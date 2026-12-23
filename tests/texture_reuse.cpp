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
#include <vector>

// Run the real GE rasterizer and DX12 backend without a game, window or HUD.
namespace vcs {
bool ge_test_t8(const psprecomp::GuestMemory &, const std::array<std::uint32_t, 256> &,
                std::uint32_t level, bool expect_table, bool checked_palette);
bool ge_test_texture_reserve(bool enabled);
void check_dx12_skin(bool reuse, bool indexed);
std::size_t ge_test_reserve_count(unsigned side);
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
bool check_t8() {
    psprecomp::GuestMemory mem;
    constexpr unsigned ram = 0x08880000u, palette = 0x08810000u;
    std::vector<std::uint8_t> indices(1024u * 2048u);
    for (unsigned i = 0; i < indices.size(); ++i)
        indices[i] = static_cast<std::uint8_t>(i * 73u ^ (i >> 5));
    mem.copy_in(ram, indices);
    mem.copy_in(0x04010000u, std::span(indices).first(32768));
    mem.copy_in(0x041ff800u, std::span(indices).first(1024));
    std::array<std::uint32_t, 256> regs{};
    regs[0xc3] = 5; // T8
    regs[0xb0] = palette & 0xffffff;
    regs[0xb1] = (palette >> 8) & 0xf0000;
    const auto check = [&](unsigned base, unsigned level, unsigned w, unsigned h, unsigned pitch,
                           bool fast, bool checked = false) {
        regs[0xa0 + level] = base & 0xffffff;
        regs[0xa8 + level] = ((base >> 8) & 0xf0000) | pitch;
        regs[0xb8 + level] = w | (h << 8);
        if (!ge_test_t8(mem, regs, level, fast, checked)) {
            std::fprintf(stderr, "T8 mismatch base=%08x mip=%u size=%ux%u pitch=%u swizzle=%u clut=%x checked=%d\n",
                         base, level, 1u << w, 1u << h, pitch, regs[0xc2], regs[0xc5], checked);
            return false;
        }
        return true;
    };
    for (unsigned pass : {0u, 1u}) {
        // Reuse the same CLUT address with different contents.
        for (unsigned i = 0; i < 1024; ++i)
            mem.store8(palette + i, static_cast<std::uint8_t>((i * 137u ^ (i >> 4)) + pass));
        for (unsigned swizzle : {0u, 1u}) {
            regs[0xc2] = swizzle;
            for (unsigned format = 0; format < 4; ++format) {
                for (unsigned transform : {0xff00u, 0x21f04u, 0x1f0f0cu}) {
                    regs[0xc5] = format | transform;
                    if (!check(ram, 0, 7, 7, 145, true) ||       // padded rows
                        !check(0x04010000u, 3, 3, 7, 24, true, true) || // partial block, checked CLUT
                        !check(ram, 7, 4, 5, 16, false) ||      // below the cutoff
                        !check(0x041ff800u, 1, 5, 5, 32, false) || // unresolved full span
                        !check(ram, 2, 6, 6, 32, false))        // overlapping rows
                        return false;
                }
            }
        }
    }
    regs[0xc5] = 0xff03;
    return check(ram, 0, 10, 11, 1024, true); // large enough for the worker path
}

constexpr unsigned fb = 0x04088000, vertices = 0x08800000;
constexpr unsigned red = 0xff0000ff, blue = 0xffff0000;

bool check_pair(psprecomp::GuestMemory &mem, unsigned texture, bool change, bool flush, unsigned frame, bool patch = false, unsigned side = 8) {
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
    regs[0xa8] = ((texture >> 8) & 0xf0000) | side;
    regs[0xb8] = side == 128 ? 0x707 : side == 64 ? 0x606 : 0x303;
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

int main(int argc, char **argv) try {
    using namespace vcs;
    if (argc == 2 && std::strcmp(argv[1], "--t8") == 0) return check_t8() ? 0 : 1;
    const bool gpu = argc > 1;
    config.rendering.backend = gpu ? RenderingBackend::DirectX12 : RenderingBackend::Software;
    config.rendering.dx12_ge_color = gpu;
    config.rendering.msaa = 1;
    config.rendering.frame_interpolation = false;
    std::string error;
    if (!initialize_ge_gpu_backend(error) || ge_gpu_backend_active() != gpu)
        throw std::runtime_error("GE initialization failed: " + error);
    if (gpu && (std::strcmp(argv[1], "--skin") == 0 || std::strcmp(argv[1], "--skin-off") == 0)) {
        check_dx12_skin(std::strcmp(argv[1], "--skin") == 0, argc > 2 && std::strcmp(argv[2], "--indexed") == 0);
        shutdown_ge_gpu_backend();
        return 0;
    }
    psprecomp::GuestMemory memory;
    bool ok = true;
    unsigned frame = 0;
    if (gpu && (std::strcmp(argv[1], "--reserve") == 0 || std::strcmp(argv[1], "--no-reserve") == 0)) {
        const bool enabled = std::strcmp(argv[1], "--reserve") == 0;
        if (!ge_test_texture_reserve(enabled)) throw std::runtime_error("DX12 reserve capacity or pressure check failed");
        for (unsigned side : {64u, 128u}) {
            const auto before = ge_test_reserve_count(side);
            ok &= check_pair(memory, 0x08900000u, true, true, ++frame, false, side);
            const auto after = ge_test_reserve_count(side);
            if (enabled ? after >= before : after != 0) throw std::runtime_error("Unexpected DX12 reserve use");
        }
        shutdown_ge_gpu_backend();
        return ok && !ge_test_reserve_count(64) && !ge_test_reserve_count(128) ? 0 : 1;
    }
    for (unsigned texture : {0x08900000u, 0x04180000u}) {
        for (bool change : {false, true})
            for (bool flush : {false, true})
                ok &= check_pair(memory, texture, change, flush, ++frame);
        ok &= check_pair(memory, texture, true, true, ++frame, true, 64);
    }
    shutdown_ge_gpu_backend();
    return ok ? 0 : 1;
} catch (const std::exception &error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 2;
}
