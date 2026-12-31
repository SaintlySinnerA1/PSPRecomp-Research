#include "ge_gpu_backend.hpp"
#include "ge_cloud_camera_math.hpp"
#include "ge_cloudworks_present_shader.hpp"
#include "vcs_config.hpp"
#include "vcs_runtime_log.hpp"
#include "mod_render.hpp"
#include "psp_host_shared.hpp"
#include "shader_cache.hpp"
#include <map>
#include <stdexcept>
#include <string>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <set>
#include <tuple>
#include <array>
#include <bit>
#include <utility>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <limits>
#include <atomic>
#include <chrono>
#include <mutex>
#include <iterator>
#include <span>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#endif

namespace vcs {

// See ge_gpu_backend_set_cpu_presentation(). Written and read on the guest
// thread that also finishes frames.
bool g_cpu_presentation = false;

#if defined(_WIN32)
namespace {

using Microsoft::WRL::ComPtr;
constexpr std::uint32_t kReferenceWidth = 480u;
constexpr std::uint32_t kReferenceHeight = 272u;
constexpr std::size_t kGeometryUploadCapacity = 64u * 1024u * 1024u;
// Stage 45.2: persistent per-frame texture upload arena. The 44.7 path created,
// mapped and destroyed one committed upload resource for every decoded texture.
// Streaming bursts therefore paid kernel/D3D12 allocation overhead on the hot GE
// thread even though the bytes live only until the frame fence completes. Keep a
// mapped arena per frame slot instead; fence-slot reuse makes it safe without any
// extra synchronization. Oversized bursts retain a committed-resource fallback.
constexpr std::size_t kTextureUploadCapacity = 32u * 1024u * 1024u;
constexpr DXGI_FORMAT kColorFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr DXGI_FORMAT kDepthFormat = DXGI_FORMAT_D32_FLOAT;
constexpr DXGI_FORMAT kCloudFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
constexpr UINT kFrameCount = 2u;
constexpr UINT kSrvCapacity = 65536u;
constexpr UINT kSamplerCapacity = 128u;
constexpr UINT kFramebufferTargetCapacity = 256u;

struct Dx12Batch {
    GeGpuDrawDescriptor draw{};
    std::uint32_t first_vertex{};
    std::uint32_t vertex_count{};
    std::uint32_t first_index{};
    std::uint32_t index_count{};
    bool indexed{};
    // Dominant VCS 0x000115 stream kept in its original 10-byte PSP encoding.
    // A separate IA layout/VS decodes UV/5551/s16 directly on the GPU.
    bool packed_0115{};
    // GPU skinning (PSPRECOMP_GE_GPU_SKIN): the vertex stream is skin_refs and
    // VSMainSkin decodes, skins and lights the raw PSP records in skin_data.
    bool skin{};
    std::uint32_t logical_draw_count{1u};
    bool framebuffer_feedback{};
    std::uint32_t feedback_address{};
    // Stage 44.7: keep model-space vertices model-space. The 44.6 backend
    // multiplied every hardware-transform vertex on the CPU before upload,
    // throwing away the main reason for having a native GPU frontend.
    bool hardware_transform{};
    GeGpuHardwareTransform transform{};
};

struct Dx12TransformConstants {
    std::array<float, 4> row0{};
    std::array<float, 4> row1{};
    std::array<float, 4> row2{};
    std::array<float, 4> row3{};
    std::array<float, 4> view_z{};
    std::array<float, 4> uv{1.0f, 1.0f, 0.0f, 0.0f};
    std::array<float, 4> fog{};
    std::array<std::uint32_t, 4> control{};
    // Stage 45.5: affine per-draw vertex lighting for the packed 0x0115 path.
    // This replaces tens of thousands of CPU lighting evaluations with eight
    // root constants and one VS MAD.
    std::array<float, 4> color_mul{1.0f, 1.0f, 1.0f, 1.0f};
    std::array<float, 4> color_add{};
};
static_assert(sizeof(Dx12TransformConstants) == 40u * sizeof(std::uint32_t));

// Stage 45.4: the native DX12 upload stream now carries only attributes that
// actually vary per vertex.  Alpha/texture/fog/framebuffer state is constant
// for a PSP draw and is sent once as root constants.  The old stream was 56
// bytes/vertex; this one is 36 bytes (-35.7% CPU memcpy + upload traffic).
struct Dx12UploadVertex {
    float x{};
    float y{};
    float z{};
    float w{1.0f};
    std::uint32_t rgba{0xFFFFFFFFu};
    float u{};
    float v{};
    float fog_factor{1.0f};
    float q{1.0f};
};
static_assert(sizeof(Dx12UploadVertex) == 36u);

struct Dx12PixelConstants {
    std::uint32_t alpha_control{};
    std::uint32_t texture_control{};
    std::uint32_t texture_env{};
    std::uint32_t fog_control{};
    std::uint32_t framebuffer_format{};
};
static_assert(sizeof(Dx12PixelConstants) == 5u * sizeof(std::uint32_t));

struct CloudCameraCandidate {
    std::array<float, 12> view{};
    std::array<float, 16> projection{};
    // scale X/Y, center X/Y and offset X/Y from the GE viewport. Keeping this
    // with the exact draw camera lets the present shader reconstruct the same
    // rays that the native geometry path rasterized.
    std::array<float, 6> viewport{};
    std::array<float, 3> camera_position{};
    std::uint32_t target{};
    std::uint64_t weight{};
    std::uint64_t occluding_weight{};
};

struct CloudShaderConstants {
    std::array<float, 4> ray_right_time{};
    std::array<float, 4> ray_up_seed{};
    std::array<float, 4> ray_forward_opacity{};
    std::array<float, 4> camera_settings{};
    std::array<float, 4> coverage_speed{};
    std::array<float, 4> sun_direction_day{};
    std::array<float, 4> sun_color_atmosphere{};
    std::array<float, 4> cloud_color_mist{};
    std::array<float, 4> fog_color_start{};
    std::array<float, 4> brightness_padding{};
};
static_assert(sizeof(CloudShaderConstants) == 40u * sizeof(std::uint32_t));

struct CloudTemporalConstants {
    std::array<float, 4> previous_right_history{};
    std::array<float, 4> previous_up_blend{};
    std::array<float, 4> previous_forward_spatial{};
    std::array<float, 4> texel_subpixel{};
    std::array<float, 4> control{};
};
static_assert(sizeof(CloudTemporalConstants) == 20u * sizeof(std::uint32_t));

struct Dx12FrameResources {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12Resource> upload_buffer;
    std::byte *mapped_upload{};
    ComPtr<ID3D12Resource> texture_upload_buffer;
    std::byte *mapped_texture_upload{};
    std::size_t texture_upload_cursor{};
    UINT64 fence_value{};
    std::vector<ComPtr<ID3D12Resource>> transient_resources;
    UINT skin_srv_index{};  // raw view of this frame's skin_data region
};

struct Dx12TextureImage {
    ComPtr<ID3D12Resource> image;
    // Placed in a shared texture heap (see allocate_texture_block); heap
    // index 0xFFFFFFFF is a committed resource of its own.
    std::uint32_t block_heap{0xFFFFFFFFu};
    UINT64 block_offset{};
    UINT64 block_size{};
};

// Only never-submitted COPY_DEST images live here. No cached pixels,
// descriptors or retired blocks can enter the reserve.
struct TextureReserve {
    std::vector<Dx12TextureImage> side64, side128;
    bool stopped{};
    unsigned hits{};
};

enum class SharpState : std::uint8_t { None, Waiting, Ready, Refused };
constexpr std::size_t kSharpPasses = 19u;

struct Dx12Texture : Dx12TextureImage {
    GeGpuDrawDescriptor descriptor{};
    ComPtr<ID3D12Resource> pending_upload;
    std::uint32_t width{};
    std::uint32_t height{};
    std::uint32_t mip_levels{1u};
    std::uint32_t srv_index{};
    std::uint32_t sampler_index{};
    std::uint64_t checksum{};
    std::uint64_t signature_epoch{};
    std::uint64_t active_version_key{};
    std::uint64_t last_used_epoch{};
    std::vector<std::byte> rgba8;
    // The larger copy the scene is drawn with (ge_texture_sharp_dx12.inl).
    Dx12TextureImage sharp;
    std::uint64_t sharp_bytes{};
    std::uint64_t sharp_epoch{};
    std::uint32_t sharp_srv{};
    std::uint32_t sharp_seen{};
    SharpState sharp_state{SharpState::None};
    bool sharp_filled{};   // it has clear texels, and in the copy those have a colour made for them
};

struct Dx12Sharp {
    ComPtr<ID3D12RootSignature> root;
    std::array<ComPtr<ID3D12PipelineState>, kSharpPasses> pipelines;
    ComPtr<ID3D12Resource> scratch, out;
    D3D12_RESOURCE_STATES out_state{D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
    std::vector<std::uint64_t> queue;          // keys of textures
    std::array<std::uint32_t, 4> samplers{};   // by clamp u, clamp v
    std::uint64_t bytes{};
    std::uint32_t alive{}, made{};
    bool failed{};
    // How long the work takes on this card, and how many pictures to leave out after it.
    ComPtr<ID3D12QueryHeap> clock;
    ComPtr<ID3D12Resource> clock_result;
    const std::uint64_t *times{};                          // two for each frame slot
    std::array<std::uint32_t, kFrameCount> timed_work{};   // result texels in between; 0: nothing to read
    std::uint64_t ticks_per_second{};
    double least_us{};                                     // of the fastest so far, for one full picture's work
    std::uint32_t timed{}, rest{}, pause{};
};

struct SceneLight {   // ge_picture_lights_dx12.inl
    float at[3]{};        // in the space of the camera
    float colour[3]{};    // as bright as one, times its area: the sum over what makes it up
    float area = 0.0f, reach = 0.0f;
    std::uint32_t parts = 0u;
};

struct Dx12FramebufferTarget {
    std::uint32_t address{};
    // Logical PSP coordinate/texture extent represented by this target. The
    // Stage 44.6 backend treated every target as 480x272 even though VCS uses
    // larger offscreen surfaces (the world surface is sampled back through a
    // larger texture). That cropped the offscreen image before composition and
    // appeared as a large zoom in the first physical DX12 run.
    std::uint32_t logical_width{};
    std::uint32_t logical_height{};
    // `color` is always a single-sample shader-readable image. With MSAA=1 it
    // is also the render target. With MSAA>1, `msaa_color` receives rasterized
    // samples and is resolved into `color` before feedback/presentation.
    ComPtr<ID3D12Resource> color;
    ComPtr<ID3D12Resource> msaa_color;
    ComPtr<ID3D12Resource> depth;
    ComPtr<ID3D12Resource> feedback_copy;
    std::uint32_t rtv_index{};
    std::uint32_t dsv_index{};
    std::uint32_t srv_index{};
    std::uint32_t feedback_srv_index{};
    std::uint32_t depth_srv_index{};   // 0: the depth cannot be read (no look is set)
    D3D12_RESOURCE_STATES color_state{D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
    D3D12_RESOURCE_STATES msaa_state{D3D12_RESOURCE_STATE_RENDER_TARGET};
    D3D12_RESOURCE_STATES feedback_state{D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
    std::uint64_t last_render_epoch{};
    // `color` already holds the resolve of everything drawn into msaa_color.
    // Every draw goes through prepare_target_for_render, which clears this.
    bool msaa_resolved{};
};

struct Dx12RetiredSrv {
    std::uint32_t index{};
    UINT64 fence_value{};
};

// Textures live in a few large heaps instead of one committed resource each:
// on this driver a committed texture costs about 2 ms to create (a kernel
// allocation), a placed one about 60 us, and a new area's first frame makes
// 30-50 of them. Free space is kept by offset and merged with its neighbours.
struct Dx12TextureHeap {
    ComPtr<ID3D12Heap> heap;
    UINT64 size{};
    bool copies{};                  // for the sharper copies alone
    std::map<UINT64, UINT64> free;  // offset -> bytes
};

struct Dx12RetiredBlock {
    std::uint32_t heap{};
    UINT64 offset{};
    UINT64 size{};
    UINT64 fence_value{};
};

struct CloudRenderTarget {
    ComPtr<ID3D12Resource> image;
    std::uint32_t rtv_index{};
    std::uint32_t srv_index{};
    std::uint32_t width{};
    std::uint32_t height{};
    D3D12_RESOURCE_STATES state{D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
};

struct Dx12GeState {
    GeGpuBackendReport report{};
    bool enabled{};
    std::uint32_t display_framebuffer{};
    std::uint32_t target_width{480u};
    std::uint32_t target_height{272u};
    UINT sample_count{1u};
    UINT sample_quality{};
    DXGI_FORMAT depth_format{kDepthFormat};
    std::uint32_t depth_bits{32u};
    std::vector<Dx12UploadVertex> vertices;
    std::vector<std::byte> packed_0115_vertices;
    // GPU skinning: two words a vertex (byte offsets in skin_data of its draw
    // record and of its raw PSP record), and the records and raw bytes.
    std::vector<std::uint32_t> skin_refs;
    std::vector<std::byte> skin_data;
    std::size_t last_skin_record_bytes{};
    // Each such draw as it came, before it went into a batch with others (ge_picture_sun_dx12.inl); only for a game with a look.
    struct SkinDraw { std::uint32_t vertex_address, first_vertex, vertex_count, first_index, index_count; std::size_t record_at, record_bytes, raw_at, raw_bytes; };
    std::vector<SkinDraw> skin_draws;
    bool reuse_skin_records{};
    std::vector<std::uint32_t> indices;
    std::vector<Dx12Batch> batches;
    std::vector<CloudCameraCandidate> cloud_cameras;
    // Smooth mouse look: copies of the last finished game frames' draw data,
    // one per framebuffer they were drawn into (front and back buffer), so the
    // frame currently on screen can be redrawn with a turned camera.
    struct SavedFrame {
        bool valid{};
        std::uint64_t serial{};
        std::uint64_t drawn_vblank{};           // vblank the game finished drawing it
        std::uint32_t target{};                 // framebuffer the scene was drawn into
        std::array<float, 12> view{};           // its dominant (scene) camera
        std::vector<Dx12UploadVertex> vertices;
        std::vector<std::byte> packed_0115_vertices;
        std::vector<std::uint32_t> skin_refs;
        std::vector<std::byte> skin_data;
        std::vector<std::uint32_t> indices;
        std::vector<Dx12Batch> batches;
        GeViewFade fade{};
        GePictureLook look{};
    };
    bool reprojection_enabled{};
    bool replaying{};
    std::uint64_t frame_serial{};
    std::array<SavedFrame, 2> saved{};
    std::uint64_t current_vblank{};
    // A picture between two of the game's (ge_gpu_backend_set_picture_turn).
    GePictureTurn picture_turn{};
    GePictureFade picture_fade{};           // ge_gpu_backend_set_picture_fade
    GeViewFade fade{};                      // this picture's; strength 0: none
    GePictureLookOf picture_look{};         // ge_gpu_backend_set_picture_look
    GePictureLook look{};                   // this picture's
    GePictureLookCounts look_counts{};
    bool look_world{};                      // the last picture had a 3D scene
    bool look_failed{};
    ComPtr<ID3D12RootSignature> look_root_signature;
    ComPtr<ID3D12PipelineState> look_pipeline, glow_take_pipeline, glow_blur_pipeline;
    struct GlowTexture {   // small, and the same height at every resolution
        ComPtr<ID3D12Resource> image;
        UINT rtv{}, srv{};
        D3D12_RESOURCE_STATES state{};
    };
    std::array<GlowTexture, 2> glow{};
    // Soft shadows (ge_picture_shade_dx12.inl): the distances, how open, the same smooth.
    ComPtr<ID3D12RootSignature> shade_root_signature;
    std::array<ComPtr<ID3D12PipelineState>, 5> shade_pipelines;
    std::array<GlowTexture, 4> shade{};     // and how much each point is turned to the sun
    ComPtr<ID3D12Resource> shade_numbers;
    std::byte *shade_numbers_at{};
    std::uint32_t shade_slot{};
    std::vector<SceneLight> lights;         // of this picture (ge_picture_lights_dx12.inl)
    struct KeptLight { std::array<float, 3> at{}, colour{}; float there = 0.0f, shown = 0.0f, own = 0.0f; std::uint32_t still = 0u; bool seen = false; };   // from the camera; 0 to 1: how much it is there, and has one of the eight places; its own time; for how many pictures in one place
    std::vector<KeptLight> kept_lights;
    std::uint32_t lights_known{};
    struct ScenePiece { std::uint64_t key, weight; std::array<float, 16> map; };
    std::vector<ScenePiece> scene_pieces;   // the last picture's, by their key
    std::unordered_map<std::uint64_t, std::pair<std::uint64_t, std::array<float, 3>>> texture_glows;   // by its key, with its checksum
    bool shade_failed{};
    // Round shadows laid on the ground (ge_picture_ground_dx12.inl).
    ComPtr<ID3D12RootSignature> ground_root_signature;
    std::array<ComPtr<ID3D12PipelineState>, 2> ground_pipelines;
    std::array<GlowTexture, 2> ground_places;   // how far away all is, before the bodies and after them
    D3D12_RECT ground_seen{};                   // where a card can be seen
    bool ground_failed{};
    // The sun's shadows (ge_picture_sun_dx12.inl).
    struct SunPiece { GeGpuDrawDescriptor draw{}; std::uint32_t first_vertex{}, vertex_count{}, first_index{}, index_count{}; bool strip{}, off{}; std::array<float, 4> uv{}; std::array<float, 16> to_place{}; };   // off: gone, or it moves after all
    // A mesh with a matrix of its own (a cart, a flower bed, a lift): the box of its points,
    // and where in the place it has been seen. One that stays there becomes a piece.
    struct SunSpot { std::array<float, 16> at{}; std::uint32_t seen{}, unseen{}; std::int32_t piece{-1}; bool here{}, before{}, fresh{}; };   // drawn in this picture, in the last; new in this one
    struct SunMesh { std::array<float, 3> low{}, high{}; bool moves{}; std::vector<SunSpot> spots; };
    struct Sun {
        bool ready{}, failed{}, on{};          // on: in this picture
        std::array<ComPtr<ID3D12PipelineState>, 2> pipelines;
        std::array<ComPtr<ID3D12Resource>, 2> maps;   // the place's, and near the camera what moves
        std::array<UINT, 2> dsv{};
        UINT srv{};                              // the maps', then the pieces' points
        ComPtr<ID3D12Resource> buffer;           // the pieces: points, where each corner's are, corners
        std::byte *mapped{};
        std::size_t data_used{}, refs_used{}, indices_used{};
        std::vector<SunPiece> pieces;
        std::unordered_set<std::uint64_t> known;
        std::unordered_map<std::uint64_t, SunMesh> meshes;
        std::vector<std::uint8_t> not_near;      // by batch: not for the near map
        std::uint32_t place{};
        bool placed{}, far_drawn{}, full{};
        std::array<float, 3> sizes{}, far_from{}, far_centre{}, near_centre{};
        std::array<float, 16> map{}, view{};     // the place's matrix, and that without its size
        std::array<std::array<float, 4>, 3> far_rows{}, near_rows{};
    } sun;
    bool between_replay{};                  // drawing one now
    SavedFrame between_saved;               // the picture on screen; valid once per picture
    Dx12FramebufferTarget between_target;   // its own surface, not in frame_targets
    UINT64 between_fence{};                 // the last one's
    std::uint32_t between_misses{}, between_since_miss{}, between_pause{}, between_pause_length{300u};
    bool between_snapshot_wanted{}, between_snapshot_ready{};
    std::vector<std::byte> between_rgba;
    std::chrono::steady_clock::time_point last_shown{};
    std::vector<std::byte> frame_rgba;
    std::vector<std::byte> last_texture_rgba;

    ComPtr<IDXGIFactory6> factory;
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    std::array<Dx12FrameResources, kFrameCount> frames;
    UINT frame_cursor{};
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12CommandAllocator> texture_allocator;
    ComPtr<ID3D12GraphicsCommandList> texture_list;
    ComPtr<ID3D12DescriptorHeap> rtv_heap;
    ComPtr<ID3D12DescriptorHeap> dsv_heap;
    ComPtr<ID3D12DescriptorHeap> srv_heap;
    ComPtr<ID3D12DescriptorHeap> sampler_heap;
    UINT rtv_stride{};
    UINT dsv_stride{};
    UINT srv_stride{};
    UINT sampler_stride{};
    UINT next_rtv{};
    UINT next_dsv{};
    UINT next_srv{1u};
    UINT next_sampler{1u};
    std::unordered_map<std::uint32_t, Dx12FramebufferTarget> frame_targets;
    ComPtr<ID3D12Resource> readback_buffer;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT readback_footprint{};
    UINT readback_rows{};
    UINT64 readback_row_size{};
    UINT64 readback_bytes{};
    ComPtr<ID3D12Fence> fence;
    HANDLE fence_event{};
    UINT64 next_fence{1u};
    ComPtr<ID3D12RootSignature> root_signature;
    ComPtr<ID3D12RootSignature> cloud_root_signature;
    ComPtr<ID3DBlob> vertex_shader;
    ComPtr<ID3DBlob> packed_0115_vertex_shader;
    ComPtr<ID3DBlob> skin_vertex_shader;
    ComPtr<ID3DBlob> fade_pixel_shader, around_pixel_shader;   // PSMainFade, PSMainAround
    ComPtr<ID3DBlob> sun_pixel_shader;                         // PSSun
    ComPtr<ID3DBlob> pixel_shader;
    std::unordered_map<std::uint64_t, ComPtr<ID3D12PipelineState>> pipelines;
    std::unordered_map<std::uint64_t, Dx12Texture> textures;
    // Hot draw streams reuse the same texture for long runs. Avoid repeating an
    // unordered_map probe in texture_available() and again while recording the
    // same batch sequence. unordered_map node addresses survive rehash; the
    // cache is explicitly cleared before erasing any texture node.
    std::uint64_t last_texture_lookup_key{};
    Dx12Texture *last_texture_lookup{};
    std::vector<std::uint64_t> pending_texture_keys;
    std::vector<std::uint32_t> free_texture_srvs;
    std::vector<Dx12RetiredSrv> retired_texture_srvs;
    std::vector<Dx12TextureHeap> texture_heaps;
    TextureReserve reserve;
    Dx12Sharp sharp;
    std::vector<Dx12RetiredBlock> retired_texture_blocks;
    std::unordered_map<std::uint64_t, std::uint32_t> sampler_cache;
    std::unordered_set<std::uint32_t> known_frame_targets;
    std::uint32_t last_registered_framebuffer_target{0xFFFFFFFFu};
    std::uint64_t texture_cache_bytes{};
    std::uint64_t frame_epoch{1u};
    std::uint64_t texture_flush_epoch{};

    // CPU-presented frames (movies) reach the flip-model swapchain through this
    // small texture; GDI paints are invisible once the swapchain owns the window.
    Dx12FramebufferTarget cpu_frame{};
    ComPtr<ID3D12Resource> cpu_frame_upload;
    std::byte *cpu_frame_mapped{};
    std::uint32_t cpu_frame_width{};
    std::uint32_t cpu_frame_height{};
    std::uint32_t cpu_frame_pitch{};

    ComPtr<IDXGISwapChain3> swapchain;
    ComPtr<ID3D12DescriptorHeap> swap_rtv_heap;
    std::array<ComPtr<ID3D12Resource>, kFrameCount> backbuffers;
    UINT swap_rtv_stride{};
    std::uint32_t swap_width{};
    std::uint32_t swap_height{};
    ComPtr<ID3D12PipelineState> present_pipeline;
    ComPtr<ID3D12PipelineState> cloud_target_pipeline;
    ComPtr<ID3D12PipelineState> cloud_resolve_pipeline;
    ComPtr<ID3D12PipelineState> cloud_composite_pipeline;
    ComPtr<ID3DBlob> present_vertex_shader;
    ComPtr<ID3DBlob> present_pixel_shader;
    ComPtr<ID3DBlob> cloud_target_pixel_shader;
    ComPtr<ID3DBlob> cloud_resolve_pixel_shader;
    ComPtr<ID3DBlob> cloud_composite_pixel_shader;
    std::array<CloudRenderTarget, 2> cloud_history;
    CloudRenderTarget cloud_march;
    std::array<std::uint32_t, 2> cloud_resolve_srv_base{};
    std::uint32_t cloud_history_index{};
    std::uint32_t cloud_temporal_frame{};
    std::array<float, 3> cloud_previous_camera{};
    std::array<float, 9> cloud_previous_ray_basis{};
    bool cloud_history_valid{};
    bool direct_present_ok{};
    std::uint32_t presented_framebuffer{};
    std::uint32_t missed_display_intervals{};
    bool swapchain_tearing{};
    HWND native_window{};
    bool readback_enabled{};
    bool texture_upload_ring_enabled{true};
    std::string adapter_name;
};

Dx12GeState &state() {
    static Dx12GeState s;
    return s;
}

// One-off frame snapshots (ge_gpu_backend_request_snapshot). Requested from
// the guest thread, filled by the frame finish on the same thread, so the
// mutex only guards against a reader on another thread.
struct SnapshotState {
    std::mutex mutex;
    std::atomic<bool> requested{false};
    std::atomic<bool> ready{false};
    std::atomic<bool> by_address{false};
    std::atomic<std::uint32_t> address{0};
    std::vector<std::byte> rgba;
    std::uint32_t width{};
    std::uint32_t height{};
};
// ge_gpu_backend_watch_model: what to look for, and what was found.
struct ModelWatch {
    std::mutex mutex;
    float lengths[3]{};
    bool found{false};
    GeGpuModelOnScreen seen{};
};
ModelWatch &model_watch() {
    static ModelWatch watch;
    return watch;
}

SnapshotState &snapshot_state() {
    static SnapshotState s;
    return s;
}

std::uint64_t hash_mix(std::uint64_t hash, std::uint64_t value) noexcept {
    hash ^= value + 0x9E3779B97F4A7C15ull + (hash << 6u) + (hash >> 2u);
    return hash;
}

std::uint64_t texture_key(const GeGpuDrawDescriptor &draw) noexcept {
    if (draw.texture_cache_key_hint != 0u) return draw.texture_cache_key_hint;
    std::uint64_t key = 0xCBF29CE484222325ull;
    const std::uint32_t levels = draw.texture_level_addresses[0] != 0u && draw.texture_mipmap_enabled
        ? std::min<std::uint32_t>(8u, draw.texture_max_level + 1u) : 1u;
    key = hash_mix(key, levels);
    for (std::uint32_t level = 0u; level < levels; ++level) {
        key = hash_mix(key, draw.texture_level_addresses[level] != 0u
            ? draw.texture_level_addresses[level] : draw.texture_address);
        key = hash_mix(key, draw.texture_level_buffer_widths[level] != 0u
            ? draw.texture_level_buffer_widths[level] : draw.texture_buffer_width);
        key = hash_mix(key, draw.texture_level_widths[level] != 0u
            ? draw.texture_level_widths[level] : draw.texture_width);
        key = hash_mix(key, draw.texture_level_heights[level] != 0u
            ? draw.texture_level_heights[level] : draw.texture_height);
    }
    key = hash_mix(key, draw.texture_format);
    key = hash_mix(key, draw.clut_address);
    key = hash_mix(key, draw.clut_format);
    key = hash_mix(key, draw.clut_shift);
    key = hash_mix(key, draw.clut_mask);
    key = hash_mix(key, draw.clut_start);
    key = hash_mix(key, draw.clut_checksum);
    key = hash_mix(key, static_cast<std::uint64_t>(draw.texture_swizzled));
    key = hash_mix(key, static_cast<std::uint64_t>(draw.texture_min_linear));
    key = hash_mix(key, static_cast<std::uint64_t>(draw.texture_mag_linear));
    key = hash_mix(key, static_cast<std::uint64_t>(draw.texture_mipmap_enabled));
    key = hash_mix(key, static_cast<std::uint64_t>(draw.texture_mipmap_linear));
    key = hash_mix(key, draw.texture_max_level);
    key = hash_mix(key, draw.texture_level_mode);
    key = hash_mix(key, static_cast<std::uint32_t>(draw.texture_level_offset16));
    key = hash_mix(key, draw.texture_selected_level);
    key = hash_mix(key, static_cast<std::uint64_t>(draw.texture_clamp_u));
    key = hash_mix(key, static_cast<std::uint64_t>(draw.texture_clamp_v));
    return key;
}

D3D12_CPU_DESCRIPTOR_HANDLE rtv_cpu(Dx12GeState &s, UINT index) noexcept {
    D3D12_CPU_DESCRIPTOR_HANDLE h = s.rtv_heap->GetCPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<SIZE_T>(index) * s.rtv_stride;
    return h;
}

D3D12_CPU_DESCRIPTOR_HANDLE dsv_cpu(Dx12GeState &s, UINT index) noexcept {
    D3D12_CPU_DESCRIPTOR_HANDLE h = s.dsv_heap->GetCPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<SIZE_T>(index) * s.dsv_stride;
    return h;
}

D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu(Dx12GeState &s, UINT index) noexcept {
    D3D12_CPU_DESCRIPTOR_HANDLE h = s.srv_heap->GetCPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<SIZE_T>(index) * s.srv_stride;
    return h;
}

D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu(Dx12GeState &s, UINT index) noexcept {
    D3D12_GPU_DESCRIPTOR_HANDLE h = s.srv_heap->GetGPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<UINT64>(index) * s.srv_stride;
    return h;
}

D3D12_CPU_DESCRIPTOR_HANDLE sampler_cpu(Dx12GeState &s, UINT index) noexcept {
    D3D12_CPU_DESCRIPTOR_HANDLE h = s.sampler_heap->GetCPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<SIZE_T>(index) * s.sampler_stride;
    return h;
}

D3D12_GPU_DESCRIPTOR_HANDLE sampler_gpu(Dx12GeState &s, UINT index) noexcept {
    D3D12_GPU_DESCRIPTOR_HANDLE h = s.sampler_heap->GetGPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<UINT64>(index) * s.sampler_stride;
    return h;
}

void reap_retired_texture_srvs(Dx12GeState &s) noexcept {
    if (!s.fence || s.retired_texture_srvs.empty()) return;
    const UINT64 completed = s.fence->GetCompletedValue();
    std::size_t write = 0u;
    for (std::size_t i = 0u; i < s.retired_texture_srvs.size(); ++i) {
        const Dx12RetiredSrv retired = s.retired_texture_srvs[i];
        if (retired.fence_value == 0u || completed >= retired.fence_value) {
            s.free_texture_srvs.push_back(retired.index);
        } else {
            if (write != i) s.retired_texture_srvs[write] = retired;
            ++write;
        }
    }
    s.retired_texture_srvs.resize(write);
}

std::uint32_t allocate_texture_srv(Dx12GeState &s) noexcept {
    reap_retired_texture_srvs(s);
    if (!s.free_texture_srvs.empty()) {
        const std::uint32_t index = s.free_texture_srvs.back();
        s.free_texture_srvs.pop_back();
        ++s.report.recycled_texture_descriptor_sets;
        return index;
    }
    if (s.next_srv >= kSrvCapacity) return 0u;
    return s.next_srv++;
}

void retire_texture_srv(Dx12GeState &s, std::uint32_t index) noexcept {
    if (index == 0u) return;
    UINT64 retire_after = 0u;
    for (const Dx12FrameResources &frame : s.frames)
        retire_after = std::max(retire_after, frame.fence_value);
    if (!s.fence || retire_after == 0u || s.fence->GetCompletedValue() >= retire_after)
        s.free_texture_srvs.push_back(index);
    else
        s.retired_texture_srvs.push_back({index, retire_after});
}

constexpr UINT64 kTextureHeapBytes = 64ull * 1024ull * 1024ull;

void drop_sharp_texture(Dx12GeState &s, Dx12Texture &texture) noexcept;
bool sharp_textures_wanted() noexcept;
bool ensure_sharp_textures(Dx12GeState &s) noexcept;

bool texture_heaps_enabled() noexcept {
    static const bool on = [] {
        const char *v = std::getenv("PSPRECOMP_DX12_TEXTURE_HEAPS");
        return v == nullptr || *v != '0';
    }();
    return on;
}

void free_texture_block(Dx12GeState &s, std::uint32_t heap_index, UINT64 offset, UINT64 size) noexcept {
    if (heap_index >= s.texture_heaps.size() || size == 0u) return;
    std::map<UINT64, UINT64> &free = s.texture_heaps[heap_index].free;
    auto next = free.lower_bound(offset);
    if (next != free.end() && offset + size == next->first) {
        size += next->second;
        next = free.erase(next);
    }
    if (next != free.begin()) {
        auto previous = std::prev(next);
        if (previous->first + previous->second == offset) {
            previous->second += size;
            return;
        }
    }
    free.emplace(offset, size);
}

void reap_retired_texture_blocks(Dx12GeState &s) noexcept {
    if (s.retired_texture_blocks.empty()) return;
    const UINT64 completed = s.fence ? s.fence->GetCompletedValue() : ~UINT64{0};
    std::size_t write = 0u;
    for (std::size_t i = 0u; i < s.retired_texture_blocks.size(); ++i) {
        const Dx12RetiredBlock retired = s.retired_texture_blocks[i];
        if (retired.fence_value == 0u || completed >= retired.fence_value) {
            free_texture_block(s, retired.heap, retired.offset, retired.size);
        } else {
            if (write != i) s.retired_texture_blocks[write] = retired;
            ++write;
        }
    }
    s.retired_texture_blocks.resize(write);
}

// The block returns to its heap once every frame that could sample the
// texture has finished, as retire_texture_srv does for the descriptor.
void retire_texture_block(Dx12GeState &s, Dx12TextureImage &texture) noexcept {
    if (texture.block_heap == 0xFFFFFFFFu) return;
    UINT64 retire_after = 0u;
    for (const Dx12FrameResources &frame : s.frames)
        retire_after = std::max(retire_after, frame.fence_value);
    if (!s.fence || retire_after == 0u || s.fence->GetCompletedValue() >= retire_after)
        free_texture_block(s, texture.block_heap, texture.block_offset, texture.block_size);
    else
        s.retired_texture_blocks.push_back({texture.block_heap, texture.block_offset, texture.block_size, retire_after});
    texture.block_heap = 0xFFFFFFFFu;
}

bool add_texture_heap(Dx12GeState &s, UINT64 bytes, bool copies = false) noexcept {
    D3D12_HEAP_DESC desc{};
    desc.SizeInBytes = bytes;
    desc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
    desc.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    desc.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;
    Dx12TextureHeap heap{};
    if (FAILED(s.device->CreateHeap(&desc, IID_PPV_ARGS(&heap.heap)))) return false;
    heap.size = bytes;
    heap.copies = copies;
    heap.free.emplace(0u, bytes);
    s.texture_heaps.push_back(std::move(heap));
    return true;
}

// Release unused images before growing a heap. Nothing in these lists
// has been submitted, so there is no fence to wait for.
void discard_texture_reserve(Dx12GeState &s) noexcept {
    for (auto *bucket : {&s.reserve.side64, &s.reserve.side128}) {
        for (auto &image : *bucket) {
            image.image.Reset();
            free_texture_block(s, image.block_heap, image.block_offset, image.block_size);
        }
        bucket->clear();
    }
    s.reserve.stopped = true;
}

// Speculation must never grow the heaps or displace a required allocation. The
// sharper copies have heaps of their own: they are many times as large, and in
// the shared ones they would push the reserve out.
bool allocate_texture_block(Dx12GeState &s, UINT64 size, UINT64 alignment, std::uint32_t &heap_index,
                            UINT64 &offset, bool speculative, bool copies = false) noexcept {
    if (size == 0u || size > kTextureHeapBytes / 2u) return false;
    reap_retired_texture_blocks(s);
    const auto fit = [&](std::uint32_t h) -> bool {
        if (s.texture_heaps[h].copies != copies) return false;
        std::map<UINT64, UINT64> &free = s.texture_heaps[h].free;
        for (auto it = free.begin(); it != free.end(); ++it) {
            const UINT64 start = (it->first + alignment - 1u) & ~(alignment - 1u);
            const UINT64 end = it->first + it->second;
            if (start + size > end) continue;
            const UINT64 range_start = it->first;
            free.erase(it);
            if (start > range_start) free.emplace(range_start, start - range_start);
            if (start + size < end) free.emplace(start + size, end - (start + size));
            heap_index = h;
            offset = start;
            return true;
        }
        return false;
    };
    for (std::uint32_t h = 0u; h < s.texture_heaps.size(); ++h)
        if (fit(h)) return true;
    if (speculative) return false;
    if (!copies && (!s.reserve.side64.empty() || !s.reserve.side128.empty())) {
        discard_texture_reserve(s);
        for (std::uint32_t h = 0u; h < s.texture_heaps.size(); ++h)
            if (fit(h)) return true;
    }
    if (!add_texture_heap(s, kTextureHeapBytes, copies)) return false;
    return fit(static_cast<std::uint32_t>(s.texture_heaps.size() - 1u));
}

D3D12_CPU_DESCRIPTOR_HANDLE swap_rtv(Dx12GeState &s, UINT index) noexcept {
    D3D12_CPU_DESCRIPTOR_HANDLE h = s.swap_rtv_heap->GetCPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<SIZE_T>(index) * s.swap_rtv_stride;
    return h;
}

std::uint64_t fnv1a64(std::span<const std::byte> bytes) noexcept {
    std::uint64_t hash = 1469598103934665603ull;
    for (const std::byte b : bytes) {
        hash ^= static_cast<std::uint8_t>(b);
        hash *= 1099511628211ull;
    }
    return hash;
}

std::uint32_t packed_texture_control(const GeGpuDrawDescriptor &draw, bool enabled) noexcept {
    return (draw.texture_function & 0xFFu) |
           (static_cast<std::uint32_t>(draw.texture_use_alpha ? 1u : 0u) << 8u) |
           (static_cast<std::uint32_t>(draw.texture_double_color ? 1u : 0u) << 16u) |
           (static_cast<std::uint32_t>(enabled ? 1u : 0u) << 24u);
}

std::uint32_t packed_alpha_control(const GeGpuDrawDescriptor &draw) noexcept {
    return static_cast<std::uint32_t>(draw.alpha_test_enabled ? 1u : 0u) |
           ((draw.alpha_function & 7u) << 8u) |
           ((draw.alpha_reference & 0xFFu) << 16u) |
           ((draw.alpha_mask & 0xFFu) << 24u);
}

// The GE worked in full colours and rounded to a 16-bit framebuffer's 32 or 64 shades only when it wrote, with a
// pattern of dots over the edges. The shader rounds before blending and has no dots, so haze laid over a picture
// had steps in it. The render target is 8 bits a colour in any case: with this on, nothing is rounded.
bool full_color_wanted() noexcept {
    static const bool on = [] {   // PSPRECOMP_DX12_FULL_COLOR: 0 or 1 over the setting
        const char *v = std::getenv("PSPRECOMP_DX12_FULL_COLOR");
        return v != nullptr && *v != '\0' ? *v != '0' : vcs_configuration().rendering.full_color;
    }();
    return on;
}

Dx12PixelConstants make_pixel_constants(const GeGpuDrawDescriptor &draw,
                                        bool sampled_texture) noexcept {
    Dx12PixelConstants out{};
    out.alpha_control = packed_alpha_control(draw);
    out.texture_control = packed_texture_control(draw, sampled_texture);
    out.texture_env = draw.texture_env & 0x00FFFFFFu;
    out.fog_control = (draw.fog_color & 0x00FFFFFFu) |
        (static_cast<std::uint32_t>(draw.fog_enabled ? 0xFFu : 0u) << 24u);
    out.framebuffer_format = draw.framebuffer_format & 3u;
    if (out.framebuffer_format != 3u && full_color_wanted()) {
        static bool said = false;
        if (!std::exchange(said, true))
            std::cerr << "[ge-color] 8 bits a colour kept; the game's framebuffer has format " << out.framebuffer_format << '\n';
        out.framebuffer_format = 3u;   // 8888
    }
    return out;
}

Dx12UploadVertex make_upload_vertex(const GeGpuVertex &source) noexcept {
    return {source.x, source.y, source.z, source.w, source.rgba, source.u, source.v,
            source.fog_factor, source.q};
}

bool native_indexed_draw_enabled() noexcept {
    static const bool enabled = [] {
        const char *text = std::getenv("PSPRECOMP_DX12_NATIVE_INDEXED_DRAW");
        if (text == nullptr || *text == '\0') return false;
        return std::strcmp(text, "0") != 0 &&
               std::strcmp(text, "false") != 0 && std::strcmp(text, "FALSE") != 0 &&
               std::strcmp(text, "off") != 0 && std::strcmp(text, "OFF") != 0;
    }();
    return enabled;
}

std::string hr_text(HRESULT hr, const char *where) {
    std::ostringstream out;
    out << where << " failed (HRESULT=0x" << std::hex << std::uppercase
        << static_cast<unsigned long>(hr) << ')';
    LPSTR message = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                        FORMAT_MESSAGE_IGNORE_INSERTS;
    if (FormatMessageA(flags, nullptr, static_cast<DWORD>(hr),
                       MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                       reinterpret_cast<LPSTR>(&message), 0u, nullptr) != 0u && message != nullptr) {
        std::string text(message);
        LocalFree(message);
        while (!text.empty() && (text.back() == '\r' || text.back() == '\n')) text.pop_back();
        if (!text.empty()) out << ": " << text;
    }
    return out.str();
}

void transition(ID3D12GraphicsCommandList *list, ID3D12Resource *resource,
                D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) noexcept {
    if (before == after || list == nullptr || resource == nullptr) return;
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    list->ResourceBarrier(1u, &barrier);
}

void prepare_target_for_render(Dx12GeState &s, Dx12FramebufferTarget &target) noexcept {
    target.msaa_resolved = false;
    if (target.msaa_color) {
        transition(s.list.Get(), target.msaa_color.Get(), target.msaa_state,
                   D3D12_RESOURCE_STATE_RENDER_TARGET);
        target.msaa_state = D3D12_RESOURCE_STATE_RENDER_TARGET;
    } else {
        transition(s.list.Get(), target.color.Get(), target.color_state,
                   D3D12_RESOURCE_STATE_RENDER_TARGET);
        target.color_state = D3D12_RESOURCE_STATE_RENDER_TARGET;
    }
}

void resolve_target_for_sampling(Dx12GeState &s, Dx12FramebufferTarget &target,
                                 bool resume_render) noexcept {
    // The bloom samples the screen from ~100 small draws a frame; resolving
    // the whole MSAA target again for each of them cost ~5 ms of GPU time.
    if (target.msaa_color && !target.msaa_resolved) {
        target.msaa_resolved = true;
        transition(s.list.Get(), target.msaa_color.Get(), target.msaa_state,
                   D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
        target.msaa_state = D3D12_RESOURCE_STATE_RESOLVE_SOURCE;
        transition(s.list.Get(), target.color.Get(), target.color_state,
                   D3D12_RESOURCE_STATE_RESOLVE_DEST);
        target.color_state = D3D12_RESOURCE_STATE_RESOLVE_DEST;
        s.list->ResolveSubresource(target.color.Get(), 0u, target.msaa_color.Get(), 0u,
                                   kColorFormat);
        ++s.report.dx12_resolves;
        transition(s.list.Get(), target.color.Get(), target.color_state,
                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        target.color_state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        if (resume_render) prepare_target_for_render(s, target);
    } else {
        transition(s.list.Get(), target.color.Get(), target.color_state,
                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        target.color_state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    }
}

// PSPRECOMP_GPU_WAIT_DIAG=<ms>: log every wait for the GPU that takes at
// least that long, with the vblank and the calling line. The CPU waiting for
// the graphics card looks like idle time in a profile.
void note_gpu_wait(const char *what, int line, std::chrono::steady_clock::time_point since) noexcept {
    static const double threshold_ms = [] {
        const char *v = std::getenv("PSPRECOMP_GPU_WAIT_DIAG");
        return v != nullptr ? std::atof(v) : -1.0;
    }();
    if (threshold_ms < 0.0) return;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since).count();
    if (ms >= threshold_ms)
        std::fprintf(stderr, "[gpu-wait] %s from line %d: %.2f ms at vblank %llu\n", what, line, ms,
                     static_cast<unsigned long long>(host_display_vblank_index()));
}

bool wait_for_fence(Dx12GeState &s, UINT64 value, std::string &error, int line = __builtin_LINE()) noexcept {
    if (value == 0u || !s.fence || s.fence->GetCompletedValue() >= value) return true;
    const auto wait_start = std::chrono::steady_clock::now();
    HRESULT hr = s.fence->SetEventOnCompletion(value, s.fence_event);
    if (FAILED(hr)) {
        error = hr_text(hr, "ID3D12Fence::SetEventOnCompletion(GE frame)");
        return false;
    }
    const DWORD result = WaitForSingleObject(s.fence_event, 5000u);
    note_gpu_wait("frame fence", line, wait_start);
    if (result != WAIT_OBJECT_0) {
        std::ostringstream out;
        out << "DirectX 12 frame fence wait failed/timed out (wait=" << result << ')';
        if (s.device) {
            const HRESULT removed = s.device->GetDeviceRemovedReason();
            if (FAILED(removed)) out << "; device removed reason=0x" << std::hex
                                     << static_cast<unsigned long>(removed);
        }
        error = out.str();
        return false;
    }
    return true;
}

bool wait_for_gpu(Dx12GeState &s, std::string &error, int line = __builtin_LINE()) noexcept {
    if (!s.queue || !s.fence) return true;
    const auto wait_start = std::chrono::steady_clock::now();
    const UINT64 value = s.next_fence++;
    HRESULT hr = s.queue->Signal(s.fence.Get(), value);
    if (FAILED(hr)) {
        error = hr_text(hr, "ID3D12CommandQueue::Signal(GE)");
        return false;
    }
    if (s.fence->GetCompletedValue() >= value) return true;
    hr = s.fence->SetEventOnCompletion(value, s.fence_event);
    if (FAILED(hr)) {
        error = hr_text(hr, "ID3D12Fence::SetEventOnCompletion(GE)");
        return false;
    }
    const DWORD result = WaitForSingleObject(s.fence_event, 5000u);
    note_gpu_wait("GPU idle", line, wait_start);
    if (result != WAIT_OBJECT_0) {
        std::ostringstream out;
        out << "DirectX 12 GE fence wait failed/timed out (wait=" << result << ')';
        if (s.device) {
            const HRESULT removed = s.device->GetDeviceRemovedReason();
            if (FAILED(removed)) out << "; device removed reason=0x" << std::hex
                                     << static_cast<unsigned long>(removed);
        }
        error = out.str();
        return false;
    }
    return true;
}

bool select_adapter(Dx12GeState &s, std::string &error) noexcept {
    for (UINT index = 0u;; ++index) {
        ComPtr<IDXGIAdapter1> candidate;
        HRESULT hr = s.factory->EnumAdapterByGpuPreference(
            index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&candidate));
        if (hr == DXGI_ERROR_NOT_FOUND) break;
        if (FAILED(hr)) continue;
        DXGI_ADAPTER_DESC1 desc{};
        candidate->GetDesc1(&desc);
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0u) continue;
        if (SUCCEEDED(D3D12CreateDevice(candidate.Get(), D3D_FEATURE_LEVEL_11_0,
                                         __uuidof(ID3D12Device), nullptr))) {
            s.adapter = candidate;
            char utf8[512]{};
            const int count = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1,
                                                   utf8, static_cast<int>(sizeof(utf8)), nullptr, nullptr);
            s.adapter_name = count > 0 ? utf8 : "Direct3D 12 adapter";
            return true;
        }
    }
    error = "No Direct3D 12-capable hardware adapter was found for the GE renderer";
    return false;
}

// The same buffer for the depth test and for a shader to read.
struct ReadableDepth { DXGI_FORMAT resource, view; };
ReadableDepth readable_depth(DXGI_FORMAT format) noexcept {
    if (format == DXGI_FORMAT_D16_UNORM) return {DXGI_FORMAT_R16_TYPELESS, DXGI_FORMAT_R16_UNORM};
    if (format == DXGI_FORMAT_D24_UNORM_S8_UINT) return {DXGI_FORMAT_R24G8_TYPELESS, DXGI_FORMAT_R24_UNORM_X8_TYPELESS};
    return {DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_R32_FLOAT};
}

DXGI_FORMAT requested_depth_format(std::uint32_t bits) noexcept {
    if (bits <= 16u) return DXGI_FORMAT_D16_UNORM;
    if (bits <= 24u) return DXGI_FORMAT_D24_UNORM_S8_UINT;
    return DXGI_FORMAT_D32_FLOAT;
}

bool format_supports_depth(ID3D12Device *device, DXGI_FORMAT format) noexcept {
    if (device == nullptr) return false;
    D3D12_FEATURE_DATA_FORMAT_SUPPORT support{};
    support.Format = format;
    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))))
        return false;
    return (support.Support1 & D3D12_FORMAT_SUPPORT1_DEPTH_STENCIL) != 0u;
}

void select_depth_and_msaa(Dx12GeState &s) noexcept {
    const RenderingConfiguration &rendering = vcs_configuration().rendering;
    s.depth_bits = rendering.depth_precision;
    s.depth_format = requested_depth_format(rendering.depth_precision);
    if (!format_supports_depth(s.device.Get(), s.depth_format)) {
        s.depth_format = DXGI_FORMAT_D32_FLOAT;
        s.depth_bits = 32u;
    }

    UINT requested = static_cast<UINT>(std::clamp(rendering.msaa, 1u, 16u));
    if (requested != 1u && requested != 2u && requested != 4u &&
        requested != 8u && requested != 16u) requested = 1u;
    s.sample_count = 1u;
    s.sample_quality = 0u;
    for (UINT samples = requested; samples >= 2u; samples >>= 1u) {
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS color{};
        color.Format = kColorFormat;
        color.SampleCount = samples;
        color.Flags = D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE;
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS depth{};
        depth.Format = s.depth_format;
        depth.SampleCount = samples;
        depth.Flags = D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE;
        const bool color_ok = SUCCEEDED(s.device->CheckFeatureSupport(
            D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &color, sizeof(color))) &&
            color.NumQualityLevels != 0u;
        const bool depth_ok = SUCCEEDED(s.device->CheckFeatureSupport(
            D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &depth, sizeof(depth))) &&
            depth.NumQualityLevels != 0u;
        if (color_ok && depth_ok) {
            s.sample_count = samples;
            // Quality 0 is universally valid whenever NumQualityLevels > 0 and
            // avoids vendor-specific quality-mode assumptions.
            s.sample_quality = 0u;
            break;
        }
    }
    s.report.dx12_msaa_samples = s.sample_count;
    s.report.dx12_depth_bits = s.depth_bits;
}

D3D12_COMPARISON_FUNC depth_compare(std::uint32_t function) noexcept {
    switch (function & 7u) {
    case 0u: return D3D12_COMPARISON_FUNC_NEVER;
    case 1u: return D3D12_COMPARISON_FUNC_ALWAYS;
    case 2u: return D3D12_COMPARISON_FUNC_EQUAL;
    case 3u: return D3D12_COMPARISON_FUNC_NOT_EQUAL;
    case 4u: return D3D12_COMPARISON_FUNC_LESS;
    case 5u: return D3D12_COMPARISON_FUNC_LESS_EQUAL;
    case 6u: return D3D12_COMPARISON_FUNC_GREATER;
    case 7u: return D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    }
    return D3D12_COMPARISON_FUNC_ALWAYS;
}

std::size_t blend_variant(const GeGpuDrawDescriptor &draw) noexcept {
    if (!draw.blend_enabled || draw.clear_mode) return 0u;
    const std::uint32_t eq = draw.blend_equation & 7u;
    const std::uint32_t src = draw.blend_source_factor & 0xFu;
    const std::uint32_t dst = draw.blend_dest_factor & 0xFu;
    if (eq == 0u && src == 2u && dst == 3u) return 1u; // src alpha / inv src alpha
    if (eq == 0u && src == 10u && dst == 10u) {
        const std::uint32_t fs = draw.blend_fix_source & 0x00FFFFFFu;
        const std::uint32_t fd = draw.blend_fix_dest & 0x00FFFFFFu;
        if (fs == 0x00FFFFFFu && fd == 0u) return 2u; // replace
        if (fs == 0x00FFFFFFu && fd == 0x00FFFFFFu) return 3u; // additive
        bool complements = true;
        for (std::uint32_t shift = 0u; shift < 24u; shift += 8u)
            complements &= (((fs >> shift) & 0xFFu) + ((fd >> shift) & 0xFFu)) == 0xFFu;
        if (complements) return 4u; // blend factor / inverse blend factor
    }
    if (eq == 0u && src == 2u && dst == 10u &&
        (draw.blend_fix_dest & 0x00FFFFFFu) == 0x00FFFFFFu) return 5u;
    // Every other way the GE has. Until 2026-12-30 these were drawn with no blending at all: MHFU's shafts of
    // light in the Desert's gorge (0.7 of them on top of the whole picture) stood there as black spikes.
    // PSPRECOMP_GE_BLEND=0: as before.
    static const bool all = [] { const char *v = std::getenv("PSPRECOMP_GE_BLEND"); return v == nullptr || std::atoi(v) != 0; }();
    return all ? 6u : 0u;
}

// Variant 6: the GE's equation and factors as D3D12's.
struct GeneralBlend {
    D3D12_BLEND source = D3D12_BLEND_ONE, dest = D3D12_BLEND_ZERO;
    D3D12_BLEND_OP op = D3D12_BLEND_OP_ADD;
    std::uint32_t factor = 0u;   // the colour both may use
    bool exact = true;
};
GeneralBlend general_blend(const GeGpuDrawDescriptor &draw) noexcept {
    GeneralBlend b;
    const std::uint32_t eq = draw.blend_equation & 7u, src = draw.blend_source_factor & 0xFu, dst = draw.blend_dest_factor & 0xFu;
    const std::uint32_t fs = draw.blend_fix_source & 0x00FFFFFFu, fd = draw.blend_fix_dest & 0x00FFFFFFu;
    bool taken = false;   // D3D12 has one such colour, the GE two
    const auto fixed = [&](std::uint32_t colour) {
        if (colour == 0u) return D3D12_BLEND_ZERO;
        if (colour == 0x00FFFFFFu) return D3D12_BLEND_ONE;
        if (!taken) { taken = true; b.factor = colour; return D3D12_BLEND_BLEND_FACTOR; }
        if (colour == b.factor) return D3D12_BLEND_BLEND_FACTOR;
        if (colour != (b.factor ^ 0x00FFFFFFu)) b.exact = false;
        return D3D12_BLEND_INV_BLEND_FACTOR;
    };
    const auto factor = [&](std::uint32_t kind, bool source, std::uint32_t colour) {
        switch (kind) {
        case 0u: return source ? D3D12_BLEND_DEST_COLOR : D3D12_BLEND_SRC_COLOR;
        case 1u: return source ? D3D12_BLEND_INV_DEST_COLOR : D3D12_BLEND_INV_SRC_COLOR;
        case 2u: return D3D12_BLEND_SRC_ALPHA;
        case 3u: return D3D12_BLEND_INV_SRC_ALPHA;
        case 4u: return D3D12_BLEND_DEST_ALPHA;
        case 5u: return D3D12_BLEND_INV_DEST_ALPHA;
        // Twice the alpha: D3D12 has no such factor.
        case 6u: b.exact = false; return D3D12_BLEND_SRC_ALPHA;
        case 7u: b.exact = false; return D3D12_BLEND_INV_SRC_ALPHA;
        case 8u: b.exact = false; return D3D12_BLEND_DEST_ALPHA;
        case 9u: b.exact = false; return D3D12_BLEND_INV_DEST_ALPHA;
        case 10u: return fixed(colour);
        default: return D3D12_BLEND_ONE;   // as the software renderer has it
        }
    };
    b.source = factor(src, true, fs);
    b.dest = factor(dst, false, fd);
    switch (eq) {
    case 1u: b.op = D3D12_BLEND_OP_SUBTRACT; break;
    case 2u: b.op = D3D12_BLEND_OP_REV_SUBTRACT; break;
    case 3u: b.op = D3D12_BLEND_OP_MIN; break;   // these two ask for no factors, neither here nor there
    case 4u: b.op = D3D12_BLEND_OP_MAX; break;
    case 5u: b.op = D3D12_BLEND_OP_SUBTRACT; b.source = b.dest = D3D12_BLEND_ONE; b.exact = false; break;   // the difference, without its sign
    default: break;
    }
    return b;
}

// The colour the draw's factors stand for, if it has one.
bool blend_colour(const GeGpuDrawDescriptor &draw, std::uint32_t &colour) noexcept {
    const std::size_t variant = blend_variant(draw);
    if (variant == 4u) { colour = draw.blend_fix_source & 0x00FFFFFFu; return true; }
    if (variant != 6u) return false;
    const GeneralBlend b = general_blend(draw);
    colour = b.factor;
    return b.source == D3D12_BLEND_BLEND_FACTOR || b.dest == D3D12_BLEND_BLEND_FACTOR || b.dest == D3D12_BLEND_INV_BLEND_FACTOR;
}

bool alpha_write_legacy() noexcept {
    static const bool legacy = [] {
        const char *v = std::getenv("PSPRECOMP_DX12_LEGACY_ALPHA_WRITE");
        return v != nullptr && std::atoi(v) != 0;
    }();
    return legacy;
}

// Destination alpha is the PSP's stencil buffer (PPSSPP models it the same
// way). Outside clear mode a draw changes it only through the stencil op for
// pixels that pass, never from fragment alpha. Coded Arms keeps its bloom mask
// there: the world draws with zpass=ZERO, glowing signs with REPLACE 0xFF, and
// the bloom pass weights the scene by it. Writing fragment alpha everywhere
// made the whole scene bloom (blurry, washed out, ghosted).
enum class StencilAlphaWrite { Keep, Zero, Fragment };

StencilAlphaWrite stencil_alpha_write(const GeGpuDrawDescriptor &draw) noexcept {
    if (alpha_write_legacy()) return StencilAlphaWrite::Fragment;
    if (!draw.stencil_test_enabled || draw.framebuffer_format == 0u) return StencilAlphaWrite::Keep;
    switch (draw.stencil_op_zpass & 7u) {
    case 1u: return StencilAlphaWrite::Zero;
    // REPLACE writes the reference. Coded Arms only uses 0xFF; fragment alpha
    // (>= the alpha-test threshold wherever the pixel survives) is the closest
    // value the fixed-function blender can produce without a shader change.
    case 2u: return draw.stencil_reference == 0u ? StencilAlphaWrite::Zero : StencilAlphaWrite::Fragment;
    default: return StencilAlphaWrite::Keep; // KEEP; INVERT/INCR/DECR unmodelled
    }
}

std::uint8_t color_write_mask(const GeGpuDrawDescriptor &draw) noexcept {
    // Clear mode writes only the channels its flags select (PPSSPP does the
    // same): Coded Arms issues alpha/depth-only clears over its dialog panels,
    // which must not erase the blurred backdrop.
    if (draw.clear_mode)
        return static_cast<std::uint8_t>((draw.clear_color ? 7u : 0u) | (draw.clear_alpha ? 8u : 0u));
    std::uint8_t mask = 0u;
    for (std::uint32_t channel = 0u; channel < 4u; ++channel) {
        const std::uint32_t byte = (draw.color_write_mask >> (channel * 8u)) & 0xFFu;
        if (byte != 0xFFu) mask |= static_cast<std::uint8_t>(1u << channel);
    }
    if (stencil_alpha_write(draw) == StencilAlphaWrite::Keep) mask &= 0x7u;
    return mask;
}

std::uint64_t pipeline_key(const GeGpuDrawDescriptor &draw) noexcept {
    std::uint64_t key = static_cast<std::uint64_t>(draw.depth_test_enabled ? 1u : 0u);
    key |= static_cast<std::uint64_t>(draw.depth_write_enabled ? 1u : 0u) << 1u;
    key |= static_cast<std::uint64_t>(draw.depth_function & 7u) << 2u;
    key |= static_cast<std::uint64_t>(blend_variant(draw) & 7u) << 5u;
    key |= static_cast<std::uint64_t>(color_write_mask(draw) & 0xFu) << 8u;
    key |= static_cast<std::uint64_t>(draw.clear_mode ? 1u : 0u) << 12u;
    key |= static_cast<std::uint64_t>(stencil_alpha_write(draw) == StencilAlphaWrite::Zero ? 1u : 0u) << 13u;
    if (blend_variant(draw) == 6u) {
        const GeneralBlend b = general_blend(draw);   // each below 32
        key |= static_cast<std::uint64_t>(b.source) << 14u | static_cast<std::uint64_t>(b.dest) << 19u | static_cast<std::uint64_t>(b.op) << 24u;
    }
    return key;
}

bool hardware_transform_equal(const GeGpuHardwareTransform &a,
                              const GeGpuHardwareTransform &b) noexcept {
    // Only fields consumed by make_transform_constants() participate.  The
    // trailing accounting counters deliberately do not: two adjacent PRIMs can
    // have different logical batching statistics while still sharing identical
    // shader constants.  Explicit field comparison avoids relying on struct
    // padding with memcmp.
    return a.model_to_clip == b.model_to_clip &&
           a.model_to_view_z == b.model_to_view_z &&
           a.viewport_scale_x == b.viewport_scale_x &&
           a.viewport_scale_y == b.viewport_scale_y &&
           a.viewport_scale_z == b.viewport_scale_z &&
           a.viewport_center_x == b.viewport_center_x &&
           a.viewport_center_y == b.viewport_center_y &&
           a.viewport_center_z == b.viewport_center_z &&
           a.viewport_offset_x == b.viewport_offset_x &&
           a.viewport_offset_y == b.viewport_offset_y &&
           a.uv_scale_u == b.uv_scale_u && a.uv_scale_v == b.uv_scale_v &&
           a.uv_offset_u == b.uv_offset_u && a.uv_offset_v == b.uv_offset_v &&
           a.fog_end == b.fog_end && a.fog_slope == b.fog_slope &&
           a.depth_clip_enabled == b.depth_clip_enabled &&
           a.cull_enabled == b.cull_enabled &&
           a.accept_counter_clockwise == b.accept_counter_clockwise &&
           a.primitive == b.primitive &&
           a.vertex_color_affine == b.vertex_color_affine &&
           a.vertex_color_mul == b.vertex_color_mul &&
           a.vertex_color_add == b.vertex_color_add;
}

bool adjacent_batch_merge_compatible(const Dx12Batch &a, const Dx12Batch &b) noexcept {
    // Framebuffer-feedback draws have an exact snapshot boundary. Indexed lists
    // are mergeable too: append_or_merge_batch() rebases the new local indices
    // onto the previous batch's base vertex before extending the draw.
    if (a.framebuffer_feedback || b.framebuffer_feedback) return false;
    if (a.indexed != b.indexed) return false;
    if (a.packed_0115 != b.packed_0115) return false;
    if (a.skin != b.skin) return false;
    if (a.first_vertex + a.vertex_count != b.first_vertex) return false;
    if (a.indexed && a.first_index + a.index_count != b.first_index) return false;
    if ((a.draw.framebuffer_address & 0x001FFFF0u) !=
        (b.draw.framebuffer_address & 0x001FFFF0u)) return false;
    if (a.hardware_transform != b.hardware_transform) return false;
    // Concatenating independent triangle strips would synthesize bridge
    // triangles between PRIMs. Only triangle-list batches may merge.
    if ((a.hardware_transform && a.transform.primitive != 3u) ||
        (b.hardware_transform && b.transform.primitive != 3u)) return false;
    if (pipeline_key(a.draw) != pipeline_key(b.draw)) return false;
    if (a.draw.mark != b.draw.mark) return false;
    if (a.draw.texture_enabled != b.draw.texture_enabled) return false;
    if (a.draw.texture_enabled && texture_key(a.draw) != texture_key(b.draw)) return false;
    if (a.draw.scissor_x0 != b.draw.scissor_x0 || a.draw.scissor_y0 != b.draw.scissor_y0 ||
        a.draw.scissor_x1 != b.draw.scissor_x1 || a.draw.scissor_y1 != b.draw.scissor_y1)
        return false;
    if (std::uint32_t ca = 0u, cb = 0u; blend_colour(a.draw, ca) && (!blend_colour(b.draw, cb) || ca != cb)) return false;
    // Pixel state moved out of the vertex stream in 45.4, so merged draws must
    // share the exact root-constant state rather than merely a compatible PSO.
    const Dx12PixelConstants pa = make_pixel_constants(a.draw, a.draw.texture_enabled);
    const Dx12PixelConstants pb = make_pixel_constants(b.draw, b.draw.texture_enabled);
    if (std::memcmp(&pa, &pb, sizeof(pa)) != 0) return false;
    if (a.draw.texture_mipmap_enabled != b.draw.texture_mipmap_enabled ||
        a.draw.texture_mipmap_linear != b.draw.texture_mipmap_linear) return false;
    return !a.hardware_transform || hardware_transform_equal(a.transform, b.transform);
}

bool append_or_merge_batch(Dx12GeState &s, Dx12Batch batch) {
    static const bool merge_enabled = [] {
        const char *text = std::getenv("PSPRECOMP_DX12_BATCH_MERGE");
        return text == nullptr || (*text != '\0' && std::strcmp(text, "0") != 0 &&
               std::strcmp(text, "false") != 0 && std::strcmp(text, "FALSE") != 0 &&
               std::strcmp(text, "off") != 0 && std::strcmp(text, "OFF") != 0);
    }();
    if (merge_enabled && !s.batches.empty() && adjacent_batch_merge_compatible(s.batches.back(), batch)) {
        Dx12Batch &previous = s.batches.back();
        const bool counts_fit =
            batch.vertex_count <= std::numeric_limits<std::uint32_t>::max() - previous.vertex_count &&
            (!batch.indexed || batch.index_count <=
                std::numeric_limits<std::uint32_t>::max() - previous.index_count);
        bool indices_fit = counts_fit;
        std::size_t begin = 0u, end = 0u;
        std::uint32_t base_delta = 0u;
        if (indices_fit && batch.indexed) {
            base_delta = batch.first_vertex - previous.first_vertex;
            begin = batch.first_index;
            end = begin + batch.index_count;
            indices_fit = end <= s.indices.size();
            for (std::size_t i = begin; indices_fit && i < end; ++i)
                indices_fit = s.indices[i] <= std::numeric_limits<std::uint32_t>::max() - base_delta;
        }
        if (indices_fit) {
            if (batch.indexed) {
                for (std::size_t i = begin; i < end; ++i) s.indices[i] += base_delta;
                previous.index_count += batch.index_count;
            }
            previous.vertex_count += batch.vertex_count;
            previous.logical_draw_count += batch.logical_draw_count;
            return true;
        }
    }
    s.batches.push_back(std::move(batch));
    return false;
}

bool compile_shaders(Dx12GeState &s, std::string &error) noexcept {
    const char *shader = R"HLSL(
Texture2D<float4> SourceTexture : register(t0);
SamplerState SourceSampler : register(s0);
cbuffer DrawTransform : register(b0) {
    float4 TransformRow0;
    float4 TransformRow1;
    float4 TransformRow2;
    float4 TransformRow3;
    float4 ModelToViewZ;
    float4 UvScaleOffset;
    float4 FogParameters;
    uint4 TransformControl;
    float4 VertexColorMul;
    float4 VertexColorAdd;
};
cbuffer DrawPixelState : register(b1) {
    uint AlphaControlPacked;
    uint TextureControlPacked;
    uint TextureEnvPacked;
    uint FogControlPacked;
    uint FramebufferFormat;
    float3 FadeScreen;    // PSMainFade: the ellipse's middle in pixels; the distance it ends at
    float4 FadeShape;     // 1 / its half width and height; his feet, in half heights under the middle; the strength
    float4 FadeGround;    // a pixel's height over his feet: dot(xy, pixel) + z, times its distance, + w
};
struct VSIn {
    float4 position : POSITION;
    float4 color : COLOR0;
    float2 uv : TEXCOORD0;
    float q : TEXCOORD1;
    float fogFactor : FOG0;
};
struct VSOut {
    float4 position : SV_POSITION;
    float4 color : COLOR0;
    float2 uv : TEXCOORD0;
    float q : TEXCOORD1;
    float fogFactor : FOG0;
};
VSOut VSMain(VSIn input) {
    VSOut o;
    if (TransformControl.x == 1u) {
        float4 p = input.position;
        float clipW = dot(TransformRow3, p);
        if (abs(clipW) < 1.0e-12) clipW = 1.0;
        float clipZ = dot(TransformRow2, p);
        if (TransformControl.y == 0u) clipZ = clamp(clipZ, 0.0, clipW);
        o.position = float4(dot(TransformRow0, p), dot(TransformRow1, p), clipZ, clipW);
        o.uv = input.uv * UvScaleOffset.xy + UvScaleOffset.zw;
        float viewZ = dot(ModelToViewZ, p);
        o.fogFactor = saturate((viewZ + FogParameters.x) * FogParameters.y);
    } else if (TransformControl.x == 2u) {
        float clipW = input.position.w;
        if (abs(clipW) < 1.0e-12) clipW = 1.0;
        o.position = float4(
            (input.position.x * UvScaleOffset.x - 1.0) * clipW,
            (1.0 - input.position.y * UvScaleOffset.y) * clipW,
            saturate(input.position.z * UvScaleOffset.z) * clipW,
            clipW);
        o.uv = input.uv;
        o.fogFactor = input.fogFactor;
    } else {
        o.position = input.position;
        o.uv = input.uv;
        o.fogFactor = input.fogFactor;
    }
    o.color = input.color;
    if (TransformControl.z != 0u) {
        float4 lit = saturate(o.color * VertexColorMul + VertexColorAdd);
        o.color = floor(lit * 255.0) * (1.0 / 255.0);
    }
    o.q = input.q;
    return o;
}

// Stage 45.4: direct GPU decode for VCS's dominant 10-byte PSP world vertex
// (vtype 0x000115). The CPU only snapshots the original bytes; conversion to
// float UV / RGBA8 / normalized XYZ is performed by the vertex shader.
struct VSInPacked0115 {
    uint2 uv8 : TEXCOORD2;
    uint color5551 : COLOR1;
    int2 positionXY : POSITION1;
    int positionZ : POSITION2;
};
float Expand5ToFloat(uint value) {
    value &= 31u;
    uint expanded = (value << 3u) | (value >> 2u);
    return float(expanded) * (1.0 / 255.0);
}
VSOut VSMainPacked0115(VSInPacked0115 input) {
    VSOut o;
    float3 model = float3(float2(input.positionXY), float(input.positionZ)) * (1.0 / 32768.0);
    float4 p = float4(model, 1.0);
    float clipW = dot(TransformRow3, p);
    if (abs(clipW) < 1.0e-12) clipW = 1.0;
    float clipZ = dot(TransformRow2, p);
    if (TransformControl.y == 0u) clipZ = clamp(clipZ, 0.0, clipW);
    o.position = float4(dot(TransformRow0, p), dot(TransformRow1, p), clipZ, clipW);
    float2 rawUv = float2(input.uv8) * (1.0 / 128.0);
    o.uv = rawUv * UvScaleOffset.xy + UvScaleOffset.zw;
    float viewZ = dot(ModelToViewZ, p);
    o.fogFactor = saturate((viewZ + FogParameters.x) * FogParameters.y);
    uint packed = input.color5551;
    o.color = float4(
        Expand5ToFloat(packed),
        Expand5ToFloat(packed >> 5u),
        Expand5ToFloat(packed >> 10u),
        (packed & 0x8000u) != 0u ? 1.0 : 0.0);
    if (TransformControl.z != 0u) {
        // Match the CPU path's per-channel RGBA8 clamp/truncation boundary.
        float4 lit = saturate(o.color * VertexColorMul + VertexColorAdd);
        o.color = floor(lit * 255.0) * (1.0 / 255.0);
    }
    o.q = 1.0;
    return o;
}

// GPU skinning (PSPRECOMP_GE_GPU_SKIN). The CPU appends, per draw, a record
// (layout, material colour, lighting terms, world matrix, bone matrices; see
// build_gpu_skin_record in ge_renderer.cpp) and the draw's untouched PSP
// vertex records to SkinData; each vertex of the stream holds the byte
// offsets of its draw record and of its PSP record. This is decode_fast_skin
// on the GPU, with the arithmetic in the same order; precise keeps the
// compiler from fusing or reordering it.
ByteAddressBuffer SkinData : register(t1);
struct VSInSkin {
    uint2 refs : TEXCOORD3;
};
uint SkinU8(uint a) { return (SkinData.Load(a & ~3u) >> ((a & 3u) * 8u)) & 0xFFu; }
uint SkinU16(uint a) { return (SkinData.Load(a & ~3u) >> ((a & 2u) * 8u)) & 0xFFFFu; }
float SkinS8(uint a) { return float(int(SkinU8(a) << 24u) >> 24) * (1.0 / 128.0); }
float SkinS16(uint a) { return float(int(SkinU16(a) << 16u) >> 16) * (1.0 / 32768.0); }
float SkinF32(uint a) { return asfloat(SkinData.Load(a)); }
uint SkinExpand4(uint v) { v &= 15u; return (v << 4u) | v; }
uint SkinExpand5(uint v) { v &= 31u; return (v << 3u) | (v >> 2u); }
uint SkinExpand6(uint v) { v &= 63u; return (v << 2u) | (v >> 4u); }
// round_clamp_to_byte()
// (One return each here and in SkinNormalize001: fxc reports early returns as
// X4000 "potentially uninitialized", an error under WARNINGS_ARE_ERRORS.)
uint SkinRoundByte(float value) {
    uint byteValue = value >= 255.5 ? 255u : 0u;
    if (value > -0.5 && value < 255.5) {
        precise float truncated = trunc(value);
        precise float fraction = value - truncated;
        int rounded = int(truncated) + (fraction >= 0.5 ? 1 : 0) - (fraction <= -0.5 ? 1 : 0);
        byteValue = uint(clamp(rounded, 0, 255));
    }
    return byteValue;
}
// transform_4x3() and transform_normal_4x3() on a 12-float column matrix
// held as three float4s (m0 = elements 0-3, m1 = 4-7, m2 = 8-11).
float3 SkinTransform(float4 m0, float4 m1, float4 m2, float3 v) {
    precise float3 r;
    r.x = m0.x * v.x + m0.w * v.y + m1.z * v.z + m2.y;
    r.y = m0.y * v.x + m1.x * v.y + m1.w * v.z + m2.z;
    r.z = m0.z * v.x + m1.y * v.y + m2.x * v.z + m2.w;
    return r;
}
float3 SkinTransformNormal(float4 m0, float4 m1, float4 m2, float3 v) {
    precise float3 r;
    r.x = m0.x * v.x + m0.w * v.y + m1.z * v.z;
    r.y = m0.y * v.x + m1.x * v.y + m1.w * v.z;
    r.z = m0.z * v.x + m1.y * v.y + m2.x * v.z;
    return r;
}
float3 SkinNormalize001(float3 v) {
    precise float lengthSquared = v.x * v.x + v.y * v.y + v.z * v.z;
    float3 result = float3(0.0, 0.0, 1.0);
    if (isfinite(lengthSquared) && lengthSquared > 1.0e-30) {
        precise float inverseLength = 1.0 / sqrt(lengthSquared);
        precise float3 scaled = v * inverseLength;
        result = scaled;
    }
    return result;
}
VSOut VSMainSkin(VSInSkin input) {
    const uint rec = input.refs.x;
    const uint vtx = input.refs.y;
    const uint flags = SkinData.Load(rec);
    const uint offsets = SkinData.Load(rec + 4u);
    const uint weightOffset = vtx + (SkinData.Load(rec + 8u) & 0xFFu);
    const bool lit = (flags & 1u) != 0u;
    const bool skinned = (flags & 2u) != 0u;
    const bool flip = (flags & 4u) != 0u;
    const uint weightCount = (flags >> 8u) & 15u;
    const uint lightCount = (flags >> 12u) & 7u;
    const uint tcType = (flags >> 16u) & 3u;
    const uint colorType = (flags >> 18u) & 7u;
    const uint normalType = (flags >> 21u) & 3u;
    const uint positionType = (flags >> 23u) & 3u;
    const uint tcOffset = vtx + (offsets & 0xFFu);
    const uint colorOffset = vtx + ((offsets >> 8u) & 0xFFu);
    const uint normalOffset = vtx + ((offsets >> 16u) & 0xFFu);
    const uint positionOffset = vtx + (offsets >> 24u);

    // precise: unprotected, fxc folds the 1/128 or 1/32768 into the draw's UV
    // scale, which moves alpha-tested texture edges by a pixel.
    precise float2 uv;
    if (tcType == 1u) uv = float2(float(SkinU8(tcOffset)), float(SkinU8(tcOffset + 1u))) * (1.0 / 128.0);
    else if (tcType == 2u) uv = float2(float(SkinU16(tcOffset)), float(SkinU16(tcOffset + 2u))) * (1.0 / 32768.0);
    else uv = float2(SkinF32(tcOffset), SkinF32(tcOffset + 4u));

    const uint material = SkinData.Load(rec + 12u);
    uint4 color = uint4(material & 0xFFu, (material >> 8u) & 0xFFu, (material >> 16u) & 0xFFu, material >> 24u);
    if (colorType >= 4u && colorType <= 6u) {
        const uint c = SkinU16(colorOffset);
        if (colorType == 4u) color = uint4(SkinExpand5(c), SkinExpand6(c >> 5u), SkinExpand5(c >> 11u), 255u);
        else if (colorType == 5u) color = uint4(SkinExpand5(c), SkinExpand5(c >> 5u), SkinExpand5(c >> 10u), (c & 0x8000u) != 0u ? 255u : 0u);
        else color = uint4(SkinExpand4(c), SkinExpand4(c >> 4u), SkinExpand4(c >> 8u), SkinExpand4(c >> 12u));
    } else if (colorType == 7u) {
        const uint c = SkinData.Load(colorOffset);
        color = uint4(c & 0xFFu, (c >> 8u) & 0xFFu, (c >> 16u) & 0xFFu, c >> 24u);
    }

    precise float3 position;
    if (positionType == 1u) position = float3(SkinS8(positionOffset), SkinS8(positionOffset + 1u), SkinS8(positionOffset + 2u));
    else if (positionType == 2u) position = float3(SkinS16(positionOffset), SkinS16(positionOffset + 2u), SkinS16(positionOffset + 4u));
    else position = float3(SkinF32(positionOffset), SkinF32(positionOffset + 4u), SkinF32(positionOffset + 8u));
    precise float3 normal = float3(0.0, 0.0, 1.0);
    if (lit && normalType == 1u)
        normal = float3(SkinS8(normalOffset), SkinS8(normalOffset + 1u), SkinS8(normalOffset + 2u));

    if (skinned) {
        precise float4 s0 = float4(0.0, 0.0, 0.0, 0.0);
        precise float4 s1 = s0;
        precise float4 s2 = s0;
        for (uint bone = 0u; bone < weightCount; ++bone) {
            const float weight = float(SkinU8(weightOffset + bone)) * (1.0 / 128.0);
            if (weight == 0.0) continue;
            const uint m = rec + 80u + bone * 48u;
            s0 = s0 + asfloat(SkinData.Load4(m)) * weight;
            s1 = s1 + asfloat(SkinData.Load4(m + 16u)) * weight;
            s2 = s2 + asfloat(SkinData.Load4(m + 32u)) * weight;
        }
        position = SkinTransform(s0, s1, s2, position);
        if (lit) normal = SkinTransformNormal(s0, s1, s2, normal);
    }

    if (lit) {
        const float4 w0 = asfloat(SkinData.Load4(rec + 32u));
        const float4 w1 = asfloat(SkinData.Load4(rec + 48u));
        const float4 w2 = asfloat(SkinData.Load4(rec + 64u));
        precise float3 worldPosition = SkinTransform(w0, w1, w2, position);
        precise float3 worldNormal = SkinTransformNormal(w0, w1, w2, normal);
        if (flip) worldNormal = worldNormal * -1.0;
        worldNormal = SkinNormalize001(worldNormal);
        worldNormal = SkinNormalize001(worldNormal);
        precise float4 result = asfloat(SkinData.Load4(rec + 16u));
        const uint lights = rec + 80u + (skinned ? weightCount * 48u : 0u);
        for (uint k = 0u; k < lightCount; ++k) {
            const uint l = lights + k * 48u;
            const float3 lightVector = asfloat(SkinData.Load3(l));
            const float4 ambient = asfloat(SkinData.Load4(l + 16u));
            const float4 diffuse = asfloat(SkinData.Load4(l + 32u));
            result.rgb = result.rgb + ambient.rgb;
            precise float diffuseFactor = lightVector.x * worldNormal.x + lightVector.y * worldNormal.y +
                                          lightVector.z * worldNormal.z;
            if (diffuseFactor > 0.0) {
                precise float scale = 1.0 * diffuseFactor;
                result.rgb = result.rgb + diffuse.rgb * scale;
            }
        }
        precise float4 scaled = result * 255.0;
        color = uint4(SkinRoundByte(scaled.r), SkinRoundByte(scaled.g), SkinRoundByte(scaled.b), SkinRoundByte(scaled.a));
        position = worldPosition;
    }

    // As VSMain with TransformControl.x == 1 (hardware transform).
    VSOut o;
    float4 p = float4(position, 1.0);
    float clipW = dot(TransformRow3, p);
    if (abs(clipW) < 1.0e-12) clipW = 1.0;
    float clipZ = dot(TransformRow2, p);
    if (TransformControl.y == 0u) clipZ = clamp(clipZ, 0.0, clipW);
    o.position = float4(dot(TransformRow0, p), dot(TransformRow1, p), clipZ, clipW);
    o.uv = uv * UvScaleOffset.xy + UvScaleOffset.zw;
    float viewZ = dot(ModelToViewZ, p);
    o.fogFactor = saturate((viewZ + FogParameters.x) * FogParameters.y);
    o.color = float4(color) / 255.0;
    o.q = 1.0;
    return o;
}

bool AlphaPass(uint fn, uint lhs, uint rhs) {
    switch (fn & 7u) {
        case 0u: return false;
        case 1u: return true;
        case 2u: return lhs == rhs;
        case 3u: return lhs != rhs;
        case 4u: return lhs < rhs;
        case 5u: return lhs <= rhs;
        case 6u: return lhs > rhs;
        case 7u: return lhs >= rhs;
    }
    return true;
}
float4 ApplyTextureFunction(float4 vertex, float4 textureValue, uint4 control, uint4 envBytes) {
    uint fn = control.x & 7u;
    bool useAlpha = control.y != 0u;
    bool doubleColor = control.z != 0u;
    float4 outColor = vertex;
    float3 env = float3(envBytes.xyz) / 255.0;
    if (fn == 0u) { // MODULATE
        outColor.rgb = vertex.rgb * textureValue.rgb;
        outColor.a = useAlpha ? vertex.a * textureValue.a : vertex.a;
    } else if (fn == 1u) { // DECAL
        float a = useAlpha ? textureValue.a : 1.0;
        outColor.rgb = lerp(vertex.rgb, textureValue.rgb, a);
        outColor.a = vertex.a;
    } else if (fn == 2u) { // BLEND
        outColor.rgb = lerp(vertex.rgb, env, textureValue.rgb);
        outColor.a = useAlpha ? vertex.a * textureValue.a : vertex.a;
    } else if (fn == 3u) { // REPLACE
        outColor = textureValue;
        if (!useAlpha) outColor.a = vertex.a;
    } else if (fn == 4u) { // ADD
        outColor.rgb = saturate(vertex.rgb + textureValue.rgb);
        outColor.a = useAlpha ? vertex.a * textureValue.a : vertex.a;
    }
    if (doubleColor) outColor.rgb = saturate(outColor.rgb * 2.0);
    return outColor;
}
float Quantize(float value, float levels) {
    return floor(saturate(value) * levels + 0.5) / levels;
}
// Colour precision of 16-bit framebuffers. Alpha is left alone: it is the
// source factor of the blend, which the PSP computes from the fragment's full
// 8-bit alpha whatever the framebuffer format; only the stored value is
// narrowed, and a 16-bit framebuffer's alpha bits hold stencil, not alpha.
// Rounding it here (5551 -> 0/1, 5650 -> 1) turned MHFU's 63%-black dialog
// dimmer into solid black (2026-12-10).
float4 QuantizeFramebuffer(float4 color, uint format) {
    color = saturate(color);
    if ((format & 3u) == 0u) { // PSP GU_PSM_5650
        color.r = Quantize(color.r, 31.0);
        color.g = Quantize(color.g, 63.0);
        color.b = Quantize(color.b, 31.0);
    } else if ((format & 3u) == 1u) { // GU_PSM_5551
        color.rgb = float3(Quantize(color.r,31.0), Quantize(color.g,31.0), Quantize(color.b,31.0));
    } else if ((format & 3u) == 2u) { // GU_PSM_4444
        color.rgb = float3(Quantize(color.r,15.0), Quantize(color.g,15.0), Quantize(color.b,15.0));
    }
    return color;
}
float4 PSMain(VSOut input) : SV_TARGET {
    const uint4 textureControl = uint4(TextureControlPacked & 0xFFu,
        (TextureControlPacked >> 8u) & 0xFFu, (TextureControlPacked >> 16u) & 0xFFu,
        (TextureControlPacked >> 24u) & 0xFFu);
    const uint4 textureEnv = uint4(TextureEnvPacked & 0xFFu,
        (TextureEnvPacked >> 8u) & 0xFFu, (TextureEnvPacked >> 16u) & 0xFFu, 0u);
    const uint4 fogControl = uint4(FogControlPacked & 0xFFu,
        (FogControlPacked >> 8u) & 0xFFu, (FogControlPacked >> 16u) & 0xFFu,
        (FogControlPacked >> 24u) & 0xFFu);
    const uint4 alphaControl = uint4(AlphaControlPacked & 0xFFu,
        (AlphaControlPacked >> 8u) & 0xFFu, (AlphaControlPacked >> 16u) & 0xFFu,
        (AlphaControlPacked >> 24u) & 0xFFu);
    float4 color = saturate(input.color);
    if (textureControl.w != 0u) {
        float q = abs(input.q) < 1.0e-20 ? 1.0 : input.q;
        float2 uv = input.uv / q;
        float4 texel = SourceTexture.Sample(SourceSampler, uv);
        color = ApplyTextureFunction(color, texel, textureControl, textureEnv);
    }
    if (fogControl.w != 0u) {
        float3 fog = float3(fogControl.xyz) / 255.0;
        color.rgb = lerp(fog, color.rgb, saturate(input.fogFactor));
    }
    if (alphaControl.x != 0u) {
        uint a = (uint)floor(saturate(color.a) * 255.0 + 0.5);
        uint mask = alphaControl.w;
        if (!AlphaPass(alphaControl.y, a & mask, alphaControl.z & mask)) discard;
    }
    return QuantizeFramebuffer(color, FramebufferFormat);
}
// What stands before the one the camera looks at (GeViewFade): fewer of its
// samples and pixels are written, the same ones for all of its faces.
static const uint FadeOrder[16] = {0u, 8u, 2u, 10u, 12u, 4u, 14u, 6u, 3u, 11u, 1u, 9u, 15u, 7u, 13u, 5u};
float4 PSMainFade(VSOut input, out uint coverage : SV_Coverage) : SV_TARGET {
    const float2 off = (input.position.xy - FadeScreen.xy) * FadeShape.xy;
    const float left = 1.0 - dot(off, off), before = FadeScreen.z - input.position.w;
    coverage = 0xFFFFFFFFu;
    [branch] if (left > 0.0 && before > 0.0) {
        float inside = saturate(left / 0.7);
        inside *= inside * (3.0 - 2.0 * inside);
        inside *= saturate((FadeShape.z - off.y) / 0.12 + 0.5);
        const float height = input.position.w * (dot(FadeGround.xy, input.position.xy) + FadeGround.z) + FadeGround.w;
        const float keep = 1.0 - FadeShape.w * inside * saturate(before / 60.0) * saturate((height - 20.0) / 40.0);
        const uint2 at = uint2(input.position.xy);
        const float order = (float(FadeOrder[(at.y & 3u) * 4u + (at.x & 3u)]) + 0.5) / 16.0;
        const uint samples = GetRenderTargetSampleCount();
        const uint kept = min(samples, uint(keep * float(samples) + order));
        if (kept == 0u) discard;
        const uint first = (at.x + 2u * at.y) % samples, bits = (1u << kept) - 1u;
        coverage = ((bits << first) | (bits >> (samples - first))) & ((1u << samples) - 1u);
    }
    return PSMain(input);
}
// The rest of such a draw: all but the box of whole pixels round that ellipse.
// Writing SV_Coverage cost 0.5 ms a picture over the whole screen (2026-12-26).
float4 PSMainAround(VSOut input) : SV_TARGET {
    const float2 off = abs((input.position.xy - FadeScreen.xy) * FadeShape.xy);
    if (max(off.x, off.y) < 1.0) discard;
    return PSMain(input);
}
// Seen from the sun (ge_picture_sun_dx12.inl): its depth, where there is something.
void PSSun(VSOut input) {
    float alpha = input.color.a;
    if ((TextureControlPacked >> 24u) != 0u && ((TextureControlPacked >> 8u) & 0xFFu) != 0u) {
        const float a = SourceTexture.Sample(SourceSampler, input.uv).a;
        alpha = (TextureControlPacked & 7u) == 3u ? a : alpha * a;
    }
    if (alpha < 0.45) discard;
}
)HLSL";
    UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_WARNINGS_ARE_ERRORS;
    ComPtr<ID3DBlob> errors;
    HRESULT hr = vcs::cached_d3d_compile(shader, std::strlen(shader), "VCSNativeDX12GE", nullptr, nullptr,
                            "VSMain", "vs_5_1", flags, 0u, &s.vertex_shader, &errors);
    if (FAILED(hr)) {
        error = errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize())
                       : hr_text(hr, "D3DCompile(DX12 GE VS)");
        return false;
    }
    errors.Reset();
    hr = vcs::cached_d3d_compile(shader, std::strlen(shader), "VCSNativeDX12GE", nullptr, nullptr,
                    "VSMainPacked0115", "vs_5_1", flags, 0u,
                    &s.packed_0115_vertex_shader, &errors);
    if (FAILED(hr)) {
        error = errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize())
                       : hr_text(hr, "D3DCompile(DX12 GE packed 0115 VS)");
        return false;
    }
    errors.Reset();
    hr = vcs::cached_d3d_compile(shader, std::strlen(shader), "VCSNativeDX12GE", nullptr, nullptr,
                    "VSMainSkin", "vs_5_1", flags, 0u, &s.skin_vertex_shader, &errors);
    if (FAILED(hr)) {
        error = errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize())
                       : hr_text(hr, "D3DCompile(DX12 GE skin VS)");
        return false;
    }
    errors.Reset();
    hr = vcs::cached_d3d_compile(shader, std::strlen(shader), "VCSNativeDX12GE", nullptr, nullptr,
                    "PSMain", "ps_5_1", flags, 0u, &s.pixel_shader, &errors);
    if (FAILED(hr)) {
        error = errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize())
                       : hr_text(hr, "D3DCompile(DX12 GE PS)");
        return false;
    }
    errors.Reset();
    hr = vcs::cached_d3d_compile(shader, std::strlen(shader), "VCSNativeDX12GE", nullptr, nullptr,
                    "PSMainFade", "ps_5_1", flags, 0u, &s.fade_pixel_shader, &errors);
    if (FAILED(hr)) {
        error = errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize())
                       : hr_text(hr, "D3DCompile(DX12 GE fade PS)");
        return false;
    }
    errors.Reset();
    hr = vcs::cached_d3d_compile(shader, std::strlen(shader), "VCSNativeDX12GE", nullptr, nullptr,
                    "PSMainAround", "ps_5_1", flags, 0u, &s.around_pixel_shader, &errors);
    if (FAILED(hr)) {
        error = errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize())
                       : hr_text(hr, "D3DCompile(DX12 GE around PS)");
        return false;
    }
    errors.Reset();
    // (Without it there are no sun shadows, and all else works.)
    if (FAILED(vcs::cached_d3d_compile(shader, std::strlen(shader), "VCSNativeDX12GE", nullptr, nullptr, "PSSun", "ps_5_1", flags, 0u, &s.sun_pixel_shader, &errors)))
        runtime_log_error("dx12 sun", errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize()) : "its shader");

    const char *present = kCloudWorksPresentShaderHlsl;
    errors.Reset();
    hr = vcs::cached_d3d_compile(present, std::strlen(present), "VCSNativeDX12GEPresent", nullptr, nullptr,
                    "PresentVS", "vs_5_1", flags, 0u, &s.present_vertex_shader, &errors);
    if (FAILED(hr)) {
        error = errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize())
                       : hr_text(hr, "D3DCompile(DX12 GE Present VS)");
        return false;
    }
    errors.Reset();
    hr = vcs::cached_d3d_compile(present, std::strlen(present), "VCSNativeDX12GEPresent", nullptr, nullptr,
                    "PresentPS", "ps_5_1", flags, 0u, &s.present_pixel_shader, &errors);
    if (FAILED(hr)) {
        error = errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize())
                       : hr_text(hr, "D3DCompile(DX12 GE Present PS)");
        return false;
    }
    errors.Reset();
    // FXC emits X4000 false positives after aggressively inlining the original
    // CloudWorks nested march/atmosphere functions (their out parameters are
    // explicitly initialized). Keep warnings-as-errors for the host shaders,
    // but compile this faithful large port with the same optimisation and let
    // genuine HLSL errors remain fatal.
    const UINT cloud_flags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
    hr = vcs::cached_d3d_compile(present, std::strlen(present), "VCSNativeDX12GECloudMarch",
                    nullptr, nullptr, "CloudMarchPS", "ps_5_1", cloud_flags, 0u,
                    &s.cloud_target_pixel_shader, &errors);
    if (FAILED(hr)) {
        error = errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()),
                                     errors->GetBufferSize())
                       : hr_text(hr, "D3DCompile(DX12 GE cloud target PS)");
        return false;
    }
    errors.Reset();
    hr = vcs::cached_d3d_compile(present, std::strlen(present), "VCSNativeDX12GECloudTemporalResolve",
                    nullptr, nullptr, "CloudTemporalResolvePS", "ps_5_1", cloud_flags, 0u,
                    &s.cloud_resolve_pixel_shader, &errors);
    if (FAILED(hr)) {
        error = errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()),
                                     errors->GetBufferSize())
                       : hr_text(hr, "D3DCompile(DX12 GE cloud temporal resolve PS)");
        return false;
    }
    errors.Reset();
    hr = vcs::cached_d3d_compile(present, std::strlen(present), "VCSNativeDX12GECloudComposite",
                    nullptr, nullptr, "CloudCompositePS", "ps_5_1", flags, 0u,
                    &s.cloud_composite_pixel_shader, &errors);
    if (FAILED(hr)) {
        error = errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()),
                                     errors->GetBufferSize())
                       : hr_text(hr, "D3DCompile(DX12 GE cloud composite PS)");
        return false;
    }
    return true;
}

bool create_root_signature(Dx12GeState &s, std::string &error) noexcept {
    D3D12_DESCRIPTOR_RANGE srv_range{};
    srv_range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srv_range.NumDescriptors = 1u;
    srv_range.BaseShaderRegister = 0u;
    srv_range.RegisterSpace = 0u;
    srv_range.OffsetInDescriptorsFromTableStart = 0u;
    D3D12_DESCRIPTOR_RANGE sampler_range{};
    sampler_range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
    sampler_range.NumDescriptors = 1u;
    sampler_range.BaseShaderRegister = 0u;
    sampler_range.RegisterSpace = 0u;
    sampler_range.OffsetInDescriptorsFromTableStart = 0u;
    D3D12_DESCRIPTOR_RANGE skin_range{};
    skin_range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    skin_range.NumDescriptors = 1u;
    skin_range.BaseShaderRegister = 1u;
    skin_range.RegisterSpace = 0u;
    skin_range.OffsetInDescriptorsFromTableStart = 0u;
    std::array<D3D12_ROOT_PARAMETER, 5> parameters{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[0].DescriptorTable.NumDescriptorRanges = 1u;
    parameters[0].DescriptorTable.pDescriptorRanges = &srv_range;
    parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[1].DescriptorTable.NumDescriptorRanges = 1u;
    parameters[1].DescriptorTable.pDescriptorRanges = &sampler_range;
    parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    // 40 DWORD root constants = four final clip rows + view-Z + UV + fog +
    // control + affine vertex-colour lighting. Still below the D3D12 root
    // signature 64-DWORD budget together with the descriptor tables/pixel state.
    parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[2].Constants.ShaderRegister = 0u;
    parameters[2].Constants.RegisterSpace = 0u;
    parameters[2].Constants.Num32BitValues = 40u;
    parameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    parameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[3].Constants.ShaderRegister = 1u;
    parameters[3].Constants.RegisterSpace = 0u;
    // 5 draw-state DWORDs plus 16 cloud-present DWORDs. Together with the
    // 40-DWORD vertex transform and two descriptor tables this uses 63 of the
    // D3D12 root signature's 64 DWORD budget.
    parameters[3].Constants.Num32BitValues = 21u;
    parameters[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    // The 64th DWORD: GPU skinning's SkinData (t1), one raw buffer view.
    parameters[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[4].DescriptorTable.NumDescriptorRanges = 1u;
    parameters[4].DescriptorTable.pDescriptorRanges = &skin_range;
    parameters[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = static_cast<UINT>(parameters.size());
    desc.pParameters = parameters.data();
    desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ComPtr<ID3DBlob> blob, errors;
    HRESULT hr = D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1,
                                              &blob, &errors);
    if (FAILED(hr)) {
        error = errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize())
                       : hr_text(hr, "D3D12SerializeRootSignature(DX12 GE)");
        return false;
    }
    hr = s.device->CreateRootSignature(0u, blob->GetBufferPointer(), blob->GetBufferSize(),
                                       IID_PPV_ARGS(&s.root_signature));
    if (FAILED(hr)) {
        error = hr_text(hr, "CreateRootSignature(DX12 GE)");
        return false;
    }
    return true;
}

bool create_targets(Dx12GeState &s, std::string &error) noexcept {
    D3D12_DESCRIPTOR_HEAP_DESC rtv_desc{};
    rtv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtv_desc.NumDescriptors = kFramebufferTargetCapacity;
    HRESULT hr = s.device->CreateDescriptorHeap(&rtv_desc, IID_PPV_ARGS(&s.rtv_heap));
    if (FAILED(hr)) { error = hr_text(hr, "CreateDescriptorHeap(DX12 GE RTV)"); return false; }
    s.rtv_stride = s.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    D3D12_DESCRIPTOR_HEAP_DESC dsv_desc{};
    dsv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsv_desc.NumDescriptors = kFramebufferTargetCapacity;
    hr = s.device->CreateDescriptorHeap(&dsv_desc, IID_PPV_ARGS(&s.dsv_heap));
    if (FAILED(hr)) { error = hr_text(hr, "CreateDescriptorHeap(DX12 GE DSV)"); return false; }
    s.dsv_stride = s.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

    D3D12_DESCRIPTOR_HEAP_DESC srv_desc{};
    srv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srv_desc.NumDescriptors = kSrvCapacity;
    srv_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    hr = s.device->CreateDescriptorHeap(&srv_desc, IID_PPV_ARGS(&s.srv_heap));
    if (FAILED(hr)) { error = hr_text(hr, "CreateDescriptorHeap(DX12 GE SRV)"); return false; }
    s.srv_stride = s.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    D3D12_DESCRIPTOR_HEAP_DESC sampler_desc{};
    sampler_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
    sampler_desc.NumDescriptors = kSamplerCapacity;
    sampler_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    hr = s.device->CreateDescriptorHeap(&sampler_desc, IID_PPV_ARGS(&s.sampler_heap));
    if (FAILED(hr)) { error = hr_text(hr, "CreateDescriptorHeap(DX12 GE sampler)"); return false; }
    s.sampler_stride = s.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);

    // Descriptor zero is a valid black/null texture. Persistent framebuffer
    // targets and decoded PSP textures share the rest of the SRV heap.
    D3D12_SHADER_RESOURCE_VIEW_DESC null_srv{};
    null_srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    null_srv.Format = kColorFormat;
    null_srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    null_srv.Texture2D.MipLevels = 1u;
    s.device->CreateShaderResourceView(nullptr, &null_srv, srv_cpu(s, 0u));

    D3D12_SAMPLER_DESC default_sampler{};
    default_sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    default_sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    default_sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    default_sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    default_sampler.MinLOD = 0.0f;
    default_sampler.MaxLOD = D3D12_FLOAT32_MAX;
    default_sampler.MaxAnisotropy = 1u;
    default_sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    s.device->CreateSampler(&default_sampler, sampler_cpu(s, 0u));

    // Readback is for the validation probe / explicit diagnostics, and for the
    // one-off snapshots menu clicks take (ge_gpu_backend_request_snapshot).
    // Normal frames go render-target -> SRV -> swapchain entirely on GPU; the
    // buffer is only copied into when one of those asks.
    {
        D3D12_RESOURCE_DESC color{};
        color.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        color.Width = s.target_width;
        color.Height = s.target_height;
        color.DepthOrArraySize = 1u;
        color.MipLevels = 1u;
        color.Format = kColorFormat;
        color.SampleDesc.Count = 1u;
        color.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        color.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        s.device->GetCopyableFootprints(&color, 0u, 1u, 0u, &s.readback_footprint,
                                         &s.readback_rows, &s.readback_row_size, &s.readback_bytes);
        D3D12_RESOURCE_DESC readback{};
        readback.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        readback.Width = std::max<UINT64>(s.readback_bytes, 256u);
        readback.Height = 1u;
        readback.DepthOrArraySize = 1u;
        readback.MipLevels = 1u;
        readback.Format = DXGI_FORMAT_UNKNOWN;
        readback.SampleDesc.Count = 1u;
        readback.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES readback_heap{};
        readback_heap.Type = D3D12_HEAP_TYPE_READBACK;
        hr = s.device->CreateCommittedResource(&readback_heap, D3D12_HEAP_FLAG_NONE, &readback,
                                                D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                IID_PPV_ARGS(&s.readback_buffer));
        if (FAILED(hr)) { error = hr_text(hr, "CreateCommittedResource(DX12 GE readback)"); return false; }
        if (s.readback_enabled)
            s.frame_rgba.resize(static_cast<std::size_t>(s.target_width) * s.target_height * 4u);
        else
            s.frame_rgba.clear();
    }

    if (vcs_configuration().volumetric_clouds.enabled) {
        const std::uint32_t divisor = std::clamp<std::uint32_t>(
            vcs_configuration().volumetric_clouds.downscale_div, 1u, 8u);
        std::uint32_t cloud_width = std::max(2u, (s.target_width + divisor - 1u) / divisor);
        std::uint32_t cloud_height = std::max(2u, (s.target_height + divisor - 1u) / divisor);
        cloud_width = (cloud_width + 1u) & ~1u;
        cloud_height = (cloud_height + 1u) & ~1u;
        if (s.next_rtv + 3u > kFramebufferTargetCapacity ||
            s.next_srv + 7u > kSrvCapacity) {
            error = "DX12 GE descriptor capacity exhausted by CloudWorks temporal targets";
            return false;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Format = kCloudFormat;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels = 1u;
        const auto create_cloud_target = [&](CloudRenderTarget &target,
                                             std::uint32_t width,
                                             std::uint32_t height,
                                             const char *name) -> bool {
            target.width = width;
            target.height = height;
            target.rtv_index = s.next_rtv++;
            target.srv_index = s.next_srv++;
            D3D12_RESOURCE_DESC image{};
            image.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            image.Width = width;
            image.Height = height;
            image.DepthOrArraySize = 1u;
            image.MipLevels = 1u;
            image.Format = kCloudFormat;
            image.SampleDesc.Count = 1u;
            image.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            image.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_CLEAR_VALUE clear{};
            clear.Format = kCloudFormat;
            // Cloud buffers store premultiplied light + remaining transmittance.
            clear.Color[3] = 1.0f;
            const HRESULT create_hr = s.device->CreateCommittedResource(
                &heap, D3D12_HEAP_FLAG_NONE, &image,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear,
                IID_PPV_ARGS(&target.image));
            if (FAILED(create_hr)) {
                error = hr_text(create_hr, name);
                return false;
            }
            s.device->CreateRenderTargetView(target.image.Get(), nullptr,
                                             rtv_cpu(s, target.rtv_index));
            s.device->CreateShaderResourceView(target.image.Get(), &srv,
                                               srv_cpu(s, target.srv_index));
            return true;
        };
        if (!create_cloud_target(s.cloud_history[0], cloud_width, cloud_height,
                                 "Create CloudWorks history 0") ||
            !create_cloud_target(s.cloud_history[1], cloud_width, cloud_height,
                                 "Create CloudWorks history 1") ||
            !create_cloud_target(s.cloud_march, cloud_width / 2u, cloud_height / 2u,
                                 "Create CloudWorks sparse march"))
            return false;
        // Resolve needs t0=march and t1=the selected previous history in one
        // contiguous descriptor table. Duplicate the SRVs for each ping-pong side.
        for (std::uint32_t index = 0u; index < 2u; ++index) {
            s.cloud_resolve_srv_base[index] = s.next_srv;
            s.device->CreateShaderResourceView(s.cloud_march.image.Get(), &srv,
                                               srv_cpu(s, s.next_srv++));
            s.device->CreateShaderResourceView(s.cloud_history[index].image.Get(), &srv,
                                               srv_cpu(s, s.next_srv++));
        }
        runtime_log_line("CloudWorks temporal buffers history=" +
                         std::to_string(cloud_width) + "x" + std::to_string(cloud_height) +
                         " march=" + std::to_string(cloud_width / 2u) + "x" +
                         std::to_string(cloud_height / 2u) + " (DownscaleDiv=" +
                         std::to_string(divisor) + ")");
    }
    return true;
}

Dx12FramebufferTarget *find_framebuffer_target(Dx12GeState &s, std::uint32_t address) noexcept {
    const auto found = s.frame_targets.find(address & 0x001FFFF0u);
    return found == s.frame_targets.end() ? nullptr : &found->second;
}

const Dx12FramebufferTarget *find_framebuffer_target(const Dx12GeState &s,
                                                      std::uint32_t address) noexcept {
    const auto found = s.frame_targets.find(address & 0x001FFFF0u);
    return found == s.frame_targets.end() ? nullptr : &found->second;
}

// The target a texture is, if it is one (ge_texture_may_be_target).
Dx12FramebufferTarget *find_sampled_target(Dx12GeState &s, std::uint32_t texture_address) noexcept {
    return ge_texture_may_be_target(texture_address) ? find_framebuffer_target(s, texture_address) : nullptr;
}

void note_framebuffer_logical_extent(Dx12GeState &s, std::uint32_t address,
                                     std::uint32_t width, std::uint32_t height) noexcept {
    address &= 0x001FFFF0u;
    Dx12FramebufferTarget *target = find_framebuffer_target(s, address);
    if (target == nullptr) return;
    if (address == s.display_framebuffer) {
        target->logical_width = kReferenceWidth;
        target->logical_height = kReferenceHeight;
        return;
    }
    if (width != 0u) target->logical_width = std::max(target->logical_width, width);
    if (height != 0u) target->logical_height = std::max(target->logical_height, height);
}

bool create_framebuffer_target(Dx12GeState &s, std::uint32_t address, Dx12FramebufferTarget &target,
                               std::string &error) noexcept {
    if (!s.device || !s.rtv_heap || !s.dsv_heap || !s.srv_heap ||
        s.next_rtv >= kFramebufferTargetCapacity || s.next_dsv >= kFramebufferTargetCapacity ||
        s.next_srv >= kSrvCapacity) {
        error = "DX12 framebuffer target/descriptor capacity exhausted";
        return false;
    }

    target = {};
    target.address = address;
    target.rtv_index = s.next_rtv++;
    target.dsv_index = s.next_dsv++;
    target.srv_index = s.next_srv++;

    D3D12_HEAP_PROPERTIES default_heap{};
    default_heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    // The shader-readable color image is always single-sampled so texture
    // feedback and swapchain presentation never need Texture2DMS shaders.
    D3D12_RESOURCE_DESC color{};
    color.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    color.Width = s.target_width;
    color.Height = s.target_height;
    color.DepthOrArraySize = 1u;
    color.MipLevels = 1u;
    color.Format = kColorFormat;
    color.SampleDesc.Count = 1u;
    color.SampleDesc.Quality = 0u;
    color.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    color.Flags = s.sample_count == 1u ? D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET
                                       : D3D12_RESOURCE_FLAG_NONE;
    D3D12_CLEAR_VALUE color_clear{};
    color_clear.Format = kColorFormat;
    color_clear.Color[3] = 1.0f;
    HRESULT hr = s.device->CreateCommittedResource(
        &default_heap, D3D12_HEAP_FLAG_NONE, &color,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
        s.sample_count == 1u ? &color_clear : nullptr,
        IID_PPV_ARGS(&target.color));
    if (FAILED(hr)) { error = hr_text(hr, "CreateCommittedResource(DX12 framebuffer color)"); return false; }

    ID3D12Resource *rtv_resource = target.color.Get();
    if (s.sample_count > 1u) {
        D3D12_RESOURCE_DESC msaa = color;
        msaa.SampleDesc.Count = s.sample_count;
        msaa.SampleDesc.Quality = s.sample_quality;
        msaa.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        hr = s.device->CreateCommittedResource(&default_heap, D3D12_HEAP_FLAG_NONE, &msaa,
                                                D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                &color_clear, IID_PPV_ARGS(&target.msaa_color));
        if (FAILED(hr)) { error = hr_text(hr, "CreateCommittedResource(DX12 framebuffer MSAA color)"); return false; }
        target.msaa_state = D3D12_RESOURCE_STATE_RENDER_TARGET;
        rtv_resource = target.msaa_color.Get();
    }
    s.device->CreateRenderTargetView(rtv_resource, nullptr, rtv_cpu(s, target.rtv_index));

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Format = kColorFormat;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Texture2D.MipLevels = 1u;
    s.device->CreateShaderResourceView(target.color.Get(), &srv, srv_cpu(s, target.srv_index));

    D3D12_RESOURCE_DESC depth{};
    depth.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    depth.Width = s.target_width;
    depth.Height = s.target_height;
    depth.DepthOrArraySize = 1u;
    depth.MipLevels = 1u;
    const bool readable = s.picture_look != nullptr && s.next_srv < kSrvCapacity;   // for its shadows
    depth.Format = readable ? readable_depth(s.depth_format).resource : s.depth_format;
    depth.SampleDesc.Count = s.sample_count;
    depth.SampleDesc.Quality = s.sample_quality;
    depth.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    depth.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_CLEAR_VALUE depth_clear{};
    depth_clear.Format = s.depth_format;
    depth_clear.DepthStencil.Depth = 0.0f;
    depth_clear.DepthStencil.Stencil = 0u;
    hr = s.device->CreateCommittedResource(&default_heap, D3D12_HEAP_FLAG_NONE, &depth,
                                            D3D12_RESOURCE_STATE_DEPTH_WRITE, &depth_clear,
                                            IID_PPV_ARGS(&target.depth));
    if (FAILED(hr)) { error = hr_text(hr, "CreateCommittedResource(DX12 framebuffer depth)"); return false; }
    D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
    dsv.Format = s.depth_format;
    dsv.ViewDimension = s.sample_count > 1u ? D3D12_DSV_DIMENSION_TEXTURE2DMS
                                            : D3D12_DSV_DIMENSION_TEXTURE2D;
    s.device->CreateDepthStencilView(target.depth.Get(), &dsv, dsv_cpu(s, target.dsv_index));
    if (readable) {
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};
        view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Format = readable_depth(s.depth_format).view;
        view.ViewDimension = s.sample_count > 1u ? D3D12_SRV_DIMENSION_TEXTURE2DMS : D3D12_SRV_DIMENSION_TEXTURE2D;
        if (s.sample_count == 1u) view.Texture2D.MipLevels = 1u;
        target.depth_srv_index = s.next_srv++;
        s.device->CreateShaderResourceView(target.depth.Get(), &view, srv_cpu(s, target.depth_srv_index));
    }

    target.color_state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    return true;
}

bool ensure_framebuffer_target(Dx12GeState &s, std::uint32_t address,
                               std::string &error) noexcept {
    address &= 0x001FFFF0u;
    if (auto *existing = find_framebuffer_target(s, address)) return existing->color != nullptr;
    Dx12FramebufferTarget target{};
    if (!create_framebuffer_target(s, address, target, error)) return false;
    s.frame_targets.emplace(address, std::move(target));
    s.known_frame_targets.insert(address);
    s.report.framebuffer_targets_observed = s.known_frame_targets.size();
    s.report.dx12_native_framebuffer_targets = s.frame_targets.size();
    {
        std::ostringstream log;
        const auto created = s.frame_targets.find(address);
        log << "dx12 framebuffer target created address=0x" << std::hex << address
            << std::dec << " size=" << s.target_width << 'x' << s.target_height
            << " msaa=" << s.sample_count << " depth=" << s.depth_bits
            << " srv=" << (created != s.frame_targets.end() ? created->second.srv_index : 0u);
        runtime_log_line(log.str());
    }
    return true;
}

bool ensure_feedback_copy(Dx12GeState &s, Dx12FramebufferTarget &target,
                          std::string &error) noexcept {
    if (target.feedback_copy) return true;
    if (s.next_srv >= kSrvCapacity) {
        error = "DX12 feedback SRV descriptor capacity exhausted";
        return false;
    }
    D3D12_HEAP_PROPERTIES default_heap{};
    default_heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC color{};
    color.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    color.Width = s.target_width;
    color.Height = s.target_height;
    color.DepthOrArraySize = 1u;
    color.MipLevels = 1u;
    color.Format = kColorFormat;
    color.SampleDesc.Count = 1u;
    color.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    color.Flags = D3D12_RESOURCE_FLAG_NONE;
    HRESULT hr = s.device->CreateCommittedResource(&default_heap, D3D12_HEAP_FLAG_NONE, &color,
                                                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                    nullptr, IID_PPV_ARGS(&target.feedback_copy));
    if (FAILED(hr)) { error = hr_text(hr, "CreateCommittedResource(DX12 feedback snapshot)"); return false; }
    target.feedback_srv_index = s.next_srv++;
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Format = kColorFormat;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Texture2D.MipLevels = 1u;
    s.device->CreateShaderResourceView(target.feedback_copy.Get(), &srv,
                                       srv_cpu(s, target.feedback_srv_index));
    target.feedback_state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    return true;
}

ComPtr<ID3D12PipelineState> create_pipeline(Dx12GeState &s,
                                            const GeGpuDrawDescriptor &draw,
                                            bool packed_0115, bool cull_enabled,
                                            bool accept_counter_clockwise,
                                            std::string &error,
                                            ID3D12RootSignature *root_override = nullptr,
                                            ID3DBlob *pixel_override = nullptr,
                                            bool skin = false) noexcept {
    static const D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0u, DXGI_FORMAT_R32G32B32A32_FLOAT, 0u,
         static_cast<UINT>(offsetof(Dx12UploadVertex, x)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"COLOR", 0u, DXGI_FORMAT_R8G8B8A8_UNORM, 0u,
         static_cast<UINT>(offsetof(Dx12UploadVertex, rgba)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"TEXCOORD", 0u, DXGI_FORMAT_R32G32_FLOAT, 0u,
         static_cast<UINT>(offsetof(Dx12UploadVertex, u)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"TEXCOORD", 1u, DXGI_FORMAT_R32_FLOAT, 0u,
         static_cast<UINT>(offsetof(Dx12UploadVertex, q)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"FOG", 0u, DXGI_FORMAT_R32_FLOAT, 0u,
         static_cast<UINT>(offsetof(Dx12UploadVertex, fog_factor)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
    };
    static const D3D12_INPUT_ELEMENT_DESC packed_layout[] = {
        {"TEXCOORD", 2u, DXGI_FORMAT_R8G8_UINT, 0u, 0u,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"COLOR", 1u, DXGI_FORMAT_R16_UINT, 0u, 2u,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"POSITION", 1u, DXGI_FORMAT_R16G16_SINT, 0u, 4u,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"POSITION", 2u, DXGI_FORMAT_R16_SINT, 0u, 8u,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
    };
    static const D3D12_INPUT_ELEMENT_DESC skin_layout[] = {
        {"TEXCOORD", 3u, DXGI_FORMAT_R32G32_UINT, 0u, 0u,
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
    };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    // Overrides: mod shaders (mod_render_dx12.inl) that share the GE vertex
    // shader and fixed-function state but bring their own pixel shader.
    pso.pRootSignature = root_override != nullptr ? root_override : s.root_signature.Get();
    ID3DBlob *vs = skin ? s.skin_vertex_shader.Get()
        : packed_0115 ? s.packed_0115_vertex_shader.Get() : s.vertex_shader.Get();
    ID3DBlob *ps = pixel_override != nullptr ? pixel_override : s.pixel_shader.Get();
    pso.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
    pso.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
    pso.InputLayout = skin
        ? D3D12_INPUT_LAYOUT_DESC{skin_layout, static_cast<UINT>(std::size(skin_layout))}
        : packed_0115
        ? D3D12_INPUT_LAYOUT_DESC{packed_layout, static_cast<UINT>(std::size(packed_layout))}
        : D3D12_INPUT_LAYOUT_DESC{layout, static_cast<UINT>(std::size(layout))};
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = cull_enabled ? D3D12_CULL_MODE_BACK : D3D12_CULL_MODE_NONE;
    // The transform's Y row is negated to convert the PSP framebuffer origin to
    // D3D's (see the row1 construction in the constant setup).  Mirroring an axis
    // reverses the screen-space winding of every triangle, so the guest's
    // front-face bit from GE command 0x9B must be inverted here.  The software
    // rasterizer classifies winding on the CPU, before that matrix, which is why
    // only the hardware path was affected: it culled the visible faces and kept
    // the hidden ones, dropping parts of models.
    pso.RasterizerState.FrontCounterClockwise = accept_counter_clockwise ? FALSE : TRUE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.BlendState.AlphaToCoverageEnable = FALSE;
    pso.BlendState.IndependentBlendEnable = FALSE;
    D3D12_RENDER_TARGET_BLEND_DESC blend{};
    blend.RenderTargetWriteMask = color_write_mask(draw);
    const std::size_t variant = blend_variant(draw);
    if (variant != 0u && variant != 2u) blend.BlendEnable = TRUE;
    blend.SrcBlend = D3D12_BLEND_ONE;
    blend.DestBlend = D3D12_BLEND_ZERO;
    blend.BlendOp = D3D12_BLEND_OP_ADD;
    blend.SrcBlendAlpha = D3D12_BLEND_ONE;
    blend.DestBlendAlpha = D3D12_BLEND_ZERO;
    blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    switch (variant) {
    case 1u:
        blend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        blend.SrcBlendAlpha = D3D12_BLEND_ONE;
        blend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        break;
    case 3u:
        blend.SrcBlend = D3D12_BLEND_ONE;
        blend.DestBlend = D3D12_BLEND_ONE;
        blend.SrcBlendAlpha = D3D12_BLEND_ONE;
        blend.DestBlendAlpha = D3D12_BLEND_ONE;
        break;
    case 4u:
        blend.SrcBlend = D3D12_BLEND_BLEND_FACTOR;
        blend.DestBlend = D3D12_BLEND_INV_BLEND_FACTOR;
        blend.SrcBlendAlpha = D3D12_BLEND_ONE;
        blend.DestBlendAlpha = D3D12_BLEND_ZERO;
        break;
    case 5u:
        blend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        blend.DestBlend = D3D12_BLEND_ONE;
        blend.SrcBlendAlpha = D3D12_BLEND_ONE;
        blend.DestBlendAlpha = D3D12_BLEND_ONE;
        break;
    case 6u: {
        const GeneralBlend b = general_blend(draw);
        blend.SrcBlend = b.source;
        blend.DestBlend = b.dest;
        blend.BlendOp = b.op;
        // Said once for each: which of the rarer ways this game uses.
        std::fprintf(stderr, "[ge-blend] equation %u, factors %u and %u, fixed %06x and %06x%s\n", draw.blend_equation & 7u, draw.blend_source_factor & 0xFu, draw.blend_dest_factor & 0xFu,
                     draw.blend_fix_source & 0x00FFFFFFu, draw.blend_fix_dest & 0x00FFFFFFu, b.exact ? "" : ": only nearly so");
        break;
    }
    default:
        break;
    }
    if (!draw.clear_mode && stencil_alpha_write(draw) == StencilAlphaWrite::Zero) {
        // Colour keeps its own factors (ONE/ZERO when unblended); alpha -> 0.
        blend.BlendEnable = TRUE;
        blend.SrcBlendAlpha = D3D12_BLEND_ZERO;
        blend.DestBlendAlpha = D3D12_BLEND_ZERO;
        blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    }
    pso.BlendState.RenderTarget[0] = blend;
    // D3D12 DepthEnable=FALSE also disables depth writes. A clear-mode draw
    // that clears depth has the test off but must still write (Coded Arms
    // resets depth this way before its HUD); outside clear mode the PSP only
    // writes depth while the test is on.
    const bool depth_clear_write = draw.clear_mode && draw.depth_write_enabled;
    pso.DepthStencilState.DepthEnable = draw.depth_test_enabled || depth_clear_write ? TRUE : FALSE;
    pso.DepthStencilState.DepthWriteMask = draw.depth_write_enabled
        ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    pso.DepthStencilState.DepthFunc = draw.depth_test_enabled
        ? depth_compare(draw.depth_function) : D3D12_COMPARISON_FUNC_ALWAYS;
    pso.DepthStencilState.StencilEnable = FALSE;
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1u;
    pso.RTVFormats[0] = kColorFormat;
    pso.DSVFormat = s.depth_format;
    pso.SampleDesc.Count = s.sample_count;
    pso.SampleDesc.Quality = s.sample_quality;
    ComPtr<ID3D12PipelineState> pipeline;
    const HRESULT hr = s.device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&pipeline));
    if (FAILED(hr)) {
        error = hr_text(hr, "CreateGraphicsPipelineState(DX12 GE)");
        return {};
    }
    return pipeline;
}

// A draw that may stand in the way is drawn twice: round the ellipse, and in it.
enum class Dx12Fade : std::uint8_t { None, Around, Inside };
std::uint64_t fade_key(Dx12Fade fade) noexcept { return static_cast<std::uint64_t>(fade) << 58u; }

ID3D12PipelineState *pipeline_for(Dx12GeState &s, const GeGpuDrawDescriptor &draw,
                                  bool packed_0115, bool cull_enabled,
                                  bool accept_counter_clockwise, std::string &error,
                                  bool skin = false, Dx12Fade fade = Dx12Fade::None) noexcept {
    const std::uint64_t key = pipeline_key(draw) |
        fade_key(fade) |
        (packed_0115 ? (std::uint64_t{1} << 63u) : 0u) |
        (skin ? (std::uint64_t{1} << 60u) : 0u) |
        (cull_enabled ? (std::uint64_t{1} << 62u) : 0u) |
        (accept_counter_clockwise ? (std::uint64_t{1} << 61u) : 0u);
    const auto found = s.pipelines.find(key);
    if (found != s.pipelines.end()) return found->second.Get();
    ComPtr<ID3D12PipelineState> pipeline = create_pipeline(
        s, draw, packed_0115, cull_enabled, accept_counter_clockwise, error, nullptr,
        fade == Dx12Fade::Inside ? s.fade_pixel_shader.Get() : fade == Dx12Fade::Around ? s.around_pixel_shader.Get() : nullptr, skin);
    if (!pipeline) return nullptr;
    ID3D12PipelineState *raw = pipeline.Get();
    s.pipelines.emplace(key, std::move(pipeline));
    s.report.unique_pipeline_keys = s.pipelines.size();
    s.report.graphics_pipeline_created = true;
    return raw;
}

D3D12_FILTER texture_filter(const GeGpuDrawDescriptor &draw) noexcept {
    const std::uint32_t af = std::clamp(vcs_configuration().rendering.anisotropic_filtering, 1u, 16u);
    if (af > 1u && draw.texture_mipmap_enabled) return D3D12_FILTER_ANISOTROPIC;
    const bool min_linear = draw.texture_min_linear;
    const bool mag_linear = draw.texture_mag_linear;
    const bool mip_linear = draw.texture_mipmap_enabled && draw.texture_mipmap_linear;
    if (!mip_linear) {
        if (min_linear && mag_linear) return D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        if (min_linear) return D3D12_FILTER_MIN_LINEAR_MAG_MIP_POINT;
        if (mag_linear) return D3D12_FILTER_MIN_POINT_MAG_LINEAR_MIP_POINT;
        return D3D12_FILTER_MIN_MAG_MIP_POINT;
    }
    if (min_linear && mag_linear) return D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    if (min_linear) return D3D12_FILTER_MIN_LINEAR_MAG_POINT_MIP_LINEAR;
    if (mag_linear) return D3D12_FILTER_MIN_POINT_MAG_MIP_LINEAR;
    return D3D12_FILTER_MIN_MAG_POINT_MIP_LINEAR;
}

std::uint64_t sampler_key(const GeGpuDrawDescriptor &draw) noexcept {
    std::uint64_t key = static_cast<std::uint64_t>(texture_filter(draw));
    key = hash_mix(key, draw.texture_clamp_u ? 1u : 0u);
    key = hash_mix(key, draw.texture_clamp_v ? 1u : 0u);
    key = hash_mix(key, draw.texture_level_mode);
    key = hash_mix(key, static_cast<std::uint32_t>(draw.texture_level_offset16));
    key = hash_mix(key, draw.texture_selected_level);
    key = hash_mix(key, draw.texture_max_level);
    return key;
}

std::uint32_t ensure_sampler(Dx12GeState &s, const GeGpuDrawDescriptor &draw) noexcept {
    const std::uint64_t key = sampler_key(draw);
    if (const auto found = s.sampler_cache.find(key); found != s.sampler_cache.end())
        return found->second;
    if (s.next_sampler >= kSamplerCapacity) return 0u;
    const std::uint32_t index = s.next_sampler++;
    D3D12_SAMPLER_DESC sampler{};
    sampler.Filter = texture_filter(draw);
    sampler.AddressU = draw.texture_clamp_u ? D3D12_TEXTURE_ADDRESS_MODE_CLAMP : D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressV = draw.texture_clamp_v ? D3D12_TEXTURE_ADDRESS_MODE_CLAMP : D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MipLODBias = static_cast<float>(draw.texture_level_offset16) / 16.0f;
    sampler.MaxAnisotropy = std::clamp(vcs_configuration().rendering.anisotropic_filtering, 1u, 16u);
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.MinLOD = 0.0f;
    sampler.MaxLOD = static_cast<float>(std::max<std::uint32_t>(1u, draw.texture_max_level + 1u));
    if (draw.texture_level_mode == 1u) {
        const float level = static_cast<float>(draw.texture_selected_level);
        sampler.MinLOD = level;
        sampler.MaxLOD = level;
    }
    s.device->CreateSampler(&sampler, sampler_cpu(s, index));
    s.sampler_cache.emplace(key, index);
    s.report.texture_samplers_created = s.sampler_cache.size() + 1u;
    return index;
}

bool create_present_pipeline(Dx12GeState &s, std::string &error) noexcept {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = s.root_signature.Get();
    pso.VS = {s.present_vertex_shader->GetBufferPointer(), s.present_vertex_shader->GetBufferSize()};
    pso.PS = {s.present_pixel_shader->GetBufferPointer(), s.present_pixel_shader->GetBufferSize()};
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.DepthStencilState.DepthEnable = FALSE;
    pso.DepthStencilState.StencilEnable = FALSE;
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1u;
    pso.RTVFormats[0] = kColorFormat;
    pso.SampleDesc.Count = 1u;
    const HRESULT hr = s.device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&s.present_pipeline));
    if (FAILED(hr)) {
        error = hr_text(hr, "CreateGraphicsPipelineState(DX12 GE present)");
        return false;
    }
    return true;
}

void release_swapchain_buffers(Dx12GeState &s) noexcept {
    for (auto &buffer : s.backbuffers) buffer.Reset();
}

bool create_swapchain_buffers(Dx12GeState &s, std::string &error) noexcept {
    for (UINT i = 0u; i < kFrameCount; ++i) {
        HRESULT hr = s.swapchain->GetBuffer(i, IID_PPV_ARGS(&s.backbuffers[i]));
        if (FAILED(hr)) { error = hr_text(hr, "IDXGISwapChain::GetBuffer(DX12 GE)"); return false; }
        s.device->CreateRenderTargetView(s.backbuffers[i].Get(), nullptr, swap_rtv(s, i));
    }
    return true;
}

bool ensure_swapchain(Dx12GeState &s, std::string &error) noexcept {
    if (s.native_window == nullptr) {
        error = "DX12 GE direct present has no active display window";
        return false;
    }
    RECT client{};
    if (!GetClientRect(s.native_window, &client)) {
        error = "GetClientRect failed for DX12 GE direct present";
        return false;
    }
    const std::uint32_t surface_width = static_cast<std::uint32_t>(std::max<LONG>(1, client.right - client.left));
    const std::uint32_t surface_height = static_cast<std::uint32_t>(std::max<LONG>(1, client.bottom - client.top));
    if (s.swapchain && s.swap_width == surface_width && s.swap_height == surface_height)
        return true;
    if (s.swapchain) {
        if (!wait_for_gpu(s, error)) return false;
        release_swapchain_buffers(s);
        const UINT resize_flags = s.swapchain_tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u;
        const HRESULT hr = s.swapchain->ResizeBuffers(kFrameCount, surface_width, surface_height,
                                                       kColorFormat, resize_flags);
        if (FAILED(hr)) { error = hr_text(hr, "IDXGISwapChain::ResizeBuffers(DX12 GE)"); return false; }
        s.swap_width = surface_width;
        s.swap_height = surface_height;
        return create_swapchain_buffers(s, error);
    }
    D3D12_DESCRIPTOR_HEAP_DESC heap{};
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap.NumDescriptors = kFrameCount;
    HRESULT hr = s.device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&s.swap_rtv_heap));
    if (FAILED(hr)) { error = hr_text(hr, "CreateDescriptorHeap(DX12 GE swap RTV)"); return false; }
    s.swap_rtv_stride = s.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = surface_width;
    desc.Height = surface_height;
    desc.Format = kColorFormat;
    desc.SampleDesc.Count = 1u;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = kFrameCount;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    desc.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    ComPtr<IDXGISwapChain1> swap1;
    hr = s.factory->CreateSwapChainForHwnd(s.queue.Get(), s.native_window,
                                            &desc, nullptr, nullptr, &swap1);
    s.swapchain_tearing = SUCCEEDED(hr);
    if (FAILED(hr)) {
        // A driver may reject tearing on a particular setup; retry without it.
        desc.Flags = 0u;
        hr = s.factory->CreateSwapChainForHwnd(s.queue.Get(), s.native_window,
                                                &desc, nullptr, nullptr, &swap1);
        s.swapchain_tearing = false;
    }
    if (FAILED(hr)) { error = hr_text(hr, "CreateSwapChainForHwnd(DX12 GE)"); return false; }
    (void)s.factory->MakeWindowAssociation(s.native_window, DXGI_MWA_NO_ALT_ENTER);
    hr = swap1.As(&s.swapchain);
    if (FAILED(hr)) { error = hr_text(hr, "Query IDXGISwapChain3(DX12 GE)"); return false; }
    s.swap_width = surface_width;
    s.swap_height = surface_height;
    if (!create_swapchain_buffers(s, error)) return false;
    s.report.swapchain_active = true;
    runtime_log_line("dx12 ge direct swapchain created " + std::to_string(surface_width) + "x" +
                     std::to_string(surface_height));
    return true;
}

std::uint32_t present_sampler(Dx12GeState &s) noexcept {
    GeGpuDrawDescriptor draw{};
    const bool linear = vcs_configuration().display.upscale_filter == DisplayUpscaleFilter::Bilinear;
    draw.texture_min_linear = linear;
    draw.texture_mag_linear = linear;
    draw.texture_clamp_u = true;
    draw.texture_clamp_v = true;
    return ensure_sampler(s, draw);
}

std::uint32_t cloud_linear_sampler(Dx12GeState &s) noexcept {
    GeGpuDrawDescriptor draw{};
    draw.texture_min_linear = true;
    draw.texture_mag_linear = true;
    draw.texture_clamp_u = true;
    draw.texture_clamp_v = true;
    return ensure_sampler(s, draw);
}

bool create_cloud_root_signature(Dx12GeState &s, std::string &error) noexcept {
    D3D12_DESCRIPTOR_RANGE srv_range{};
    srv_range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srv_range.NumDescriptors = 2u;
    srv_range.BaseShaderRegister = 0u;
    D3D12_DESCRIPTOR_RANGE sampler_range{};
    sampler_range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
    sampler_range.NumDescriptors = 1u;
    sampler_range.BaseShaderRegister = 0u;
    std::array<D3D12_ROOT_PARAMETER, 4> parameters{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[0].Constants.ShaderRegister = 0u;
    parameters[0].Constants.Num32BitValues = 40u;
    parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[1].DescriptorTable.NumDescriptorRanges = 1u;
    parameters[1].DescriptorTable.pDescriptorRanges = &srv_range;
    parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[2].DescriptorTable.NumDescriptorRanges = 1u;
    parameters[2].DescriptorTable.pDescriptorRanges = &sampler_range;
    parameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    parameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[3].Constants.ShaderRegister = 2u;
    parameters[3].Constants.Num32BitValues = 20u;
    parameters[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = static_cast<UINT>(parameters.size());
    desc.pParameters = parameters.data();
    desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ComPtr<ID3DBlob> blob, errors;
    HRESULT hr = D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1,
                                              &blob, &errors);
    if (FAILED(hr)) {
        error = errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()),
                                     errors->GetBufferSize())
                       : hr_text(hr, "D3D12SerializeRootSignature(DX12 GE clouds)");
        return false;
    }
    hr = s.device->CreateRootSignature(0u, blob->GetBufferPointer(), blob->GetBufferSize(),
                                       IID_PPV_ARGS(&s.cloud_root_signature));
    if (FAILED(hr)) {
        error = hr_text(hr, "CreateRootSignature(DX12 GE clouds)");
        return false;
    }
    return true;
}

bool invert_cloud_matrix(const std::array<float, 16> &matrix,
                         std::array<double, 16> &inverse) noexcept {
    // Gauss-Jordan in double precision. GE projection matrices are small, but
    // the far plane can still make a float-only inverse needlessly fragile.
    double rows[4][8]{};
    double scale = 0.0;
    for (std::size_t row = 0u; row < 4u; ++row) {
        for (std::size_t column = 0u; column < 4u; ++column) {
            const double value = matrix[column * 4u + row];
            if (!std::isfinite(value)) return false;
            rows[row][column] = value;
            scale = std::max(scale, std::abs(value));
        }
        rows[row][4u + row] = 1.0;
    }
    if (!(scale > 0.0)) return false;
    const double epsilon = scale * 1.0e-12;
    for (std::size_t column = 0u; column < 4u; ++column) {
        std::size_t pivot = column;
        for (std::size_t row = column + 1u; row < 4u; ++row) {
            if (std::abs(rows[row][column]) > std::abs(rows[pivot][column]))
                pivot = row;
        }
        if (std::abs(rows[pivot][column]) <= epsilon) return false;
        if (pivot != column) {
            for (std::size_t entry = 0u; entry < 8u; ++entry)
                std::swap(rows[pivot][entry], rows[column][entry]);
        }
        const double divisor = rows[column][column];
        for (double &entry : rows[column]) entry /= divisor;
        for (std::size_t row = 0u; row < 4u; ++row) {
            if (row == column) continue;
            const double factor = rows[row][column];
            for (std::size_t entry = 0u; entry < 8u; ++entry)
                rows[row][entry] -= factor * rows[column][entry];
        }
    }
    std::array<double, 16> result{};
    for (std::size_t row = 0u; row < 4u; ++row) {
        for (std::size_t column = 0u; column < 4u; ++column) {
            const double value = rows[row][4u + column];
            if (!std::isfinite(value)) return false;
            result[column * 4u + row] = value;
        }
    }
    inverse = result;
    return true;
}

bool create_cloud_target_pipeline(Dx12GeState &s, std::string &error) noexcept {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = s.cloud_root_signature.Get();
    pso.VS = {s.present_vertex_shader->GetBufferPointer(),
              s.present_vertex_shader->GetBufferSize()};
    pso.PS = {s.cloud_target_pixel_shader->GetBufferPointer(),
              s.cloud_target_pixel_shader->GetBufferSize()};
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    auto &blend = pso.BlendState.RenderTarget[0];
    blend.BlendEnable = FALSE;
    blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.DepthStencilState.DepthEnable = FALSE;
    pso.DepthStencilState.StencilEnable = FALSE;
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1u;
    pso.RTVFormats[0] = kCloudFormat;
    pso.SampleDesc.Count = 1u;
    const HRESULT hr = s.device->CreateGraphicsPipelineState(
        &pso, IID_PPV_ARGS(&s.cloud_target_pipeline));
    if (FAILED(hr)) {
        error = hr_text(hr, "CreateGraphicsPipelineState(DX12 GE cloud target)");
        return false;
    }
    return true;
}

bool create_cloud_resolve_pipeline(Dx12GeState &s, std::string &error) noexcept {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = s.cloud_root_signature.Get();
    pso.VS = {s.present_vertex_shader->GetBufferPointer(),
              s.present_vertex_shader->GetBufferSize()};
    pso.PS = {s.cloud_resolve_pixel_shader->GetBufferPointer(),
              s.cloud_resolve_pixel_shader->GetBufferSize()};
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.BlendState.RenderTarget[0].BlendEnable = FALSE;
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.DepthStencilState.DepthEnable = FALSE;
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1u;
    pso.RTVFormats[0] = kCloudFormat;
    pso.SampleDesc.Count = 1u;
    const HRESULT hr = s.device->CreateGraphicsPipelineState(
        &pso, IID_PPV_ARGS(&s.cloud_resolve_pipeline));
    if (FAILED(hr)) {
        error = hr_text(hr, "CreateGraphicsPipelineState(DX12 GE cloud temporal resolve)");
        return false;
    }
    return true;
}

bool create_cloud_composite_pipeline(Dx12GeState &s, std::string &error) noexcept {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = s.cloud_root_signature.Get();
    pso.VS = {s.present_vertex_shader->GetBufferPointer(),
              s.present_vertex_shader->GetBufferSize()};
    pso.PS = {s.cloud_composite_pixel_shader->GetBufferPointer(),
              s.cloud_composite_pixel_shader->GetBufferSize()};
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    auto &blend = pso.BlendState.RenderTarget[0];
    blend.BlendEnable = TRUE;
    blend.SrcBlend = D3D12_BLEND_ONE;
    blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOp = D3D12_BLEND_OP_ADD;
    // Alpha in the PSP world framebuffer is composition metadata, not spare
    // storage for cloud opacity. Preserve it exactly; changing it makes the
    // later framebuffer/HUD composite treat clouds as foreground content.
    blend.SrcBlendAlpha = D3D12_BLEND_ZERO;
    blend.DestBlendAlpha = D3D12_BLEND_ONE;
    blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_RED |
                                  D3D12_COLOR_WRITE_ENABLE_GREEN |
                                  D3D12_COLOR_WRITE_ENABLE_BLUE;
    pso.DepthStencilState.DepthEnable = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1u;
    pso.RTVFormats[0] = kColorFormat;
    pso.DSVFormat = s.depth_format;
    pso.SampleDesc.Count = s.sample_count;
    pso.SampleDesc.Quality = s.sample_quality;
    const HRESULT hr = s.device->CreateGraphicsPipelineState(
        &pso, IID_PPV_ARGS(&s.cloud_composite_pipeline));
    if (FAILED(hr)) {
        error = hr_text(hr, "CreateGraphicsPipelineState(DX12 GE cloud composite)");
        return false;
    }
    return true;
}

const CloudCameraCandidate *select_cloud_camera(const Dx12GeState &s) noexcept {
    if (s.display_framebuffer == 0u) return nullptr;
    std::vector<std::uint32_t> ancestors;
    ancestors.reserve(std::min<std::size_t>(s.frame_targets.size() + 1u,
                                             kFramebufferTargetCapacity));
    ancestors.push_back(s.display_framebuffer & 0x001FFFF0u);
    const auto contains = [&](std::uint32_t address) {
        address &= 0x001FFFF0u;
        return std::find(ancestors.begin(), ancestors.end(), address) != ancestors.end();
    };
    bool changed = true;
    while (changed && ancestors.size() < kFramebufferTargetCapacity) {
        changed = false;
        for (const Dx12Batch &batch : s.batches) {
            if (!batch.framebuffer_feedback) continue;
            const std::uint32_t source = batch.feedback_address & 0x001FFFF0u;
            const std::uint32_t destination = batch.draw.framebuffer_address & 0x001FFFF0u;
            if (source == destination || !contains(destination) || contains(source)) continue;
            ancestors.push_back(source);
            changed = true;
            if (ancestors.size() == kFramebufferTargetCapacity) break;
        }
    }

    // VCS' main 3D world surface is 0x00088000. Prefer it strictly over the
    // later display/HUD target; choosing the latter makes clouds cover the HUD
    // and every transparent entity regardless of the insertion boundary.
    constexpr std::uint32_t kVcsWorldFramebuffer = 0x00088000u;
    const CloudCameraCandidate *best_world = nullptr;
    for (const CloudCameraCandidate &candidate : s.cloud_cameras) {
        if ((candidate.target & 0x001FFFF0u) != kVcsWorldFramebuffer ||
            candidate.occluding_weight == 0u)
            continue;
        if (best_world == nullptr ||
            candidate.occluding_weight > best_world->occluding_weight ||
            (candidate.occluding_weight == best_world->occluding_weight &&
             candidate.weight > best_world->weight))
            best_world = &candidate;
    }
    // Never fall back to a later framebuffer. Missing clouds are safer and
    // correctable; clouds composited over HUD/transparency are categorically
    // the wrong render phase.
    return best_world;
}

CloudShaderConstants cloud_present_constants(const Dx12GeState &s) noexcept {
    CloudShaderConstants out{};
    const auto &config = vcs_configuration().volumetric_clouds;
    if (!config.enabled || s.cloud_cameras.empty()) return out;
    const CloudCameraCandidate *camera = select_cloud_camera(s);
    if (camera == nullptr) return out;

    GeCloudCameraFrame frame{};
    if (!ge_cloud_camera_frame_from_view(camera->view, frame)) return out;
    const Dx12FramebufferTarget *target = find_framebuffer_target(s, camera->target);
    const float logical_width = static_cast<float>(std::max<std::uint32_t>(
        1u, target != nullptr ? target->logical_width : kReferenceWidth));
    const float logical_height = static_cast<float>(std::max<std::uint32_t>(
        1u, target != nullptr ? target->logical_height : kReferenceHeight));
    const float x_a = camera->viewport[0] * (2.0f / logical_width);
    const float y_a = camera->viewport[1] * (2.0f / logical_height);
    const float x_b = (camera->viewport[2] - camera->viewport[4]) *
                          (2.0f / logical_width) - 1.0f;
    const float y_b = (camera->viewport[3] - camera->viewport[5]) *
                          (2.0f / logical_height) - 1.0f;
    if (!std::isfinite(x_a) || !std::isfinite(y_a) ||
        std::abs(x_a) < 1.0e-6f || std::abs(y_a) < 1.0e-6f)
        return out;

    // Fold the GE viewport into projection exactly as make_transform_constants
    // does for native geometry. This eliminates the camera-relative drift that
    // came from treating raw P00/P11 as if every pass occupied the full target.
    std::array<float, 16> effective_projection{};
    for (std::size_t column = 0u; column < 4u; ++column) {
        const std::size_t base = column * 4u;
        effective_projection[base + 0u] =
            x_a * camera->projection[base + 0u] + x_b * camera->projection[base + 3u];
        effective_projection[base + 1u] =
            -y_a * camera->projection[base + 1u] - y_b * camera->projection[base + 3u];
        effective_projection[base + 2u] = camera->projection[base + 2u];
        effective_projection[base + 3u] = camera->projection[base + 3u];
    }
    std::array<double, 16> inverse_projection{};
    if (!invert_cloud_matrix(effective_projection, inverse_projection)) return out;

    const auto view_direction = [&](double ndc_x, double ndc_y,
                                    std::array<double, 3> &direction) {
        constexpr double clip_z = 0.5;
        const std::array<double, 4> clip{ndc_x, ndc_y, clip_z, 1.0};
        std::array<double, 4> point{};
        for (std::size_t row = 0u; row < 4u; ++row) {
            for (std::size_t column = 0u; column < 4u; ++column)
                point[row] += inverse_projection[column * 4u + row] * clip[column];
        }
        if (!std::isfinite(point[3]) || std::abs(point[3]) < 1.0e-12) return false;
        for (std::size_t axis = 0u; axis < 3u; ++axis) {
            direction[axis] = point[axis] / point[3];
            if (!std::isfinite(direction[axis])) return false;
        }
        return true;
    };
    std::array<double, 3> center_view{}, right_view{}, up_view{};
    if (!view_direction(0.0, 0.0, center_view) ||
        !view_direction(1.0, 0.0, right_view) ||
        !view_direction(0.0, 1.0, up_view)) return out;
    const auto to_world = [&](const std::array<double, 3> &value) {
        return std::array<double, 3>{
            frame.view_to_world[0] * value[0] + frame.view_to_world[1] * value[1] +
                frame.view_to_world[2] * value[2],
            frame.view_to_world[3] * value[0] + frame.view_to_world[4] * value[1] +
                frame.view_to_world[5] * value[2],
            frame.view_to_world[6] * value[0] + frame.view_to_world[7] * value[1] +
                frame.view_to_world[8] * value[2]};
    };
    const std::array<double, 3> center_world = to_world(center_view);
    const std::array<double, 3> right_world = to_world(right_view);
    const std::array<double, 3> up_world = to_world(up_view);
    for (std::size_t axis = 0u; axis < 3u; ++axis) {
        const double ray_right = right_world[axis] - center_world[axis];
        const double ray_up = up_world[axis] - center_world[axis];
        if (!std::isfinite(ray_right) || !std::isfinite(ray_up) ||
            !std::isfinite(center_world[axis])) return {};
        out.ray_right_time[axis] = static_cast<float>(ray_right);
        out.ray_up_seed[axis] = static_cast<float>(ray_up);
        out.ray_forward_opacity[axis] = static_cast<float>(center_world[axis]);
        out.camera_settings[axis] = camera->camera_position[axis];
    }
    // ProperShaders converts CTimer's milliseconds to seconds before setting
    // g_Time. Keep the same unit: both the stochastic march and the animated
    // density field use this value directly.
    out.ray_right_time[3] = static_cast<float>(s.frame_epoch) * (1.0f / 60.0f);
    out.ray_up_seed[3] = config.random_seed;
    out.ray_forward_opacity[3] = config.opacity;
    const std::uint32_t settings = std::clamp<std::uint32_t>(config.layers, 1u, 3u) |
        (std::clamp<std::uint32_t>(config.shadow_steps, 2u, 8u) << 8u) | 0x10000u;
    out.camera_settings[3] = std::bit_cast<float>(settings);
    out.coverage_speed = {config.coverage_low, config.coverage_mid,
                          config.coverage_high, config.speed};
    out.sun_direction_day = {config.sun_direction_x, config.sun_direction_y,
                             config.sun_direction_z, config.day_progression};
    out.sun_color_atmosphere = {config.sun_color_r, config.sun_color_g,
                                config.sun_color_b, config.atmosphere_density};
    out.cloud_color_mist = {config.cloud_base_color_r, config.cloud_base_color_g,
                            config.cloud_base_color_b, config.mist};
    out.fog_color_start = {config.fog_color_r, config.fog_color_g,
                           config.fog_color_b, config.fog_start};
    out.brightness_padding[0] = config.brightness;
    return out;
}

void record_clouds_into_world_target(Dx12GeState &s, Dx12FramebufferTarget &target,
                                     const CloudShaderConstants &clouds) noexcept {
    if (!s.cloud_history[0].image || !s.cloud_history[1].image ||
        !s.cloud_march.image || !s.cloud_target_pipeline ||
        !s.cloud_resolve_pipeline || !s.cloud_composite_pipeline)
        return;
    CloudShaderConstants draw_clouds = clouds;
    const std::uint32_t settings = std::bit_cast<std::uint32_t>(draw_clouds.camera_settings[3]);
    if ((settings & 0x10000u) == 0u) return;

    const std::uint32_t previous_index = s.cloud_history_index & 1u;
    const std::uint32_t current_index = 1u - previous_index;
    CloudRenderTarget &previous = s.cloud_history[previous_index];
    CloudRenderTarget &current = s.cloud_history[current_index];
    const auto &config = vcs_configuration().volumetric_clouds;

    float camera_delta_squared = 0.0f;
    if (s.cloud_history_valid) {
        for (std::size_t axis = 0u; axis < 3u; ++axis) {
            const float delta = draw_clouds.camera_settings[axis] - s.cloud_previous_camera[axis];
            camera_delta_squared += delta * delta;
        }
    }
    // VCS' third-person camera translates while orbiting the player. Reproject
    // ordinary translation against the physical cloud slabs in the shader and
    // reset only for an actual cut/teleport (50 world units in one frame).
    const bool camera_cut = s.cloud_history_valid && camera_delta_squared > 2500.0f;
    const bool full_current_frame = !s.cloud_history_valid || camera_cut;
    for (std::size_t axis = 0u; axis < 3u; ++axis)
        draw_clouds.brightness_padding[1u + axis] = s.cloud_history_valid
            ? s.cloud_previous_camera[axis] : draw_clouds.camera_settings[axis];
    constexpr std::array<std::array<float, 2>, 4> kBayerSlots{{
        {{0.0f, 0.0f}}, {{1.0f, 1.0f}}, {{1.0f, 0.0f}}, {{0.0f, 1.0f}}}};
    const auto &subpixel = kBayerSlots[s.cloud_temporal_frame & 3u];

    CloudTemporalConstants temporal{};
    const auto copy_previous_basis = [&](std::array<float, 4> &destination,
                                         std::size_t offset) {
        for (std::size_t axis = 0u; axis < 3u; ++axis)
            destination[axis] = s.cloud_history_valid
                ? s.cloud_previous_ray_basis[offset + axis]
                : (offset == 0u ? draw_clouds.ray_right_time[axis]
                   : offset == 3u ? draw_clouds.ray_up_seed[axis]
                                  : draw_clouds.ray_forward_opacity[axis]);
    };
    copy_previous_basis(temporal.previous_right_history, 0u);
    copy_previous_basis(temporal.previous_up_blend, 3u);
    copy_previous_basis(temporal.previous_forward_spatial, 6u);
    temporal.previous_right_history[3] =
        s.cloud_history_valid && !camera_cut ? 1.0f : 0.0f;
    temporal.previous_up_blend[3] = std::clamp(config.temporal_blend, 0.0f, 0.95f);
    temporal.previous_forward_spatial[3] =
        std::clamp(config.temporal_denoise * 0.012f, 0.0f, 0.25f);
    temporal.texel_subpixel = {
        1.0f / static_cast<float>(current.width),
        1.0f / static_cast<float>(current.height), subpixel[0], subpixel[1]};
    temporal.control = {
        full_current_frame ? 1.0f : 0.0f,
        config.temporal_clamp <= 0.0f ? 1000.0f
                                      : std::clamp(config.temporal_clamp * 2.0f,
                                                   0.5f, 16.0f),
        0.0f, 0.0f};

    ID3D12DescriptorHeap *heaps[]{s.srv_heap.Get(), s.sampler_heap.Get()};
    s.list->SetDescriptorHeaps(2u, heaps);
    s.list->SetGraphicsRootSignature(s.cloud_root_signature.Get());
    s.list->SetGraphicsRoot32BitConstants(0u, 40u, &draw_clouds, 0u);
    s.list->SetGraphicsRoot32BitConstants(3u, 20u, &temporal, 0u);
    s.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    constexpr float clear_cloud[4]{0.0f, 0.0f, 0.0f, 1.0f};
    const auto bind_cloud_target = [&](CloudRenderTarget &destination,
                                       bool clear) {
        transition(s.list.Get(), destination.image.Get(), destination.state,
                   D3D12_RESOURCE_STATE_RENDER_TARGET);
        destination.state = D3D12_RESOURCE_STATE_RENDER_TARGET;
        const D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_cpu(s, destination.rtv_index);
        s.list->OMSetRenderTargets(1u, &rtv, FALSE, nullptr);
        if (clear) s.list->ClearRenderTargetView(rtv, clear_cloud, 0u, nullptr);
        const D3D12_VIEWPORT viewport{
            0.0f, 0.0f, static_cast<float>(destination.width),
            static_cast<float>(destination.height), 0.0f, 1.0f};
        const D3D12_RECT scissor{0, 0, static_cast<LONG>(destination.width),
                                 static_cast<LONG>(destination.height)};
        s.list->RSSetViewports(1u, &viewport);
        s.list->RSSetScissorRects(1u, &scissor);
    };
    const auto make_shader_readable = [&](CloudRenderTarget &source) {
        transition(s.list.Get(), source.image.Get(), source.state,
                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        source.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    };

    if (full_current_frame) {
        bind_cloud_target(current, true);
        s.list->SetPipelineState(s.cloud_target_pipeline.Get());
        s.list->DrawInstanced(3u, 1u, 0u, 0u);
        make_shader_readable(current);
    } else {
        temporal.control[0] = 0.0f;
        s.list->SetGraphicsRoot32BitConstants(3u, 20u, &temporal, 0u);
        bind_cloud_target(s.cloud_march, true);
        s.list->SetPipelineState(s.cloud_target_pipeline.Get());
        s.list->DrawInstanced(3u, 1u, 0u, 0u);
        make_shader_readable(s.cloud_march);

        bind_cloud_target(current, true);
        s.list->SetPipelineState(s.cloud_resolve_pipeline.Get());
        s.list->SetGraphicsRootDescriptorTable(
            1u, srv_gpu(s, s.cloud_resolve_srv_base[previous_index]));
        s.list->SetGraphicsRootDescriptorTable(
            2u, sampler_gpu(s, cloud_linear_sampler(s)));
        s.list->DrawInstanced(3u, 1u, 0u, 0u);
        make_shader_readable(current);
    }

    static std::uint32_t temporal_trace_count = 0u;
    if (temporal_trace_count < 8u) {
        runtime_log_line("CLOUD_TEMPORAL frame=" + std::to_string(s.frame_epoch) +
                         " mode=" + (full_current_frame ? std::string("full")
                                                        : std::string("sparse")) +
                         " delta2=" + std::to_string(camera_delta_squared) +
                         " history=" + std::to_string(previous_index) + "->" +
                         std::to_string(current_index) + " bayer=" +
                         std::to_string(static_cast<unsigned>(subpixel[0])) + "," +
                         std::to_string(static_cast<unsigned>(subpixel[1])));
        ++temporal_trace_count;
    }

    s.cloud_history_index = current_index;
    ++s.cloud_temporal_frame;
    for (std::size_t axis = 0u; axis < 3u; ++axis) {
        s.cloud_previous_camera[axis] = draw_clouds.camera_settings[axis];
        s.cloud_previous_ray_basis[axis] = draw_clouds.ray_right_time[axis];
        s.cloud_previous_ray_basis[3u + axis] = draw_clouds.ray_up_seed[axis];
        s.cloud_previous_ray_basis[6u + axis] = draw_clouds.ray_forward_opacity[axis];
    }
    s.cloud_history_valid = true;

    prepare_target_for_render(s, target);
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_cpu(s, target.rtv_index);
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsv_cpu(s, target.dsv_index);
    s.list->OMSetRenderTargets(1u, &rtv, FALSE, &dsv);
    const D3D12_VIEWPORT viewport{
        0.0f, 0.0f, static_cast<float>(s.target_width),
        static_cast<float>(s.target_height), 0.0f, 1.0f};
    const D3D12_RECT scissor{0, 0, static_cast<LONG>(s.target_width),
                             static_cast<LONG>(s.target_height)};
    s.list->RSSetViewports(1u, &viewport);
    s.list->RSSetScissorRects(1u, &scissor);
    s.list->SetPipelineState(s.cloud_composite_pipeline.Get());
    s.list->SetGraphicsRootSignature(s.cloud_root_signature.Get());
    s.list->SetGraphicsRoot32BitConstants(0u, 40u, &draw_clouds, 0u);
    temporal.control[0] = 0.0f;
    s.list->SetGraphicsRoot32BitConstants(3u, 20u, &temporal, 0u);
    s.list->SetGraphicsRootDescriptorTable(1u, srv_gpu(s, current.srv_index));
    s.list->SetGraphicsRootDescriptorTable(
        2u, sampler_gpu(s, cloud_linear_sampler(s)));
    s.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    s.list->DrawInstanced(3u, 1u, 0u, 0u);
}

// Mod HUD lists (mod_render_dx12.inl), drawn over the presented picture.
void mod_record_hud(Dx12GeState &s, const PresentationRectangle &rect) noexcept;

bool record_direct_present(Dx12GeState &s, Dx12FramebufferTarget &source,
                           std::string &error) noexcept {
    if (!ensure_swapchain(s, error)) return false;
    const UINT index = s.swapchain->GetCurrentBackBufferIndex();
    ID3D12Resource *backbuffer = s.backbuffers[index].Get();
    resolve_target_for_sampling(s, source, false);
    transition(s.list.Get(), backbuffer, D3D12_RESOURCE_STATE_PRESENT,
               D3D12_RESOURCE_STATE_RENDER_TARGET);
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = swap_rtv(s, index);
    s.list->OMSetRenderTargets(1u, &rtv, FALSE, nullptr);
    constexpr float black[4]{0.0f, 0.0f, 0.0f, 1.0f};
    s.list->ClearRenderTargetView(rtv, black, 0u, nullptr);
    const PresentationRectangle rect = calculate_presentation_rectangle(
        s.swap_width, s.swap_height, s.target_width, s.target_height,
        vcs_configuration().display.aspect_mode, vcs_configuration().display.integer_scale);
    D3D12_VIEWPORT viewport{static_cast<float>(rect.x), static_cast<float>(rect.y),
                            static_cast<float>(std::max(1, rect.width)),
                            static_cast<float>(std::max(1, rect.height)), 0.0f, 1.0f};
    D3D12_RECT scissor{rect.x, rect.y, rect.x + std::max(1, rect.width),
                       rect.y + std::max(1, rect.height)};
    s.list->RSSetViewports(1u, &viewport);
    s.list->RSSetScissorRects(1u, &scissor);
    s.list->SetPipelineState(s.present_pipeline.Get());
    s.list->SetGraphicsRootSignature(s.root_signature.Get());
    ID3D12DescriptorHeap *heaps[]{s.srv_heap.Get(), s.sampler_heap.Get()};
    s.list->SetDescriptorHeaps(2u, heaps);
    s.list->SetGraphicsRootDescriptorTable(0u, srv_gpu(s, source.srv_index));
    s.list->SetGraphicsRootDescriptorTable(1u, sampler_gpu(s, present_sampler(s)));
    // Clouds are rendered into the selected 3D world target before VCS samples
    // it for composition. Applying them here would mix world-camera rays with
    // final-display pixels and make the layer follow the screen.
    struct LegacyCloudPresentConstants { std::array<std::uint32_t, 16> zero{}; } clouds{};
    std::array<std::uint32_t, 21> present_constants{};
    std::memcpy(present_constants.data() + 5u, &clouds, sizeof(clouds));
    s.list->SetGraphicsRoot32BitConstants(
        3u, static_cast<UINT>(present_constants.size()), present_constants.data(), 0u);
    s.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    s.list->DrawInstanced(3u, 1u, 0u, 0u);
    mod_record_hud(s, rect);
    transition(s.list.Get(), backbuffer, D3D12_RESOURCE_STATE_RENDER_TARGET,
               D3D12_RESOURCE_STATE_PRESENT);
    // Keep persistent framebuffer targets shader-readable between display
    // intervals. The next render pass transitions only the target it writes.
    return true;
}

Dx12Texture *find_cached_texture(Dx12GeState &s, std::uint64_t key) noexcept {
    if (s.last_texture_lookup != nullptr && s.last_texture_lookup_key == key)
        return s.last_texture_lookup;
    const auto found = s.textures.find(key);
    if (found == s.textures.end()) {
        s.last_texture_lookup = nullptr;
        s.last_texture_lookup_key = key;
        return nullptr;
    }
    s.last_texture_lookup_key = key;
    s.last_texture_lookup = &found->second;
    return s.last_texture_lookup;
}

void clear_texture_lookup_cache(Dx12GeState &s) noexcept {
    s.last_texture_lookup = nullptr;
    s.last_texture_lookup_key = 0u;
}

D3D12_RESOURCE_DESC texture_image_desc(std::uint32_t base_width, std::uint32_t base_height,
                                       std::uint32_t mip_levels) noexcept {
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = base_width;
    desc.Height = base_height;
    desc.DepthOrArraySize = 1u;
    desc.MipLevels = static_cast<UINT16>(mip_levels);
    desc.Format = kColorFormat;
    desc.SampleDesc.Count = 1u;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    return desc;
}

bool create_placed_texture(Dx12GeState &s, D3D12_RESOURCE_DESC desc,
                           Dx12TextureImage &image, bool speculative, bool copies = false) noexcept {
    desc.Alignment = D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT;
    auto info = s.device->GetResourceAllocationInfo(0u, 1u, &desc);
    if (info.Alignment != D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT) {
        desc.Alignment = 0u;
        info = s.device->GetResourceAllocationInfo(0u, 1u, &desc);
    }
    std::uint32_t heap = 0u;
    UINT64 offset = 0u;
    if (info.SizeInBytes == ~UINT64{0} || (speculative && info.SizeInBytes > 65536u) ||
        !allocate_texture_block(s, info.SizeInBytes, info.Alignment, heap, offset, speculative, copies))
        return false;
    if (FAILED(s.device->CreatePlacedResource(s.texture_heaps[heap].heap.Get(), offset, &desc,
                                              D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                              IID_PPV_ARGS(&image.image)))) {
        free_texture_block(s, heap, offset, info.SizeInBytes);
        return false;
    }
    image.block_heap = heap;
    image.block_offset = offset;
    image.block_size = info.SizeInBytes;
    return true;
}

// All requests come from texture_image_desc, so only these three fields vary.
bool take_reserved_texture(Dx12GeState &s, const D3D12_RESOURCE_DESC &desc,
                           Dx12TextureImage &image) noexcept {
    if (desc.MipLevels != 1 || desc.Width != desc.Height ||
        (desc.Width != 64 && desc.Width != 128)) return false;
    auto &bucket = desc.Width == 64 ? s.reserve.side64 : s.reserve.side128;
    if (bucket.empty()) return false;
    image = std::move(bucket.back());
    bucket.pop_back();
    ++s.reserve.hits;
    return true;
}

int texture_reserve_mode() noexcept {
    static const int mode = [] {
        const char *v = std::getenv("PSPRECOMP_DX12_TEXTURE_RESERVE"); // 0 off, 1 on, 2 trace
        return v && *v == '0' ? 0 : v && *v == '2' ? 2 : 1;
    }();
    return mode;
}

// At most 72 unused images, each at most 64 KiB. Fill in a 2:1 ratio
// and stop on memory pressure or allocation failure.
unsigned prepare_spare_texture(Dx12GeState &s) noexcept {
    auto &r = s.reserve;
    if (r.stopped || !texture_heaps_enabled() || !texture_reserve_mode() ||
        (r.side64.size() >= 48 && r.side128.size() >= 24)) return 0;
    const unsigned side = r.side64.size() <= 2 * r.side128.size() ? 64 : 128;
    auto &bucket = side == 64 ? r.side64 : r.side128;
    bucket.emplace_back();
    if (!create_placed_texture(s, texture_image_desc(side, side, 1), bucket.back(), true)) {
        bucket.pop_back();
        r.stopped = true;
        return 0;
    }
    return side;
}

// PSPRECOMP_DX12_TEXTURE_DUMP=<existing folder>: every picture the game loads, as raw RGBA8
// (all its levels), once each; the name says size, format, levels, filter, edges and 2D or 3D.
void dump_texture(const GeGpuDrawDescriptor &draw, std::uint32_t width, std::uint32_t height, std::uint32_t levels,
                  std::uint64_t checksum, const std::vector<std::byte> &pixels) {
    static const char *folder = std::getenv("PSPRECOMP_DX12_TEXTURE_DUMP");
    if (folder == nullptr || *folder == '\0') return;
    static std::set<std::uint64_t> seen;
    if (!seen.insert(checksum ^ (draw.through ? 1u : 0u)).second) return;
    char name[160];
    std::snprintf(name, sizeof name, "/%s_%016llx_%ux%u_f%u_m%u_%c%c%c_%c%c.rgba", draw.through ? "2d" : "3d",
                  static_cast<unsigned long long>(checksum), width, height, draw.texture_format, levels,
                  draw.texture_min_linear ? 'l' : 'n', draw.texture_mag_linear ? 'l' : 'n',
                  !draw.texture_mipmap_enabled ? '0' : draw.texture_mipmap_linear ? 'l' : 'n',
                  draw.texture_clamp_u ? 'c' : 'w', draw.texture_clamp_v ? 'c' : 'w');
    if (std::FILE *file = std::fopen((std::string(folder) + name).c_str(), "wb")) {
        std::fwrite(pixels.data(), 1u, pixels.size(), file);
        std::fclose(file);
    }
}

bool prepare_texture_upload(Dx12GeState &s, const GeGpuDrawDescriptor &draw,
                            std::uint32_t base_width, std::uint32_t base_height,
                            std::uint32_t mip_levels, std::vector<std::byte> packed) noexcept {
    if (!s.enabled || !draw.texture_enabled || base_width == 0u || base_height == 0u ||
        mip_levels == 0u || mip_levels > 8u) return false;
    std::size_t expected = 0u;
    std::uint32_t w = base_width, h = base_height;
    for (std::uint32_t level = 0u; level < mip_levels; ++level) {
        const std::uint64_t bytes = static_cast<std::uint64_t>(w) * h * 4ull;
        if (bytes > std::numeric_limits<std::size_t>::max() - expected) return false;
        expected += static_cast<std::size_t>(bytes);
        w = std::max(1u, w >> 1u);
        h = std::max(1u, h >> 1u);
    }
    if (packed.size() != expected) return false;
    const std::uint64_t key = texture_key(draw);
    const std::uint64_t checksum = fnv1a64(packed);
    dump_texture(draw, base_width, base_height, mip_levels, checksum, packed);
    if (auto found = s.textures.find(key); found != s.textures.end()) {
        found->second.signature_epoch = s.texture_flush_epoch;
        if (found->second.checksum == checksum) {
            found->second.descriptor = draw;
            ++s.report.texture_cache_hits;
            return true;
        }
        // Do not overwrite a descriptor/resource that an in-flight frame can still reference.
        // Keep one ComPtr in *every* frame slot. Each slot drops its reference only
        // after its own fence completes, so replacing a palette/streamed texture can
        // never free the old D3D12 resource while either of the two submitted frames
        // is still sampling it.
        drop_sharp_texture(s, found->second);
        for (Dx12FrameResources &retire : s.frames)
            retire.transient_resources.push_back(found->second.image);
        retire_texture_srv(s, found->second.srv_index);
        retire_texture_block(s, found->second);
        s.texture_cache_bytes -= std::min<std::uint64_t>(s.texture_cache_bytes, found->second.rgba8.size());
        clear_texture_lookup_cache(s);
        s.textures.erase(found);
    }
    const std::uint32_t entry_limit = vcs_configuration().rendering.texture_cache_entries;
    const std::uint64_t byte_limit = static_cast<std::uint64_t>(vcs_configuration().rendering.texture_cache_mb) * 1024ull * 1024ull;
    while (s.textures.size() >= entry_limit || s.texture_cache_bytes + packed.size() > byte_limit) {
        auto victim = s.textures.end();
        for (auto it = s.textures.begin(); it != s.textures.end(); ++it) {
            if (it->second.last_used_epoch == s.frame_epoch) continue;
            if (victim == s.textures.end() ||
                it->second.last_used_epoch < victim->second.last_used_epoch)
                victim = it;
        }
        if (victim == s.textures.end()) {
            ++s.report.rejected_texture_decodes;
            return false;
        }
        drop_sharp_texture(s, victim->second);
        for (Dx12FrameResources &retire : s.frames)
            retire.transient_resources.push_back(victim->second.image);
        retire_texture_srv(s, victim->second.srv_index);
        retire_texture_block(s, victim->second);
        s.texture_cache_bytes -= std::min<std::uint64_t>(
            s.texture_cache_bytes, victim->second.rgba8.size());
        clear_texture_lookup_cache(s);
        s.textures.erase(victim);
        ++s.report.evicted_textures;
    }

    const auto desc = texture_image_desc(base_width, base_height, mip_levels);
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    Dx12Texture texture{};
    texture.descriptor = draw;
    texture.width = base_width;
    texture.height = base_height;
    texture.mip_levels = mip_levels;
    texture.checksum = checksum;
    texture.signature_epoch = s.texture_flush_epoch;
    texture.last_used_epoch = s.frame_epoch;
    texture.rgba8 = std::move(packed);
    HRESULT hr = E_FAIL;
    if (texture_heaps_enabled() &&
        (take_reserved_texture(s, desc, texture) || create_placed_texture(s, desc, texture, false)))
        hr = S_OK;
    if (FAILED(hr))
        hr = s.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                               D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                               IID_PPV_ARGS(&texture.image));
    if (FAILED(hr)) { runtime_log_error("dx12 texture create", hr_text(hr, "CreateCommittedResource(texture)")); return false; }

    // Stage 45.2 defers the CPU copy until the frame slot is fence-safe.
    // `rgba8` already owns the decoded mip chain, so allocating/mapping a D3D12
    // upload resource here is pure churn. record_pending_texture_uploads() copies
    // it into the persistent mapped arena of the frame being submitted.
    texture.srv_index = allocate_texture_srv(s);
    if (texture.srv_index == 0u) {
        ++s.report.rejected_texture_decodes;
        texture.image.Reset();
        free_texture_block(s, texture.block_heap, texture.block_offset, texture.block_size);
        runtime_log_error("dx12 texture", "SRV descriptor heap exhausted");
        return false;
    }
    texture.sampler_index = ensure_sampler(s, draw);
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Format = kColorFormat;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Texture2D.MipLevels = mip_levels;
    s.device->CreateShaderResourceView(texture.image.Get(), &srv, srv_cpu(s, texture.srv_index));
    s.last_texture_rgba.assign(texture.rgba8.begin(), texture.rgba8.begin() + static_cast<std::size_t>(base_width) * base_height * 4u);
    const std::uint32_t srv_index = texture.srv_index;
    s.texture_cache_bytes += texture.rgba8.size();
    s.pending_texture_keys.push_back(key);
    s.textures.emplace(key, std::move(texture));
    ++s.report.decoded_texture_uploads;
    s.report.decoded_texture_bytes += expected;
    s.report.texture_images_created = s.textures.size();
    s.report.texture_image_uploads = s.report.decoded_texture_uploads;
    s.report.texture_image_upload_bytes += expected;
    s.report.last_texture_key = key;
    s.report.last_texture_checksum = checksum;
    s.report.last_texture_width = base_width;
    s.report.last_texture_height = base_height;
    s.report.last_texture_format = draw.texture_format;
    if (draw.texture_format == 4u) ++s.report.decoded_t4_textures;
    if (draw.texture_format == 5u) ++s.report.decoded_t8_textures;
    if (draw.texture_format <= 2u) ++s.report.decoded_direct16_textures;
    if (draw.texture_format == 3u) ++s.report.decoded_direct32_textures;
    if (draw.texture_format == 6u) ++s.report.decoded_indexed16_textures;
    if (draw.texture_format == 7u) ++s.report.decoded_indexed32_textures;
    if (draw.texture_format == 8u) ++s.report.decoded_dxt1_textures;
    if (draw.texture_format == 9u) ++s.report.decoded_dxt3_textures;
    if (draw.texture_format == 10u) ++s.report.decoded_dxt5_textures;
    if (draw.texture_format >= 8u && draw.texture_format <= 10u)
        s.report.compressed_texture_formats_active = true;
    s.report.uploaded_mip_levels += mip_levels;
    s.report.texture_descriptor_layout_created = true;
    s.report.texture_descriptor_pool_created = true;
    s.report.texture_descriptor_sets_allocated = s.textures.size();
    (void)srv_index;
    return true;
}

void record_pending_texture_uploads(Dx12GeState &s, Dx12FrameResources &frame) noexcept {
    constexpr UINT64 kPlacementAlignment = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT;
    const auto align_up = [](UINT64 value, UINT64 alignment) noexcept {
        return (value + alignment - 1u) & ~(alignment - 1u);
    };

    for (const std::uint64_t key : s.pending_texture_keys) {
        auto found = s.textures.find(key);
        if (found == s.textures.end()) continue;
        Dx12Texture &texture = found->second;
        if (!texture.image || texture.rgba8.empty()) continue;

        const D3D12_RESOURCE_DESC desc = texture.image->GetDesc();
        std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT, 8> footprints{};
        std::array<UINT, 8> rows{};
        std::array<UINT64, 8> row_sizes{};
        UINT64 upload_bytes = 0u;
        s.device->GetCopyableFootprints(&desc, 0u, texture.mip_levels, 0u,
                                         footprints.data(), rows.data(), row_sizes.data(),
                                         &upload_bytes);

        const UINT64 arena_offset = align_up(
            static_cast<UINT64>(frame.texture_upload_cursor), kPlacementAlignment);
        const bool use_arena = s.texture_upload_ring_enabled &&
            frame.texture_upload_buffer && frame.mapped_texture_upload &&
            arena_offset <= kTextureUploadCapacity &&
            upload_bytes <= kTextureUploadCapacity - arena_offset;

        ID3D12Resource *upload_resource = nullptr;
        std::byte *mapped_base = nullptr;
        UINT64 footprint_base = 0u;
        ComPtr<ID3D12Resource> fallback_upload;

        if (use_arena) {
            footprint_base = arena_offset;
            s.device->GetCopyableFootprints(&desc, 0u, texture.mip_levels, footprint_base,
                                             footprints.data(), rows.data(), row_sizes.data(),
                                             nullptr);
            upload_resource = frame.texture_upload_buffer.Get();
            mapped_base = frame.mapped_texture_upload;
            frame.texture_upload_cursor = static_cast<std::size_t>(footprint_base + upload_bytes);
        } else {
            // Extremely large streaming bursts keep the old safe behavior rather
            // than dropping a texture. This path should be rare; the normal path
            // performs zero upload-resource allocations per texture.
            D3D12_RESOURCE_DESC upload{};
            upload.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            upload.Width = std::max<UINT64>(upload_bytes, 256u);
            upload.Height = 1u;
            upload.DepthOrArraySize = 1u;
            upload.MipLevels = 1u;
            upload.Format = DXGI_FORMAT_UNKNOWN;
            upload.SampleDesc.Count = 1u;
            upload.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            D3D12_HEAP_PROPERTIES up_heap{};
            up_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
            const HRESULT create_hr = s.device->CreateCommittedResource(
                &up_heap, D3D12_HEAP_FLAG_NONE, &upload,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                IID_PPV_ARGS(&fallback_upload));
            if (FAILED(create_hr)) {
                runtime_log_error("dx12 texture upload",
                    hr_text(create_hr, "CreateCommittedResource(texture upload fallback)"));
                continue;
            }
            void *mapped = nullptr;
            const D3D12_RANGE no_read{0u, 0u};
            const HRESULT map_hr = fallback_upload->Map(0u, &no_read, &mapped);
            if (FAILED(map_hr) || mapped == nullptr) {
                runtime_log_error("dx12 texture upload",
                    hr_text(map_hr, "Map(texture upload fallback)"));
                continue;
            }
            upload_resource = fallback_upload.Get();
            mapped_base = static_cast<std::byte *>(mapped);
        }

        std::size_t source_offset = 0u;
        std::uint32_t w = texture.width;
        std::uint32_t h = texture.height;
        for (std::uint32_t level = 0u; level < texture.mip_levels; ++level) {
            const std::size_t row_bytes = static_cast<std::size_t>(w) * 4u;
            for (std::uint32_t y = 0u; y < h; ++y) {
                std::memcpy(mapped_base + footprints[level].Offset +
                                static_cast<std::size_t>(y) * footprints[level].Footprint.RowPitch,
                            texture.rgba8.data() + source_offset +
                                static_cast<std::size_t>(y) * row_bytes,
                            row_bytes);
            }
            source_offset += row_bytes * h;
            w = std::max(1u, w >> 1u);
            h = std::max(1u, h >> 1u);
        }

        if (fallback_upload) {
            fallback_upload->Unmap(0u, nullptr);
            frame.transient_resources.push_back(fallback_upload);
        }

        if (texture.block_heap != 0xFFFFFFFFu) {
            D3D12_RESOURCE_BARRIER alias{};
            alias.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
            alias.Aliasing.pResourceBefore = nullptr;
            alias.Aliasing.pResourceAfter = texture.image.Get();
            s.list->ResourceBarrier(1u, &alias);
        }
        for (std::uint32_t level = 0u; level < texture.mip_levels; ++level) {
            D3D12_TEXTURE_COPY_LOCATION dst{};
            dst.pResource = texture.image.Get();
            dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dst.SubresourceIndex = level;
            D3D12_TEXTURE_COPY_LOCATION src{};
            src.pResource = upload_resource;
            src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            src.PlacedFootprint = footprints[level];
            s.list->CopyTextureRegion(&dst, 0u, 0u, 0u, &src, nullptr);
        }
        transition(s.list.Get(), texture.image.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        texture.pending_upload.Reset();
    }
    s.pending_texture_keys.clear();
}

GeGpuVertex screen_to_d3d(GeGpuVertex source) noexcept {
    float w = source.w;
    if (!std::isfinite(w) || std::fabs(w) < 1.0e-12f) w = 1.0f;
    source.x = (source.x * (2.0f / static_cast<float>(kReferenceWidth)) - 1.0f) * w;
    // D3D's viewport has +Y upward in NDC while the PSP/Vulkan path used -1 at
    // the top edge. Negate the Vulkan-space Y mapping here.
    source.y = (1.0f - source.y * (2.0f / static_cast<float>(kReferenceHeight))) * w;
    source.z = std::clamp(source.z / 65535.0f, 0.0f, 1.0f) * w;
    source.w = w;
    source.transform_control = 0u;
    return source;
}

float dot4(const std::array<float, 16> &m, std::size_t row,
           float x, float y, float z, float w) noexcept {
    return m[row] * x + m[4u + row] * y + m[8u + row] * z + m[12u + row] * w;
}

Dx12TransformConstants make_transform_constants(const Dx12Batch &batch,
                                                 std::uint32_t logical_width,
                                                 std::uint32_t logical_height) noexcept {
    Dx12TransformConstants constants{};
    logical_width = std::max<std::uint32_t>(1u, logical_width);
    logical_height = std::max<std::uint32_t>(1u, logical_height);
    if (!batch.hardware_transform) {
        // Mode 2 converts already viewport-transformed PSP screen coordinates
        // into D3D clip space using this framebuffer's *logical* extent.
        constants.uv = {2.0f / static_cast<float>(logical_width),
                        2.0f / static_cast<float>(logical_height),
                        1.0f / 65535.0f, 0.0f};
        constants.control = {2u, 0u, 0u, 0u};
        return constants;
    }
    const GeGpuHardwareTransform &hw = batch.transform;
    const auto row = [&](std::size_t r) {
        return std::array<float, 4>{
            hw.model_to_clip[r], hw.model_to_clip[4u + r],
            hw.model_to_clip[8u + r], hw.model_to_clip[12u + r]};
    };
    const auto add_scaled = [](const std::array<float, 4> &a, float sa,
                               const std::array<float, 4> &b, float sb) {
        return std::array<float, 4>{a[0] * sa + b[0] * sb,
                                    a[1] * sa + b[1] * sb,
                                    a[2] * sa + b[2] * sb,
                                    a[3] * sa + b[3] * sb};
    };
    const auto clip_x = row(0u);
    const auto clip_y = row(1u);
    const auto clip_z = row(2u);
    const auto clip_w = row(3u);
    const float x_a = hw.viewport_scale_x * (2.0f / static_cast<float>(logical_width));
    const float x_b = (hw.viewport_center_x - hw.viewport_offset_x) *
                      (2.0f / static_cast<float>(logical_width)) - 1.0f;
    const float y_a = hw.viewport_scale_y * (2.0f / static_cast<float>(logical_height));
    const float y_b = (hw.viewport_center_y - hw.viewport_offset_y) *
                      (2.0f / static_cast<float>(logical_height)) - 1.0f;
    constexpr float inv_depth = 1.0f / 65535.0f;
    const float z_a = hw.viewport_scale_z * inv_depth;
    const float z_b = hw.viewport_center_z * inv_depth;
    constants.row0 = add_scaled(clip_x, x_a, clip_w, x_b);
    constants.row1 = add_scaled(clip_y, -y_a, clip_w, -y_b);
    constants.row2 = add_scaled(clip_z, z_a, clip_w, z_b);
    constants.row3 = clip_w;
    constants.view_z = hw.model_to_view_z;
    constants.uv = {hw.uv_scale_u, hw.uv_scale_v, hw.uv_offset_u, hw.uv_offset_v};
    constants.fog = {hw.fog_end, hw.fog_slope, 0.0f, 0.0f};
    constants.control = {1u, hw.depth_clip_enabled ? 1u : 0u,
                         hw.vertex_color_affine ? 1u : 0u, 0u};
    constants.color_mul = hw.vertex_color_mul;
    constants.color_add = hw.vertex_color_add;
    return constants;
}

GeGpuVertex model_to_d3d(GeGpuVertex source, const GeGpuHardwareTransform &t) noexcept {
    const float x = source.x, y = source.y, z = source.z, w = source.w;
    const float cx = dot4(t.model_to_clip, 0u, x, y, z, w);
    const float cy = dot4(t.model_to_clip, 1u, x, y, z, w);
    float cz = dot4(t.model_to_clip, 2u, x, y, z, w);
    float cw = dot4(t.model_to_clip, 3u, x, y, z, w);
    if (!std::isfinite(cw) || std::fabs(cw) < 1.0e-12f) cw = 1.0f;
    const float x_a = t.viewport_scale_x * (2.0f / static_cast<float>(kReferenceWidth));
    const float x_b = (t.viewport_center_x - t.viewport_offset_x) *
                      (2.0f / static_cast<float>(kReferenceWidth)) - 1.0f;
    const float y_a = t.viewport_scale_y * (2.0f / static_cast<float>(kReferenceHeight));
    const float y_b = (t.viewport_center_y - t.viewport_offset_y) *
                      (2.0f / static_cast<float>(kReferenceHeight)) - 1.0f;
    constexpr float inv_depth = 1.0f / 65535.0f;
    const float z_a = t.viewport_scale_z * inv_depth;
    const float z_b = t.viewport_center_z * inv_depth;
    source.x = cx * x_a + cw * x_b;
    source.y = -(cy * y_a + cw * y_b);
    source.z = cz * z_a + cw * z_b;
    source.w = cw;
    if (!t.depth_clip_enabled)
        source.z = std::clamp(source.z, 0.0f, cw);
    const float view_z = t.model_to_view_z[0] * x + t.model_to_view_z[1] * y +
                         t.model_to_view_z[2] * z + t.model_to_view_z[3] * w;
    source.fog_factor = std::clamp((view_z + t.fog_end) * t.fog_slope, 0.0f, 1.0f);
    source.u = source.u * t.uv_scale_u + t.uv_offset_u;
    source.v = source.v * t.uv_scale_v + t.uv_offset_v;
    source.transform_control = 0u;
    return source;
}

bool interp_diag() noexcept {
    static const bool on = std::getenv("PSPRECOMP_INTERP_DIAG") != nullptr;
    return on;
}

// PSPRECOMP_INTERP_DIAG: where finish_color_frame spends its time, split into
// game frames and replays (interpolated/reprojected refreshes), every 2 s.
void finish_timing_sample(bool replay, std::chrono::steady_clock::time_point t0,
                          std::chrono::steady_clock::time_point t_wait,
                          std::chrono::steady_clock::time_point t_copy,
                          std::chrono::steady_clock::time_point t_record,
                          std::chrono::steady_clock::time_point t_present,
                          std::chrono::steady_clock::time_point t_end) noexcept {
    if (!interp_diag()) return;
    struct Acc { double wait = 0, copy = 0, record = 0, present = 0, rest = 0, max = 0; std::uint32_t n = 0; };
    static Acc acc[2];
    static auto last = std::chrono::steady_clock::now();
    const auto us = [](auto a, auto b) { return std::chrono::duration<double, std::micro>(b - a).count(); };
    Acc &a = acc[replay ? 1 : 0];
    a.wait += us(t0, t_wait); a.copy += us(t_wait, t_copy); a.record += us(t_copy, t_record);
    a.present += us(t_record, t_present); a.rest += us(t_present, t_end);
    a.max = std::max(a.max, us(t0, t_end)); ++a.n;
    if (us(last, t_end) < 2000000.0) return;
    last = t_end;
    for (int i = 0; i < 2; ++i) {
        Acc &x = acc[i];
        if (x.n == 0u) continue;
        std::cerr << "[finish-time] " << (i ? "replay" : "game") << " n=" << x.n
                  << " wait_us=" << static_cast<int>(x.wait / x.n) << " copy_us=" << static_cast<int>(x.copy / x.n)
                  << " record_us=" << static_cast<int>(x.record / x.n)
                  << " submit_present_us=" << static_cast<int>(x.present / x.n)
                  << " rest_us=" << static_cast<int>(x.rest / x.n) << " max_us=" << static_cast<int>(x.max) << "\n";
        x = Acc{};
    }
}

void clear_accumulation(Dx12GeState &s) noexcept {
    // A replay borrows a saved frame's buffers; reproject_displayed_frame
    // hands them back afterwards.
    if (s.replaying) return;
    s.vertices.clear();
    s.packed_0115_vertices.clear();
    s.skin_refs.clear();
    s.skin_data.clear();
    s.last_skin_record_bytes = 0u;
    s.skin_draws.clear();
    s.indices.clear();
    s.batches.clear();
    s.cloud_cameras.clear();
}

// The camera that drew most of the depth-tested 3D geometry (the player's
// view in a first-person frame) and the framebuffer it drew into. Coded Arms
// draws into the back buffer while the front buffer is displayed, so the
// target is usually not the displayed framebuffer at the time of drawing.
bool dominant_scene_view(const std::vector<Dx12Batch> &batches, std::array<float, 12> &view,
                         std::uint32_t &target) noexcept {
    struct Entry {
        std::array<float, 12> view;
        std::uint32_t target;
        std::uint64_t weight;
    };
    std::vector<Entry> weights;
    for (const Dx12Batch &batch : batches) {
        if (!batch.hardware_transform || batch.draw.through || batch.draw.clear_mode ||
            !batch.draw.depth_test_enabled)
            continue;
        const std::uint32_t fb = batch.draw.framebuffer_address & 0x001FFFF0u;
        const std::uint64_t weight = batch.indexed ? batch.index_count : batch.vertex_count;
        auto found = std::find_if(weights.begin(), weights.end(), [&](const Entry &entry) {
            return entry.target == fb && entry.view == batch.transform.view;
        });
        if (found != weights.end()) found->weight += weight;
        else if (weights.size() < 32u) weights.push_back({batch.transform.view, fb, weight});
    }
    if (weights.empty()) return false;
    const auto best = std::max_element(weights.begin(), weights.end(),
                                       [](const Entry &a, const Entry &b) { return a.weight < b.weight; });
    view = best->view;
    target = best->target;
    return true;
}

// Every real game frame gets a serial; frames with a recognisable scene camera
// are kept in the slot for their framebuffer (or the older slot).
void save_frame_for_reprojection(Dx12GeState &s) {
    const std::uint64_t serial = ++s.frame_serial;
    if (interp_diag())
        std::cerr << "[interp] drawn vblank=" << s.current_vblank << " serial=" << serial << " batches=" << s.batches.size() << '\n';
    std::array<float, 12> view{};
    std::uint32_t target = 0u;
    if (!dominant_scene_view(s.batches, view, target)) return;
    Dx12GeState::SavedFrame *slot = nullptr;
    for (auto &candidate : s.saved)
        if (candidate.valid && candidate.target == target) slot = &candidate;
    if (slot == nullptr)
        slot = s.saved[0].serial <= s.saved[1].serial ? &s.saved[0] : &s.saved[1];
    slot->valid = true;
    slot->serial = serial;
    slot->drawn_vblank = s.current_vblank;
    slot->target = target;
    slot->view = view;
    slot->vertices = s.vertices;
    slot->packed_0115_vertices = s.packed_0115_vertices;
    slot->skin_refs = s.skin_refs;
    slot->skin_data = s.skin_data;
    slot->indices = s.indices;
    slot->batches = s.batches;
}

Dx12GeState::SavedFrame *displayed_saved_frame(Dx12GeState &s) noexcept {
    Dx12GeState::SavedFrame *best = nullptr;
    for (auto &slot : s.saved)
        if (slot.valid && slot.target == (s.display_framebuffer & 0x001FFFF0u) && (!best || slot.serial > best->serial))
            best = &slot;
    return best;
}

// PSPRECOMP_PRESENT_LOG=1: when each picture went to the window, and which kind:
// drawn by the game this vblank, an older buffer flipped to, or a CPU one.
HRESULT show_picture(Dx12GeState &s, const char *kind) {
    static const bool log = [] { const char *e = std::getenv("PSPRECOMP_PRESENT_LOG"); return e != nullptr && *e == '1'; }();
    const HRESULT hr = s.swapchain->Present(0u, s.swapchain_tearing ? DXGI_PRESENT_ALLOW_TEARING : 0u);
    s.last_shown = std::chrono::steady_clock::now();
    if (log)
        std::fprintf(stderr, "[shown] vblank=%llu us=%lld kind=%s\n", static_cast<unsigned long long>(s.current_vblank),
                     static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()), kind);
    return hr;
}

// The game flipped to a framebuffer the GPU already finished drawing (it
// draws into the back buffer, then flips on a later vblank). Show it now
// instead of waiting for the next game frame's draws, which used to put every
// frame on screen one game frame (50 ms at 20 FPS) late.
bool present_display_only(Dx12GeState &s) noexcept {
    Dx12FramebufferTarget *target = find_framebuffer_target(s, s.display_framebuffer);
    if (target == nullptr || !target->color || !s.swapchain || !s.direct_present_ok) return false;
    std::string error;
    Dx12FrameResources &frame = s.frames[s.frame_cursor];
    if (!wait_for_fence(s, frame.fence_value, error)) return false;
    frame.transient_resources.clear();
    if (FAILED(frame.allocator->Reset()) || FAILED(s.list->Reset(frame.allocator.Get(), nullptr))) {
        runtime_log_error("dx12 flip present", "command list reset failed");
        return false;
    }
    if (!record_direct_present(s, *target, error)) {
        s.list->Close();
        if (!error.empty()) runtime_log_error("dx12 flip present", error);
        return false;
    }
    if (FAILED(s.list->Close())) return false;
    ID3D12CommandList *lists[]{s.list.Get()};
    s.queue->ExecuteCommandLists(1u, lists);
    const HRESULT hr = show_picture(s, "flip");
    frame.fence_value = s.next_fence++;
    s.queue->Signal(s.fence.Get(), frame.fence_value);
    s.frame_cursor = (s.frame_cursor + 1u) % kFrameCount;
    if (FAILED(hr)) {
        runtime_log_error("dx12 flip present", hr_text(hr, "IDXGISwapChain::Present"));
        s.direct_present_ok = false;
        s.presented_framebuffer = 0u;
        return false;
    }
    s.presented_framebuffer = s.display_framebuffer;
    s.missed_display_intervals = 0u;
    ++s.report.flip_presents;
    return true;
}

std::array<float, 16> mat4_multiply(const std::array<float, 16> &a, const std::array<float, 16> &b) noexcept {
    std::array<float, 16> result{};
    for (std::size_t column = 0; column < 4u; ++column)
        for (std::size_t row = 0; row < 4u; ++row) {
            float sum = 0.0f;
            for (std::size_t k = 0; k < 4u; ++k) sum += a[k * 4u + row] * b[column * 4u + k];
            result[column * 4u + row] = sum;
        }
    return result;
}

bool create_backend(Dx12GeState &s, std::string &error) noexcept {
    const InternalResolutionDimensions dims = resolve_internal_resolution(vcs_configuration().rendering);
    s.target_width = std::max<std::uint32_t>(1u, dims.width);
    s.target_height = std::max<std::uint32_t>(1u, dims.height);
    const char *readback = std::getenv("PSPRECOMP_DX12_GE_READBACK");
    s.readback_enabled = readback != nullptr && *readback != '\0' && *readback != '0';
    if (const char *ring = std::getenv("PSPRECOMP_DX12_TEXTURE_UPLOAD_RING");
        ring != nullptr && *ring != '\0') {
        s.texture_upload_ring_enabled = *ring != '0' &&
            std::strcmp(ring, "false") != 0 && std::strcmp(ring, "FALSE") != 0 &&
            std::strcmp(ring, "off") != 0 && std::strcmp(ring, "OFF") != 0;
    } else {
        s.texture_upload_ring_enabled = true;
    }
    HRESULT hr = CreateDXGIFactory2(0u, IID_PPV_ARGS(&s.factory));
    if (FAILED(hr)) { error = hr_text(hr, "CreateDXGIFactory2(DX12 GE)"); return false; }
    if (!select_adapter(s, error)) return false;
    hr = D3D12CreateDevice(s.adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&s.device));
    if (FAILED(hr)) { error = hr_text(hr, "D3D12CreateDevice(DX12 GE)"); return false; }
    select_depth_and_msaa(s);
    if (texture_heaps_enabled()) (void)add_texture_heap(s, kTextureHeapBytes);
    D3D12_COMMAND_QUEUE_DESC queue_desc{};
    queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    hr = s.device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&s.queue));
    if (FAILED(hr)) { error = hr_text(hr, "CreateCommandQueue(DX12 GE)"); return false; }

    D3D12_HEAP_PROPERTIES upload_heap{};
    upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC upload{};
    upload.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    upload.Width = kGeometryUploadCapacity;
    upload.Height = 1u;
    upload.DepthOrArraySize = 1u;
    upload.MipLevels = 1u;
    upload.Format = DXGI_FORMAT_UNKNOWN;
    upload.SampleDesc.Count = 1u;
    upload.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    for (Dx12FrameResources &frame : s.frames) {
        hr = s.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&frame.allocator));
        if (FAILED(hr)) { error = hr_text(hr, "CreateCommandAllocator(DX12 GE frame)"); return false; }
        hr = s.device->CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &upload,
                                                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                IID_PPV_ARGS(&frame.upload_buffer));
        if (FAILED(hr)) { error = hr_text(hr, "CreateCommittedResource(DX12 GE geometry upload)"); return false; }
        void *mapped = nullptr;
        const D3D12_RANGE no_read{0u, 0u};
        hr = frame.upload_buffer->Map(0u, &no_read, &mapped);
        if (FAILED(hr) || mapped == nullptr) { error = hr_text(hr, "Map(DX12 GE geometry upload)"); return false; }
        frame.mapped_upload = static_cast<std::byte *>(mapped);

        if (s.texture_upload_ring_enabled) {
            D3D12_RESOURCE_DESC texture_upload = upload;
            texture_upload.Width = kTextureUploadCapacity;
            hr = s.device->CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &texture_upload,
                                                    D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                    IID_PPV_ARGS(&frame.texture_upload_buffer));
            if (FAILED(hr)) { error = hr_text(hr, "CreateCommittedResource(DX12 texture upload arena)"); return false; }
            mapped = nullptr;
            hr = frame.texture_upload_buffer->Map(0u, &no_read, &mapped);
            if (FAILED(hr) || mapped == nullptr) { error = hr_text(hr, "Map(DX12 texture upload arena)"); return false; }
            frame.mapped_texture_upload = static_cast<std::byte *>(mapped);
        }
        frame.texture_upload_cursor = 0u;
        frame.transient_resources.reserve(128u);
    }
    hr = s.device->CreateCommandList(0u, D3D12_COMMAND_LIST_TYPE_DIRECT, s.frames[0].allocator.Get(), nullptr,
                                     IID_PPV_ARGS(&s.list));
    if (FAILED(hr)) { error = hr_text(hr, "CreateCommandList(DX12 GE)"); return false; }
    s.list->Close();

    hr = s.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&s.texture_allocator));
    if (FAILED(hr)) { error = hr_text(hr, "CreateCommandAllocator(DX12 GE texture)"); return false; }
    hr = s.device->CreateCommandList(0u, D3D12_COMMAND_LIST_TYPE_DIRECT, s.texture_allocator.Get(), nullptr,
                                     IID_PPV_ARGS(&s.texture_list));
    if (FAILED(hr)) { error = hr_text(hr, "CreateCommandList(DX12 GE texture)"); return false; }
    s.texture_list->Close();

    hr = s.device->CreateFence(0u, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&s.fence));
    if (FAILED(hr)) { error = hr_text(hr, "CreateFence(DX12 GE)"); return false; }
    s.fence_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (s.fence_event == nullptr) { error = "CreateEventW failed for DX12 GE fence"; return false; }
    {
        const auto compile_start = std::chrono::steady_clock::now();
        if (!compile_shaders(s, error)) {
            // Loud: without its shaders the DX12 GE stays off and every frame
            // takes the slow path, which otherwise looks like a hang.
            std::fprintf(stderr, "[dx12 ge] shader compile failed: %s\n", error.c_str());
            return false;
        }
        std::fprintf(stderr, "[dx12 ge] shaders ready in %.0f ms (%u from shader_cache, %u compiled)\n",
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - compile_start).count(),
                     g_shader_cache_hits.load(), g_shader_cache_misses.load());
    }
    if (!create_root_signature(s, error)) return false;
    if (!create_cloud_root_signature(s, error)) return false;
    if (!create_targets(s, error)) return false;
    if (!create_present_pipeline(s, error)) return false;
    if (!create_cloud_target_pipeline(s, error)) return false;
    if (!create_cloud_resolve_pipeline(s, error)) return false;
    if (!create_cloud_composite_pipeline(s, error)) return false;
    if (sharp_textures_wanted()) (void)ensure_sharp_textures(s);   // now, not in play
    s.vertices.reserve(262144u);
    s.packed_0115_vertices.reserve(2621440u);
    s.skin_refs.reserve(524288u);
    s.skin_data.reserve(4u << 20u);
    const char *reuse = std::getenv("PSPRECOMP_DX12_SKIN_REUSE"); // 0 stores one record per skin draw
    s.reuse_skin_records = !reuse || *reuse != '0';
    s.indices.reserve(524288u);
    s.batches.reserve(4096u);
    // Stage 45.2: reserve hot node maps up front. City streaming otherwise can
    // grow buckets while the GE thread is preparing a frame. References to
    // unordered_map nodes remain valid across rehash, but avoiding rehash also
    // reduces allocator/driver-thread noise.
    s.textures.reserve(std::max<std::uint32_t>(256u,
        vcs_configuration().rendering.texture_cache_entries));
    s.frame_targets.reserve(64u);
    s.pipelines.reserve(512u);
    s.sampler_cache.reserve(64u);
    s.pending_texture_keys.reserve(256u);
    s.free_texture_srvs.reserve(1024u);
    s.retired_texture_srvs.reserve(256u);
    return true;
}

void destroy_backend(Dx12GeState &s) noexcept {
    std::string ignored;
    if (s.queue && s.fence) (void)wait_for_gpu(s, ignored);
    for (Dx12FrameResources &frame : s.frames) {
        if (frame.upload_buffer && frame.mapped_upload != nullptr)
            frame.upload_buffer->Unmap(0u, nullptr);
        if (frame.texture_upload_buffer && frame.mapped_texture_upload != nullptr)
            frame.texture_upload_buffer->Unmap(0u, nullptr);
        frame.mapped_upload = nullptr;
        frame.mapped_texture_upload = nullptr;
        frame.transient_resources.clear();
        frame.texture_upload_buffer.Reset();
        frame.upload_buffer.Reset();
        frame.texture_upload_cursor = 0u;
        frame.allocator.Reset();
        frame.fence_value = 0u;
    }
    release_swapchain_buffers(s);
    s.swapchain.Reset();
    s.swap_rtv_heap.Reset();
    s.present_pipeline.Reset();
    s.cloud_target_pipeline.Reset();
    s.cloud_resolve_pipeline.Reset();
    s.cloud_composite_pipeline.Reset();
    s.cloud_target_pixel_shader.Reset();
    s.cloud_resolve_pixel_shader.Reset();
    s.cloud_composite_pixel_shader.Reset();
    s.cloud_history = {};
    s.cloud_march = {};
    s.cloud_resolve_srv_base = {};
    s.cloud_history_index = 0u;
    s.cloud_temporal_frame = 0u;
    s.cloud_previous_camera = {};
    s.cloud_previous_ray_basis = {};
    s.cloud_history_valid = false;
    s.present_pixel_shader.Reset();
    s.present_vertex_shader.Reset();
    s.look_pipeline.Reset();
    s.glow_take_pipeline.Reset();
    s.glow_blur_pipeline.Reset();
    s.glow = {};
    s.look_root_signature.Reset();
    s.look_failed = false;
    s.shade_pipelines = {};
    s.shade = {};
    s.shade_numbers.Reset();
    s.shade_numbers_at = nullptr;
    s.shade_root_signature.Reset();
    s.ground_pipelines = {};
    s.ground_places = {};
    s.ground_root_signature.Reset();
    s.ground_failed = false;
    s.shade_failed = false;
    s.sun = {};
    s.sharp = {};
    s.pipelines.clear();
    s.textures.clear();
    s.retired_texture_blocks.clear();
    s.reserve = {};
    s.texture_heaps.clear();
    s.pending_texture_keys.clear();
    s.free_texture_srvs.clear();
    s.retired_texture_srvs.clear();
    s.sampler_cache.clear();
    s.known_frame_targets.clear();
    s.last_registered_framebuffer_target = 0xFFFFFFFFu;
    s.pixel_shader.Reset();
    s.packed_0115_vertex_shader.Reset();
    s.skin_vertex_shader.Reset();
    s.vertex_shader.Reset();
    s.root_signature.Reset();
    s.cloud_root_signature.Reset();
    s.readback_buffer.Reset();
    s.frame_targets.clear();
    s.between_target = {};
    s.between_saved = {};
    s.between_fence = 0u;
    s.sampler_heap.Reset();
    s.srv_heap.Reset();
    s.dsv_heap.Reset();
    s.rtv_heap.Reset();
    s.texture_list.Reset();
    s.texture_allocator.Reset();
    s.list.Reset();
    if (s.fence_event != nullptr) CloseHandle(s.fence_event);
    s.fence_event = nullptr;
    s.fence.Reset();
    s.queue.Reset();
    s.device.Reset();
    s.adapter.Reset();
    s.factory.Reset();
    s.frame_rgba.clear();
    s.last_texture_rgba.clear();
    s.texture_cache_bytes = 0u;
    s.next_rtv = 0u;
    s.next_dsv = 0u;
    s.next_srv = 1u;
    for (Dx12FrameResources &frame : s.frames) frame.skin_srv_index = 0u;
    s.next_sampler = 1u;
    s.frame_cursor = 0u;
    s.frame_epoch = 1u;
    s.sample_count = 1u;
    s.sample_quality = 0u;
    s.depth_format = kDepthFormat;
    s.depth_bits = 32u;
    s.swap_width = s.swap_height = 0u;
    s.native_window = nullptr;
    s.direct_present_ok = false;
    s.presented_framebuffer = 0u;
    s.missed_display_intervals = 0u;
    s.swapchain_tearing = false;
    clear_accumulation(s);
    s.enabled = false;
}

#include "ge_texture_sharp_dx12.inl"
#include "mod_render_dx12.inl"
#include "ge_picture_look_dx12.inl"

} // namespace

#if defined(PSPRECOMP_GE_TEXTURE_TEST)
// The offscreen fixture checks the two offsets the vertex shader reads.
std::span<const std::byte> ge_test_skin_data() { return state().skin_data; }
std::span<const std::uint32_t> ge_test_skin_refs() { return state().skin_refs; }
std::span<const std::uint32_t> ge_test_indices() { return state().indices; }
void ge_test_disable_skin_reuse() { state().reuse_skin_records = false; }

std::size_t ge_test_reserve_count(unsigned side) {
    const auto &r = state().reserve;
    return side == 64 ? r.side64.size() : r.side128.size();
}

bool ge_test_texture_reserve(bool enabled) {
    auto &s = state();
    if (!enabled) return !prepare_spare_texture(s) && !ge_test_reserve_count(64) && !ge_test_reserve_count(128);
    if (s.texture_heaps.size() != 1) return false;
    const auto initial = s.texture_heaps.front().free;
    for (unsigned i = 0; i < 72; ++i)
        if (!prepare_spare_texture(s)) return false;
    if (prepare_spare_texture(s) || ge_test_reserve_count(64) != 48 ||
        ge_test_reserve_count(128) != 24 || !s.textures.empty() || !s.pending_texture_keys.empty()) return false;
    Dx12TextureImage miss;
    if (take_reserved_texture(s, texture_image_desc(64, 128, 1), miss) ||
        take_reserved_texture(s, texture_image_desc(128, 128, 2), miss) ||
        take_reserved_texture(s, texture_image_desc(32, 32, 1), miss)) return false;

    // Hold all remaining ranges. A speculative request must fail, but a
    // real request must get space back from the reserve before growing.
    auto held = std::exchange(s.texture_heaps.front().free, {});
    std::uint32_t heap{};
    UINT64 offset{};
    constexpr UINT64 bytes = D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT;
    if (allocate_texture_block(s, bytes, bytes, heap, offset, true) ||
        !allocate_texture_block(s, bytes, bytes, heap, offset, false) ||
        heap != 0 || s.texture_heaps.size() != 1 || !s.reserve.stopped ||
        ge_test_reserve_count(64) || ge_test_reserve_count(128) || prepare_spare_texture(s)) return false;
    free_texture_block(s, heap, offset, bytes);
    for (auto [start, size] : held) free_texture_block(s, 0, start, size);
    if (s.texture_heaps.front().free != initial) return false;

    // Refill before the actual upload, texture replacement and pixel checks.
    s.reserve = {};
    for (unsigned i = 0; i < 18; ++i)
        if (!prepare_spare_texture(s)) return false;
    return true;
}
#endif

bool initialize_ge_gpu_backend(std::string &error) {
    Dx12GeState &s = state();
    destroy_backend(s);
    s.report = {};
    s.display_framebuffer = 0u;
    const RenderingConfiguration &rendering = vcs_configuration().rendering;
    s.report.requested = rendering.backend == RenderingBackend::DirectX12
        ? GeGpuBackendKind::DirectX12 : GeGpuBackendKind::Software;
    s.report.active = GeGpuBackendKind::Software;
    s.report.frames_in_flight_capacity = kFrameCount;
    if (rendering.backend != RenderingBackend::DirectX12) {
        s.report.message = "Software GE backend active";
        error.clear();
        return true;
    }
    if (!rendering.dx12_ge_color) {
        s.report.message = "DirectX 12 presentation active; native DX12 GE path is available but DX12GEColor=false";
        error.clear();
        return true;
    }
    if (!create_backend(s, error)) {
        const std::string native_error = error;
        runtime_log_error("dx12 ge initialize", native_error);
        destroy_backend(s);
        const char *strict = std::getenv("PSPRECOMP_DX12_GE_STRICT");
        const bool strict_mode = strict != nullptr && *strict != '\0' && *strict != '0';
        s.report.requested = GeGpuBackendKind::DirectX12;
        s.report.active = GeGpuBackendKind::Software;
        s.report.frames_in_flight_capacity = kFrameCount;
        s.report.message = "Native DirectX 12 GE failed; using stable software GE with DX12 presentation: " + native_error;
        error = native_error;
        return !strict_mode;
    }
    s.enabled = true;
    s.report.active = GeGpuBackendKind::DirectX12;
    s.report.loader_opened = true;
    s.report.instance_created = true;
    s.report.device_created = true;
    s.report.transfer_buffer_created = true;
    s.report.transfer_memory_mapped = true;
    s.report.command_pool_created = true;
    s.report.transfer_self_test_passed = true;
    s.report.offscreen_image_created = true;
    s.report.offscreen_image_memory_bound = true;
    s.report.offscreen_image_view_created = true;
    s.report.render_pass_created = true;
    s.report.framebuffer_created = true;
    s.report.shader_modules_created = true;
    s.report.graphics_pipeline_created = false;
    s.report.offscreen_self_test_passed = true;
    s.report.physical_device_count = 1u;
    s.report.graphics_queue_family = 0u;
    s.report.memory_type_index = 0u;
    s.report.upload_capacity_bytes = kGeometryUploadCapacity;
    s.report.offscreen_width = s.target_width;
    s.report.offscreen_height = s.target_height;
    s.report.game_frame_readback_bytes = s.readback_enabled ? s.frame_rgba.size() : 0u;
    s.report.frames_in_flight_capacity = kFrameCount;
    s.report.texture_descriptor_layout_created = true;
    s.report.texture_descriptor_pool_created = true;
    s.report.textured_shader_modules_created = true;
    s.report.textured_pipeline_created = true;
    s.report.full_mip_chain_active = true;
    s.report.mipmap_state_active = true;
    s.report.base_texture_formats_active = true;
    s.report.depth_image_created = true;
    s.report.depth_image_memory_bound = true;
    s.report.depth_image_view_created = true;
    s.report.depth_attachment_active = true;
    s.report.alpha_test_shader_active = true;
    s.report.standard_alpha_blend_pipeline_active = true;
    s.report.observed_blend_modes_pipeline_active = true;
    s.report.color_write_mask_pipeline_active = true;
    s.report.fog_shader_active = true;
    s.report.message = "DirectX 12 native GE path: packed/lit 0x0115 GPU decode + native strips/indexing + hardware culling + batch merge + PSP textures + widescreen HUD + direct swapchain";
    runtime_log_line(std::string("dx12 ge initialized adapter=") + s.adapter_name +
                     " target=" + std::to_string(s.target_width) + "x" +
                     std::to_string(s.target_height) +
                     " msaa=" + std::to_string(s.sample_count) +
                     " depth=" + std::to_string(s.depth_bits));
    error.clear();
    return true;
}

void shutdown_ge_gpu_backend() noexcept {
    Dx12GeState &s = state();
    if (s.enabled) runtime_log_line("dx12 ge shutdown");
    destroy_backend(s);
    s.report = {};
    s.display_framebuffer = 0u;
}

bool ge_gpu_backend_active() noexcept { return state().enabled; }
bool ge_gpu_backend_transfer_ready() noexcept { return state().enabled; }
bool ge_gpu_backend_graphics_ready() noexcept { return state().enabled; }

void ge_gpu_backend_record_draw(const GeGpuDrawDescriptor &draw) noexcept {
    Dx12GeState &s = state();
    if (!s.enabled) return;
    ++s.report.draw_calls;
    s.report.vertices += draw.vertex_count;
    if (draw.texture_enabled) ++s.report.textured_draw_calls;
    const std::uint32_t target = draw.framebuffer_address & 0x001FFFF0u;
    static const bool target_diag = std::getenv("PSPRECOMP_GE_TARGET_DIAG") != nullptr;
    if (target_diag) {
        static std::set<std::tuple<std::uint32_t, std::uint32_t, std::int32_t, std::int32_t, std::uint32_t>> seen;
        const auto key = std::make_tuple(target, draw.framebuffer_stride, draw.scissor_x1, draw.scissor_y1,
                                         draw.texture_enabled ? (draw.texture_address & 0x1FFFFFF0u) : 0u);
        if (seen.size() < 200u && seen.insert(key).second)
            std::cerr << "[ge-target] fb=" << std::hex << target << " stride=" << std::dec << draw.framebuffer_stride
                      << " fmt=" << draw.framebuffer_format << " scissor=" << draw.scissor_x0 << ',' << draw.scissor_y0
                      << '-' << draw.scissor_x1 << ',' << draw.scissor_y1 << " through=" << draw.through
                      << " tex=" << std::hex << (draw.texture_enabled ? draw.texture_address : 0u) << std::dec
                      << ' ' << draw.texture_width << 'x' << draw.texture_height << "\n";
    }
    // Register/create render targets as soon as the GE identifies them. That
    // makes a target produced by an earlier PRIM immediately available as a
    // GPU SRV to a later framebuffer-feedback PRIM in the same display interval.
    if (draw.framebuffer_stride != 0u || target == s.display_framebuffer) {
        // VCS emits long runs into the same framebuffer. Stage 44.6 performed
        // an unordered_set insert + unordered_map lookup + resource ensure for
        // every PRIM. Cache the hot target and touch the containers only when
        // the target actually changes (or has not been created yet).
        if (target != s.last_registered_framebuffer_target ||
            find_framebuffer_target(s, target) == nullptr) {
            s.last_registered_framebuffer_target = target;
            s.known_frame_targets.insert(target);
            s.report.framebuffer_targets_observed = s.known_frame_targets.size();
            std::string error;
            if (!ensure_framebuffer_target(s, target, error) && !error.empty())
                runtime_log_error("dx12 framebuffer target", error);
        }
        // Visible extent is the scissor, capped by the allocation pitch: Coded
        // Arms double-buffers 480x272 inside 512-pitch buffers, and the back
        // buffer is not the display framebuffer while it is being drawn.
        const std::uint32_t scissor_width =
            static_cast<std::uint32_t>(std::max(1, draw.scissor_x1 + 1));
        const std::uint32_t logical_width = target == s.display_framebuffer
            ? kReferenceWidth
            : std::max<std::uint32_t>(1u, draw.framebuffer_stride != 0u
                  ? std::min<std::uint32_t>(draw.framebuffer_stride, scissor_width)
                  : scissor_width);
        const std::uint32_t logical_height = target == s.display_framebuffer
            ? kReferenceHeight
            : std::min<std::uint32_t>(512u,
                  static_cast<std::uint32_t>(std::max(1, draw.scissor_y1 + 1)));
        note_framebuffer_logical_extent(s, target, logical_width, logical_height);
    }
    // When a later composition pass samples a render target, the texture state
    // provides the authoritative logical texture extent. This is available
    // before command recording, so all earlier accumulated vertices can still
    // be mapped into the correct coordinate space at finish_color_frame().
    if (draw.texture_enabled) {
        const std::uint32_t feedback = draw.texture_address & 0x001FFFF0u;
        if (Dx12FramebufferTarget *feedback_target = find_sampled_target(s, draw.texture_address)) {
            if (feedback == s.display_framebuffer) {
                feedback_target->logical_width = kReferenceWidth;
                feedback_target->logical_height = kReferenceHeight;
            }
            // Other targets keep their drawn (scissor) extent: Coded Arms
            // declares 480x272 buffers as 512x512 textures, and inflating the
            // extent here squashed everything drawn into them. feedback_uv_scale()
            // maps the declared texture space onto the drawn extent instead.
        }
    }
}

void ge_gpu_backend_note_view(const std::array<float, 12> &view, const std::array<float, 16> &projection) noexcept {
    mod_note_view(view, projection);
}

void ge_gpu_backend_observe_camera(const std::array<float, 12> &view,
                                   const std::array<float, 16> &projection,
                                   const std::array<float, 6> &viewport,
                                   const std::array<float, 3> &camera_position,
                                   const GeGpuDrawDescriptor &draw,
                                   std::uint32_t vertex_weight) noexcept {
    Dx12GeState &s = state();
    if (!s.enabled || !vcs_configuration().volumetric_clouds.enabled ||
        vertex_weight == 0u || !draw.depth_test_enabled) return;
    if (!std::all_of(view.begin(), view.end(), [](float value) { return std::isfinite(value); }) ||
        !std::all_of(projection.begin(), projection.end(), [](float value) { return std::isfinite(value); }) ||
        !std::all_of(viewport.begin(), viewport.end(), [](float value) { return std::isfinite(value); }) ||
        !std::all_of(camera_position.begin(), camera_position.end(),
                     [](float value) { return std::isfinite(value); }))
        return;
    const std::uint32_t target = draw.framebuffer_address & 0x001FFFF0u;
    const auto found = std::find_if(
        s.cloud_cameras.begin(), s.cloud_cameras.end(),
        [&](const CloudCameraCandidate &candidate) {
            return candidate.target == target && candidate.view == view &&
                   candidate.projection == projection && candidate.viewport == viewport;
        });
    if (found != s.cloud_cameras.end()) {
        found->weight += vertex_weight;
        found->camera_position = camera_position;
        if ((draw.depth_function & 7u) >= 2u) found->occluding_weight += vertex_weight;
        return;
    }
    // Normal gameplay has only a handful of camera variants per frame. A hard
    // cap prevents malformed guest state from growing this host-only observer.
    if (s.cloud_cameras.size() >= 16u) return;
    const std::uint64_t occluding_weight = (draw.depth_function & 7u) >= 2u
        ? vertex_weight : 0u;
    s.cloud_cameras.push_back({view, projection, viewport, camera_position,
                               target, vertex_weight, occluding_weight});
}

bool ge_gpu_backend_stage_vertices(const GeGpuDrawDescriptor &, std::span<const GeGpuVertex> vertices) noexcept {
    Dx12GeState &s = state();
    if (!s.enabled) return false;
    ++s.report.staged_draw_calls;
    s.report.staged_vertices += vertices.size();
    s.report.staged_bytes += vertices.size_bytes();
    return true;
}

void ge_gpu_backend_flush_textures() noexcept {
    ++state().texture_flush_epoch;
}

bool ge_gpu_backend_texture_needed(GeGpuDrawDescriptor &draw) noexcept {
    Dx12GeState &s = state();
    if (!s.enabled || !draw.texture_enabled || draw.texture_format > 10u ||
        draw.texture_width == 0u || draw.texture_height == 0u) return false;
    if (find_sampled_target(s, draw.texture_address) != nullptr) {
        ++s.report.texture_cache_hits;
        return false; // native GPU->GPU framebuffer feedback: no CPU decode
    }
    ++s.report.texture_decode_requests;
    const std::uint64_t key = texture_key(draw);
    Dx12Texture *found = find_cached_texture(s, key);
    if (found == nullptr) return true;
    // Batches and pending uploads resolve their keys at frame submission.
    // Keep the first image under its normal key. When a flush reveals a
    // different image in the same frame, give it a separate cache entry.
    // Draws without a new signature keep using the last selected version.
    if (found->last_used_epoch != s.frame_epoch) {
        found->active_version_key = 0u;
    } else if (draw.texture_content_signature != 0u) {
        found->active_version_key = found->descriptor.texture_content_signature == draw.texture_content_signature
            ? 0u : hash_mix(key, draw.texture_content_signature);
    }
    found->signature_epoch = s.texture_flush_epoch;
    if (found->active_version_key != 0u) {
        draw.texture_cache_key_hint = found->active_version_key;
        found = find_cached_texture(s, draw.texture_cache_key_hint);
        if (found == nullptr) return true;
    }
    found->last_used_epoch = s.frame_epoch;
    if (draw.texture_content_signature != 0u &&
        found->descriptor.texture_content_signature != draw.texture_content_signature)
        return true;
    ++s.report.texture_cache_hits;
    return false;
}

void ge_gpu_backend_prepare_texture_keys(GeGpuDrawDescriptor &draw) noexcept {
    if (!draw.texture_enabled) {
        draw.texture_cache_key_hint = 0u;
        draw.texture_image_key_hint = 0u;
        return;
    }
    draw.texture_cache_key_hint = 0u;
    draw.texture_image_key_hint = 0u;
    const std::uint64_t key = texture_key(draw);
    draw.texture_cache_key_hint = key;
    draw.texture_image_key_hint = key;
}

bool ge_gpu_backend_texture_signature_needed(const GeGpuDrawDescriptor &draw) noexcept {
    Dx12GeState &s = state();
    if (!s.enabled || !draw.texture_enabled || draw.texture_width == 0u || draw.texture_height == 0u)
        return false;
    if (find_sampled_target(s, draw.texture_address) != nullptr)
        return false; // framebuffer target already has authoritative content on the GPU
    Dx12Texture *found = find_cached_texture(s, texture_key(draw));
    return found == nullptr || found->last_used_epoch != s.frame_epoch ||
           found->signature_epoch != s.texture_flush_epoch;
}

bool ge_gpu_backend_is_framebuffer_feedback_texture(const GeGpuDrawDescriptor &draw) noexcept {
    const Dx12GeState &s = state();
    return s.enabled && draw.texture_enabled && ge_texture_may_be_target(draw.texture_address) &&
           find_framebuffer_target(s, draw.texture_address) != nullptr;
}
GeGpuWidescreenHud ge_gpu_backend_widescreen_hud(
    const GeGpuDrawDescriptor &draw) noexcept {
    GeGpuWidescreenHud hud{};
    Dx12GeState &s = state();
    if (!s.enabled) return hud;

    const VcsConfiguration &config = vcs_configuration();
    if (!config.initialized || !config.widescreen.enabled) return hud;

    // Widescreen is a property of the output surface, not of the internal
    // resolution. Keeping these independent allows a 960x544 performance
    // target to still produce a correct 21:9/32:9 camera and HUD.
    const DisplaySurfaceDimensions output =
        resolve_display_surface_dimensions(config.display);
    const float shrink = widescreen_stretch_factor(config, output.width, output.height);
    if (!std::isfinite(shrink) || shrink <= 0.0f ||
        std::abs(shrink - 1.0f) < 1.0e-5f)
        return hud;

    // Through-mode HUD vertices use the logical coordinate space of the PSP
    // target. The display target is 480 px wide; oversized offscreen targets
    // scale the same span, so preserve their center while shrinking UI X.
    std::uint32_t logical_width = kReferenceWidth;
    if (const Dx12FramebufferTarget *target =
            find_framebuffer_target(s, draw.framebuffer_address)) {
        logical_width = std::max<std::uint32_t>(1u, target->logical_width);
    }

    hud.shrink = shrink;
    hud.display_scale_x = static_cast<float>(kReferenceWidth) /
                          static_cast<float>(logical_width);
    hud.source_center = static_cast<float>(logical_width) * 0.5f;
    return hud;
}
void ge_gpu_backend_note_through_extent(const GeGpuDrawDescriptor &, float, float) noexcept {}
bool ge_gpu_backend_adopt_shared_texture(const GeGpuDrawDescriptor &) noexcept { return false; }

bool ge_gpu_backend_texture_available(const GeGpuDrawDescriptor &draw) noexcept {
    Dx12GeState &s = state();
    if (!s.enabled || !draw.texture_enabled) return false;
    if (const auto *target = find_sampled_target(s, draw.texture_address))
        return target->color != nullptr;
    Dx12Texture *found = find_cached_texture(s, texture_key(draw));
    if (found == nullptr || !found->image) return false;
    found->last_used_epoch = s.frame_epoch;
    return true;
}

bool ge_gpu_backend_upload_decoded_texture(const GeGpuDrawDescriptor &draw, std::uint32_t width,
                                           std::uint32_t height,
                                           std::span<const std::byte> rgba) noexcept {
    if (rgba.empty()) return false;
    std::vector<std::byte> packed(rgba.begin(), rgba.end());
    return prepare_texture_upload(state(), draw, width, height, 1u, std::move(packed));
}

bool ge_gpu_backend_upload_decoded_texture_chain(const GeGpuDrawDescriptor &draw,
                                                 std::span<const GeGpuDecodedMipLevel> levels) noexcept {
    if (levels.empty() || levels.size() > 8u) return false;
    std::size_t total = 0u;
    std::uint32_t w = levels.front().width;
    std::uint32_t h = levels.front().height;
    if (w == 0u || h == 0u) return false;
    for (const auto &level : levels) {
        const std::size_t bytes = static_cast<std::size_t>(level.width) * level.height * 4u;
        if (level.width != w || level.height != h || level.rgba8.size() != bytes) return false;
        total += bytes;
        w = std::max(1u, w >> 1u);
        h = std::max(1u, h >> 1u);
    }
    std::vector<std::byte> packed;
    try {
        packed.reserve(total);
        for (const auto &level : levels) packed.insert(packed.end(), level.rgba8.begin(), level.rgba8.end());
    } catch (...) { return false; }
    return prepare_texture_upload(state(), draw, levels.front().width, levels.front().height,
                                  static_cast<std::uint32_t>(levels.size()), std::move(packed));
}

bool ge_gpu_backend_upload_decoded_texture_chain_packed(const GeGpuDrawDescriptor &draw,
                                                        std::uint32_t width, std::uint32_t height,
                                                        std::uint32_t mip_levels,
                                                        std::vector<std::byte> packed) noexcept {
    return prepare_texture_upload(state(), draw, width, height, mip_levels, std::move(packed));
}
bool ge_gpu_backend_copy_last_texture_rgba(std::span<std::byte> destination) noexcept {
    const Dx12GeState &s = state();
    if (s.last_texture_rgba.empty() || destination.size() < s.last_texture_rgba.size()) return false;
    std::memcpy(destination.data(), s.last_texture_rgba.data(), s.last_texture_rgba.size());
    return true;
}

void ge_gpu_backend_accumulate_color_triangles(
    const GeGpuDrawDescriptor &draw,
    std::span<const GeGpuVertex> triangle_vertices) noexcept {
    Dx12GeState &s = state();
    if (!s.enabled || triangle_vertices.empty() || triangle_vertices.size() % 3u != 0u) return;
    const std::size_t required =
        (s.vertices.size() + triangle_vertices.size()) * sizeof(Dx12UploadVertex) +
        s.packed_0115_vertices.size() +
        s.indices.size() * sizeof(std::uint32_t) + 16u;
    if (required > kGeometryUploadCapacity ||
        s.vertices.size() > std::numeric_limits<std::uint32_t>::max()) {
        ++s.report.game_vertex_overflows;
        return;
    }
    try {
        const bool sampled_texture = draw.texture_enabled && ge_gpu_backend_texture_available(draw);
        const std::uint32_t first = static_cast<std::uint32_t>(s.vertices.size());
        for (const GeGpuVertex &source : triangle_vertices) {
            Dx12UploadVertex vertex = make_upload_vertex(source);
            if (sampled_texture && draw.texture_width != 0u && draw.texture_height != 0u) {
                vertex.u /= static_cast<float>(draw.texture_width);
                vertex.v /= static_cast<float>(draw.texture_height);
            }
            s.vertices.push_back(vertex);
        }
        const std::uint32_t feedback_address = draw.texture_address & 0x001FFFF0u;
        const bool framebuffer_feedback = draw.texture_enabled &&
            find_sampled_target(s, draw.texture_address) != nullptr;
        Dx12Batch batch{};
        batch.draw = draw;
        batch.first_vertex = first;
        batch.vertex_count = static_cast<std::uint32_t>(triangle_vertices.size());
        batch.logical_draw_count = 1u;
        batch.framebuffer_feedback = framebuffer_feedback;
        batch.feedback_address = feedback_address;
        (void)append_or_merge_batch(s, std::move(batch));
        ++s.report.game_draw_calls;
        s.report.game_triangles += triangle_vertices.size() / 3u;
        s.report.game_vertices += triangle_vertices.size();
        if (draw.texture_enabled && sampled_texture) ++s.report.textured_game_draw_calls;
        else if (draw.texture_enabled) ++s.report.game_textured_draws_without_texture;
    } catch (...) {
        ++s.report.game_vertex_overflows;
    }
}

void ge_gpu_backend_accumulate_hardware_triangles(
    const GeGpuDrawDescriptor &draw,
    const GeGpuHardwareTransform &transform,
    std::span<const GeGpuVertex> vertices,
    std::span<const std::uint32_t> triangle_indices) noexcept {
    Dx12GeState &s = state();
    if (!s.enabled || vertices.empty()) return;

    // Native indices are deliberately isolated behind one DX12-only switch.
    // Stage 44.8 changed indexed submission *and* auto-enabled parallel decode
    // in the same regression window, so the original crash never proved the
    // index buffer itself guilty. 45.4 reintroduces only this one optimization;
    // the compatibility launcher can turn it off without rebuilding.
    const bool indexed = native_indexed_draw_enabled() && !triangle_indices.empty();
    const std::size_t emitted_count = triangle_indices.empty() ? vertices.size()
                                                               : triangle_indices.size();
    if (emitted_count == 0u ||
        (transform.primitive == 4u ? emitted_count < 3u : (emitted_count % 3u) != 0u)) return;
    if (s.vertices.size() > std::numeric_limits<std::uint32_t>::max() ||
        s.indices.size() > std::numeric_limits<std::uint32_t>::max()) {
        ++s.report.game_vertex_overflows;
        return;
    }

    const std::size_t vertices_to_append = indexed ? vertices.size() : emitted_count;
    const std::size_t indices_to_append = indexed ? triangle_indices.size() : 0u;
    const std::size_t required =
        (s.vertices.size() + vertices_to_append) * sizeof(Dx12UploadVertex) +
        s.packed_0115_vertices.size() +
        (s.indices.size() + indices_to_append) * sizeof(std::uint32_t) + 16u;
    if (required > kGeometryUploadCapacity) {
        ++s.report.game_vertex_overflows;
        return;
    }

    try {
        const bool sampled_texture = draw.texture_enabled && ge_gpu_backend_texture_available(draw);
        const std::uint32_t first_vertex = static_cast<std::uint32_t>(s.vertices.size());
        const std::uint32_t first_index = static_cast<std::uint32_t>(s.indices.size());

        if (indexed || triangle_indices.empty()) {
            for (const GeGpuVertex &source : vertices)
                s.vertices.push_back(make_upload_vertex(source));
        } else {
            // Exact Stage 44.7 fallback: expand the index stream on the CPU.
            for (std::uint32_t index : triangle_indices) {
                if (static_cast<std::size_t>(index) >= vertices.size()) {
                    ++s.report.game_vertex_overflows;
                    s.vertices.resize(first_vertex);
                    return;
                }
                s.vertices.push_back(make_upload_vertex(vertices[index]));
            }
        }

        if (indexed) {
            std::uint32_t largest = 0u;
            for (std::uint32_t index : triangle_indices) largest = std::max(largest, index);
            if (static_cast<std::size_t>(largest) >= vertices.size()) {
                ++s.report.game_vertex_overflows;
                s.vertices.resize(first_vertex);
                return;
            }
            s.indices.insert(s.indices.end(), triangle_indices.begin(), triangle_indices.end());
        }

        const std::uint32_t logical = std::max<std::uint32_t>(1u, transform.logical_prim_batches);
        const std::uint32_t feedback_address = draw.texture_address & 0x001FFFF0u;
        const bool framebuffer_feedback = draw.texture_enabled &&
            find_sampled_target(s, draw.texture_address) != nullptr;
        Dx12Batch batch{};
        batch.draw = draw;
        batch.first_vertex = first_vertex;
        batch.vertex_count = static_cast<std::uint32_t>(vertices_to_append);
        batch.first_index = first_index;
        batch.index_count = indexed ? static_cast<std::uint32_t>(triangle_indices.size()) : 0u;
        batch.indexed = indexed;
        batch.logical_draw_count = logical;
        batch.framebuffer_feedback = framebuffer_feedback;
        batch.feedback_address = feedback_address;
        batch.hardware_transform = true;
        batch.transform = transform;
        (void)append_or_merge_batch(s, std::move(batch));

        s.report.game_draw_calls += logical;
        s.report.game_triangles += transform.primitive == 4u
            ? (emitted_count > 2u ? emitted_count - 2u : 0u) : emitted_count / 3u;
        s.report.game_vertices += emitted_count;
        s.report.hw_transform_draw_calls += logical;
        s.report.hw_transform_vertices += vertices.size();
        s.report.hw_transform_prim_batches += logical;
        s.report.hw_transform_unique_vertices_decoded += transform.unique_vertices_decoded;
        s.report.hw_transform_index_reuses += transform.index_reuses;
        if (draw.texture_enabled && sampled_texture) s.report.textured_game_draw_calls += logical;
        else if (draw.texture_enabled) s.report.game_textured_draws_without_texture += logical;
    } catch (...) {
        ++s.report.game_vertex_overflows;
    }
}

bool ge_gpu_backend_accumulate_hardware_packed_0115(
    const GeGpuDrawDescriptor &draw,
    const GeGpuHardwareTransform &transform,
    std::span<const std::byte> packed_vertices,
    std::uint32_t vertex_count,
    std::span<const std::uint32_t> triangle_indices) noexcept {
    Dx12GeState &s = state();
    constexpr std::size_t kPackedStride = 10u;
    if (!s.enabled || vertex_count == 0u ||
        packed_vertices.size() != static_cast<std::size_t>(vertex_count) * kPackedStride)
        return false;

    const bool indexed = native_indexed_draw_enabled() && !triangle_indices.empty();
    const std::size_t emitted_count = triangle_indices.empty()
        ? static_cast<std::size_t>(vertex_count) : triangle_indices.size();
    if (emitted_count == 0u ||
        (transform.primitive == 4u ? emitted_count < 3u : (emitted_count % 3u) != 0u)) return false;

    const std::size_t first_packed_byte = s.packed_0115_vertices.size();
    if ((first_packed_byte % kPackedStride) != 0u) return false;
    const std::size_t first_vertex64 = first_packed_byte / kPackedStride;
    if (first_vertex64 > std::numeric_limits<std::uint32_t>::max() ||
        s.indices.size() > std::numeric_limits<std::uint32_t>::max())
        return false;

    const std::size_t packed_append_bytes = indexed || triangle_indices.empty()
        ? packed_vertices.size() : emitted_count * kPackedStride;
    const std::size_t index_append_count = indexed ? triangle_indices.size() : 0u;
    const std::size_t required = s.vertices.size() * sizeof(Dx12UploadVertex) +
        s.packed_0115_vertices.size() + packed_append_bytes +
        (s.indices.size() + index_append_count) * sizeof(std::uint32_t) + 16u;
    if (required > kGeometryUploadCapacity) {
        ++s.report.game_vertex_overflows;
        return false;
    }

    const std::uint32_t first_vertex = static_cast<std::uint32_t>(first_vertex64);
    const std::uint32_t first_index = static_cast<std::uint32_t>(s.indices.size());
    try {
        if (indexed || triangle_indices.empty()) {
            s.packed_0115_vertices.insert(s.packed_0115_vertices.end(),
                                          packed_vertices.begin(), packed_vertices.end());
        } else {
            // Compatibility mode keeps Stage 44.7 DrawInstanced semantics while
            // still avoiding CPU vertex conversion: duplicate only the original
            // 10-byte PSP records according to the triangle stream.
            for (std::uint32_t index : triangle_indices) {
                if (index >= vertex_count) {
                    ++s.report.game_vertex_overflows;
                    s.packed_0115_vertices.resize(first_packed_byte);
                    return false;
                }
                const std::byte *source = packed_vertices.data() +
                    static_cast<std::size_t>(index) * kPackedStride;
                s.packed_0115_vertices.insert(s.packed_0115_vertices.end(),
                                               source, source + kPackedStride);
            }
        }
        if (indexed) {
            for (std::uint32_t index : triangle_indices) {
                if (index >= vertex_count) {
                    ++s.report.game_vertex_overflows;
                    s.packed_0115_vertices.resize(first_packed_byte);
                    s.indices.resize(first_index);
                    return false;
                }
                s.indices.push_back(index);
            }
        }

        const std::uint32_t logical = std::max<std::uint32_t>(1u, transform.logical_prim_batches);
        const std::uint32_t feedback_address = draw.texture_address & 0x001FFFF0u;
        const bool framebuffer_feedback = draw.texture_enabled &&
            find_sampled_target(s, draw.texture_address) != nullptr;
        Dx12Batch batch{};
        batch.draw = draw;
        batch.first_vertex = first_vertex;
        batch.vertex_count = static_cast<std::uint32_t>(indexed || triangle_indices.empty()
            ? vertex_count : emitted_count);
        batch.first_index = first_index;
        batch.index_count = indexed ? static_cast<std::uint32_t>(triangle_indices.size()) : 0u;
        batch.indexed = indexed;
        batch.packed_0115 = true;
        batch.logical_draw_count = logical;
        batch.framebuffer_feedback = framebuffer_feedback;
        batch.feedback_address = feedback_address;
        batch.hardware_transform = true;
        batch.transform = transform;
        (void)append_or_merge_batch(s, std::move(batch));

        s.report.game_draw_calls += logical;
        s.report.game_triangles += transform.primitive == 4u
            ? (emitted_count > 2u ? emitted_count - 2u : 0u) : emitted_count / 3u;
        s.report.game_vertices += emitted_count;
        s.report.hw_transform_draw_calls += logical;
        s.report.hw_transform_vertices += vertex_count;
        s.report.hw_transform_prim_batches += logical;
        s.report.hw_transform_unique_vertices_decoded += transform.unique_vertices_decoded;
        s.report.hw_transform_index_reuses += transform.index_reuses;
        if (draw.texture_enabled && ge_gpu_backend_texture_available(draw))
            s.report.textured_game_draw_calls += logical;
        else if (draw.texture_enabled)
            s.report.game_textured_draws_without_texture += logical;
        return true;
    } catch (...) {
        s.packed_0115_vertices.resize(first_packed_byte);
        s.indices.resize(first_index);
        ++s.report.game_vertex_overflows;
        return false;
    }
}

bool ge_gpu_backend_accumulate_hardware_skin(
    const GeGpuDrawDescriptor &draw,
    const GeGpuHardwareTransform &transform,
    std::span<const std::byte> raw_vertices,
    std::uint32_t stride,
    std::uint32_t vertex_count,
    std::span<const std::uint32_t> triangle_indices,
    std::span<const std::uint32_t> record) noexcept {
    Dx12GeState &s = state();
    if (!s.enabled || !s.skin_vertex_shader || vertex_count == 0u || stride == 0u || record.empty() ||
        raw_vertices.size() != static_cast<std::size_t>(vertex_count) * stride)
        return false;
    const bool indexed = native_indexed_draw_enabled() && !triangle_indices.empty();
    const std::size_t emitted_count = triangle_indices.empty()
        ? static_cast<std::size_t>(vertex_count) : triangle_indices.size();
    if (emitted_count == 0u ||
        (transform.primitive == 4u ? emitted_count < 3u : (emitted_count % 3u) != 0u)) return false;

    const std::size_t first_ref_word = s.skin_refs.size();
    const std::size_t first_data_byte = s.skin_data.size();  // always a multiple of 4
    const std::size_t ref_count = indexed || triangle_indices.empty()
        ? static_cast<std::size_t>(vertex_count) : emitted_count;
    // Small independent strips often share every shader input except the
    // vertex stream. Matrix writes need not change the draw revision, so
    // compare the entire encoded record. The last vertex names the record
    // even for expanded indices. Keep an offset across vector growth.
    const std::size_t previous = first_ref_word >= 2u ? s.skin_refs[first_ref_word - 2u] : 0u;
    const bool reuse = s.reuse_skin_records && first_ref_word >= 2u &&
        s.last_skin_record_bytes == record.size_bytes() && previous <= first_data_byte &&
        record.size_bytes() <= first_data_byte - previous &&
        std::memcmp(s.skin_data.data() + previous, record.data(), record.size_bytes()) == 0;
    const std::size_t raw_offset = first_data_byte + (reuse ? 0u : record.size_bytes());
    const std::size_t data_end = raw_offset + ((raw_vertices.size() + 3u) & ~std::size_t{3u});
    const std::size_t index_append_count = indexed ? triangle_indices.size() : 0u;
    const std::size_t required = s.vertices.size() * sizeof(Dx12UploadVertex) + s.packed_0115_vertices.size() +
        (first_ref_word + ref_count * 2u) * sizeof(std::uint32_t) + data_end +
        (s.indices.size() + index_append_count) * sizeof(std::uint32_t) + 64u;
    if (required > kGeometryUploadCapacity || data_end > std::numeric_limits<std::uint32_t>::max() ||
        first_ref_word / 2u + ref_count > std::numeric_limits<std::uint32_t>::max() ||
        s.indices.size() > std::numeric_limits<std::uint32_t>::max()) {
        ++s.report.game_vertex_overflows;
        return false;
    }
    const std::uint32_t first_vertex = static_cast<std::uint32_t>(first_ref_word / 2u);
    const std::uint32_t first_index = static_cast<std::uint32_t>(s.indices.size());
    const auto roll_back = [&] {
        s.skin_refs.resize(first_ref_word);
        s.skin_data.resize(first_data_byte);
        s.indices.resize(first_index);
        ++s.report.game_vertex_overflows;
    };
    try {
        s.skin_data.resize(data_end);
        if (!reuse) std::memcpy(s.skin_data.data() + first_data_byte, record.data(), record.size_bytes());
        std::memcpy(s.skin_data.data() + raw_offset, raw_vertices.data(), raw_vertices.size());
        const auto record_at = static_cast<std::uint32_t>(reuse ? previous : first_data_byte);
        const auto raw_at = static_cast<std::uint32_t>(raw_offset);
        s.skin_refs.resize(first_ref_word + ref_count * 2u);
        std::uint32_t *out = s.skin_refs.data() + first_ref_word;
        if (indexed || triangle_indices.empty()) {
            for (std::uint32_t i = 0u; i < vertex_count; ++i) {
                *out++ = record_at;
                *out++ = raw_at + i * stride;
            }
        } else {
            for (std::uint32_t index : triangle_indices) {
                if (index >= vertex_count) { roll_back(); return false; }
                *out++ = record_at;
                *out++ = raw_at + index * stride;
            }
        }
        if (indexed) {
            for (std::uint32_t index : triangle_indices) {
                if (index >= vertex_count) { roll_back(); return false; }
                s.indices.push_back(index);
            }
        }

        const std::uint32_t logical = std::max<std::uint32_t>(1u, transform.logical_prim_batches);
        const std::uint32_t feedback_address = draw.texture_address & 0x001FFFF0u;
        const bool framebuffer_feedback = draw.texture_enabled &&
            find_sampled_target(s, draw.texture_address) != nullptr;
        Dx12Batch batch{};
        batch.draw = draw;
        batch.first_vertex = first_vertex;
        batch.vertex_count = static_cast<std::uint32_t>(ref_count);
        batch.first_index = first_index;
        batch.index_count = indexed ? static_cast<std::uint32_t>(triangle_indices.size()) : 0u;
        batch.indexed = indexed;
        batch.skin = true;
        if (s.picture_look != nullptr)
            s.skin_draws.push_back({draw.vertex_address, first_vertex, batch.vertex_count, first_index, batch.index_count, record_at, record.size_bytes(), raw_offset, raw_vertices.size()});
        batch.logical_draw_count = logical;
        batch.framebuffer_feedback = framebuffer_feedback;
        batch.feedback_address = feedback_address;
        batch.hardware_transform = true;
        batch.transform = transform;
        (void)append_or_merge_batch(s, std::move(batch));

        s.report.game_draw_calls += logical;
        s.report.game_triangles += transform.primitive == 4u
            ? (emitted_count > 2u ? emitted_count - 2u : 0u) : emitted_count / 3u;
        s.report.game_vertices += emitted_count;
        s.report.hw_transform_draw_calls += logical;
        s.report.hw_transform_vertices += vertex_count;
        s.report.hw_transform_prim_batches += logical;
        s.report.hw_transform_unique_vertices_decoded += transform.unique_vertices_decoded;
        s.report.hw_transform_index_reuses += transform.index_reuses;
        if (draw.texture_enabled && ge_gpu_backend_texture_available(draw))
            s.report.textured_game_draw_calls += logical;
        else if (draw.texture_enabled)
            s.report.game_textured_draws_without_texture += logical;
        s.last_skin_record_bytes = record.size_bytes();
        return true;
    } catch (...) {
        roll_back();
        return false;
    }
}

void ge_gpu_backend_set_native_window(void *native_window) noexcept {
    Dx12GeState &s = state();
    const HWND window = static_cast<HWND>(native_window);
    if (s.native_window == window) return;
    if (s.swapchain) {
        std::string ignored;
        (void)wait_for_gpu(s, ignored);
        release_swapchain_buffers(s);
        s.swapchain.Reset();
        s.swap_rtv_heap.Reset();
        s.swap_width = s.swap_height = 0u;
        s.direct_present_ok = false;
        s.presented_framebuffer = 0u;
        s.missed_display_intervals = 0u;
        s.report.swapchain_active = false;
    }
    s.native_window = window;
}

void ge_gpu_backend_set_display_framebuffer(std::uint32_t address) noexcept {
    Dx12GeState &s = state();
    if (interp_diag() && (address & 0x001FFFF0u) != s.display_framebuffer)
        std::cerr << "[interp] flip vblank=" << s.current_vblank + 1u << " fb=0x" << std::hex << (address & 0x001FFFF0u) << std::dec << '\n';
    s.display_framebuffer = address & 0x001FFFF0u;
    if (!s.enabled || !s.device) return;
    std::string error;
    if (!ensure_framebuffer_target(s, s.display_framebuffer, error) && !error.empty())
        runtime_log_error("dx12 display framebuffer", error);
    note_framebuffer_logical_extent(s, s.display_framebuffer,
                                    kReferenceWidth, kReferenceHeight);
}

// Coded Arms samples render targets (notably the 480x272 display, declared as
// a 512x512 texture). Guest UVs are normalized against the declared texture
// size, but a DX12 target maps its *logical* extent onto the whole resource,
// so feedback UVs must be rescaled into that space.
bool feedback_uv_scale(Dx12GeState &s, const Dx12Batch &batch,
                       float &scale_u, float &scale_v) noexcept {
    scale_u = scale_v = 1.0f;
    if (!batch.framebuffer_feedback) return false;
    const Dx12FramebufferTarget *source = find_framebuffer_target(s, batch.feedback_address);
    if (source == nullptr || source->logical_width == 0u || source->logical_height == 0u ||
        batch.draw.texture_width == 0u || batch.draw.texture_height == 0u) return false;
    scale_u = static_cast<float>(batch.draw.texture_width) / static_cast<float>(source->logical_width);
    scale_v = static_cast<float>(batch.draw.texture_height) / static_cast<float>(source->logical_height);
    return scale_u != 1.0f || scale_v != 1.0f;
}

// The scene's 3D draws, as MHFU's camera hook tells them apart from flat ones
// (a perspective projection); not those that place themselves on the screen.
bool turned_with_the_view(const Dx12Batch &b) noexcept {
    return b.hardware_transform && !b.draw.through && !b.draw.clear_mode && b.transform.view_to_clip[15] == 0.0f;
}
// A sheet before the eye (mist) goes with it: at the eye, not turned, as large as its model. A body with
// bones may be at the eye too, at size 1.
bool goes_with_the_eye(const std::array<float, 16> &m) noexcept {
    return m[0] > 100.0f && m[5] > 100.0f && m[10] > 100.0f && std::fabs(m[1]) + std::fabs(m[2]) + std::fabs(m[4]) + std::fabs(m[6]) + std::fabs(m[8]) + std::fabs(m[9]) < 0.01f &&
           std::fabs(m[12]) + std::fabs(m[13]) + std::fabs(m[14]) < 0.1f;
}
void turn_scene(std::vector<Dx12Batch> &batches, const std::array<float, 16> &turn) noexcept {
    for (Dx12Batch &batch : batches) {
        if (!turned_with_the_view(batch) || goes_with_the_eye(batch.transform.model_to_view)) continue;
        GeGpuHardwareTransform &t = batch.transform;
        t.model_to_view = mat4_multiply(turn, t.model_to_view);
        t.model_to_clip = mat4_multiply(t.view_to_clip, t.model_to_view);
        t.model_to_view_z = {t.model_to_view[2], t.model_to_view[6], t.model_to_view[10], t.model_to_view[14]};
    }
}

void turn_fade(GeViewFade &f, const std::array<float, 16> &turn) noexcept {
    const auto rotated = [&](const float (&v)[3]) {
        return std::array<float, 3>{turn[0] * v[0] + turn[4] * v[1] + turn[8] * v[2], turn[1] * v[0] + turn[5] * v[1] + turn[9] * v[2],
                                    turn[2] * v[0] + turn[6] * v[1] + turn[10] * v[2]};
    };
    const std::array<float, 3> centre = rotated(f.centre), up = rotated(f.up);
    for (std::size_t k = 0u; k < 3u; ++k) {
        f.centre[k] = centre[k] + turn[12u + k];
        f.up[k] = up[k];
        f.ground += up[k] * turn[12u + k];
    }
}
bool solid_in_the_scene(const Dx12Batch &b) noexcept;
// The picture up to the first flat thing after its scene, where the look goes. A shop
// draws the piece of armour one looks at after that: solid, but not of the place.
std::span<const Dx12Batch> scene_batches(const Dx12GeState &s) noexcept {
    bool world = false;
    std::size_t end = 0u;
    for (; end < s.batches.size(); ++end) {
        const Dx12Batch &b = s.batches[end];
        if ((b.draw.framebuffer_address & 0x001FFFF0u) != s.display_framebuffer || b.draw.clear_mode) continue;
        if (turned_with_the_view(b)) world = true;
        else if (world && b.draw.through) break;
    }
    return {s.batches.data(), end};
}
#include "ge_picture_lights_dx12.inl"
#include "ge_picture_sun_dx12.inl"
#include "ge_picture_shade_dx12.inl"
#include "ge_picture_ground_dx12.inl"
// What is drawn see-through if it stands in the way: the solid things (they
// write depth), and the layers over them, which would else be left hanging.
// MHFU's layers let every alpha pass by >= (7); its smoke, shadows and signs
// have > (6), and its sky no depth to compare with (1).
bool fades_in_the_way(const Dx12Batch &b) noexcept {
    return b.draw.mark == 0u && turned_with_the_view(b) && b.draw.depth_test_enabled && b.draw.depth_function != 1u &&
           (b.draw.depth_write_enabled || (b.draw.alpha_test_enabled && b.draw.alpha_function == 7u));
}
// The fade for the shader (FadeScreen, FadeShape, FadeGround), in this draw's
// projection. False if it is not one down -z, or he is behind the camera.
struct Dx12FadeConstants { float screen[3], shape[4], ground[4]; };
// The ellipse's box, on whole pixels: no pixel's middle is on its edge, so the
// two draws of a fading thing meet exactly.
void fade_box(float middle, float half, LONG &from, LONG &to) noexcept {
    const auto pixel = [](float v) { return static_cast<LONG>(std::clamp(std::round(v), -30000.0f, 30000.0f)); };
    from = pixel(middle - half);
    to = std::max(pixel(middle + half), from + 1);
}
bool fade_constants(const Dx12Batch &batch, const GeViewFade &f, std::uint32_t logical_width, std::uint32_t logical_height,
                    float width, float height, Dx12FadeConstants &out, D3D12_RECT &box) noexcept {
    Dx12Batch flat = batch;
    flat.transform.model_to_clip = batch.transform.view_to_clip;
    const Dx12TransformConstants t = make_transform_constants(flat, logical_width, logical_height);
    const float away = -f.centre[2], a = t.row0[0], b = t.row0[2], c = t.row1[2], d = t.row1[1];
    if (std::fabs(t.row3[2] + 1.0f) > 1e-3f || std::fabs(t.row3[3]) > 1e-3f || !(away > 1.0f) || std::fabs(a) < 1e-6f || std::fabs(d) < 1e-6f) return false;
    fade_box(((a * f.centre[0] + b * f.centre[2]) / away + 1.0f) * width * 0.5f,
             std::fabs(a) * f.half_width * width * 0.5f / away, box.left, box.right);
    fade_box((1.0f - (d * f.centre[1] + c * f.centre[2]) / away) * height * 0.5f,
             std::fabs(d) * f.half_height * height * 0.5f / away, box.top, box.bottom);
    out.screen[0] = static_cast<float>(box.left + box.right) * 0.5f;
    out.screen[1] = static_cast<float>(box.top + box.bottom) * 0.5f;
    out.screen[2] = away - f.before;
    out.shape[0] = 2.0f / static_cast<float>(box.right - box.left);
    out.shape[1] = 2.0f / static_cast<float>(box.bottom - box.top);
    // His feet: straight down from the middle by as much as that is over them.
    const float over = f.centre[0] * f.up[0] + f.centre[1] * f.up[1] + f.centre[2] * f.up[2] - f.ground;
    const float feet[3] = {f.centre[0] - over * f.up[0], f.centre[1] - over * f.up[1], f.centre[2] - over * f.up[2]};
    out.shape[2] = feet[2] < -1.0f ? ((1.0f - (d * feet[1] + c * feet[2]) / -feet[2]) * height * 0.5f - out.screen[1]) * out.shape[1] : 1.0f;
    out.shape[3] = f.strength;
    // x = distance * (screen x + b) / a, and y alike.
    out.ground[0] = 2.0f * f.up[0] / (width * a);
    out.ground[1] = -2.0f * f.up[1] / (height * d);
    out.ground[2] = f.up[0] * (b - 1.0f) / a + f.up[1] * (1.0f + c) / d - f.up[2];
    out.ground[3] = -f.ground;
    return std::isfinite(out.screen[0]) && std::isfinite(out.screen[1]) && std::isfinite(out.ground[2]);
}

bool ge_gpu_backend_finish_color_frame(std::uint64_t vblank) noexcept {
    Dx12GeState &s = state();
    if (!s.replaying) s.current_vblank = vblank;
    // The picture kept for one between is the one on screen, until anything new.
    if (!s.replaying && (g_cpu_presentation || !s.batches.empty() || s.display_framebuffer != s.presented_framebuffer))
        s.between_saved.valid = false;
    if (!s.enabled || !s.device) {
        clear_accumulation(s);
        ++s.frame_epoch;
        return false;
    }
    if (g_cpu_presentation) {
        // The guest framebuffer is authoritative: give the window back to the
        // CPU presentation path immediately and drop this frame's GPU work.
        s.direct_present_ok = false;
        s.presented_framebuffer = 0u;
        clear_accumulation(s);
        ++s.frame_epoch;
        return false;
    }
    if ((s.vertices.empty() && s.packed_0115_vertices.empty() && s.skin_refs.empty()) || s.batches.empty()) {
        static const bool flip_present = [] {
            const char *v = std::getenv("PSPRECOMP_FLIP_PRESENT");
            return v == nullptr || std::atoi(v) != 0;
        }();
        // With smooth mouse look on, the host presents (reprojected or not)
        // through ge_gpu_backend_present_displayed / reproject_displayed_frame.
        if (flip_present && !s.reprojection_enabled && s.batches.empty() && s.vertices.empty() &&
            s.packed_0115_vertices.empty() && s.skin_refs.empty() && s.display_framebuffer != s.presented_framebuffer &&
            present_display_only(s)) {
            ++s.frame_epoch;
            return true;
        }
        if (++s.missed_display_intervals > 4u) {
            s.direct_present_ok = false;
            s.presented_framebuffer = 0u;
        }
        clear_accumulation(s);
        ++s.frame_epoch;
        return false;
    }

    const std::size_t vertex_bytes = s.vertices.size() * sizeof(Dx12UploadVertex);
    const std::size_t packed_offset = (vertex_bytes + 3u) & ~std::size_t{3u};
    const std::size_t packed_bytes = s.packed_0115_vertices.size();
    const std::size_t skin_refs_offset = (packed_offset + packed_bytes + 15u) & ~std::size_t{15u};
    const std::size_t skin_refs_bytes = s.skin_refs.size() * sizeof(std::uint32_t);
    const std::size_t skin_data_offset = (skin_refs_offset + skin_refs_bytes + 15u) & ~std::size_t{15u};
    const std::size_t skin_data_bytes = (s.skin_data.size() + 15u) & ~std::size_t{15u};
    const std::size_t index_offset = skin_data_offset + skin_data_bytes;
    const std::size_t index_bytes = s.indices.size() * sizeof(std::uint32_t);
    const std::size_t bytes = index_offset + index_bytes;
    if (bytes > kGeometryUploadCapacity) {
        ++s.report.game_vertex_overflows;
        clear_accumulation(s);
        ++s.frame_epoch;
        return false;
    }

    // Targets are registered once in ge_gpu_backend_record_draw(). Stage 44.6
    // repeated the same unordered_map/resource checks for every batch here,
    // doubling hot frontend bookkeeping before command recording even began.
    Dx12FramebufferTarget *display_target = find_framebuffer_target(s, s.display_framebuffer);

    // A picture between that is still being drawn when the game's next one is
    // ready holds that one up. Twice in 30: none for five seconds, then ten...
    if (s.picture_turn != nullptr && !s.replaying && s.fence != nullptr) {
        if (s.between_pause != 0u) --s.between_pause;
        if (s.between_fence != 0u) {
            ++s.between_since_miss;
            if (s.fence->GetCompletedValue() < s.between_fence) {
                s.between_misses = s.between_since_miss <= 30u ? s.between_misses + 1u : 1u;
                s.between_since_miss = 0u;
                if (s.between_misses >= 2u) {
                    s.between_misses = 0u;
                    s.between_pause = s.between_pause_length / 2u;
                    s.between_pause_length = std::min(s.between_pause_length * 2u, 4800u);
                    runtime_log_line("the GPU is behind: no pictures between for " + std::to_string(s.between_pause / 30u) + " s");
                    std::fprintf(stderr, "[shown] the GPU is behind: no pictures between for %u s\n", s.between_pause / 30u);
                }
            } else if (s.between_since_miss > 1800u) s.between_pause_length = 300u;
            s.between_fence = 0u;
        }
    }

    Dx12FrameResources &frame = s.frames[s.frame_cursor];
    std::string error;
    const bool uploaded = !s.pending_texture_keys.empty();
    const auto ft0 = std::chrono::steady_clock::now(); auto ft1 = ft0, ft2 = ft0, ft3 = ft0;
    if (!wait_for_fence(s, frame.fence_value, error)) {
        runtime_log_error("dx12 ge frame wait", error);
        clear_accumulation(s);
        return false;
    }
    ft1 = std::chrono::steady_clock::now();
    frame.transient_resources.clear();
    frame.texture_upload_cursor = 0u;
    if (frame.mapped_upload == nullptr ||
        (s.texture_upload_ring_enabled && frame.mapped_texture_upload == nullptr)) {
        runtime_log_error("dx12 ge", "frame upload arena is not mapped");
        clear_accumulation(s);
        return false;
    }
    // A replayed frame was saved after this scaling; scaling again would compound.
    for (const Dx12Batch &batch : s.batches) {
        if (s.replaying) break;
        float scale_u = 1.0f, scale_v = 1.0f;
        if (batch.hardware_transform || !feedback_uv_scale(s, batch, scale_u, scale_v)) continue;
        const std::size_t end = std::min<std::size_t>(
            s.vertices.size(), static_cast<std::size_t>(batch.first_vertex) + batch.vertex_count);
        for (std::size_t i = batch.first_vertex; i < end; ++i) {
            s.vertices[i].u *= scale_u;
            s.vertices[i].v *= scale_v;
        }
    }
    if (s.reprojection_enabled && !s.replaying) save_frame_for_reprojection(s);
    // The mouse as it is now, not as it was when the game sent the list. (After
    // the wait above, which would age it.)
    if (!s.replaying && (s.picture_fade == nullptr || !s.picture_fade(s.fade))) s.fade = {};
    if (s.picture_look != nullptr && !s.replaying) {
        GePictureLook look;
        s.look = s.picture_look(look, s.look_world) ? look : GePictureLook{};
        if (!ensure_picture_look(s)) s.look = {};   // made at the first picture, not in play
        if (shade_wanted(s.look) && !ensure_picture_shade(s)) s.look.shade = s.look.fires = s.look.sun = 0.0f;
        const auto sunrise = std::chrono::steady_clock::now();
        follow_sun(s);
        s.look_counts.sun_us += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - sunrise).count());
        const auto began = std::chrono::steady_clock::now();
        follow_scene_lights(s);
        s.look_counts.lights_us += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - began).count());
    }
    if (std::array<float, 16> turn; s.picture_turn != nullptr && !s.replaying && s.picture_turn(false, turn)) {
        turn_scene(s.batches, turn);
        turn_fade(s.fade, turn);
        turn_lights(s.lights, turn);
        turn_sun(s.sun, turn);
    }
    // PSPRECOMP_DX12_FRAME_TRACE=<vblank>: dump every batch of the first frame
    // finished at or after that vblank.
    static const std::uint64_t trace_vblank = [] {
        const char *text = std::getenv("PSPRECOMP_DX12_FRAME_TRACE");
        return text != nullptr ? std::strtoull(text, nullptr, 10) : 0ull;
    }();
    static bool trace_done = false;
    // PSPRECOMP_DX12_FRAME_TRACE_FILE=<path>: creating that file traces the
    // next frame (the file is deleted), for live sessions.
    static const char *trace_file = std::getenv("PSPRECOMP_DX12_FRAME_TRACE_FILE");
    bool trace_now = false;
    static std::uint32_t trace_poll = 0u;
    if (trace_file != nullptr && ++trace_poll % 20u == 0u) {
        std::error_code ignored;
        if (std::filesystem::remove(trace_file, ignored)) trace_now = true;
    }
    // A watched model's place on screen (ge_gpu_backend_watch_model).
    {
        ModelWatch &w = model_watch();
        const std::lock_guard<std::mutex> guard(w.mutex);
        if (w.lengths[0] > 0.0f)
            for (const Dx12Batch &batch : s.batches) {
                if (!batch.hardware_transform || batch.draw.through) continue;
                const auto &mv = batch.transform.model_to_view;
                bool match = true;
                for (int k = 0; k < 3 && match; ++k) {
                    const float l = std::sqrt(mv[4 * k] * mv[4 * k] + mv[4 * k + 1] * mv[4 * k + 1] + mv[4 * k + 2] * mv[4 * k + 2]);
                    match = std::fabs(l - w.lengths[k]) <= 1e-3f * w.lengths[k];
                }
                if (!match) continue;
                const GeGpuHardwareTransform &t = batch.transform;
                w.seen.model_to_clip = t.model_to_clip;
                w.seen.viewport_scale_x = t.viewport_scale_x;
                w.seen.viewport_scale_y = t.viewport_scale_y;
                w.seen.viewport_center_x = t.viewport_center_x;
                w.seen.viewport_center_y = t.viewport_center_y;
                w.seen.viewport_offset_x = t.viewport_offset_x;
                w.seen.viewport_offset_y = t.viewport_offset_y;
                w.seen.vblank = vblank;
                w.found = true;
                break;
            }
    }
    if (trace_now || (trace_vblank != 0u && !trace_done && vblank >= trace_vblank)) {
        trace_done = true;
        std::cerr << "[frame-trace] vblank=" << vblank << " display=0x" << std::hex
                  << s.display_framebuffer << std::dec << " batches=" << s.batches.size() << " srv=" << s.next_srv
                  << " samplers=" << s.next_sampler << " textures=" << s.textures.size() << " cache_bytes=" << s.texture_cache_bytes
                  << " sharp=" << s.sharp.alive << " sharp_bytes=" << s.sharp.bytes
                  << " pending=" << s.pending_texture_keys.size() << " free_srv=" << s.free_texture_srvs.size()
                  << " evicted=" << s.report.evicted_textures << " rejected=" << s.report.rejected_texture_decodes
                  << " hits=" << s.report.texture_cache_hits << " uploads=" << s.report.decoded_texture_uploads
                  << " packed_bytes=" << s.packed_0115_vertices.size() << "\n";
        for (const Dx12Batch &batch : s.batches) {
            const Dx12FramebufferTarget *t = find_framebuffer_target(s, batch.draw.framebuffer_address);
            std::cerr << "  fb=0x" << std::hex << (batch.draw.framebuffer_address & 0x001FFFF0u)
                      << std::dec << " log=" << (t ? t->logical_width : 0u) << 'x'
                      << (t ? t->logical_height : 0u) << " hw=" << batch.hardware_transform
                      << " clear=" << batch.draw.clear_mode << " blend=" << batch.draw.blend_enabled
                      << " tex=" << std::hex << (batch.draw.texture_enabled ? batch.draw.texture_address : 0u)
                      << std::dec << ' ' << batch.draw.texture_width << 'x' << batch.draw.texture_height
                      << " fbk=" << batch.framebuffer_feedback << " n=" << batch.vertex_count
                      << " sc=" << batch.draw.scissor_x0 << ',' << batch.draw.scissor_y0 << '-'
                      << batch.draw.scissor_x1 << ',' << batch.draw.scissor_y1
                      << " fmt=" << batch.draw.framebuffer_format << " eq=" << batch.draw.blend_equation
                      << " src=" << batch.draw.blend_source_factor << " dst=" << batch.draw.blend_dest_factor
                      << std::hex << " fix=" << batch.draw.blend_fix_source << '/' << batch.draw.blend_fix_dest
                      << " tfx=" << batch.draw.texture_function << " tcc=" << batch.draw.texture_use_alpha
                      << " at=" << batch.draw.alpha_test_enabled << '/' << batch.draw.alpha_function << '/'
                      << batch.draw.alpha_reference << " pmsk=" << batch.draw.color_write_mask
                      << " st=" << batch.draw.stencil_test_enabled << '/' << batch.draw.stencil_function
                      << '/' << batch.draw.stencil_reference << '/' << batch.draw.stencil_mask
                      << " sop=" << batch.draw.stencil_op_fail << batch.draw.stencil_op_zfail
                      << batch.draw.stencil_op_zpass
                      << " clr=" << batch.draw.clear_color << batch.draw.clear_alpha << batch.draw.clear_depth
                      << " rgba0=" << (batch.vertex_count != 0u && !batch.hardware_transform &&
                                        batch.first_vertex < s.vertices.size()
                                        ? s.vertices[batch.first_vertex].rgba : 0u) << std::dec
                      << " dt=" << batch.draw.depth_test_enabled << '/' << batch.draw.depth_function
                      << '/' << batch.draw.depth_write_enabled << " mark=" << batch.draw.mark
                      << " fades=" << (s.fade.strength > 0.0f && fades_in_the_way(batch))
                      << " thr=" << batch.draw.through << " view=" << batch.transform.view[0] << "," << batch.transform.view[2]
                      << "," << batch.transform.view[9] << "," << batch.transform.view[11];
            if (batch.first_vertex + batch.vertex_count <= s.vertices.size() && !batch.packed_0115 && !batch.skin) {
                float zmin = 1e30f, zmax = -1e30f, wmin = 1e30f, wmax = -1e30f, xmin = 1e30f, xmax = -1e30f, ymin = 1e30f, ymax = -1e30f;
                std::uint32_t amin = 255u, amax = 0u, cor = 0u, cand = 0xFFFFFFFFu;
                for (std::uint32_t i = 0u; i < batch.vertex_count; ++i) {
                    const Dx12UploadVertex &v = s.vertices[batch.first_vertex + i];
                    zmin = std::min(zmin, v.z); zmax = std::max(zmax, v.z);
                    wmin = std::min(wmin, v.w); wmax = std::max(wmax, v.w);
                    xmin = std::min(xmin, v.x); xmax = std::max(xmax, v.x); ymin = std::min(ymin, v.y); ymax = std::max(ymax, v.y);
                    amin = std::min<std::uint32_t>(amin, v.rgba >> 24u); amax = std::max<std::uint32_t>(amax, v.rgba >> 24u); cor |= v.rgba; cand &= v.rgba;
                }
                std::cerr << " z=" << zmin << ".." << zmax << " w=" << wmin << ".." << wmax << " x=" << xmin << ".." << xmax << " y=" << ymin << ".." << ymax << " a=" << amin << ".." << amax << std::hex << " rgba_or=" << cor << " rgba_and=" << cand << std::dec;
            }
            if (!batch.hardware_transform && batch.vertex_count != 0u &&
                batch.first_vertex + batch.vertex_count <= s.vertices.size()) {
                const Dx12UploadVertex &a = s.vertices[batch.first_vertex];
                const Dx12UploadVertex &b = s.vertices[batch.first_vertex + batch.vertex_count - 1u];
                std::cerr << " v0=(" << a.x << ',' << a.y << " uv " << a.u << ',' << a.v << ")"
                          << " vN=(" << b.x << ',' << b.y << " uv " << b.u << ',' << b.v << ")";
            }
            // Hashes of each batch's draw state, transform, vertices and indices (padding
            // included), and the transform's raw words: diff two traces to find the batch
            // that differs (LEARNINGS 2026-12-19, the cloud ring that hid the hunter).
            {
                auto fnv = [](const void *p, std::size_t n, std::uint64_t h = 1469598103934665603ull) {
                    const auto *b = static_cast<const unsigned char *>(p);
                    for (std::size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
                    return h;
                };
                std::uint64_t hv = 0, hi = 0;
                if (!batch.packed_0115 && !batch.skin && batch.first_vertex + batch.vertex_count <= s.vertices.size())
                    hv = fnv(s.vertices.data() + batch.first_vertex, sizeof(Dx12UploadVertex) * batch.vertex_count);
                if (batch.indexed && batch.first_index + batch.index_count <= s.indices.size())
                    hi = fnv(s.indices.data() + batch.first_index, sizeof(s.indices[0]) * batch.index_count);
                std::cerr << std::hex << " H_draw=" << fnv(&batch.draw, sizeof batch.draw) << " H_xf=" << fnv(&batch.transform, sizeof batch.transform)
                          << " H_v=" << hv << " H_i=" << hi << std::dec;
                if (batch.hardware_transform) {
                    std::uint32_t words[sizeof(GeGpuHardwareTransform) / 4];
                    std::memcpy(words, &batch.transform, sizeof words);
                    std::cerr << std::hex << " XW=";
                    for (std::size_t k = 0; k < sizeof words / 4; ++k) std::cerr << words[k] << ",";
                    std::cerr << std::dec;
                }
            }
            if (batch.hardware_transform) {
                const GeGpuHardwareTransform &t = batch.transform;
                std::cerr << " vp=" << t.viewport_scale_x << ',' << t.viewport_scale_y << ',' << t.viewport_scale_z
                          << '/' << t.viewport_center_x << ',' << t.viewport_center_y << ',' << t.viewport_center_z
                          << " fog=" << t.fog_end << ',' << t.fog_slope << (batch.draw.fog_enabled ? " on 0x" : " off 0x") << std::hex << batch.draw.fog_color << std::dec << " dclip=" << t.depth_clip_enabled
                          << " cull=" << t.cull_enabled << " m2c=";
                for (int k = 0; k < 16; ++k) std::cerr << t.model_to_clip[k] << (k == 15 ? "" : ",");
            }
            // The mesh of a small thing drawn over the scene (a round shadow, a puff), in halves of
            // a word: u v colour x y z as the game stores them. First its record: flags and colour.
            std::cerr << " kind=" << (batch.packed_0115 ? "packed" : batch.skin ? "skin" : "plain");
            if (batch.skin && !batch.draw.depth_write_enabled && batch.vertex_count <= 600u && (std::size_t{batch.first_vertex} + batch.vertex_count) * 2u <= s.skin_refs.size()) {
                const auto word = [&](std::size_t at) { std::uint32_t v = 0u; if (at + 4u <= s.skin_data.size()) std::memcpy(&v, s.skin_data.data() + at, 4u); return v; };
                const std::uint32_t record = s.skin_refs[2u * batch.first_vertex], end = word(record + 4u) >> 24u;
                std::cerr << " record=" << std::hex << word(record) << ',' << word(record + 4u) << ',' << word(record + 12u) << std::dec << " mesh=";
                for (std::uint32_t i = 0u; i < batch.vertex_count; ++i) {
                    const std::size_t at = s.skin_refs[2u * (batch.first_vertex + i) + 1u];
                    for (std::uint32_t k = 0u; k < end + 6u; k += 2u) std::cerr << static_cast<std::int16_t>(word((at + k) & ~std::size_t{3u}) >> (((at + k) & 2u) * 8u)) << ' ';
                    std::cerr << ';';
                }
            }
            std::cerr << "\n";
        }
    }
    if (vertex_bytes != 0u)
        std::memcpy(frame.mapped_upload, s.vertices.data(), vertex_bytes);
    if (packed_bytes != 0u)
        std::memcpy(frame.mapped_upload + packed_offset, s.packed_0115_vertices.data(), packed_bytes);
    if (skin_refs_bytes != 0u)
        std::memcpy(frame.mapped_upload + skin_refs_offset, s.skin_refs.data(), skin_refs_bytes);
    if (skin_data_bytes != 0u) {
        std::memcpy(frame.mapped_upload + skin_data_offset, s.skin_data.data(), s.skin_data.size());
        // This frame slot's fence was waited above, so its view is free to rewrite.
        if (frame.skin_srv_index == 0u && s.next_srv < kSrvCapacity) frame.skin_srv_index = s.next_srv++;
        if (frame.skin_srv_index != 0u) {
            D3D12_SHADER_RESOURCE_VIEW_DESC view{};
            view.Format = DXGI_FORMAT_R32_TYPELESS;
            view.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            view.Buffer.FirstElement = skin_data_offset / 4u;
            view.Buffer.NumElements = static_cast<UINT>(skin_data_bytes / 4u);
            view.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
            s.device->CreateShaderResourceView(frame.upload_buffer.Get(), &view, srv_cpu(s, frame.skin_srv_index));
        }
    }
    if (index_bytes != 0u)
        std::memcpy(frame.mapped_upload + index_offset, s.indices.data(), index_bytes);
    const auto ftc = std::chrono::steady_clock::now();

    bool direct_possible = false;
    if (s.native_window != nullptr) {
        std::string present_error;
        direct_possible = ensure_swapchain(s, present_error);
        if (!direct_possible && !present_error.empty())
            runtime_log_error("dx12 ge swapchain", present_error);
    }

    HRESULT hr = frame.allocator->Reset();
    if (FAILED(hr)) {
        runtime_log_error("dx12 ge", hr_text(hr, "CommandAllocator::Reset"));
        clear_accumulation(s);
        return false;
    }
    hr = s.list->Reset(frame.allocator.Get(), nullptr);
    if (FAILED(hr)) {
        runtime_log_error("dx12 ge", hr_text(hr, "CommandList::Reset"));
        clear_accumulation(s);
        return false;
    }

    record_pending_texture_uploads(s, frame);
    record_sharp_textures(s, frame);

    const D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(s.target_width),
                                  static_cast<float>(s.target_height), 0.0f, 1.0f};
    s.list->RSSetViewports(1u, &viewport);
    const D3D12_VERTEX_BUFFER_VIEW vb{
        frame.upload_buffer->GetGPUVirtualAddress(), static_cast<UINT>(vertex_bytes),
        static_cast<UINT>(sizeof(Dx12UploadVertex))};
    const D3D12_VERTEX_BUFFER_VIEW packed_vb{
        frame.upload_buffer->GetGPUVirtualAddress() + packed_offset,
        static_cast<UINT>(packed_bytes), 10u};
    const D3D12_VERTEX_BUFFER_VIEW skin_vb{
        frame.upload_buffer->GetGPUVirtualAddress() + skin_refs_offset,
        static_cast<UINT>(skin_refs_bytes), 8u};
    D3D12_INDEX_BUFFER_VIEW ib{};
    if (index_bytes != 0u) {
        ib.BufferLocation = frame.upload_buffer->GetGPUVirtualAddress() + index_offset;
        ib.SizeInBytes = static_cast<UINT>(index_bytes);
        ib.Format = DXGI_FORMAT_R32_UINT;
        s.list->IASetIndexBuffer(&ib);
    }
    s.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    s.list->SetGraphicsRootSignature(s.root_signature.Get());
    ID3D12DescriptorHeap *descriptor_heaps[]{s.srv_heap.Get(), s.sampler_heap.Get()};
    s.list->SetDescriptorHeaps(2u, descriptor_heaps);
    if (s.sun.on && !s.replaying) {
        const auto sunrise = std::chrono::steady_clock::now();
        record_sun_maps(s, frame, vb, skin_vb, ib);
        s.look_counts.sun_us += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - sunrise).count());
        s.list->RSSetViewports(1u, &viewport);
        s.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        if (index_bytes != 0u) s.list->IASetIndexBuffer(&ib);
    }

    ID3D12PipelineState *active_pipeline = nullptr;
    std::uint64_t active_pipeline_key = std::numeric_limits<std::uint64_t>::max();
    Dx12FramebufferTarget *current_target = nullptr;
    std::uint32_t current_address = 0xFFFFFFFFu;
    std::uint32_t executed_batches = 0u;
    std::uint32_t bound_srv = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t bound_sampler = std::numeric_limits<std::uint32_t>::max();
    Dx12TransformConstants active_transform{};
    bool active_transform_valid = false;
    Dx12PixelConstants active_pixel{};
    bool active_pixel_valid = false;
    Dx12FadeConstants active_fade{};
    bool active_fade_valid = false;
    D3D12_RECT active_scissor{};
    bool active_scissor_valid = false;
    std::uint32_t active_blend_fix = std::numeric_limits<std::uint32_t>::max();
    bool active_packed_0115 = false;
    bool active_skin = false;
    bool active_vertex_layout_valid = false;
    D3D12_PRIMITIVE_TOPOLOGY active_topology = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
    bool touched_display = false;
    const CloudCameraCandidate *cloud_camera = select_cloud_camera(s);
    const CloudShaderConstants clouds = cloud_present_constants(s);
    const std::uint32_t cloud_target_address = cloud_camera != nullptr
        ? cloud_camera->target : 0u;
    bool clouds_injected = false;
    // Mod meshes go into the scene target once its world is drawn, before
    // the weapon, the depth clear and the HUD (mod_render_dx12.inl).
    const ModCamera mod_camera = s.between_replay ? ModCamera{} : mod_find_camera(s);
    bool mod_scene_seen = false;
    bool mod_injected = s.between_replay;
    const auto inject_mod_world = [&]() {
        mod_injected = true;
        Dx12FramebufferTarget *mod_target = find_framebuffer_target(s, mod_camera.target);
        if (mod_target == nullptr || !mod_target->color || !mod_target->depth) return;
        if (current_target != mod_target) {
            if (current_target != nullptr)
                resolve_target_for_sampling(s, *current_target, false);
            prepare_target_for_render(s, *mod_target);
            const D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_cpu(s, mod_target->rtv_index);
            const D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsv_cpu(s, mod_target->dsv_index);
            s.list->OMSetRenderTargets(1u, &rtv, FALSE, &dsv);
            current_target = mod_target;
            current_address = mod_camera.target;
        }
        mod_record_world(s, mod_camera, *mod_target);
        active_pipeline = nullptr;
        active_pipeline_key = std::numeric_limits<std::uint64_t>::max();
        bound_srv = bound_sampler = std::numeric_limits<std::uint32_t>::max();
        active_transform_valid = false;
        active_pixel_valid = false;
        active_fade_valid = false;
        active_scissor_valid = false;
        active_blend_fix = std::numeric_limits<std::uint32_t>::max();
        active_vertex_layout_valid = false;
        active_topology = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
        if (index_bytes != 0u) s.list->IASetIndexBuffer(&ib);
        s.list->RSSetViewports(1u, &viewport);
    };
    // The picture's look: once, after a clear and a 3D scene, before what is flat.
    const bool look_asked = s.picture_look != nullptr;
    bool look_cleared = false, look_world = false, look_flat_first = false, look_done = false;
    // Its shadows, after the last solid thing: what comes then lies over them.
    std::size_t last_solid = 0u;   // from 1
    if (look_asked && s.look.on && (s.look.shade > 0.0f || !s.lights.empty() || s.sun.on))
        for (std::size_t k = scene_batches(s).size(); k > 0u && last_solid == 0u; --k)
            if ((s.batches[k - 1u].draw.framebuffer_address & 0x001FFFF0u) == s.display_framebuffer && solid_in_the_scene(s.batches[k - 1u])) last_solid = k;
    bool shade_done = last_solid == 0u;
    const auto forget_state = [&]() {
        s.list->SetGraphicsRootSignature(s.root_signature.Get());
        active_pipeline = nullptr;
        active_pipeline_key = std::numeric_limits<std::uint64_t>::max();
        bound_srv = bound_sampler = std::numeric_limits<std::uint32_t>::max();
        active_transform_valid = false;
        active_pixel_valid = false;
        active_fade_valid = false;
        active_scissor_valid = false;
        active_blend_fix = std::numeric_limits<std::uint32_t>::max();
        active_vertex_layout_valid = false;
        active_topology = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
        s.list->RSSetViewports(1u, &viewport);
    };
    const auto give_shade = [&]() {
        shade_done = true;
        if (!look_cleared || look_flat_first || look_done) return;
        if (!record_picture_shade(s, *current_target, s.batches[last_solid - 1u])) return;
        if (!s.between_replay) ++s.look_counts.shaded;
        forget_state();
    };
    // The round shadows of large creatures: on the ground, in place of the game's cards.
    thread_local std::vector<GroundCard> ground_cards;
    ground_cards.clear();
    GroundTimes ground = look_asked && s.look.on && s.look.ground_shadow != 0u && ensure_ground_shadow(s) ? find_ground_cards(s, ground_cards) : GroundTimes{};
    // Before draw `next` (from 1). True: that is one of the cards, and it is on the ground already.
    const auto give_ground = [&](std::size_t next) {
        if (ground.step == 0 && next >= ground.first_body) {
            if (!aim_ground_cards(s, *current_target, s.batches[ground.first_body - 1u], ground_cards)) { ground_cards.clear(); return false; }
            record_ground_distances(s, *current_target, ground_cards, 0u);
            ground.step = 1;
            forget_state();
        }
        if (ground.step == 1 && next > ground.last_solid) {
            record_ground_distances(s, *current_target, ground_cards, 1u);
            ground.step = 2;
            forget_state();
        }
        if (ground.step == 2 && next >= ground_cards.front().batch) {
            const std::size_t laid = record_ground_shadows(s, *current_target, ground_cards);
            if (!s.between_replay) s.look_counts.on_ground += laid;
            ground.step = 3;
            forget_state();
        }
        return ground.step == 3 && std::any_of(ground_cards.begin(), ground_cards.end(), [&](const GroundCard &c) { return c.batch == next; });
    };
    const auto give_look = [&]() {
        look_done = true;
        if (!s.look.on || !record_picture_look(s, *current_target)) return;
        ++(s.between_replay ? s.look_counts.between : s.look_counts.lit);
        forget_state();
    };
    bool cloud_depth_writing_world_seen = false;
    static bool cloud_trace_done = false;
    const bool trace_cloud_frame = !cloud_trace_done && cloud_camera != nullptr;
    std::size_t cloud_batch_index = 0u;
    if (trace_cloud_frame) {
        std::ostringstream line;
        line << "CLOUD_TRACE build=temporal-fading-v4 frame=" << s.frame_epoch
             << " selected=0x" << std::hex << cloud_target_address
             << " display=0x" << s.display_framebuffer << std::dec
             << " batches=" << s.batches.size();
        runtime_log_line(line.str());
    }

    constexpr float black[4]{0.0f, 0.0f, 0.0f, 1.0f};
    for (const Dx12Batch &batch : s.batches) {
        const std::uint32_t address = batch.draw.framebuffer_address & 0x001FFFF0u;
        const bool cloud_target_batch = address == cloud_target_address;
        if (trace_cloud_frame && (cloud_target_batch || address == s.display_framebuffer)) {
            std::ostringstream line;
            line << "CLOUD_BATCH i=" << cloud_batch_index << " target=0x" << std::hex
                 << address << std::dec << " clear=" << batch.draw.clear_mode
                 << " depth_test=" << batch.draw.depth_test_enabled
                 << " depth_write=" << batch.draw.depth_write_enabled
                 << " blend=" << batch.draw.blend_enabled
                 << " alpha_test=" << batch.draw.alpha_test_enabled
                 << " feedback=" << batch.framebuffer_feedback;
            runtime_log_line(line.str());
        }
        // Captured VCS frame: opaque/alpha-tested world geometry is the run
        // with depth writes (batches 2..92); FadingEntities starts at the first
        // depth-tested draw without depth writes (batch 93). Blend and alpha
        // test stay enabled throughout and cannot identify this boundary.
        if (cloud_target_batch && !batch.draw.clear_mode &&
            batch.draw.depth_test_enabled && batch.draw.depth_write_enabled)
            cloud_depth_writing_world_seen = true;
        const bool fading_entities_boundary = cloud_target_batch &&
            cloud_depth_writing_world_seen && !batch.draw.clear_mode &&
            batch.draw.depth_test_enabled && !batch.draw.depth_write_enabled;
        if (!clouds_injected && cloud_camera != nullptr &&
            fading_entities_boundary) {
            if (trace_cloud_frame) {
                runtime_log_line("CLOUD_INJECT before_batch=" +
                                 std::to_string(cloud_batch_index) +
                                 " reason=fading_entities");
            }
            if (Dx12FramebufferTarget *cloud_target =
                    find_framebuffer_target(s, cloud_target_address);
                cloud_target != nullptr && cloud_target->color && cloud_target->depth) {
                if (current_target != nullptr && current_target != cloud_target)
                    resolve_target_for_sampling(s, *current_target, false);
                record_clouds_into_world_target(s, *cloud_target, clouds);
                // The cloud passes use their own 62-DWORD root layout. Restore
                // the GE layout before recording the first FadingEntities draw;
                // all cached bindings below are invalidated and repopulated.
                s.list->SetGraphicsRootSignature(s.root_signature.Get());
                current_target = cloud_target;
                current_address = cloud_target_address;
                clouds_injected = true;
                active_pipeline = nullptr;
                active_pipeline_key = std::numeric_limits<std::uint64_t>::max();
                bound_srv = bound_sampler = std::numeric_limits<std::uint32_t>::max();
                active_transform_valid = false;
                active_pixel_valid = false;
                active_fade_valid = false;
                active_scissor_valid = false;
                active_blend_fix = std::numeric_limits<std::uint32_t>::max();
                active_vertex_layout_valid = false;
                active_topology = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
            }
        }
        ++cloud_batch_index;
        // Debugging: PSPRECOMP_DX12_SKIP_BATCHES=first-last (1-based, as in the frame trace) draws none of them.
        static const std::pair<std::size_t, std::size_t> skip_batches = [] {
            std::pair<std::size_t, std::size_t> r{0u, 0u};
            if (const char *t = std::getenv("PSPRECOMP_DX12_SKIP_BATCHES")) {
                char *end = nullptr;
                r.first = std::strtoull(t, &end, 10);
                r.second = (end != nullptr && *end == '-') ? std::strtoull(end + 1, nullptr, 10) : r.first;
            }
            return r;
        }();
        if (cloud_batch_index >= skip_batches.first && cloud_batch_index <= skip_batches.second && skip_batches.first != 0u) continue;
        if (!mod_injected && mod_world_boundary(mod_camera, batch, mod_scene_seen)) inject_mod_world();
        if (mod_is_scene_batch(mod_camera, batch)) mod_scene_seen = true;
        // One between is drawn on a surface of its own; what the game drew aside
        // for it (shadows, reflections) is as the game left it.
        if (s.between_replay && address != s.display_framebuffer) continue;
        Dx12FramebufferTarget *target = address == current_address ? current_target
            : s.between_replay ? &s.between_target : find_framebuffer_target(s, address);
        if (target == nullptr || !target->color || !target->depth) continue;
        static const int skip_feedback = [] {
            const char *text = std::getenv("PSPRECOMP_DX12_SKIP_FEEDBACK");
            return text != nullptr ? std::atoi(text) : 0;
        }();
        if (batch.framebuffer_feedback &&
            (skip_feedback == 3 || (skip_feedback == 1 && address != 0x154000u) ||
             (skip_feedback == 2 && address == 0x154000u)))
            continue;

        if (current_target != target) {
            if (current_target != nullptr)
                resolve_target_for_sampling(s, *current_target, false);
            prepare_target_for_render(s, *target);
            const D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_cpu(s, target->rtv_index);
            const D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsv_cpu(s, target->dsv_index);
            s.list->OMSetRenderTargets(1u, &rtv, FALSE, &dsv);

            // PSP EDRAM is persistent. Offscreen colors survive across display
            // intervals and are only initialized once; the displayed surface is
            // cleared once per interval to retain the stable Stage 44.4 behavior.
            const bool first_ever_use = target->last_render_epoch == 0u;
            const bool first_use_this_frame = target->last_render_epoch != s.frame_epoch;
            if (first_use_this_frame) {
                static const bool clear_display = std::getenv("PSPRECOMP_DX12_CLEAR_DISPLAY") != nullptr;
                if (first_ever_use || (clear_display && address == s.display_framebuffer))
                    s.list->ClearRenderTargetView(rtv, black, 0u, nullptr);
                s.list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0u, 0u, nullptr);
                target->last_render_epoch = s.frame_epoch;
            }
            current_target = target;
            current_address = address;
            bound_srv = std::numeric_limits<std::uint32_t>::max();
            bound_sampler = std::numeric_limits<std::uint32_t>::max();
        }

        if (address == s.display_framebuffer) touched_display = true;
        if (!shade_done && cloud_batch_index > last_solid && address == s.display_framebuffer) give_shade();
        if (!ground_cards.empty() && address == s.display_framebuffer && give_ground(cloud_batch_index)) continue;
        if (look_asked && !look_done && address == s.display_framebuffer) {
            if (batch.draw.clear_mode) {   // one for the depth alone, or later: not a new picture
                if (batch.draw.clear_color && !look_world && !look_flat_first) look_cleared = true;
            } else if (turned_with_the_view(batch)) {
                look_world = true;
            } else if (batch.draw.through) {
                if (!look_world) look_flat_first = true;
                else if (look_cleared && !look_flat_first) give_look();
            }
        }

        const D3D12_PRIMITIVE_TOPOLOGY topology =
            batch.hardware_transform && batch.transform.primitive == 4u
                ? D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP
                : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
        if (topology != active_topology) {
            s.list->IASetPrimitiveTopology(topology);
            active_topology = topology;
        }

        if (batch.skin && frame.skin_srv_index == 0u) continue;  // no view: cannot draw it
        if (!active_vertex_layout_valid || active_packed_0115 != batch.packed_0115 || active_skin != batch.skin) {
            const D3D12_VERTEX_BUFFER_VIEW &active_vb = batch.skin ? skin_vb : batch.packed_0115 ? packed_vb : vb;
            s.list->IASetVertexBuffers(0u, 1u, &active_vb);
            active_packed_0115 = batch.packed_0115;
            active_skin = batch.skin;
            active_vertex_layout_valid = true;
        }
        // Set for every skin batch: mod and cloud passes rebind root signatures.
        if (batch.skin) s.list->SetGraphicsRootDescriptorTable(4u, srv_gpu(s, frame.skin_srv_index));

        const bool batch_cull = batch.hardware_transform && batch.transform.cull_enabled;
        const bool batch_accept_ccw = batch_cull && batch.transform.accept_counter_clockwise;
        Dx12FadeConstants fade;
        D3D12_RECT fade_rect{};
        const bool fades = s.fade.strength > 0.0f && current_target != nullptr && current_address == s.display_framebuffer && fades_in_the_way(batch) &&
            fade_constants(batch, s.fade, current_target->logical_width != 0u ? current_target->logical_width : kReferenceWidth,
                           current_target->logical_height != 0u ? current_target->logical_height : kReferenceHeight,
                           static_cast<float>(s.target_width), static_cast<float>(s.target_height), fade, fade_rect);
        if (fades && (!active_fade_valid || std::memcmp(&fade, &active_fade, sizeof fade) != 0)) {
            s.list->SetGraphicsRoot32BitConstants(3u, 11u, &fade, 5u);
            active_fade = fade;
            active_fade_valid = true;
        }
        const std::uint64_t batch_pipeline_key = pipeline_key(batch.draw) |
            fade_key(fades ? Dx12Fade::Around : Dx12Fade::None) |
            (batch.packed_0115 ? (std::uint64_t{1} << 63u) : 0u) |
            (batch.skin ? (std::uint64_t{1} << 60u) : 0u) |
            (batch_cull ? (std::uint64_t{1} << 62u) : 0u) |
            (batch_accept_ccw ? (std::uint64_t{1} << 61u) : 0u);
        if (active_pipeline == nullptr || batch_pipeline_key != active_pipeline_key) {
            ID3D12PipelineState *pipeline = pipeline_for(
                s, batch.draw, batch.packed_0115, batch_cull, batch_accept_ccw, error, batch.skin,
                fades ? Dx12Fade::Around : Dx12Fade::None);
            if (pipeline == nullptr) {
                runtime_log_error("dx12 ge pipeline", error);
                continue;
            }
            if (pipeline != active_pipeline)
                s.list->SetPipelineState(pipeline);
            active_pipeline = pipeline;
            active_pipeline_key = batch_pipeline_key;
        }

        std::uint32_t srv_index = 0u;
        std::uint32_t sampler_index = 0u;
        if (batch.draw.texture_enabled) {
            const std::uint32_t feedback_address = batch.feedback_address;
            Dx12FramebufferTarget *feedback = !batch.framebuffer_feedback ? nullptr
                : s.between_replay && feedback_address == s.display_framebuffer ? &s.between_target
                : find_framebuffer_target(s, feedback_address);
            if (feedback != nullptr && feedback->color) {
                sampler_index = ensure_sampler(s, batch.draw);
                if (feedback == current_target) {
                    // D3D12 cannot sample the target while it is bound for
                    // writing. Resolve MSAA first (if active), snapshot the
                    // single-sample image GPU->GPU, then resume rendering.
                    std::string feedback_error;
                    if (ensure_feedback_copy(s, *feedback, feedback_error)) {
                        resolve_target_for_sampling(s, *feedback, false);
                        transition(s.list.Get(), feedback->color.Get(), feedback->color_state,
                                   D3D12_RESOURCE_STATE_COPY_SOURCE);
                        feedback->color_state = D3D12_RESOURCE_STATE_COPY_SOURCE;
                        transition(s.list.Get(), feedback->feedback_copy.Get(), feedback->feedback_state,
                                   D3D12_RESOURCE_STATE_COPY_DEST);
                        feedback->feedback_state = D3D12_RESOURCE_STATE_COPY_DEST;
                        s.list->CopyResource(feedback->feedback_copy.Get(), feedback->color.Get());
                        transition(s.list.Get(), feedback->feedback_copy.Get(), feedback->feedback_state,
                                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                        feedback->feedback_state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                        transition(s.list.Get(), feedback->color.Get(), feedback->color_state,
                                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                        feedback->color_state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                        prepare_target_for_render(s, *feedback);
                        const D3D12_CPU_DESCRIPTOR_HANDLE self_rtv = rtv_cpu(s, feedback->rtv_index);
                        const D3D12_CPU_DESCRIPTOR_HANDLE self_dsv = dsv_cpu(s, feedback->dsv_index);
                        s.list->OMSetRenderTargets(1u, &self_rtv, FALSE, &self_dsv);
                        srv_index = feedback->feedback_srv_index;
                        ++s.report.vram_feedback_refreshes;
                        ++s.report.dx12_gpu_feedback_draws;
                        ++s.report.dx12_self_feedback_snapshots;
                    } else if (!feedback_error.empty()) {
                        runtime_log_error("dx12 self-feedback", feedback_error);
                    }
                } else {
                    resolve_target_for_sampling(s, *feedback, false);
                    srv_index = feedback->srv_index;
                    ++s.report.vram_feedback_refreshes;
                    ++s.report.dx12_gpu_feedback_draws;
                }
                if (feedback_address == s.display_framebuffer)
                    ++s.report.display_framebuffer_sampled_draws;
            } else {
                if (Dx12Texture *texture = find_cached_texture(s, texture_key(batch.draw));
                    texture != nullptr && texture->image) {
                    const bool sharp = sharp_textures_wanted() && turned_with_the_view(batch) &&
                        (!texture->sharp_filled || texture_alpha_is_seen(batch.draw)) && sharp_texture_ready(s, texture_key(batch.draw), *texture);
                    srv_index = sharp ? texture->sharp_srv : texture->srv_index;
                    sampler_index = sharp ? sharp_sampler(s, texture->descriptor) : texture->sampler_index;
                }
            }
        }
        if (srv_index != bound_srv) {
            s.list->SetGraphicsRootDescriptorTable(0u, srv_gpu(s, srv_index));
            bound_srv = srv_index;
        }
        if (sampler_index != bound_sampler) {
            s.list->SetGraphicsRootDescriptorTable(1u, sampler_gpu(s, sampler_index));
            bound_sampler = sampler_index;
        }

        const std::uint32_t logical_width = current_target != nullptr && current_target->logical_width != 0u
            ? current_target->logical_width : kReferenceWidth;
        const std::uint32_t logical_height = current_target != nullptr && current_target->logical_height != 0u
            ? current_target->logical_height : kReferenceHeight;
        Dx12TransformConstants draw_transform =
            make_transform_constants(batch, logical_width, logical_height);
        if (batch.hardware_transform) {
            float scale_u = 1.0f, scale_v = 1.0f;
            if (feedback_uv_scale(s, batch, scale_u, scale_v)) {
                draw_transform.uv[0] *= scale_u; draw_transform.uv[1] *= scale_v;
                draw_transform.uv[2] *= scale_u; draw_transform.uv[3] *= scale_v;
            }
        }
        if (!active_transform_valid ||
            std::memcmp(&draw_transform, &active_transform, sizeof(draw_transform)) != 0) {
            s.list->SetGraphicsRoot32BitConstants(
                2u, 40u, &draw_transform, 0u);
            active_transform = draw_transform;
            active_transform_valid = true;
        }

        const Dx12PixelConstants pixel_state = make_pixel_constants(batch.draw, srv_index != 0u);
        if (!active_pixel_valid ||
            std::memcmp(&pixel_state, &active_pixel, sizeof(pixel_state)) != 0) {
            s.list->SetGraphicsRoot32BitConstants(3u, 5u, &pixel_state, 0u);
            active_pixel = pixel_state;
            active_pixel_valid = true;
        }

        const auto scale_x = [&](std::int32_t value) {
            return static_cast<LONG>(std::clamp<std::int64_t>(
                static_cast<std::int64_t>(value) * s.target_width /
                    std::max<std::uint32_t>(1u, logical_width),
                0, static_cast<std::int64_t>(s.target_width)));
        };
        const auto scale_y = [&](std::int32_t value) {
            return static_cast<LONG>(std::clamp<std::int64_t>(
                static_cast<std::int64_t>(value) * s.target_height /
                    std::max<std::uint32_t>(1u, logical_height),
                0, static_cast<std::int64_t>(s.target_height)));
        };
        D3D12_RECT scissor{
            scale_x(batch.draw.scissor_x0), scale_y(batch.draw.scissor_y0),
            scale_x(batch.draw.scissor_x1 + 1), scale_y(batch.draw.scissor_y1 + 1)};
        if (scissor.right <= scissor.left || scissor.bottom <= scissor.top) continue;
        if (!active_scissor_valid ||
            std::memcmp(&scissor, &active_scissor, sizeof(scissor)) != 0) {
            s.list->RSSetScissorRects(1u, &scissor);
            active_scissor = scissor;
            active_scissor_valid = true;
        }
        if (std::uint32_t fix = 0u; blend_colour(batch.draw, fix)) {
            if (fix != active_blend_fix) {
                const float factors[4]{
                    static_cast<float>(fix & 0xFFu) / 255.0f,
                    static_cast<float>((fix >> 8u) & 0xFFu) / 255.0f,
                    static_cast<float>((fix >> 16u) & 0xFFu) / 255.0f,
                    1.0f};
                s.list->OMSetBlendFactor(factors);
                active_blend_fix = fix;
            }
        }
        const auto draw_batch = [&] {
            if (batch.indexed)
                s.list->DrawIndexedInstanced(batch.index_count, 1u, batch.first_index,
                                             static_cast<INT>(batch.first_vertex), 0u);
            else
                s.list->DrawInstanced(batch.vertex_count, 1u, batch.first_vertex, 0u);
        };
        draw_batch();
        if (fades) {
            const D3D12_RECT inside{std::max(scissor.left, fade_rect.left), std::max(scissor.top, fade_rect.top),
                                    std::min(scissor.right, fade_rect.right), std::min(scissor.bottom, fade_rect.bottom)};
            ID3D12PipelineState *pipeline = inside.right <= inside.left || inside.bottom <= inside.top ? nullptr
                : pipeline_for(s, batch.draw, batch.packed_0115, batch_cull, batch_accept_ccw, error, batch.skin, Dx12Fade::Inside);
            if (pipeline != nullptr) {
                s.list->SetPipelineState(pipeline);
                s.list->RSSetScissorRects(1u, &inside);
                draw_batch();
                s.list->SetPipelineState(active_pipeline);
                s.list->RSSetScissorRects(1u, &active_scissor);
            }
        }
        ++executed_batches;
        ++s.report.gpu_batches;

        if (batch.draw.depth_test_enabled) s.report.depth_tested_game_draw_calls += batch.logical_draw_count;
        if (batch.draw.depth_write_enabled) s.report.depth_writing_game_draw_calls += batch.logical_draw_count;
        if (batch.draw.alpha_test_enabled) s.report.alpha_tested_game_draw_calls += batch.logical_draw_count;
        switch (blend_variant(batch.draw)) {
        case 1u: s.report.standard_alpha_blended_game_draw_calls += batch.logical_draw_count; break;
        case 2u: s.report.fixed_replace_blended_game_draw_calls += batch.logical_draw_count; break;
        case 3u: s.report.additive_blended_game_draw_calls += batch.logical_draw_count; break;
        default: break;
        }
        if (batch.draw.fog_enabled) s.report.fogged_game_draw_calls += batch.logical_draw_count;
        if (srv_index != 0u) {
            const std::uint32_t submitted_vertices = batch.indexed ? batch.index_count : batch.vertex_count;
            s.report.textured_game_triangles +=
                batch.hardware_transform && batch.transform.primitive == 4u
                    ? (submitted_vertices > 2u ? submitted_vertices - 2u : 0u)
                    : submitted_vertices / 3u;
            s.report.textured_game_vertices += submitted_vertices;
            switch (batch.draw.texture_function & 7u) {
            case 0u: s.report.modulate_texture_game_draw_calls += batch.logical_draw_count; break;
            case 1u: s.report.decal_texture_game_draw_calls += batch.logical_draw_count; break;
            case 2u: s.report.blend_texture_game_draw_calls += batch.logical_draw_count; break;
            case 3u: s.report.replace_texture_game_draw_calls += batch.logical_draw_count; break;
            case 4u: s.report.add_texture_game_draw_calls += batch.logical_draw_count; break;
            default: ++s.report.unsupported_texture_function_game_draw_calls; break;
            }
            if (batch.draw.texture_double_color)
                s.report.double_color_texture_game_draw_calls += batch.logical_draw_count;
            if (batch.draw.texture_mipmap_enabled) {
                s.report.mipmapped_game_draw_calls += batch.logical_draw_count;
                if (batch.draw.texture_mipmap_linear)
                    s.report.mip_linear_game_draw_calls += batch.logical_draw_count;
            }
        }
    }
    if (trace_cloud_frame) {
        runtime_log_line(std::string("CLOUD_TRACE_END injected=") +
                         (clouds_injected ? "1" : "0"));
        cloud_trace_done = true;
    }

    if (!mod_injected && (mod_scene_seen || mod_camera.synthetic)) inject_mod_world();

    if (look_asked) {
        if (!shade_done && current_target != nullptr && current_address == s.display_framebuffer) give_shade();
        if (look_world && look_cleared && !look_flat_first && !look_done && current_target != nullptr && current_address == s.display_framebuffer) give_look();
        if (!s.replaying) {
            s.look_world = look_world;
            if (!look_world) ++s.look_counts.no_world;
            else if (look_flat_first) ++s.look_counts.flat_first;
            else if (!look_cleared) ++s.look_counts.no_clear;
        }
    }
    if (current_target != nullptr)
        resolve_target_for_sampling(s, *current_target, false);

    if (executed_batches == 0u) {
        hr = s.list->Close();
        if (SUCCEEDED(hr)) {
            ID3D12CommandList *upload_lists[]{s.list.Get()};
            s.queue->ExecuteCommandLists(1u, upload_lists);
            frame.fence_value = s.next_fence++;
            hr = s.queue->Signal(s.fence.Get(), frame.fence_value);
            if (FAILED(hr))
                runtime_log_error("dx12 ge", hr_text(hr, "ID3D12CommandQueue::Signal(upload-only)"));
            s.frame_cursor = (s.frame_cursor + 1u) % kFrameCount;
        } else {
            runtime_log_error("dx12 ge", hr_text(hr, "CommandList::Close(upload-only)"));
        }
        clear_accumulation(s);
        ++s.frame_epoch;
        return false;
    }

    display_target = s.between_replay ? &s.between_target : find_framebuffer_target(s, s.display_framebuffer);
    // The screen shows whatever the displayed framebuffer holds. Coded Arms
    // double-buffers: it draws the next frame into the back buffer while the
    // front one is displayed, so the displayed target is rarely drawn in the
    // same batch. Requiring that (as the VCS heuristic did) never presented.
    (void)touched_display;
    const bool display_ready = display_target != nullptr && display_target->color;
    if (!display_ready) {
        ++s.report.frames_without_displayed_target;
        if (++s.missed_display_intervals > 4u) {
            s.direct_present_ok = false;
            s.presented_framebuffer = 0u;
        }
    }

    const bool snapshot_wanted = !s.between_replay && snapshot_state().requested.load(std::memory_order_acquire);
    const bool between_wanted = s.between_replay && s.between_snapshot_wanted;
    // A snapshot can name a framebuffer other than the displayed one (a game
    // copying its just-drawn back buffer). Only same-size targets fit the
    // readback buffer; anything else falls back to the displayed frame.
    Dx12FramebufferTarget *readback_target = display_ready ? display_target : nullptr;
    if (snapshot_wanted && snapshot_state().by_address.load(std::memory_order_acquire)) {
        Dx12FramebufferTarget *named =
            find_framebuffer_target(s, snapshot_state().address.load(std::memory_order_acquire));
        bool used = false;
        if (named != nullptr && named->color) {
            const D3D12_RESOURCE_DESC desc = named->color->GetDesc();
            if (desc.Width == s.target_width && desc.Height == s.target_height) {
                resolve_target_for_sampling(s, *named, false);
                readback_target = named;
                used = true;
            }
        }
        static const bool diag = std::getenv("PSPRECOMP_GE_TRANSFER_DIAG") != nullptr;
        if (diag)
            std::cerr << "[ge-transfer] snapshot of 0x"
                      << std::hex << snapshot_state().address.load() << std::dec
                      << (named == nullptr ? ": no such target" : used ? ": target found" : ": size differs")
                      << ", targets:";
        if (diag) {
            for (const auto &[address, t] : s.frame_targets)
                std::cerr << " 0x" << std::hex << address << std::dec << (t.color ? "" : "(no color)")
                          << " epoch=" << t.last_render_epoch;
            std::cerr << " (frame epoch " << s.frame_epoch << ", display 0x" << std::hex
                      << s.display_framebuffer << std::dec << ")\n";
        }
    }
    const bool copy_readback = ((s.readback_enabled && !s.between_replay) || snapshot_wanted || between_wanted) && s.readback_buffer &&
                               readback_target != nullptr;
    if (copy_readback) {
        transition(s.list.Get(), readback_target->color.Get(), readback_target->color_state,
                   D3D12_RESOURCE_STATE_COPY_SOURCE);
        readback_target->color_state = D3D12_RESOURCE_STATE_COPY_SOURCE;
        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = readback_target->color.Get();
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = s.readback_buffer.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint = s.readback_footprint;
        s.list->CopyTextureRegion(&dst, 0u, 0u, 0u, &src, nullptr);
        transition(s.list.Get(), readback_target->color.Get(), readback_target->color_state,
                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        readback_target->color_state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    }

    bool recorded_present = false;
    // Drawing into the back buffer leaves the screen as it is: presenting the
    // unchanged front buffer again would step back to an older image whenever
    // a newer (flip-presented or reprojected) one is already showing.
    static const bool flip_mode = [] {
        const char *v = std::getenv("PSPRECOMP_FLIP_PRESENT");
        return v == nullptr || std::atoi(v) != 0;
    }();
    const bool stale_front = flip_mode && !touched_display && !s.replaying &&
                             s.presented_framebuffer == s.display_framebuffer && s.direct_present_ok;
    if (direct_possible && display_ready && !stale_front) {
        std::string present_error;
        recorded_present = record_direct_present(s, *display_target, present_error);
        if (!recorded_present && !present_error.empty())
            runtime_log_error("dx12 ge direct present", present_error);
    }

    ft2 = std::chrono::steady_clock::now();
    hr = s.list->Close();
    if (FAILED(hr)) {
        runtime_log_error("dx12 ge", hr_text(hr, "CommandList::Close"));
        clear_accumulation(s);
        return false;
    }
    ID3D12CommandList *lists[]{s.list.Get()};
    // PSPRECOMP_GPU_DRAIN_DIAG=1: run each frame's GPU work alone and time it
    // (serializes CPU and GPU; diagnostics only).
    static const bool gpu_drain = std::getenv("PSPRECOMP_GPU_DRAIN_DIAG") != nullptr;
    if (gpu_drain) (void)wait_for_gpu(s, error);
    const auto gpu_start = std::chrono::steady_clock::now();
    s.queue->ExecuteCommandLists(1u, lists);
    if (gpu_drain) {
        (void)wait_for_gpu(s, error);
        static double total[2]{};
        static std::uint32_t count[2]{};
        const int k = s.replaying ? 1 : 0;
        total[k] += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - gpu_start).count();
        if (++count[k] == 60u) {
            static std::uint64_t last_resolves = 0u, last_snapshots = 0u, last_frames = 0u;
            const std::uint64_t frames = s.report.game_frames - last_frames;
            std::cerr << "[gpu-drain] " << (k ? "replay" : "game") << " gpu_us=" << static_cast<int>(total[k] / count[k])
                      << " batches=" << s.batches.size()
                      << " resolves/frame=" << (s.report.dx12_resolves - last_resolves) / std::max<std::uint64_t>(frames, 1u)
                      << " self_copies/frame="
                      << (s.report.dx12_self_feedback_snapshots - last_snapshots) / std::max<std::uint64_t>(frames, 1u) << '\n';
            last_resolves = s.report.dx12_resolves;
            last_snapshots = s.report.dx12_self_feedback_snapshots;
            last_frames = s.report.game_frames;
            total[k] = 0.0;
            count[k] = 0u;
        }
    }

    bool presented = false;
    if (recorded_present && s.swapchain) {
        hr = show_picture(s, s.between_replay ? "between" : "game");
        if (SUCCEEDED(hr)) {
            presented = true;
            s.direct_present_ok = true;
            s.presented_framebuffer = s.display_framebuffer;
            s.missed_display_intervals = 0u;
            s.report.gpu_frame_presented_to_window = true;
        } else {
            runtime_log_error("dx12 ge present", hr_text(hr, "IDXGISwapChain::Present"));
            s.direct_present_ok = false;
            s.presented_framebuffer = 0u;
        }
    }

    ft3 = std::chrono::steady_clock::now();
    frame.fence_value = s.next_fence++;
    hr = s.queue->Signal(s.fence.Get(), frame.fence_value);
    if (FAILED(hr)) {
        runtime_log_error("dx12 ge", hr_text(hr, "ID3D12CommandQueue::Signal(frame)"));
        clear_accumulation(s);
        return false;
    }

    if (copy_readback) {
        if (!wait_for_fence(s, frame.fence_value, error)) {
            runtime_log_error("dx12 ge readback wait", error);
        } else {
            void *mapped = nullptr;
            const D3D12_RANGE read_range{0u, static_cast<SIZE_T>(s.readback_bytes)};
            hr = s.readback_buffer->Map(0u, &read_range, &mapped);
            if (SUCCEEDED(hr) && mapped != nullptr) {
                const auto *source = static_cast<const std::byte *>(mapped) + s.readback_footprint.Offset;
                const std::size_t row_bytes = static_cast<std::size_t>(s.target_width) * 4u;
                if (between_wanted) {
                    s.between_rgba.resize(row_bytes * s.target_height);
                    for (std::uint32_t y = 0u; y < s.target_height; ++y)
                        std::memcpy(s.between_rgba.data() + static_cast<std::size_t>(y) * row_bytes,
                                    source + static_cast<std::size_t>(y) * s.readback_footprint.Footprint.RowPitch, row_bytes);
                    s.between_snapshot_wanted = false;
                    s.between_snapshot_ready = true;
                }
                if (s.readback_enabled && !s.between_replay) {
                    for (std::uint32_t y = 0u; y < s.target_height; ++y)
                        std::memcpy(s.frame_rgba.data() + static_cast<std::size_t>(y) * row_bytes,
                                    source + static_cast<std::size_t>(y) * s.readback_footprint.Footprint.RowPitch,
                                    row_bytes);
                }
                if (snapshot_wanted) {
                    SnapshotState &snap = snapshot_state();
                    const std::lock_guard<std::mutex> guard(snap.mutex);
                    snap.rgba.resize(row_bytes * s.target_height);
                    for (std::uint32_t y = 0u; y < s.target_height; ++y)
                        std::memcpy(snap.rgba.data() + static_cast<std::size_t>(y) * row_bytes,
                                    source + static_cast<std::size_t>(y) * s.readback_footprint.Footprint.RowPitch,
                                    row_bytes);
                    snap.width = s.target_width;
                    snap.height = s.target_height;
                    snap.requested.store(false, std::memory_order_relaxed);
                    snap.by_address.store(false, std::memory_order_relaxed);
                    snap.ready.store(true, std::memory_order_release);
                }
                const D3D12_RANGE no_write{0u, 0u};
                s.readback_buffer->Unmap(0u, &no_write);
            }
        }
    }

    if (s.between_replay) {
        finish_timing_sample(true, ft0, ft1, ftc, ft2, ft3, std::chrono::steady_clock::now());
        s.between_fence = frame.fence_value;
        s.frame_cursor = (s.frame_cursor + 1u) % kFrameCount;
        return presented || between_wanted;
    }
    ++s.report.game_frames;
    ++s.report.transfer_submissions;
    s.report.transfer_bytes += bytes;
    s.report.game_frame_vblank = vblank;
    s.report.game_frame_readback_bytes = (s.readback_enabled && display_ready) ? s.frame_rgba.size() : 0u;
    s.report.presented_framebuffer_target = display_ready ? s.display_framebuffer : 0u;
    s.report.release_candidate_ready = s.enabled && display_ready &&
        (presented || s.readback_enabled) && s.report.transfer_self_test_passed &&
        s.report.offscreen_self_test_passed && s.report.texture_descriptor_layout_created &&
        s.report.depth_attachment_active && s.report.alpha_test_shader_active &&
        s.report.observed_blend_modes_pipeline_active && s.report.fog_shader_active;
    // One creation after a light submission. Skip uploads and synthetic frames.
    if (!s.replaying) {
        const auto start = std::chrono::steady_clock::now();
        const unsigned side = !uploaded && start - ft0 < std::chrono::milliseconds(4)
            ? prepare_spare_texture(s) : 0;
        if (texture_reserve_mode() == 2 && (side || s.reserve.hits)) {
            const auto us = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - start).count();
            std::cerr << "[texture-reserve] vblank=" << vblank << " side=" << side
                      << " us=" << us << " hits=" << s.reserve.hits
                      << " n64=" << s.reserve.side64.size() << " n128=" << s.reserve.side128.size() << '\n';
        }
        s.reserve.hits = 0;
    }
    finish_timing_sample(s.replaying, ft0, ft1, ftc, ft2, ft3, std::chrono::steady_clock::now());
    s.report.swapchain_active = s.swapchain != nullptr;
    if (s.picture_turn != nullptr && !s.replaying && touched_display && (presented || s.native_window == nullptr) && mod_render().draws.empty()) {
        // Kept by a swap: the old one's vectors are cleared below, and keep their room.
        Dx12GeState::SavedFrame &f = s.between_saved;
        std::swap(s.vertices, f.vertices);
        std::swap(s.packed_0115_vertices, f.packed_0115_vertices);
        std::swap(s.skin_refs, f.skin_refs);
        std::swap(s.skin_data, f.skin_data);
        std::swap(s.indices, f.indices);
        std::swap(s.batches, f.batches);
        f.fade = s.fade;
        f.look = s.look;
        f.target = s.display_framebuffer;
        f.drawn_vblank = vblank;
        f.valid = true;
    }
    clear_accumulation(s);
    s.frame_cursor = (s.frame_cursor + 1u) % kFrameCount;
    ++s.frame_epoch;
    return presented || (s.readback_enabled && display_ready);
}

void ge_gpu_backend_set_picture_fade(GePictureFade fade) noexcept { state().picture_fade = fade; }
void ge_gpu_backend_set_picture_look(GePictureLookOf look) noexcept { state().picture_look = look; }
GePictureLookCounts ge_gpu_backend_picture_look_counts() noexcept { return state().look_counts; }
void ge_gpu_backend_set_picture_turn(GePictureTurn turn) noexcept {
    Dx12GeState &s = state();
    s.picture_turn = turn;
    if (turn == nullptr) s.between_saved = {};
}

bool ge_gpu_backend_between_ready() noexcept {
    Dx12GeState &s = state();
    return s.enabled && s.picture_turn != nullptr && !g_cpu_presentation && s.between_saved.valid && s.between_pause == 0u &&
           s.between_saved.target == s.display_framebuffer && s.batches.empty() && s.vertices.empty() && s.packed_0115_vertices.empty() &&
           s.skin_refs.empty() && (s.native_window == nullptr || (s.direct_present_ok && s.presented_framebuffer == s.display_framebuffer));
}

std::chrono::steady_clock::time_point ge_gpu_backend_last_shown() noexcept { return state().last_shown; }

bool ge_gpu_backend_idle() noexcept {
    const Dx12GeState &s = state();
    return s.fence == nullptr || s.fence->GetCompletedValue() + 1u >= s.next_fence;
}

bool ge_gpu_backend_draw_between(std::uint64_t vblank, bool paced) noexcept {
    Dx12GeState &s = state();
    if (!ge_gpu_backend_between_ready()) return false;
    std::array<float, 16> turn;
    if (!s.picture_turn(true, turn)) return false;
    Dx12GeState::SavedFrame &f = s.between_saved;
    f.valid = false;
    const Dx12FramebufferTarget *shown = find_framebuffer_target(s, f.target);
    if (shown == nullptr) return false;
    if (!s.between_target.color) {
        std::string error;
        if (!create_framebuffer_target(s, f.target, s.between_target, error)) {
            runtime_log_error("dx12 picture between", error);
            s.between_target = {};
            s.picture_turn = nullptr;
            return false;
        }
    }
    s.between_target.logical_width = shown->logical_width;
    s.between_target.logical_height = shown->logical_height;
    s.between_target.last_render_epoch = 0u;   // cleared at its first use, colour and depth
    const auto borrow = [&] {
        std::swap(s.vertices, f.vertices);
        std::swap(s.packed_0115_vertices, f.packed_0115_vertices);
        std::swap(s.skin_refs, f.skin_refs);
        std::swap(s.skin_data, f.skin_data);
        std::swap(s.indices, f.indices);
        std::swap(s.batches, f.batches);
        std::swap(s.fade, f.fade);
        std::swap(s.look, f.look);
    };
    borrow();
    if (s.between_snapshot_wanted) {   // a pair: only the picture that is kept, or the window would flicker
        if (!s.look.between_too) s.look = {};
        if (!s.look.between_sun) s.look.sun = 0.0f;
        if (!s.look.between_ground) s.look.ground_shadow = 0u;
    }
    turn_scene(s.batches, turn);
    turn_fade(s.fade, turn);
    const std::vector<SceneLight> lights = s.lights;
    turn_lights(s.lights, turn);
    const auto sun_view = s.sun.view, sun_map = s.sun.map;
    turn_sun(s.sun, turn);
    const std::uint64_t epoch = s.frame_epoch;
    s.replaying = s.between_replay = true;
    const bool drawn = ge_gpu_backend_finish_color_frame(vblank);
    s.replaying = s.between_replay = false;
    s.lights = lights;
    s.sun.view = sun_view;
    s.sun.map = sun_map;
    if (!paced) s.between_fence = 0u;
    s.frame_epoch = epoch;
    borrow();
    return drawn;
}

void ge_gpu_backend_request_between_snapshot() noexcept {
    state().between_snapshot_ready = false;   // one asked for before and given up on
    state().between_snapshot_wanted = true;
}
bool ge_gpu_backend_take_between_snapshot(std::vector<std::byte> &rgba, std::uint32_t &width, std::uint32_t &height) noexcept {
    Dx12GeState &s = state();
    if (!s.between_snapshot_ready) return false;
    s.between_snapshot_ready = false;
    rgba.swap(s.between_rgba);
    width = s.target_width;
    height = s.target_height;
    return true;
}

void ge_gpu_backend_set_reprojection_enabled(bool enabled) noexcept {
    Dx12GeState &s = state();
    s.reprojection_enabled = enabled;
    if (!enabled) s.saved = {};
}

std::uint64_t ge_gpu_backend_frame_serial() noexcept { return state().frame_serial; }

bool ge_gpu_backend_displayed_frame(std::uint64_t &serial, std::array<float, 12> &view) noexcept {
    Dx12GeState &s = state();
    const Dx12GeState::SavedFrame *frame = displayed_saved_frame(s);
    if (frame == nullptr) return false;
    serial = frame->serial;
    view = frame->view;
    return true;
}

bool ge_gpu_backend_present_displayed() noexcept {
    Dx12GeState &s = state();
    if (!s.enabled || g_cpu_presentation || s.display_framebuffer == s.presented_framebuffer) return false;
    return present_display_only(s);
}

bool ge_gpu_backend_reproject_displayed_frame(std::uint64_t vblank, const std::array<float, 9> &r) noexcept {
    Dx12GeState &s = state();
    // Never touch a frame the game is still drawing.
    if (!s.enabled || !s.reprojection_enabled || g_cpu_presentation || !s.batches.empty() ||
        !s.vertices.empty() || !s.packed_0115_vertices.empty() || !s.skin_refs.empty())
        return false;
    Dx12GeState::SavedFrame *frame = displayed_saved_frame(s);
    if (frame == nullptr) return false;
    // Column-major 4x4 of the row-major 3x3 rotation.
    const std::array<float, 16> rotation{r[0], r[3], r[6], 0.0f,
                                         r[1], r[4], r[7], 0.0f,
                                         r[2], r[5], r[8], 0.0f,
                                         0.0f, 0.0f, 0.0f, 1.0f};
    // Borrow the saved buffers (no copy); they are handed back below.
    const auto swap_buffers = [&] {
        std::swap(s.vertices, frame->vertices);
        std::swap(s.packed_0115_vertices, frame->packed_0115_vertices);
        std::swap(s.skin_refs, frame->skin_refs);
        std::swap(s.skin_data, frame->skin_data);
        std::swap(s.indices, frame->indices);
        std::swap(s.batches, frame->batches);
    };
    swap_buffers();
    for (Dx12Batch &batch : s.batches) {
        if (!batch.hardware_transform || batch.transform.view != frame->view) continue;
        GeGpuHardwareTransform &t = batch.transform;
        const std::array<float, 16> model_to_view = mat4_multiply(rotation, t.model_to_view);
        t.model_to_clip = mat4_multiply(t.view_to_clip, model_to_view);
        t.model_to_view_z = {model_to_view[2], model_to_view[6], model_to_view[10], model_to_view[14]};
    }
    s.replaying = true;
    const bool presented = ge_gpu_backend_finish_color_frame(vblank);
    s.replaying = false;
    // Undo the turn (model_to_clip is rebuilt from the untouched stages).
    for (Dx12Batch &batch : s.batches) {
        if (!batch.hardware_transform || batch.transform.view != frame->view) continue;
        GeGpuHardwareTransform &t = batch.transform;
        t.model_to_clip = mat4_multiply(t.view_to_clip, t.model_to_view);
        t.model_to_view_z = {t.model_to_view[2], t.model_to_view[6], t.model_to_view[10], t.model_to_view[14]};
    }
    swap_buffers();
    if (frame->batches.empty()) frame->valid = false;
    clear_accumulation(s);
    return presented;
}

// ---- Frame interpolation ----------------------------------------------------
// RT64-style: the game's own frames are matched draw-for-draw and every
// matched transform is decomposed (scale, rotation, translation), blended and
// recomposed. Matrices are column-major 4x4: element (row, col) = m[col*4+row].
namespace interp {

using Mat4 = std::array<float, 16>;

Mat4 from_ge_view(const std::array<float, 12> &v) noexcept {
    Mat4 m{};
    for (std::size_t col = 0; col < 4u; ++col)
        for (std::size_t row = 0; row < 3u; ++row) m[col * 4u + row] = v[col * 3u + row];
    m[15] = 1.0f;
    return m;
}

Mat4 affine_inverse(const Mat4 &m) noexcept {
    const float a = m[0], b = m[4], c = m[8];
    const float d = m[1], e = m[5], f = m[9];
    const float g = m[2], h = m[6], i = m[10];
    const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    Mat4 r{};
    if (std::abs(det) < 1e-12f) { r[0] = r[5] = r[10] = r[15] = 1.0f; return r; }
    const float k = 1.0f / det;
    r[0] = (e * i - f * h) * k; r[4] = (c * h - b * i) * k; r[8] = (b * f - c * e) * k;
    r[1] = (f * g - d * i) * k; r[5] = (a * i - c * g) * k; r[9] = (c * d - a * f) * k;
    r[2] = (d * h - e * g) * k; r[6] = (b * g - a * h) * k; r[10] = (a * e - b * d) * k;
    for (std::size_t row = 0; row < 3u; ++row)
        r[12u + row] = -(r[row] * m[12] + r[4u + row] * m[13] + r[8u + row] * m[14]);
    r[15] = 1.0f;
    return r;
}

Mat4 translation(float x, float y, float z) noexcept {
    Mat4 m{};
    m[0] = m[5] = m[10] = m[15] = 1.0f;
    m[12] = x; m[13] = y; m[14] = z;
    return m;
}

float distance3(const Mat4 &a, const Mat4 &b) noexcept {
    const float dx = a[12] - b[12], dy = a[13] - b[13], dz = a[14] - b[14];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool nearly_equal(const Mat4 &a, const Mat4 &b) noexcept {
    for (std::size_t i = 0; i < 16u; ++i)
        if (std::abs(a[i] - b[i]) > 1e-4f * std::max(1.0f, std::abs(b[i]))) return false;
    return true;
}

using Quat = std::array<float, 4>; // x y z w

Quat quat_from_rotation(const std::array<float, 9> &r) noexcept { // r[col*3+row]
    const float m00 = r[0], m11 = r[4], m22 = r[8];
    const float m10 = r[1], m20 = r[2], m01 = r[3], m21 = r[5], m02 = r[6], m12 = r[7];
    Quat q{};
    const float trace = m00 + m11 + m22;
    if (trace > 0.0f) {
        const float s = std::sqrt(trace + 1.0f) * 2.0f;
        q = {(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25f * s};
    } else if (m00 > m11 && m00 > m22) {
        const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
        q = {0.25f * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s};
    } else if (m11 > m22) {
        const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
        q = {(m01 + m10) / s, 0.25f * s, (m12 + m21) / s, (m02 - m20) / s};
    } else {
        const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
        q = {(m02 + m20) / s, (m12 + m21) / s, 0.25f * s, (m10 - m01) / s};
    }
    return q;
}

std::array<float, 9> rotation_from_quat(Quat q) noexcept {
    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (n > 0.0f) for (float &c : q) c /= n;
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    return {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w),
            2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w),
            2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)};
}

// Decompose-blend-recompose of two affine transforms. Falls back to a plain
// element blend for degenerate or mirrored matrices.
Mat4 blend(const Mat4 &a, const Mat4 &b, float t) noexcept {
    Mat4 out{};
    const auto lerp = [t](float x, float y) { return x + (y - x) * t; };
    std::array<float, 3> sa{}, sb{};
    std::array<float, 9> ra{}, rb{};
    bool ok = true;
    for (std::size_t col = 0; col < 3u; ++col) {
        for (std::size_t row = 0; row < 3u; ++row) {
            sa[col] += a[col * 4u + row] * a[col * 4u + row];
            sb[col] += b[col * 4u + row] * b[col * 4u + row];
        }
        sa[col] = std::sqrt(sa[col]);
        sb[col] = std::sqrt(sb[col]);
        if (sa[col] < 1e-6f || sb[col] < 1e-6f) ok = false;
    }
    if (ok) {
        for (std::size_t col = 0; col < 3u; ++col)
            for (std::size_t row = 0; row < 3u; ++row) {
                ra[col * 3u + row] = a[col * 4u + row] / sa[col];
                rb[col * 3u + row] = b[col * 4u + row] / sb[col];
            }
        const auto det3 = [](const std::array<float, 9> &m) {
            return m[0] * (m[4] * m[8] - m[7] * m[5]) - m[3] * (m[1] * m[8] - m[7] * m[2]) +
                   m[6] * (m[1] * m[5] - m[4] * m[2]);
        };
        if (det3(ra) <= 0.0f || det3(rb) <= 0.0f) ok = false;
    }
    if (!ok) {
        for (std::size_t i = 0; i < 16u; ++i) out[i] = lerp(a[i], b[i]);
        return out;
    }
    Quat qa = quat_from_rotation(ra);
    const Quat qb = quat_from_rotation(rb);
    if (qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3] < 0.0f)
        for (float &c : qa) c = -c;
    Quat q{};
    for (std::size_t i = 0; i < 4u; ++i) q[i] = lerp(qa[i], qb[i]); // nlerp: steps are small
    const std::array<float, 9> r = rotation_from_quat(q);
    for (std::size_t col = 0; col < 3u; ++col) {
        const float scale = lerp(sa[col], sb[col]);
        for (std::size_t row = 0; row < 3u; ++row) out[col * 4u + row] = r[col * 3u + row] * scale;
    }
    for (std::size_t row = 0; row < 3u; ++row) out[12u + row] = lerp(a[12u + row], b[12u + row]);
    out[15] = 1.0f;
    return out;
}

// Same mesh in two frames: vertex data address, texture, size. The frames
// alternate between the two display buffers, so the target address is left
// out for scene draws.
std::uint64_t match_key(const Dx12Batch &b) noexcept {
    std::uint64_t h = 1469598103934665603ull;
    const auto mix = [&h](std::uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    mix(b.draw.vertex_address);
    mix(b.draw.texture_enabled && !b.framebuffer_feedback ? b.draw.texture_address : 0u);
    mix(b.vertex_count);
    mix(b.indexed ? b.index_count : 0u);
    mix(b.draw.vertex_type);
    return h;
}

// Largest plausible movement in one game frame (PSP world units). Anything
// further is a teleport, respawn or camera cut and is shown without blending.
constexpr float kMaxCameraStep = 40.0f;
constexpr float kMaxObjectStep = 60.0f;

} // namespace interp

bool ge_gpu_backend_latest_frame(std::uint64_t &serial, std::uint64_t &drawn_vblank,
                                 std::uint64_t &interval_vblanks) noexcept {
    Dx12GeState &s = state();
    const Dx12GeState::SavedFrame *latest = nullptr, *previous = nullptr;
    for (const auto &slot : s.saved)
        if (slot.valid && (!latest || slot.serial > latest->serial)) latest = &slot;
    // The newest real game frame had no scene (menu, movie): nothing to blend.
    if (latest == nullptr || latest->serial != s.frame_serial) return false;
    for (const auto &slot : s.saved)
        if (&slot != latest && slot.valid && slot.serial + 1u == latest->serial) previous = &slot;
    serial = latest->serial;
    drawn_vblank = latest->drawn_vblank;
    interval_vblanks = previous != nullptr && latest->drawn_vblank > previous->drawn_vblank
        ? latest->drawn_vblank - previous->drawn_vblank : 0u;
    return true;
}

bool ge_gpu_backend_present_interpolated(std::uint64_t vblank, float alpha,
                                         const std::array<float, 9> &r,
                                         GeGpuInterpolationStats *stats) noexcept {
    using namespace interp;
    Dx12GeState &s = state();
    const auto prep_start = std::chrono::steady_clock::now();
    if (!s.enabled || !s.reprojection_enabled || g_cpu_presentation || !s.batches.empty() ||
        !s.vertices.empty() || !s.packed_0115_vertices.empty() || !s.skin_refs.empty())
        return false;
    Dx12GeState::SavedFrame *latest = nullptr, *previous = nullptr;
    for (auto &slot : s.saved)
        if (slot.valid && (!latest || slot.serial > latest->serial)) latest = &slot;
    if (latest == nullptr || latest->serial != s.frame_serial) return false;
    for (auto &slot : s.saved)
        if (&slot != latest && slot.valid && slot.serial + 1u == latest->serial) previous = &slot;
    alpha = std::clamp(alpha, 0.0f, 1.0f);
    if (previous == nullptr) alpha = 1.0f;

    GeGpuInterpolationStats local{};
    GeGpuInterpolationStats &st = stats != nullptr ? *stats : local;
    st = {};

    const Mat4 rotation{r[0], r[3], r[6], 0.0f, r[1], r[4], r[7], 0.0f,
                        r[2], r[5], r[8], 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    const Mat4 view_n = from_ge_view(latest->view);
    const Mat4 inv_view_n = affine_inverse(view_n);
    Mat4 view_p{}, inv_view_p{};
    // Camera position = translation of the inverse view.
    bool blend_camera = false;
    if (previous != nullptr && alpha < 1.0f) {
        view_p = from_ge_view(previous->view);
        inv_view_p = affine_inverse(view_p);
        blend_camera = distance3(inv_view_n, inv_view_p) <= kMaxCameraStep;
    }
    const bool blend_objects = blend_camera;
    st.camera_interpolated = blend_camera;
    // New scene view: rotate (mouse) * view_N * move the world so the camera
    // sits at the blended position.
    Mat4 scene_view = view_n;
    if (blend_camera) {
        const float t = alpha;
        const float cx = inv_view_p[12] + (inv_view_n[12] - inv_view_p[12]) * t;
        const float cy = inv_view_p[13] + (inv_view_n[13] - inv_view_p[13]) * t;
        const float cz = inv_view_p[14] + (inv_view_n[14] - inv_view_p[14]) * t;
        scene_view = mat4_multiply(view_n, translation(inv_view_n[12] - cx, inv_view_n[13] - cy,
                                                       inv_view_n[14] - cz));
        static const bool trace = [] {
            const char *v = std::getenv("PSPRECOMP_INTERP_DIAG");
            return v != nullptr && std::atoi(v) >= 2;
        }();
        if (trace)
            std::cerr << "[interp-cam] vblank=" << vblank << " serial=" << latest->serial << " a=" << alpha
                      << " cam=" << cx << ',' << cy << ',' << cz << '\n';
    }
    scene_view = mat4_multiply(rotation, scene_view);

    // Index the previous frame's hardware-transform draws by mesh.
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> previous_by_key;
    std::vector<Mat4> previous_world;
    std::vector<bool> previous_used;
    if (blend_objects) {
        previous_world.resize(previous->batches.size());
        previous_used.assign(previous->batches.size(), false);
        for (std::uint32_t i = 0; i < previous->batches.size(); ++i) {
            const Dx12Batch &b = previous->batches[i];
            if (!b.hardware_transform || b.draw.through) continue;
            previous_by_key[match_key(b)].push_back(i);
            previous_world[i] = b.transform.view == previous->view
                ? mat4_multiply(inv_view_p, b.transform.model_to_view) : b.transform.model_to_view;
        }
    }

    std::vector<std::pair<std::uint32_t, std::vector<Dx12UploadVertex>>> restore_vertices;
    std::vector<GeGpuHardwareTransform> original;
    original.reserve(latest->batches.size());
    for (const Dx12Batch &b : latest->batches) original.push_back(b.transform);

    for (Dx12Batch &b : latest->batches) {
        if (!b.hardware_transform || b.draw.through) continue;
        ++st.batches;
        GeGpuHardwareTransform &t = b.transform;
        const bool scene = t.view == latest->view;
        Mat4 current = scene ? mat4_multiply(inv_view_n, t.model_to_view) : t.model_to_view;
        Mat4 blended = current;
        Mat4 projection = t.view_to_clip;
        if (blend_objects) {
            const auto found = previous_by_key.find(match_key(b));
            std::int64_t best = -1;
            float best_distance = 0.0f;
            if (found != previous_by_key.end()) {
                for (const std::uint32_t i : found->second) {
                    if (previous_used[i]) continue;
                    const bool previous_scene = previous->batches[i].transform.view == previous->view;
                    if (previous_scene != scene) continue;
                    const float d = distance3(previous_world[i], current);
                    if (best < 0 || d < best_distance) { best = i; best_distance = d; }
                }
            }
            if (best < 0) {
                ++st.unmatched;
            } else if (best_distance > kMaxObjectStep) {
                ++st.snapped;
            } else {
                previous_used[static_cast<std::size_t>(best)] = true;
                ++st.matched;
                const Mat4 &before = previous_world[static_cast<std::size_t>(best)];
                if (!nearly_equal(before, current)) {
                    ++st.moved;
                    blended = blend(before, current, alpha);
                }
                // Animated meshes are skinned on the CPU into model space: the
                // same mesh with moved vertices is blended vertex by vertex.
                const Dx12Batch &pb = previous->batches[static_cast<std::size_t>(best)];
                if (!b.packed_0115 && !pb.packed_0115 && !b.skin && !pb.skin && b.vertex_count == pb.vertex_count &&
                    b.vertex_count != 0u &&
                    std::size_t{b.first_vertex} + b.vertex_count <= latest->vertices.size() &&
                    std::size_t{pb.first_vertex} + pb.vertex_count <= previous->vertices.size()) {
                    Dx12UploadVertex *now = latest->vertices.data() + b.first_vertex;
                    const Dx12UploadVertex *was = previous->vertices.data() + pb.first_vertex;
                    bool differs = false, plausible = true;
                    for (std::uint32_t i = 0; i < b.vertex_count; ++i) {
                        const float dx = now[i].x - was[i].x, dy = now[i].y - was[i].y, dz = now[i].z - was[i].z;
                        if (dx != 0.0f || dy != 0.0f || dz != 0.0f) {
                            differs = true;
                            if (dx * dx + dy * dy + dz * dz > kMaxObjectStep * kMaxObjectStep) { plausible = false; break; }
                        }
                    }
                    if (differs && plausible) {
                        restore_vertices.emplace_back(b.first_vertex,
                            std::vector<Dx12UploadVertex>(now, now + b.vertex_count));
                        for (std::uint32_t i = 0; i < b.vertex_count; ++i) {
                            now[i].x = was[i].x + (now[i].x - was[i].x) * alpha;
                            now[i].y = was[i].y + (now[i].y - was[i].y) * alpha;
                            now[i].z = was[i].z + (now[i].z - was[i].z) * alpha;
                        }
                        ++st.deformed;
                    }
                }
                const Mat4 &projection_before = pb.transform.view_to_clip;
                if (projection_before != projection)
                    for (std::size_t i = 0; i < 16u; ++i)
                        projection[i] = projection_before[i] + (projection[i] - projection_before[i]) * alpha;
            }
        }
        const Mat4 model_to_view = scene ? mat4_multiply(scene_view, blended) : blended;
        t.model_to_clip = mat4_multiply(projection, model_to_view);
        t.model_to_view_z = {model_to_view[2], model_to_view[6], model_to_view[10], model_to_view[14]};
    }

    const auto swap_buffers = [&] {
        std::swap(s.vertices, latest->vertices);
        std::swap(s.packed_0115_vertices, latest->packed_0115_vertices);
        std::swap(s.skin_refs, latest->skin_refs);
        std::swap(s.skin_data, latest->skin_data);
        std::swap(s.indices, latest->indices);
        std::swap(s.batches, latest->batches);
    };
    // The newest frame may still be in the back buffer (the game flips to it
    // on the next vblank): present that buffer for this replay.
    if (interp_diag()) {
        static double prep_us = 0.0;
        static std::uint32_t prep_n = 0u;
        prep_us += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - prep_start).count();
        if (++prep_n == 120u) {
            std::cerr << "[interp-prep] blend_us=" << static_cast<int>(prep_us / prep_n) << " batches="
                      << latest->batches.size() << " vertices=" << latest->vertices.size() << '\n';
            prep_us = 0.0;
            prep_n = 0u;
        }
    }
    const std::uint32_t display = s.display_framebuffer;
    s.display_framebuffer = latest->target;
    swap_buffers();
    s.replaying = true;
    const bool presented = ge_gpu_backend_finish_color_frame(vblank);
    s.replaying = false;
    swap_buffers();
    s.display_framebuffer = display;
    for (std::size_t i = 0; i < original.size() && i < latest->batches.size(); ++i)
        latest->batches[i].transform = original[i];
    for (const auto &[first, saved_vertices] : restore_vertices)
        if (first + saved_vertices.size() <= latest->vertices.size())
            std::copy(saved_vertices.begin(), saved_vertices.end(), latest->vertices.begin() + first);
    if (latest->batches.empty()) latest->valid = false;
    clear_accumulation(s);
    return presented;
}

bool ge_gpu_backend_copy_game_frame_rgba(std::span<std::byte> destination) noexcept {
    const Dx12GeState &s = state();
    if (s.frame_rgba.empty() || destination.size() < s.frame_rgba.size()) return false;
    std::memcpy(destination.data(), s.frame_rgba.data(), s.frame_rgba.size());
    return true;
}

void ge_gpu_backend_watch_model(float length_x, float length_y, float length_z) noexcept {
    ModelWatch &w = model_watch();
    const std::lock_guard<std::mutex> guard(w.mutex);
    if (w.lengths[0] != length_x || w.lengths[1] != length_y || w.lengths[2] != length_z) w.found = false;
    w.lengths[0] = length_x;
    w.lengths[1] = length_y;
    w.lengths[2] = length_z;
}

bool ge_gpu_backend_watched_model(GeGpuModelOnScreen &out) noexcept {
    ModelWatch &w = model_watch();
    const std::lock_guard<std::mutex> guard(w.mutex);
    if (!w.found) return false;
    out = w.seen;
    return true;
}

void ge_gpu_backend_request_snapshot() noexcept {
    SnapshotState &snap = snapshot_state();
    snap.ready.store(false, std::memory_order_relaxed);
    snap.by_address.store(false, std::memory_order_relaxed);
    snap.requested.store(true, std::memory_order_release);
}

void ge_gpu_backend_request_snapshot_of(std::uint32_t address) noexcept {
    SnapshotState &snap = snapshot_state();
    snap.ready.store(false, std::memory_order_relaxed);
    snap.address.store(address & 0x001FFFF0u, std::memory_order_relaxed);
    snap.by_address.store(true, std::memory_order_release);
    snap.requested.store(true, std::memory_order_release);
}

bool ge_gpu_backend_take_snapshot(std::vector<std::byte> &rgba, std::uint32_t &width,
                                  std::uint32_t &height) noexcept {
    SnapshotState &snap = snapshot_state();
    if (!snap.ready.load(std::memory_order_acquire)) return false;
    const std::lock_guard<std::mutex> guard(snap.mutex);
    rgba.swap(snap.rgba);
    width = snap.width;
    height = snap.height;
    snap.ready.store(false, std::memory_order_relaxed);
    return true;
}

namespace {
bool ensure_cpu_frame_resources(Dx12GeState &s, std::uint32_t width, std::uint32_t height,
                                std::string &error) noexcept {
    if (s.cpu_frame.color && s.cpu_frame_width == width && s.cpu_frame_height == height)
        return true;
    if (s.cpu_frame.color) {
        // Size changed: keep the old resources alive until in-flight frames end.
        for (Dx12FrameResources &retire : s.frames) {
            retire.transient_resources.push_back(s.cpu_frame.color);
            retire.transient_resources.push_back(s.cpu_frame_upload);
        }
        if (s.cpu_frame_upload) s.cpu_frame_upload->Unmap(0u, nullptr);
        s.cpu_frame.color.Reset();
        s.cpu_frame_upload.Reset();
        s.cpu_frame_mapped = nullptr;
    }
    if (s.cpu_frame.srv_index == 0u) {
        if (s.next_srv >= kSrvCapacity) { error = "DX12 CPU-frame SRV capacity exhausted"; return false; }
        s.cpu_frame.srv_index = s.next_srv++;
    }
    D3D12_HEAP_PROPERTIES default_heap{};
    default_heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC color{};
    color.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    color.Width = width;
    color.Height = height;
    color.DepthOrArraySize = 1u;
    color.MipLevels = 1u;
    color.Format = kColorFormat;
    color.SampleDesc.Count = 1u;
    color.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    HRESULT hr = s.device->CreateCommittedResource(&default_heap, D3D12_HEAP_FLAG_NONE, &color,
                                                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                    IID_PPV_ARGS(&s.cpu_frame.color));
    if (FAILED(hr)) { error = hr_text(hr, "CreateCommittedResource(DX12 CPU frame)"); return false; }
    s.cpu_frame.color_state = D3D12_RESOURCE_STATE_COPY_DEST;
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Format = kColorFormat;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Texture2D.MipLevels = 1u;
    s.device->CreateShaderResourceView(s.cpu_frame.color.Get(), &srv, srv_cpu(s, s.cpu_frame.srv_index));

    s.cpu_frame_pitch = (width * 4u + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1u) &
                        ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1u);
    D3D12_HEAP_PROPERTIES upload_heap{};
    upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC buffer{};
    buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buffer.Width = static_cast<UINT64>(s.cpu_frame_pitch) * height * kFrameCount;
    buffer.Height = 1u;
    buffer.DepthOrArraySize = 1u;
    buffer.MipLevels = 1u;
    buffer.SampleDesc.Count = 1u;
    buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    hr = s.device->CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &buffer,
                                           D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                           IID_PPV_ARGS(&s.cpu_frame_upload));
    if (FAILED(hr)) { error = hr_text(hr, "CreateCommittedResource(DX12 CPU frame upload)"); return false; }
    void *mapped = nullptr;
    hr = s.cpu_frame_upload->Map(0u, nullptr, &mapped);
    if (FAILED(hr) || mapped == nullptr) { error = hr_text(hr, "Map(DX12 CPU frame upload)"); return false; }
    s.cpu_frame_mapped = static_cast<std::byte *>(mapped);
    s.cpu_frame_width = width;
    s.cpu_frame_height = height;
    s.cpu_frame.logical_width = width;
    s.cpu_frame.logical_height = height;
    return true;
}
} // namespace

bool ge_gpu_backend_present_cpu_frame(std::span<const std::byte> rgba, std::uint32_t width,
                                      std::uint32_t height) noexcept {
    Dx12GeState &s = state();
    if (!s.enabled || !s.device || s.native_window == nullptr || width == 0u || height == 0u ||
        rgba.size() < static_cast<std::size_t>(width) * height * 4u) return false;
    std::string error;
    Dx12FrameResources &frame = s.frames[s.frame_cursor];
    if (!wait_for_fence(s, frame.fence_value, error) ||
        !ensure_cpu_frame_resources(s, width, height, error) || !ensure_swapchain(s, error)) {
        if (!error.empty()) runtime_log_error("dx12 cpu frame", error);
        return false;
    }
    frame.transient_resources.clear();
    const std::size_t slot_offset = static_cast<std::size_t>(s.frame_cursor) * s.cpu_frame_pitch * height;
    for (std::uint32_t y = 0u; y < height; ++y)
        std::memcpy(s.cpu_frame_mapped + slot_offset + static_cast<std::size_t>(y) * s.cpu_frame_pitch,
                    rgba.data() + static_cast<std::size_t>(y) * width * 4u, static_cast<std::size_t>(width) * 4u);

    if (FAILED(frame.allocator->Reset()) || FAILED(s.list->Reset(frame.allocator.Get(), nullptr))) {
        runtime_log_error("dx12 cpu frame", "command list reset failed");
        return false;
    }
    transition(s.list.Get(), s.cpu_frame.color.Get(), s.cpu_frame.color_state,
               D3D12_RESOURCE_STATE_COPY_DEST);
    s.cpu_frame.color_state = D3D12_RESOURCE_STATE_COPY_DEST;
    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource = s.cpu_frame.color.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource = s.cpu_frame_upload.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint.Offset = slot_offset;
    src.PlacedFootprint.Footprint = {kColorFormat, width, height, 1u, s.cpu_frame_pitch};
    s.list->CopyTextureRegion(&dst, 0u, 0u, 0u, &src, nullptr);
    if (!record_direct_present(s, s.cpu_frame, error)) {
        s.list->Close();
        runtime_log_error("dx12 cpu frame present", error);
        return false;
    }
    if (FAILED(s.list->Close())) return false;
    ID3D12CommandList *lists[]{s.list.Get()};
    s.queue->ExecuteCommandLists(1u, lists);
    const HRESULT hr = show_picture(s, "cpu");
    frame.fence_value = s.next_fence++;
    s.queue->Signal(s.fence.Get(), frame.fence_value);
    s.frame_cursor = (s.frame_cursor + 1u) % kFrameCount;
    if (FAILED(hr)) {
        runtime_log_error("dx12 cpu frame present", hr_text(hr, "IDXGISwapChain::Present"));
        return false;
    }
    return true;
}

bool ge_gpu_backend_presents_directly() noexcept {
    const Dx12GeState &s = state();
    return s.enabled && s.swapchain != nullptr && s.direct_present_ok;
}
std::uint32_t ge_gpu_backend_owned_framebuffer() noexcept {
    const Dx12GeState &s = state();
    return s.enabled && s.swapchain != nullptr && s.direct_present_ok
        ? s.presented_framebuffer : 0u;
}
std::uint32_t ge_gpu_backend_display_framebuffer() noexcept { return state().display_framebuffer; }
std::span<const std::byte> ge_gpu_backend_game_frame_rgba() noexcept {
    const Dx12GeState &s = state();
    return s.frame_rgba.empty() ? std::span<const std::byte>{}
                                : std::span<const std::byte>(s.frame_rgba.data(), s.frame_rgba.size());
}
bool ge_gpu_backend_copy_offscreen_rgba(std::span<std::byte> destination) noexcept {
    return ge_gpu_backend_copy_game_frame_rgba(destination);
}
void ge_gpu_backend_mark_window_presented() noexcept { state().report.gpu_frame_presented_to_window = true; }
GeGpuBackendReport ge_gpu_backend_report() { return state().report; }

#else

namespace {
struct Dx12StubState { GeGpuBackendReport report{}; std::uint32_t display_framebuffer{}; };
Dx12StubState &state() { static Dx12StubState s; return s; }
}
bool initialize_ge_gpu_backend(std::string &error) {
    auto &s = state(); s = {};
    s.report.requested = GeGpuBackendKind::DirectX12;
    s.report.active = GeGpuBackendKind::Software;
    s.report.message = "DirectX 12 GE backend is available only on Windows";
    error.clear(); return true;
}
void shutdown_ge_gpu_backend() noexcept { state() = {}; }
bool ge_gpu_backend_active() noexcept { return false; }
bool ge_gpu_backend_transfer_ready() noexcept { return false; }
bool ge_gpu_backend_graphics_ready() noexcept { return false; }
void ge_gpu_backend_record_draw(const GeGpuDrawDescriptor &) noexcept {}
void ge_gpu_backend_note_view(const std::array<float, 12> &, const std::array<float, 16> &) noexcept {}
void ge_gpu_backend_observe_camera(const std::array<float, 12> &,
                                   const std::array<float, 16> &,
                                   const std::array<float, 6> &,
                                   const std::array<float, 3> &,
                                   const GeGpuDrawDescriptor &,
                                   std::uint32_t) noexcept {}
bool ge_gpu_backend_stage_vertices(const GeGpuDrawDescriptor &, std::span<const GeGpuVertex>) noexcept { return false; }
void ge_gpu_backend_flush_textures() noexcept {}
bool ge_gpu_backend_texture_needed(GeGpuDrawDescriptor &) noexcept { return false; }
void ge_gpu_backend_prepare_texture_keys(GeGpuDrawDescriptor &) noexcept {}
bool ge_gpu_backend_texture_signature_needed(const GeGpuDrawDescriptor &) noexcept { return false; }
bool ge_gpu_backend_is_framebuffer_feedback_texture(const GeGpuDrawDescriptor &) noexcept { return false; }
GeGpuWidescreenHud ge_gpu_backend_widescreen_hud(const GeGpuDrawDescriptor &) noexcept { return {}; }
void ge_gpu_backend_note_through_extent(const GeGpuDrawDescriptor &, float, float) noexcept {}
bool ge_gpu_backend_adopt_shared_texture(const GeGpuDrawDescriptor &) noexcept { return false; }
bool ge_gpu_backend_texture_available(const GeGpuDrawDescriptor &) noexcept { return false; }
bool ge_gpu_backend_upload_decoded_texture(const GeGpuDrawDescriptor &, std::uint32_t, std::uint32_t, std::span<const std::byte>) noexcept { return false; }
bool ge_gpu_backend_upload_decoded_texture_chain(const GeGpuDrawDescriptor &, std::span<const GeGpuDecodedMipLevel>) noexcept { return false; }
bool ge_gpu_backend_upload_decoded_texture_chain_packed(const GeGpuDrawDescriptor &, std::uint32_t, std::uint32_t, std::uint32_t, std::vector<std::byte>) noexcept { return false; }
bool ge_gpu_backend_copy_last_texture_rgba(std::span<std::byte>) noexcept { return false; }
void ge_gpu_backend_accumulate_color_triangles(const GeGpuDrawDescriptor &, std::span<const GeGpuVertex>) noexcept {}
void ge_gpu_backend_accumulate_hardware_triangles(const GeGpuDrawDescriptor &, const GeGpuHardwareTransform &, std::span<const GeGpuVertex>, std::span<const std::uint32_t>) noexcept {}
bool ge_gpu_backend_accumulate_hardware_packed_0115(const GeGpuDrawDescriptor &, const GeGpuHardwareTransform &, std::span<const std::byte>, std::uint32_t, std::span<const std::uint32_t>) noexcept { return false; }
bool ge_gpu_backend_accumulate_hardware_skin(const GeGpuDrawDescriptor &, const GeGpuHardwareTransform &, std::span<const std::byte>, std::uint32_t, std::uint32_t, std::span<const std::uint32_t>, std::span<const std::uint32_t>) noexcept { return false; }
void ge_gpu_backend_set_native_window(void *) noexcept {}
void ge_gpu_backend_set_display_framebuffer(std::uint32_t address) noexcept { state().display_framebuffer = address & 0x001FFFF0u; }
bool ge_gpu_backend_finish_color_frame(std::uint64_t) noexcept { return false; }
void ge_gpu_backend_set_picture_turn(GePictureTurn) noexcept {}
void ge_gpu_backend_set_picture_fade(GePictureFade) noexcept {}
void ge_gpu_backend_set_picture_look(GePictureLookOf) noexcept {}
GePictureLookCounts ge_gpu_backend_picture_look_counts() noexcept { return {}; }
bool ge_gpu_backend_between_ready() noexcept { return false; }
std::chrono::steady_clock::time_point ge_gpu_backend_last_shown() noexcept { return {}; }
bool ge_gpu_backend_idle() noexcept { return true; }
bool ge_gpu_backend_draw_between(std::uint64_t, bool) noexcept { return false; }
void ge_gpu_backend_request_between_snapshot() noexcept {}
bool ge_gpu_backend_take_between_snapshot(std::vector<std::byte> &, std::uint32_t &, std::uint32_t &) noexcept { return false; }
void ge_gpu_backend_set_reprojection_enabled(bool) noexcept {}
std::uint64_t ge_gpu_backend_frame_serial() noexcept { return 0u; }
bool ge_gpu_backend_displayed_frame(std::uint64_t &, std::array<float, 12> &) noexcept { return false; }
bool ge_gpu_backend_present_displayed() noexcept { return false; }
bool ge_gpu_backend_reproject_displayed_frame(std::uint64_t, const std::array<float, 9> &) noexcept { return false; }
bool ge_gpu_backend_latest_frame(std::uint64_t &, std::uint64_t &, std::uint64_t &) noexcept { return false; }
bool ge_gpu_backend_present_interpolated(std::uint64_t, float, const std::array<float, 9> &,
                                         GeGpuInterpolationStats *) noexcept { return false; }
bool ge_gpu_backend_copy_game_frame_rgba(std::span<std::byte>) noexcept { return false; }
void ge_gpu_backend_request_snapshot() noexcept {}
void ge_gpu_backend_request_snapshot_of(std::uint32_t) noexcept {}
bool ge_gpu_backend_take_snapshot(std::vector<std::byte> &, std::uint32_t &, std::uint32_t &) noexcept { return false; }
void ge_gpu_backend_watch_model(float, float, float) noexcept {}
bool ge_gpu_backend_watched_model(GeGpuModelOnScreen &) noexcept { return false; }
bool ge_gpu_backend_presents_directly() noexcept { return false; }
bool ge_gpu_backend_present_cpu_frame(std::span<const std::byte>, std::uint32_t, std::uint32_t) noexcept { return false; }
std::uint32_t ge_gpu_backend_owned_framebuffer() noexcept { return 0u; }
std::uint32_t ge_gpu_backend_display_framebuffer() noexcept { return state().display_framebuffer; }
std::span<const std::byte> ge_gpu_backend_game_frame_rgba() noexcept { return {}; }
bool ge_gpu_backend_copy_offscreen_rgba(std::span<std::byte>) noexcept { return false; }
void ge_gpu_backend_mark_window_presented() noexcept {}
GeGpuBackendReport ge_gpu_backend_report() { return state().report; }

#endif

const char *ge_gpu_backend_name(GeGpuBackendKind kind) noexcept {
    switch (kind) {
    case GeGpuBackendKind::Software: return "software";
    case GeGpuBackendKind::DirectX12: return "directx12";
    }
    return "unknown";
}

void ge_gpu_backend_set_cpu_presentation(bool active) noexcept { g_cpu_presentation = active; }
bool ge_gpu_backend_cpu_presentation() noexcept { return g_cpu_presentation; }

} // namespace vcs
