#include "ge_gpu_backend.hpp"
#include "ge_renderer.hpp"
#include "vcs_config.hpp"
#include "vcs_fps_overlay.hpp"
#include "vcs_project2dfx.hpp"
#include "vcs_runtime_log.hpp"
#include "psp_host_shared.hpp"

#include <cstdio>
#include <cstring>
#include <stdexcept>

// Run the real GE rasterizer and DX12 backend without a game, window or HUD.
namespace vcs {
VcsConfiguration config;
const VcsConfiguration &vcs_configuration() { return config; }
DisplaySurfaceDimensions resolve_display_surface_dimensions(const DisplayConfiguration &) noexcept { return {}; }
InternalResolutionDimensions resolve_internal_resolution(const RenderingConfiguration &) noexcept { return {}; }
float widescreen_stretch_factor(const VcsConfiguration &, unsigned, unsigned) noexcept { return 1.f; }
PresentationRectangle calculate_presentation_rectangle(unsigned, unsigned, unsigned, unsigned,
                                                        DisplayAspectMode, bool) noexcept { return {0, 0, 480, 272}; }
void runtime_log_line(std::string_view) {}
void runtime_log_error(std::string_view category, std::string_view message) {
    std::fprintf(stderr, "%s: %s\n", std::string(category).c_str(), std::string(message).c_str());
}
const std::uint64_t &host_display_vblank_index() { static const std::uint64_t value = 1; return value; }
void fps_overlay_observe_draw(const GeGpuDrawDescriptor &, unsigned) noexcept {}
bool project2dfx_observe_camera_hot(const GeGpuDrawDescriptor &, unsigned, std::uint64_t) noexcept { return false; }
void project2dfx_observe_camera(const std::array<float, 12> &, const std::array<float, 16> &,
                               float, float, float, float, float, float, float, float, float,
                               const GeGpuDrawDescriptor &, unsigned, std::uint64_t) noexcept {}
} // namespace vcs

namespace {
using namespace vcs;
constexpr unsigned fb = 0x04088000, vertices = 0x08800000;
constexpr unsigned red = 0xff0000ff, blue = 0xffff0000;

bool check_pair(psprecomp::GuestMemory &mem, unsigned texture, bool change, bool flush, unsigned frame, bool patch = false) {
    std::array<std::uint32_t, 256> regs{};
    GeTransformState transform{};
    reset_ge_transform_state(transform);
    regs[0x12] = (1u << 23) | (3u << 7) | 3u; // through, float XYZ and UV
    regs[0x9c] = fb & 0xffffff;
    regs[0x9d] = 512;
    regs[0xd2] = 3; // RGBA8888 framebuffer
    regs[0xd5] = 479 | (271 << 10);
    regs[0x1e] = 1;
    regs[0xa0] = texture & 0xffffff;
    const unsigned side = patch ? 64 : 8;
    regs[0xa8] = ((texture >> 8) & 0xf0000) | side;
    regs[0xb8] = patch ? 0x606 : 0x303;
    regs[0xc3] = 3; // RGBA8888 texture
    regs[0xc9] = 0x103; // replace
    auto draw = [&](float x, bool issue_flush) {
        if (issue_flush) ge_write_command(regs, 0xcb000000);
        const float uv = static_cast<float>(side);
        const float sprite[] = {0, 0, x, 32, 0, uv, uv, x + 64, 96, 0};
        mem.copy_in(vertices, {reinterpret_cast<const std::uint8_t *>(sprite), sizeof sprite});
        GeRenderStats stats{};
        std::string error;
        if (!render_ge_primitive(mem, regs, transform, vertices, 0, (6 << 16) | 2, stats, error, 1, frame))
            throw std::runtime_error(error);
    };
    ge_gpu_backend_set_display_framebuffer(fb);
    auto fill = [&](unsigned color) {
        for (unsigned i = 0; i < side * side; ++i) mem.store32(texture + 4 * i, color);
    };
    fill(red);
    draw(32, true);
    if (patch) {
        // Four central texels between the old RAM signature's sample lines.
        for (unsigned y : {31u, 32u})
            for (unsigned x : {31u, 32u}) mem.store32(texture + 4 * (y * side + x), blue);
    } else {
        fill(change ? blue : red);
    }
    draw(128, flush);
    draw(224, false); // the selected version must persist until the next flush
    fill(red);
    draw(320, true); // the identical command word is another event
    std::array<unsigned, 4> colors{};
    constexpr unsigned centers[] = {64, 160, 256, 352};
    if (ge_gpu_backend_active()) {
        ge_gpu_backend_request_snapshot();
        (void)ge_gpu_backend_finish_color_frame(frame);
        std::vector<std::byte> data;
        unsigned w{}, h{};
        if (!ge_gpu_backend_take_snapshot(data, w, h) || w != 480 || h != 272 || data.size() != w*h*4)
            throw std::runtime_error("Missing DX12 readback");
        for (unsigned i = 0; i < colors.size(); ++i)
            std::memcpy(&colors[i], &data[(64 * w + centers[i]) * 4], 4);
    } else {
        for (unsigned i = 0; i < colors.size(); ++i)
            colors[i] = mem.load32(fb + (64 * 512 + centers[i]) * 4);
    }
    std::printf("%08x change=%d flush=%d patch=%d pixels=%08x %08x %08x %08x\n",
                texture, change, flush, patch, colors[0], colors[1], colors[2], colors[3]);
    // Without a flush, DX12 may reuse the last validated texture.
    const bool cached = ge_gpu_backend_active() && !flush && colors[1] == red;
    const unsigned middle = change && !cached ? blue : red;
    return colors == std::array<unsigned, 4>{red, middle, middle, red};
}
}

int main(int argc, char **) try {
    using namespace vcs;
    const bool gpu = argc > 1;
    config.rendering.backend = gpu ? RenderingBackend::DirectX12 : RenderingBackend::Software;
    config.rendering.dx12_ge_color = gpu;
    config.rendering.msaa = 1;
    config.rendering.frame_interpolation = false;
    std::string error;
    if (!initialize_ge_gpu_backend(error) || ge_gpu_backend_active() != gpu)
        throw std::runtime_error("GE initialization failed: " + error);
    psprecomp::GuestMemory memory;
    bool ok = true;
    unsigned frame = 0;
    for (unsigned texture : {0x08900000u, 0x04180000u}) {
        for (bool change : {false, true})
            for (bool flush : {false, true})
                ok &= check_pair(memory, texture, change, flush, ++frame);
        ok &= check_pair(memory, texture, true, true, ++frame, true);
    }
    shutdown_ge_gpu_backend();
    return ok ? 0 : 1;
} catch (const std::exception &error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 2;
}
