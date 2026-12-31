#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace vcs {

enum class GeGpuBackendKind : std::uint8_t {
    Software,
    DirectX12,
};

// The data of a NOP in a display list that marks the draws after it: these 16
// bits, and the mark (0 to 255; 0 ends it).
inline constexpr std::uint32_t kGeDrawMark = 0x4D4600u;
// The mark of draws that are left out of the picture.
inline constexpr std::uint32_t kGeDrawLeftOut = 0xFFu;

// Whether a texture can be a picture drawn before. Those are known by their place
// in the 2 MB of video memory; a texture in main memory at a multiple of 2 MB
// (0x0B800000) has the same low bits as the screen and is none.
constexpr bool ge_texture_may_be_target(std::uint32_t texture_address) noexcept {
    return (texture_address & 0x0FFFFFFFu) < 0x08000000u;
}
static_assert(ge_texture_may_be_target(0x04088000u) && ge_texture_may_be_target(0x00044000u) && ge_texture_may_be_target(0x44000000u));
static_assert(!ge_texture_may_be_target(0x0B800000u) && !ge_texture_may_be_target(0x08800000u) && !ge_texture_may_be_target(0x4B800000u));

struct GeGpuDrawDescriptor {
    std::uint32_t primitive{};
    std::uint32_t vertex_count{};
    std::uint32_t vertex_type{};
    // GE VADDR of the draw's vertex data. Not render state: frame
    // interpolation uses it to recognise the same mesh in consecutive frames.
    std::uint32_t vertex_address{};
    // What a mod marked the draw with (a NOP with kGeDrawMark). 0: nothing; any
    // other: never drawn see-through (GeViewFade). Not render state.
    std::uint32_t mark{};
    // GE render target for this draw. Stage 33 uses it to exclude prelight,
    // reflection and other offscreen passes from the presented framebuffer.
    std::uint32_t framebuffer_address{};
    std::uint32_t framebuffer_stride{};
    std::uint32_t framebuffer_format{};
    std::uint32_t texture_format{};
    std::uint32_t texture_address{};
    std::uint32_t texture_buffer_width{};
    std::uint32_t texture_width{};
    std::uint32_t texture_height{};
    std::uint32_t texture_function{};
    bool texture_use_alpha{};
    bool texture_double_color{};
    std::uint32_t texture_env{};
    std::uint32_t clut_address{};
    std::uint32_t clut_format{};
    std::uint32_t clut_shift{};
    std::uint32_t clut_mask{};
    std::uint32_t clut_start{};
    // Checksum of the palette bytes themselves. The cache keys carry the CLUT
    // *address*, and VCS recolours vehicles by loading a new palette into the
    // same address: two cars of different colours collided on one key, so
    // whichever decoded first decided the paint and the colour flipped as the
    // cache refreshed or evicted. That is the blinking bodywork, and the reason
    // the software rasterizer -- which decodes the palette on every draw and
    // caches nothing -- never showed it.
    std::uint32_t clut_checksum{};
    // Source texel signature. Only same-frame rewrites need a versioned
    // cache key so earlier batches retain their original pixels.
    std::uint64_t texture_content_signature{};
    // Stage 42 host-only derived keys. The PSP state above is hashed once after
    // the per-draw CLUT checksum is known; texture lookup/signature/upload and
    // accumulation then reuse the key instead of re-hashing 8 mip descriptors
    // and sampler state several times for the same PRIM. Zero means "compute".
    std::uint64_t texture_cache_key_hint{};
    std::uint64_t texture_image_key_hint{};
    bool texture_swizzled{};
    // Full PSP GE filter/mipmap state. texture_linear remains the legacy alias
    // for magnification filtering so older probes and packages stay source-compatible.
    bool texture_linear{};
    bool texture_min_linear{};
    bool texture_mag_linear{};
    bool texture_mipmap_enabled{};
    bool texture_mipmap_linear{};
    std::uint32_t texture_max_level{};
    std::uint32_t texture_level_mode{};
    std::int32_t texture_level_offset16{};
    float texture_lod_slope{};
    std::uint32_t texture_selected_level{};
    std::array<std::uint32_t, 8> texture_level_addresses{};
    std::array<std::uint32_t, 8> texture_level_buffer_widths{};
    std::array<std::uint32_t, 8> texture_level_widths{};
    std::array<std::uint32_t, 8> texture_level_heights{};
    bool texture_clamp_u{};
    bool texture_clamp_v{};
    // GE scissor rectangle, in PSP 480x272 screen space, inclusive on both ends.
    // The Vulkan path used to scissor to the whole target, so every 2D element
    // the game clips with this register -- the radar map above all -- spilled
    // across the screen.
    std::int32_t scissor_x0{};
    std::int32_t scissor_y0{};
    std::int32_t scissor_x1{479};
    std::int32_t scissor_y1{271};
    bool through{};
    // Set by the GE renderer when it has already shrunk this draw's vertices
    // back into the 16:9 box. The backend reads it to move the scissor with
    // them. See ge_gpu_backend_widescreen_hud().
    bool widescreen_hud{};
    bool texture_enabled{};
    bool blend_enabled{};
    std::uint32_t blend_equation{};
    std::uint32_t blend_source_factor{};
    std::uint32_t blend_dest_factor{};
    std::uint32_t blend_fix_source{};
    std::uint32_t blend_fix_dest{};
    std::uint32_t color_write_mask{};
    bool alpha_test_enabled{};
    std::uint32_t alpha_function{};
    std::uint32_t alpha_reference{};
    std::uint32_t alpha_mask{};
    bool depth_test_enabled{};
    bool depth_write_enabled{};
    std::uint32_t depth_function{};
    bool fog_enabled{};
    std::uint32_t fog_color{};
    float fog_end{};
    float fog_slope{};
    bool clear_mode{};
    bool clear_color{};
    bool clear_alpha{};
    bool clear_depth{};
    // PSP stencil = the framebuffer's alpha channel. Outside clear mode a draw
    // changes destination alpha only through these ops, never from fragment alpha.
    bool stencil_test_enabled{};
    std::uint32_t stencil_function{};
    std::uint32_t stencil_reference{};
    std::uint32_t stencil_mask{};
    std::uint32_t stencil_op_fail{};
    std::uint32_t stencil_op_zfail{};
    std::uint32_t stencil_op_zpass{};
};

// Stable host-side vertex format for the first Vulkan bring-up path.  Values
// are the already decoded GE coordinates/colors produced by ge_renderer.cpp;
// no guest-memory format assumptions leak into the backend.
// Per-draw hardware-transform state for the Vulkan geometry frontend.
// PSP vertex format decode stays on the CPU in this hardware-transform path,
// but does not materialize clipped/screen-space
// triangles. The backend folds viewport/composition into model_to_clip once per
// draw and pushes the final constants to the vertex shader.
struct GeGpuHardwareTransform {
    std::array<float, 16> model_to_clip{};
    std::array<float, 4> model_to_view_z{};
    // The stages model_to_clip was built from (column-major), kept so the
    // backend can redraw a finished frame from a turned camera (smooth mouse
    // look): model_to_clip' = view_to_clip * R * model_to_view. `view` is the
    // GE view matrix, used to tell the scene camera from other passes.
    std::array<float, 16> view_to_clip{};
    std::array<float, 16> model_to_view{};
    std::array<float, 12> view{};
    float viewport_scale_x{};
    float viewport_scale_y{};
    float viewport_scale_z{};
    float viewport_center_x{};
    float viewport_center_y{};
    float viewport_center_z{};
    float viewport_offset_x{};
    float viewport_offset_y{};
    float uv_scale_u{1.0f};
    float uv_scale_v{1.0f};
    float uv_offset_u{};
    float uv_offset_v{};
    float fog_end{};
    float fog_slope{};
    bool depth_clip_enabled{};
    bool cull_enabled{};
    bool accept_counter_clockwise{};
    // Stage 45.5: preserve the PSP primitive topology on the native GPU path.
    // 3 = triangle list, 4 = triangle strip, 5 = fan (fan is expanded).
    std::uint32_t primitive{3u};
    // Optional affine vertex-lighting transform. For the dominant 0x0115
    // layout the normal is constant per draw; when every enabled light is
    // directional the complete PSP lighting equation is affine in vertex
    // colour. Applying it in the VS keeps the original 10-byte stream on GPU.
    bool vertex_color_affine{};
    std::array<float, 4> vertex_color_mul{1.0f, 1.0f, 1.0f, 1.0f};
    std::array<float, 4> vertex_color_add{};
    std::uint32_t logical_prim_batches{1u};
    std::uint32_t unique_vertices_decoded{};
    std::uint32_t index_reuses{};
};

struct GeGpuVertex {
    float x{};
    float y{};
    float z{};
    float w{1.0f};
    std::uint32_t rgba{0xFFFFFFFFu};
    float u{};
    float v{};
    // Packed as R8G8B8A8_UINT: enable, function, reference, mask.
    std::uint32_t alpha_control{0xFF000100u};
    // Packed as R8G8B8A8_UINT: function, use-alpha, double-color, reserved.
    std::uint32_t texture_control{};
    // Packed as R8G8B8A8_UINT. RGB is the PSP GE texture-environment color;
    // A is reserved. Required by GU_TFX_BLEND and carried flat per primitive.
    std::uint32_t texture_env{};
    // Perspective-interpolated PSP fog coefficient in [0, 1]. 1 preserves the
    // fragment color; 0 selects the flat fog color.
    float fog_factor{1.0f};
    // Packed R8G8B8A8_UINT: RGB fog color, A nonzero when fog is enabled.
    std::uint32_t fog_control{};
    // PSP projective texture denominator. The hardware interpolates U, V and Q
    // perspective-correctly, then the fragment stage samples at (U/Q, V/Q).
    float q{1.0f};
    // bit 0 = model-space/HW transform, bit 1 = culling enabled,
    // bit 2 = PSP accepts counter-clockwise faces, bit 3 = depth clip enabled.
    std::uint32_t transform_control{};
};

struct GeGpuDecodedMipLevel {
    std::uint32_t width{};
    std::uint32_t height{};
    std::span<const std::byte> rgba8{};
};

struct GeGpuBackendReport {
    GeGpuBackendKind requested{GeGpuBackendKind::Software};
    GeGpuBackendKind active{GeGpuBackendKind::Software};
    bool strict{};
    bool loader_opened{};
    bool instance_created{};
    bool device_created{};
    bool transfer_buffer_created{};
    bool transfer_memory_mapped{};
    bool command_pool_created{};
    bool transfer_self_test_passed{};
    bool offscreen_image_created{};
    bool offscreen_image_memory_bound{};
    bool offscreen_image_view_created{};
    bool render_pass_created{};
    bool framebuffer_created{};
    bool shader_modules_created{};
    bool graphics_pipeline_created{};
    bool offscreen_self_test_passed{};
    std::uint32_t physical_device_count{};
    std::uint32_t graphics_queue_family{0xFFFFFFFFu};
    std::uint32_t memory_type_index{0xFFFFFFFFu};
    std::uint64_t draw_calls{};
    // DrawInstanced/DrawIndexedInstanced calls for game geometry, after merging.
    std::uint64_t gpu_batches{};
    std::uint64_t vertices{};
    std::uint64_t textured_draw_calls{};
    std::uint64_t unique_pipeline_keys{};
    std::uint64_t unique_texture_keys{};
    // Distinct decoded images behind those keys. The gap between the two is the
    // share of the texture cache that is duplicate art differing only in sampler
    // state (filtering, wrap, LOD).
    std::uint64_t unique_texture_image_keys{};
    // Cache entries that adopted an image another entry had already decoded and
    // uploaded, instead of creating and filling a duplicate.
    std::uint64_t shared_texture_images{};
    std::uint64_t captured_draws{};
    std::uint64_t draw_ring_capacity{};
    std::uint64_t draw_ring_overwrites{};
    std::uint64_t upload_capacity_bytes{};
    // Complete host frame resource sets available for CPU/GPU overlap.
    std::uint32_t frames_in_flight_capacity{1u};
    std::uint64_t staged_draw_calls{};
    std::uint64_t staged_vertices{};
    std::uint64_t staged_bytes{};
    std::uint64_t upload_wraps{};
    std::uint64_t transfer_submissions{};
    std::uint64_t transfer_bytes{};
    // Performance diagnostics only. These counters are populated only when
    // PSPRECOMP_GPU_TIMING_DIAG is set; they do not change renderer policy.
    std::uint64_t perf_wait_for_frame_calls{};
    std::uint64_t perf_wait_for_frame_ns{};
    std::uint64_t perf_upload_flush_wait_calls{};
    std::uint64_t perf_upload_flush_wait_ns{};
    std::uint64_t perf_acquire_calls{};
    std::uint64_t perf_acquire_ns{};
    std::uint64_t perf_queue_submit_calls{};
    std::uint64_t perf_queue_submit_ns{};
    std::uint64_t perf_queue_present_calls{};
    std::uint64_t perf_queue_present_ns{};
    std::uint64_t perf_finish_frame_calls{};
    std::uint64_t perf_finish_frame_ns{};
    std::uint64_t rejected_gpu_draws{};
    std::uint32_t offscreen_width{};
    std::uint32_t offscreen_height{};
    std::uint32_t offscreen_center_rgba{};
    std::uint64_t offscreen_draw_calls{};
    std::uint64_t offscreen_readback_bytes{};
    std::uint64_t offscreen_changed_pixels{};
    std::uint64_t offscreen_checksum{};
    // Stage 24: actual VCS screen-space triangles rasterized into the configured
    // internal-resolution Vulkan target. Textures/depth are not authoritative
    // yet, so this remains a diagnostic color-geometry preview.
    std::uint64_t game_frames{};
    std::uint64_t game_draw_calls{};
    std::uint64_t game_triangles{};
    std::uint64_t game_vertices{};
    std::uint64_t hw_transform_draw_calls{};
    std::uint64_t hw_transform_vertices{};
    std::uint64_t hw_transform_prim_batches{};
    std::uint64_t hw_transform_unique_vertices_decoded{};
    std::uint64_t hw_transform_index_reuses{};
    std::uint64_t game_textured_draws_without_texture{};
    std::uint64_t game_vertex_overflows{};
    std::uint64_t game_frame_readback_bytes{};
    std::uint64_t game_frame_changed_pixels{};
    std::uint64_t game_frame_checksum{};
    std::uint64_t game_frame_vblank{};
    // Stage 25: exact CPU decode of PSP indexed textures before descriptor-backed
    // sampling lands. T4/T8 + CLUT data are cached as RGBA8 and staged into the
    // persistent upload ring so the next Vulkan stage can create images without
    // touching guest memory again.
    std::uint64_t texture_decode_requests{};
    std::uint64_t texture_cache_hits{};
    std::uint64_t decoded_texture_uploads{};
    std::uint64_t decoded_texture_bytes{};
    std::uint64_t decoded_t4_textures{};
    std::uint64_t decoded_t8_textures{};
    std::uint64_t texture_images_created{};
    std::uint64_t texture_image_uploads{};
    std::uint64_t texture_image_upload_bytes{};
    // Stage 26: descriptor-backed sampling of the Stage 25 RGBA8 VkImages.
    bool texture_descriptor_layout_created{};
    bool texture_descriptor_pool_created{};
    bool textured_shader_modules_created{};
    bool textured_pipeline_created{};
    // Stage 27: D16 depth attachment plus PSP GE compare/write state.
    bool depth_image_created{};
    bool depth_image_memory_bound{};
    bool depth_image_view_created{};
    bool depth_attachment_active{};
    std::uint64_t depth_pipeline_variants_created{};
    std::uint64_t depth_tested_game_draw_calls{};
    std::uint64_t depth_writing_game_draw_calls{};
    // Stage 28: exact PSP GE alpha compare in color and textured fragments.
    bool alpha_test_shader_active{};
    std::uint64_t alpha_tested_game_draw_calls{};
    // Stage 29: dominant PSP ADD/SRC_ALPHA/ONE_MINUS_SRC_ALPHA blend path.
    bool standard_alpha_blend_pipeline_active{};
    bool observed_blend_modes_pipeline_active{};
    std::uint64_t blend_pipeline_variants_created{};
    std::uint64_t standard_alpha_blended_game_draw_calls{};
    std::uint64_t fixed_replace_blended_game_draw_calls{};
    std::uint64_t additive_blended_game_draw_calls{};
    std::uint64_t unsupported_blend_game_draw_calls{};
    // Stage 31: complete PSP texture-function switch (MODULATE, DECAL, BLEND,
    // REPLACE and ADD), texture environment color, all uncompressed base
    // texture formats 0..7, and whole-channel color write masks.
    bool observed_texture_function_shader_active{};
    bool complete_texture_function_shader_active{};
    bool color_write_mask_pipeline_active{};
    bool base_texture_formats_active{};
    std::uint64_t modulate_texture_game_draw_calls{};
    std::uint64_t decal_texture_game_draw_calls{};
    std::uint64_t blend_texture_game_draw_calls{};
    std::uint64_t replace_texture_game_draw_calls{};
    std::uint64_t add_texture_game_draw_calls{};
    std::uint64_t double_color_texture_game_draw_calls{};
    std::uint64_t unsupported_texture_function_game_draw_calls{};
    std::uint64_t color_mask_pipeline_variants_created{};
    std::uint64_t masked_color_game_draw_calls{};
    std::uint64_t unsupported_partial_color_mask_game_draw_calls{};
    std::uint64_t decoded_direct16_textures{};
    std::uint64_t decoded_direct32_textures{};
    std::uint64_t decoded_indexed16_textures{};
    std::uint64_t decoded_indexed32_textures{};
    // Stage 32: PSP S3TC, explicit mip-level/filter state and per-fragment fog.
    bool compressed_texture_formats_active{};
    bool mipmap_state_active{};
    bool fog_shader_active{};
    std::uint64_t decoded_dxt1_textures{};
    std::uint64_t decoded_dxt3_textures{};
    std::uint64_t decoded_dxt5_textures{};
    std::uint64_t mipmapped_game_draw_calls{};
    std::uint64_t mip_linear_game_draw_calls{};
    std::uint64_t fixed_lod_game_draw_calls{};
    std::uint64_t selected_nonzero_mip_game_draw_calls{};
    bool full_mip_chain_active{};
    std::uint64_t uploaded_mip_levels{};
    std::uint64_t automatic_lod_game_draw_calls{};
    std::uint64_t slope_lod_game_draw_calls{};
    std::uint64_t fogged_game_draw_calls{};
    // Stage 33: persistent framebuffer-feedback bridge and display-target
    // selection for VCS's delayed prelight/bloom/final-composition chain.
    std::uint64_t framebuffer_targets_observed{};
    // Draws that sample the surface the guest is currently displaying.  This is
    // the empirical test for PSPRECOMP_GE_GPU_SKIP_DISPLAYED_RASTER: skipping
    // the CPU rasterization of that surface is only safe if nothing reads it
    // back, and a nonzero count here means something does.
    std::uint64_t display_framebuffer_sampled_draws{};
    // LRU eviction. evicted_textures rising while unbound_textured_draws stays
    // at zero is the cache working; unbound_textured_draws rising again means
    // the working set no longer fits and the ceilings need raising.
    std::uint64_t evicted_textures{};
    std::uint64_t recycled_texture_descriptor_sets{};
    std::uint64_t vram_feedback_refreshes{};
    // Stage 44.5 DX12: persistent EDRAM framebuffer surfaces live as native
    // D3D12 render-target/SRV resources. Feedback draws sample them GPU->GPU;
    // same-target feedback snapshots the pre-draw image on the GPU to avoid
    // the D3D12 RTV+SRV hazard without a CPU readback.
    std::uint64_t dx12_native_framebuffer_targets{};
    std::uint64_t dx12_gpu_feedback_draws{};
    std::uint64_t dx12_self_feedback_snapshots{};
    // Stage 44.6 Direct3D 12 release-candidate diagnostics.
    std::uint32_t dx12_msaa_samples{1u};
    std::uint32_t dx12_depth_bits{32u};
    std::uint64_t dx12_resolves{};
    std::uint64_t dx12_device_recoveries{};
    std::uint32_t presented_framebuffer_target{};
    // True once the rendered image goes straight to a native GPU swapchain instead
    // of being copied back to system memory and blitted with GDI.
    bool swapchain_active{};
    // Vblanks whose batches never touched the displayed framebuffer and were
    // therefore handed back to the software path instead of being presented.
    std::uint64_t frames_without_displayed_target{};
    // Vblanks where the game flipped to an already-drawn framebuffer and it was
    // presented straight away (no new draws).
    std::uint64_t flip_presents{};
    bool gpu_frame_presented_to_window{};
    bool release_candidate_ready{};
    std::uint64_t texture_samplers_created{};
    std::uint64_t texture_descriptor_sets_allocated{};
    std::uint64_t textured_game_draw_calls{};
    std::uint64_t textured_game_triangles{};
    std::uint64_t textured_game_vertices{};
    std::uint64_t missing_texture_draw_calls{};
    std::uint64_t rejected_texture_decodes{};
    std::uint64_t texture_upload_wraps{};
    std::uint64_t last_texture_key{};
    std::uint64_t last_texture_checksum{};
    std::uint32_t last_texture_width{};
    std::uint32_t last_texture_height{};
    std::uint32_t last_texture_format{};
    std::string message;
};

// Initializes the optional persistent GPU prototype. The default remains the
// bit-exact software rasterizer. Set PSPRECOMP_GE_BACKEND=vulkan to create a
// persistent Vulkan instance/device and transfer/upload path while software
// rendering remains authoritative during bring-up.
[[nodiscard]] bool initialize_ge_gpu_backend(std::string &error);
void shutdown_ge_gpu_backend() noexcept;
void ge_gpu_backend_flush_textures() noexcept;

// TEXFLUSH is an event even when the register already holds the same word.
inline void ge_write_command(std::array<std::uint32_t, 256> &commands, std::uint32_t op) noexcept {
    const auto command = op >> 24u;
    commands[command] = op;
    if (command == 0xCBu) ge_gpu_backend_flush_textures();
}

[[nodiscard]] bool ge_gpu_backend_active() noexcept;
[[nodiscard]] bool ge_gpu_backend_transfer_ready() noexcept;
[[nodiscard]] bool ge_gpu_backend_graphics_ready() noexcept;
void ge_gpu_backend_record_draw(const GeGpuDrawDescriptor &draw) noexcept;

// Every view/projection the guest loads (even when nothing is drawn with
// it), for mod rendering to find the scene camera with the game's own level
// hidden (mod_render_dx12.inl).
void ge_gpu_backend_note_view(const std::array<float, 12> &view, const std::array<float, 16> &projection) noexcept;

// Captures the dominant projected world camera for optional native post effects.
// The matrices are observed with the draw, before the GE state advances.
void ge_gpu_backend_observe_camera(const std::array<float, 12> &view,
                                   const std::array<float, 16> &projection,
                                   const std::array<float, 6> &viewport,
                                   const std::array<float, 3> &camera_position,
                                   const GeGpuDrawDescriptor &draw,
                                   std::uint32_t vertex_weight) noexcept;

// Stages already-decoded vertices into a persistently mapped Vulkan buffer.
// This does not replace the software rasterizer yet; it proves that real VCS
// geometry can cross the host->Vulkan boundary with no per-draw allocation.
[[nodiscard]] bool ge_gpu_backend_stage_vertices(
    const GeGpuDrawDescriptor &draw,
    std::span<const GeGpuVertex> vertices) noexcept;

// Resolves this draw's image version and returns true if it needs decoding.
[[nodiscard]] bool ge_gpu_backend_texture_needed(GeGpuDrawDescriptor &draw) noexcept;

// Validate once per frame and again after each TEXFLUSH. Framebuffer
// feedback uses the GPU target directly and skips source hashing.
void ge_gpu_backend_prepare_texture_keys(GeGpuDrawDescriptor &draw) noexcept;
[[nodiscard]] bool ge_gpu_backend_texture_signature_needed(
    const GeGpuDrawDescriptor &draw) noexcept;

// True when the sampled texture aliases a render target observed by the GE.
// Renderer-side upload code uses this to force framebuffer feedback to one mip
// level; generated render targets do not have a valid PSP mip chain behind them.
[[nodiscard]] bool ge_gpu_backend_is_framebuffer_feedback_texture(
    const GeGpuDrawDescriptor &draw) noexcept;

// Widescreen interface correction, expressed in the coordinates the GE renderer
// actually has: the draw's own render target, before the game's composition
// pass shrinks it into the 480x272 display.
//
// The correction has to be applied once, in the renderer, and not here. VCS
// renders on a two-vblank cycle: one vblank draws the interface, the next only
// replays 64 composition quads that copy an already-finished surface. The
// software rasterizer keeps filling guest VRAM for targets the GPU does not
// own, so correcting only the Vulkan vertices left two copies of the HUD --
// corrected on drawing vblanks, stretched on composition vblanks, alternating
// at 30 Hz on the loading screen.
struct GeGpuWidescreenHud {
    // Divide distances from source_center by this. 1 means the correction is
    // off, and every other field should be ignored.
    float shrink{1.0f};
    // Middle of the display, in this target's coordinates.
    float source_center{240.0f};
    // Target-to-display scale, so a caller can test a span against the real
    // 480 px screen width without knowing the target's size.
    float display_scale_x{1.0f};
};
[[nodiscard]] GeGpuWidescreenHud ge_gpu_backend_widescreen_hud(
    const GeGpuDrawDescriptor &draw) noexcept;

// Records a through-mode draw's reach *before* the widescreen correction moves
// it. Whether a target counts as oversized is decided from how far its draws
// go, so feeding it shrunk coordinates would let the correction argue the
// composition mapping it depends on out of existence.
void ge_gpu_backend_note_through_extent(const GeGpuDrawDescriptor &draw,
                                        float max_x, float max_y) noexcept;

// Creates the cache entry for this draw out of an image another entry already
// decoded, when the two differ only in sampler state. Returns false when there
// is no such image and the caller must decode.
//
// The cache key includes filtering, wrap mode and LOD, none of which change the
// decoded pixels, so the same art appears under many keys -- measured at 17
// keys per distinct image. Without this the duplicates are decoded from guest
// memory every time even though the result is thrown away.
[[nodiscard]] bool ge_gpu_backend_adopt_shared_texture(
    const GeGpuDrawDescriptor &draw) noexcept;

// Returns true only after the complete texture state has a sampled VkImage,
// sampler and descriptor set ready for Stage 26 draw submission.
[[nodiscard]] bool ge_gpu_backend_texture_available(
    const GeGpuDrawDescriptor &draw) noexcept;

// Stores one exact native-resolution RGBA8 decode of a T4/T8 PSP texture in the
// persistent cache and stages the bytes through the mapped Vulkan upload ring.
// This stage does not sample the image in the fragment shader yet.
[[nodiscard]] bool ge_gpu_backend_upload_decoded_texture(
    const GeGpuDrawDescriptor &draw,
    std::uint32_t width, std::uint32_t height,
    std::span<const std::byte> rgba8) noexcept;

[[nodiscard]] bool ge_gpu_backend_upload_decoded_texture_chain(
    const GeGpuDrawDescriptor &draw,
    std::span<const GeGpuDecodedMipLevel> levels) noexcept;

// Stage 40 fast path: the renderer can decode a complete mip chain directly
// into one contiguous allocation and transfer ownership here. This avoids the
// old vector-per-mip allocation followed by a second full-size pack/copy.
[[nodiscard]] bool ge_gpu_backend_upload_decoded_texture_chain_packed(
    const GeGpuDrawDescriptor &draw,
    std::uint32_t base_width, std::uint32_t base_height,
    std::uint32_t mip_levels, std::vector<std::byte> rgba8) noexcept;

// Copies the most recently accepted decoded texture for proof/debug tooling.
[[nodiscard]] bool ge_gpu_backend_copy_last_texture_rgba(
    std::span<std::byte> destination) noexcept;

// Adds already-clipped, screen-space triangle-list vertices to the current
// high-resolution Vulkan frame. Coordinates are in the PSP 480x272 viewport;
// the backend maps them to the configured internal target.
void ge_gpu_backend_accumulate_color_triangles(
    const GeGpuDrawDescriptor &draw,
    std::span<const GeGpuVertex> triangle_vertices) noexcept;

// Model-space triangle-list submission used by Stage 39.
void ge_gpu_backend_accumulate_hardware_triangles(
    const GeGpuDrawDescriptor &draw,
    const GeGpuHardwareTransform &transform,
    std::span<const GeGpuVertex> vertices,
    std::span<const std::uint32_t> triangle_indices) noexcept;

// Stage 45.4 DX12 fast path for the dominant VCS world vertex format
// (vtype 0x000115: u8 UV + 5551 colour + s16 XYZ, 10-byte stride).
// The renderer snapshots the untouched PSP bytes and lets the DX12 vertex
// shader decode them, removing the float/color conversion loop from the CPU.
// Returns false on backends that do not implement this exact packed format so
// the caller can fall back to ge_gpu_backend_accumulate_hardware_triangles().
[[nodiscard]] bool ge_gpu_backend_accumulate_hardware_packed_0115(
    const GeGpuDrawDescriptor &draw,
    const GeGpuHardwareTransform &transform,
    std::span<const std::byte> packed_vertices,
    std::uint32_t vertex_count,
    std::span<const std::uint32_t> triangle_indices) noexcept;

// GPU skinning and lighting (PSPRECOMP_GE_GPU_SKIN) for the draws the CPU's
// fast skin path takes: raw_vertices is the draw's compact run of original
// PSP records (stride bytes each), record the per-draw words that
// build_gpu_skin_record() writes (layout, material, lights, world and bone
// matrices), triangle_indices local indices as for the packed path. The DX12
// vertex shader does decode_fast_skin's arithmetic. Returns false where not
// implemented, so the caller decodes on the CPU instead.
[[nodiscard]] bool ge_gpu_backend_accumulate_hardware_skin(
    const GeGpuDrawDescriptor &draw,
    const GeGpuHardwareTransform &transform,
    std::span<const std::byte> raw_vertices,
    std::uint32_t stride,
    std::uint32_t vertex_count,
    std::span<const std::uint32_t> triangle_indices,
    std::span<const std::uint32_t> record) noexcept;

// Stage 45.5 broad raw-vertex GPU decode. The source span contains a compact
// contiguous range of original PSP records described by `layout`. `indices`
// are local indices into that compact range; an empty span means non-indexed.
// Supplies the native host window used by a backend-owned swapchain. Passing
// nullptr detaches it. DX12 uses this to present the native GE render target
// directly without routing pixels back through the CPU presenter.
void ge_gpu_backend_set_native_window(void *native_window) noexcept;

// Publishes the framebuffer address the guest is currently displaying
// (sceDisplaySetFrameBuf). The frame assembler needs it to tell the displayed
// surface apart from the offscreen render targets VCS also draws into, which
// otherwise alternate into the window as unrelated images.
void ge_gpu_backend_set_display_framebuffer(std::uint32_t address) noexcept;

// Finishes one real VCS GPU preview frame at vblank, submits it once, waits for
// completion and stores an RGBA8 readback. Returns true when a new frame exists.
[[nodiscard]] bool ge_gpu_backend_finish_color_frame(std::uint64_t vblank) noexcept;

// Smooth mouse look. When enabled, each finished game frame is kept (one per
// framebuffer, so both the frame on screen and the one being drawn exist) and
// the host takes over presentation:
//  - reproject_displayed_frame redraws the frame currently on screen with the
//    scene camera turned by `view_rotation` (3x3 row-major, view space) and
//    presents it. Only batches drawn with that frame's dominant camera view are
//    turned, so the first-person weapon and the HUD stay put.
//  - present_displayed presents a freshly flipped framebuffer as it is.
// frame_serial counts real game frames; displayed_frame reports the serial and
// scene camera (GE 4x3 view) of the frame on screen.
void ge_gpu_backend_set_reprojection_enabled(bool enabled) noexcept;
[[nodiscard]] std::uint64_t ge_gpu_backend_frame_serial() noexcept;
[[nodiscard]] bool ge_gpu_backend_displayed_frame(std::uint64_t &serial, std::array<float, 12> &view) noexcept;
[[nodiscard]] bool ge_gpu_backend_present_displayed() noexcept;
[[nodiscard]] bool ge_gpu_backend_reproject_displayed_frame(std::uint64_t vblank,
                                                            const std::array<float, 9> &view_rotation) noexcept;

// Frame interpolation (60 Hz presentation of a 20 FPS game). latest_frame
// reports the newest finished game frame that has a scene camera, the vblank
// it finished on and how many vblanks after its predecessor (0 when the
// predecessor is unusable). present_interpolated redraws that frame with
// everything moved `alpha` (0..1) of the way from the previous frame to it:
// the camera position, every object matched in both frames and the weapon;
// the camera is then turned by `view_rotation` as in reproject_displayed_frame.
struct GeGpuInterpolationStats {
    std::uint32_t batches{};
    std::uint32_t matched{};
    std::uint32_t moved{};
    std::uint32_t unmatched{};
    std::uint32_t snapped{};
    std::uint32_t deformed{};   // animated (CPU-skinned) meshes blended per vertex
    bool camera_interpolated{};
};
[[nodiscard]] bool ge_gpu_backend_latest_frame(std::uint64_t &serial, std::uint64_t &drawn_vblank,
                                               std::uint64_t &interval_vblanks) noexcept;
[[nodiscard]] bool ge_gpu_backend_present_interpolated(std::uint64_t vblank, float alpha,
                                                       const std::array<float, 9> &view_rotation,
                                                       GeGpuInterpolationStats *stats) noexcept;

// A picture between two of a 30 FPS game's: the picture on screen drawn once
// more, its 3D scene turned by where the player looks by then. The game's own
// target is not touched. The function gives the turn (column-major, in view
// space, applied after everything the game did) from how the picture was last
// drawn to now; it is called right before the commands are recorded, for the
// game's own pictures too (between false), which are then turned the same way.
// False: no turn, and for a picture between, no such picture. nullptr: off.
using GePictureTurn = bool (*)(bool between, std::array<float, 16> &turn);
void ge_gpu_backend_set_picture_turn(GePictureTurn turn) noexcept;
// What stands between the camera and the one it looks at, drawn see-through:
// the 3D scene's draws within an ellipse on the screen round him, nearer than he
// is, above his feet and over them on the screen (what is below them there, the
// ground of a slope or a stair before him, hides nothing). By leaving out samples and pixels, so nothing has to be
// sorted. In the space the draws arrive in (the camera at 0, looking down -z).
struct GeViewFade {
    float centre[3]{};
    float up[3]{};              // straight up there, and how far along it his feet are
    float ground = 0.0f;
    float half_width = 0.0f, half_height = 0.0f;
    float before = 0.0f;        // so much nearer than the centre at least
    float strength = 0.0f;      // 0: nothing to do; 1: all of it gone
};
// Asked once for each picture of the game's, right before it is recorded.
using GePictureFade = bool (*)(GeViewFade &fade);
void ge_gpu_backend_set_picture_fade(GePictureFade fade) noexcept;
// Another look for the 3D scene of a picture: one pass over it before the first
// flat draw (HUD, menus), which stay as they are. A picture that does not begin
// with a clear and a 3D scene is left alone. Numbers as parts of one, 0: none.
struct GePictureLook {
    bool on = false;
    bool neutral = false;                // the whole pass, changing nothing (tests)
    bool between_too = true;             // false: a picture between that a test keeps has the game's look (a pair)
    bool between_sun = true;             // false: the same, without the shadows of the sun alone
    bool between_ground = true;          // false: the same, with the game's round shadows alone
    float light = 0.0f, shadow = 0.0f;   // how much warmer (cooler: below 0) bright and dark parts are
    float contrast = 0.0f, pivot = 0.4f;
    float colour = 0.0f;                 // stronger colours
    float corners = 0.0f;                // darker corners
    float glow = 0.0f, glow_from = 0.85f; // light round what is brighter than that
    float glow_warm = 0.0f;              // how much red counts as bright: lava
    float shade = 0.0f;                  // soft shadows where things touch, under smoke, fire and water
    float shade_reach = 0.0f;            // from how far away something can still shade, in the game's units
    float shade_warm = 0.0f;             // the shade's colour: above 0 warm, below 0 cool
    float fires = 0.0f;                  // how much flames and lamps light what stands round them
    float flicker = 0.0f;                // how much that light wavers; it does so by the picture's number
    // The sun's shadows: how strong; where it is, from the place, in the place's own space; how
    // much brighter a point in it is and how much darker one out of it (1: black), at full
    // strength; and a number for the place: another one, and what was known of it is forgotten.
    float sun = 0.0f;
    std::array<float, 3> sun_from{0.0f, 1.0f, 0.0f}, sun_light{}, sun_dark{};
    std::uint32_t place = 0u;
    // A round wall the place's sky is painted on: its middle (x, z), how far away it stands at
    // height 0 (0: none) and how much farther for each unit up, in the place's own space.
    // No shadow falls on it. Known only together with the sun.
    std::array<float, 4> sky_wall{};
    // The round shadows under large creatures, laid on the ground: how many corners the game's
    // flat card for them has (0: they stay as the game draws them).
    std::uint32_t ground_shadow = 0u;
};
// Asked once for each picture of the game's, right before it is recorded. `world`:
// the picture before had a 3D scene.
using GePictureLookOf = bool (*)(GePictureLook &look, bool world);
void ge_gpu_backend_set_picture_look(GePictureLookOf look) noexcept;
struct GePictureLookCounts { std::uint64_t lit = 0, no_world = 0, no_clear = 0, flat_first = 0, between = 0, shaded = 0, lights = 0, lights_us = 0, sun_pieces = 0, sun_far = 0, sun_missing = 0, sun_moving = 0, sun_us = 0, on_ground = 0; };   // lights: in the last picture; the processor's time for them in all
[[nodiscard]] GePictureLookCounts ge_gpu_backend_picture_look_counts() noexcept;
// Whether the picture on screen can be drawn once more; and when it was shown.
[[nodiscard]] bool ge_gpu_backend_between_ready() noexcept;
[[nodiscard]] std::chrono::steady_clock::time_point ge_gpu_backend_last_shown() noexcept;
// Everything given to the GPU so far is done.
[[nodiscard]] bool ge_gpu_backend_idle() noexcept;
// `paced`: the frame limiter is on, so one still being drawn at the game's next
// picture means that the GPU is behind (without it they come back to back).
[[nodiscard]] bool ge_gpu_backend_draw_between(std::uint64_t vblank, bool paced) noexcept;
// The next picture between as RGBA (tests); a record of its own, apart from the snapshots below.
void ge_gpu_backend_request_between_snapshot() noexcept;
[[nodiscard]] bool ge_gpu_backend_take_between_snapshot(std::vector<std::byte> &rgba, std::uint32_t &width, std::uint32_t &height) noexcept;

[[nodiscard]] bool ge_gpu_backend_copy_game_frame_rgba(
    std::span<std::byte> destination) noexcept;

// Asks for one RGBA8 copy of the next finished frame (as displayed, at the
// internal resolution). Costs one GPU wait on that frame only; menu clicks
// use it to see where the game's highlight is.
void ge_gpu_backend_request_snapshot() noexcept;
// Same, but of the framebuffer at a guest address (VRAM 0x04xxxxxx or its
// offset) as it stands when the frame finishes, not of the displayed one.
// Falls back to the displayed frame if there is no such target.
void ge_gpu_backend_request_snapshot_of(std::uint32_t address) noexcept;
// Hands over the requested snapshot once it exists.
// A model's place on screen, for host tools (the MHFU village editor): the
// last game frame's model_to_clip and viewport of a hardware-transformed draw
// whose model_to_view columns have the watched lengths -- a model drawn with
// only its own scale, such as a stage model, so that world to clip is
// model_to_clip times 1/scale. Watch with the lengths, stop with zeros.
struct GeGpuModelOnScreen {
    std::array<float, 16> model_to_clip{};
    float viewport_scale_x{}, viewport_scale_y{}, viewport_center_x{}, viewport_center_y{};
    float viewport_offset_x{}, viewport_offset_y{};
    std::uint64_t vblank{};
};
void ge_gpu_backend_watch_model(float length_x, float length_y, float length_z) noexcept;
[[nodiscard]] bool ge_gpu_backend_watched_model(GeGpuModelOnScreen &out) noexcept;

[[nodiscard]] bool ge_gpu_backend_take_snapshot(std::vector<std::byte> &rgba, std::uint32_t &width,
                                                std::uint32_t &height) noexcept;

// True when finished frames are presented by the backend itself through a
// native GPU swapchain. The caller must not present the window in that case.
[[nodiscard]] bool ge_gpu_backend_presents_directly() noexcept;

// Framebuffer address (masked to VRAM) whose image the GPU rendered and put on
// screen last, or 0 when the GPU owns nothing. Rasterizing that surface again
// on the CPU produces pixels no one reads.
[[nodiscard]] std::uint32_t ge_gpu_backend_owned_framebuffer() noexcept;

// Framebuffer address (masked to VRAM) the guest last handed to
// sceDisplaySetFrameBuf, or 0 when the swapchain is not presenting. While the
// backend presents its own image this surface never reaches the screen, so the
// composition VCS rasterizes into it is only needed by whatever samples it back.
[[nodiscard]] std::uint32_t ge_gpu_backend_display_framebuffer() noexcept;

// Borrowed view of the last readback, valid until the next finished frame.
// Presenting through this avoids allocating and copying a desktop-sized RGBA
// buffer on every vblank.
[[nodiscard]] std::span<const std::byte> ge_gpu_backend_game_frame_rgba() noexcept;

// Copies the cached 64x64 RGBA8 offscreen self-test result. This is intended
// for validation/proof tooling; game output still comes from the software GE.
[[nodiscard]] bool ge_gpu_backend_copy_offscreen_rgba(
    std::span<std::byte> destination) noexcept;

void ge_gpu_backend_mark_window_presented() noexcept;

// CPU presentation: while set, GPU frames are dropped so the window shows the
// guest framebuffer, and the software rasterizer draws every GE target. Used
// while the game writes movie frames straight into a framebuffer and draws GE
// overlays on top: the GPU path cannot see the CPU-written pixels.
void ge_gpu_backend_set_cpu_presentation(bool active) noexcept;
[[nodiscard]] bool ge_gpu_backend_cpu_presentation() noexcept;
// Shows a CPU-decoded RGBA frame through the native swapchain (GDI paints are
// invisible once a flip-model swapchain owns the window). False if unavailable.
[[nodiscard]] bool ge_gpu_backend_present_cpu_frame(std::span<const std::byte> rgba,
                                                    std::uint32_t width, std::uint32_t height) noexcept;

[[nodiscard]] GeGpuBackendReport ge_gpu_backend_report();
[[nodiscard]] const char *ge_gpu_backend_name(GeGpuBackendKind kind) noexcept;

} // namespace vcs
