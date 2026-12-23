#include "ge_gpu_backend.hpp"

#include <array>
#include <bit>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace vcs {
std::span<const std::byte> ge_test_skin_data();
std::span<const std::uint32_t> ge_test_skin_refs();
std::span<const std::uint32_t> ge_test_indices();
void ge_test_disable_skin_reuse();

namespace {
void require(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}

// VSMainSkin reads the header followed by a 4x3 world matrix, bones and lights.
using Record = std::vector<std::uint32_t>;
constexpr auto bits(float value) { return std::bit_cast<std::uint32_t>(value); }
constexpr unsigned red = 0x0000ff, blue = 0xff0000;
Record skin_record(unsigned rgb) {
    Record r(32);
    r[0] = 2u | (1u << 8) | (1u << 16) | (3u << 23); // one bone, byte UV, float XYZ
    r[1] = (4u << 24) | 1u;
    r[3] = 0xff000000u | rgb;
    for (unsigned base : {8u, 20u})
        r[base] = r[base + 4] = r[base + 8] = bits(1.f);
    return r;
}

std::vector<std::byte> snapshot() {
    std::vector<std::byte> pixels;
    unsigned width{}, height{};
    require(ge_gpu_backend_take_snapshot(pixels, width, height) && width == 480 && height == 272 &&
            pixels.size() == width * height * 4, "Missing skin readback");
    return pixels;
}

std::vector<std::byte> render(bool reuse, bool indexed, unsigned frame) {
    constexpr unsigned fb = 0x04088000;
    ge_gpu_backend_set_display_framebuffer(fb);
    GeGpuDrawDescriptor draw{};
    draw.framebuffer_address = fb;
    draw.framebuffer_stride = 512;
    draw.framebuffer_format = 3;
    draw.depth_test_enabled = true;
    draw.depth_function = 1; // always
    GeGpuHardwareTransform hw{};
    hw.viewport_scale_x = hw.viewport_scale_y = 1.f;
    hw.model_to_clip = hw.model_to_view = hw.view_to_clip =
        {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    hw.view = {1,0,0, 0,1,0, 0,0,1, 0,0,0};
    hw.model_to_view_z[2] = 1.f;
    require(ge_test_skin_data().empty() && ge_test_skin_refs().empty(), "Stale frame input");

    // The quad uses a non-identity index stream with an unused vertex.
    struct Vertex { std::uint32_t weight_uv; float x, y, z; };
    constexpr std::array<unsigned, 6> indices{0, 2, 3, 3, 2, 4};
    Record previous;
    std::size_t previous_offset = 0;
    auto submit = [&](const Record &record, float x, bool reject = false) {
        const Vertex vertices[] = {{128,x,32,0}, {128,0,0,0}, {128,x+32,32,0},
                                   {128,x,64,0}, {128,x+32,64,0}};
        const auto raw = std::as_bytes(std::span(vertices));
        const auto before = ge_test_skin_data().size();
        const auto first = ge_test_skin_refs().size();
        const auto start_index = ge_test_indices().size();
        auto order = indices;
        if (reject) order.back() = 5;
        const bool accepted = ge_gpu_backend_accumulate_hardware_skin(
            draw, hw, raw, sizeof(Vertex), 5, order, record);
        if (reject) {
            require(!accepted && ge_test_skin_data().size() == before &&
                    ge_test_skin_refs().size() == first && ge_test_indices().size() == start_index,
                    "Invalid skin draw did not roll back");
            return;
        }
        require(accepted, "Skin draw rejected");
        const bool shared = reuse && previous == record;
        const auto rec = shared ? previous_offset : before;
        const auto vertex_base = before + (shared ? 0 : record.size() * 4);
        const auto data = ge_test_skin_data();
        const auto refs = ge_test_skin_refs();
        const auto ib = ge_test_indices();
        require(data.size() == vertex_base + raw.size() && refs.size() == first + (indexed ? 10 : 12) &&
                ib.size() == start_index + (indexed ? 6 : 0), "Wrong skin storage or index mode");
        require(!std::memcmp(data.data() + rec, record.data(), record.size() * 4) &&
                !std::memcmp(data.data() + vertex_base, raw.data(), raw.size()), "Skin bytes changed");
        for (std::size_t i = 0; i < (indexed ? 5u : 6u); ++i) {
            const auto source = indexed ? i : order[i];
            require(refs[first + 2*i] == rec &&
                    refs[first + 2*i + 1] == vertex_base + source * sizeof(Vertex), "Wrong shader reference");
        }
        previous_offset = rec;
        previous = record;
    };

    auto r = skin_record(red);
    submit(r, 16);
    auto invalid = skin_record(blue);
    invalid.resize(44);
    submit(invalid, 0, true);
    submit(r, 80);
    submit(r, 144);
    r[29] = bits(64.f); // change only the bone translation
    submit(r, 144);
    r[3] = 0xff000000u | blue;
    submit(r, 208);
    submit(r, 272);
    // A longer record with identical prefix must get its own storage.
    r.resize(44);
    submit(r, 336);
    r[0] |= 1u | (1u << 12);
    r[7] = r[34] = r[41] = bits(1.f); // alpha, light direction Z and diffuse green
    r[17] = bits(-64.f);
    submit(r, 400);

    // Direct triangles share a record with the preceding indexed quad.
    // Then change only a late light component. The material and matrices
    // at the beginning of the record are still identical.
    for (unsigned i = 0; i < 2; ++i) {
        const float x = i ? 160.f : 80.f;
        const Vertex tri[] = {{128,x,96,0}, {128,x+32,96,0}, {128,x,128,0}};
        if (i) r[42] = bits(1.f);
        const auto raw = std::as_bytes(std::span(tri));
        const auto start = ge_test_skin_data().size();
        const auto first = ge_test_skin_refs().size();
        const auto rec = reuse && !i ? previous_offset : start;
        const auto pos = start + (reuse && !i ? 0u : r.size() * 4);
        require(ge_gpu_backend_accumulate_hardware_skin(draw, hw, raw, sizeof(Vertex), 3, {}, r),
                "Direct triangle rejected");
        const auto data = ge_test_skin_data();
        const auto refs = ge_test_skin_refs();
        require(data.size() == pos + raw.size() && refs.size() == first + 6 &&
                !std::memcmp(data.data() + rec, r.data(), r.size() * 4) &&
                !std::memcmp(data.data() + pos, raw.data(), raw.size()), "Wrong direct triangle bytes");
        for (unsigned v = 0; v < 3; ++v)
            require(refs[first + 2*v] == rec && refs[first + 2*v + 1] == pos + v * sizeof(Vertex),
                    "Wrong direct triangle reference");
    }

    ge_gpu_backend_request_snapshot();
    (void)ge_gpu_backend_finish_color_frame(frame);
    auto image = snapshot();
    constexpr unsigned expected[] = {red, red, red, red, blue, blue, 0x00ff00};
    for (unsigned i = 0; i < 7; ++i) {
        unsigned value{};
        std::memcpy(&value, image.data() + 4 * (48 * 480 + 32 + 64*i), 4);
        require((value & 0xffffff) == expected[i], "Wrong skin material, light or position");
    }
    for (unsigned i = 0; i < 2; ++i) {
        unsigned value{};
        std::memcpy(&value, image.data() + 4 * (104 * 480 + 88 + i * 80), 4);
        require((value & 0xffffff) == (i ? 0xffff00u : 0x00ff00u), "Wrong direct triangle lighting");
    }
    ge_gpu_backend_request_snapshot();
    (void)ge_gpu_backend_reproject_displayed_frame(frame + 1, {1,0,0, 0,1,0, 0,0,1});
    require(snapshot() == image, "Skin replay changed pixels");
    return image;
}
} // namespace

void check_dx12_skin(bool reuse, bool indexed) {
    ge_gpu_backend_set_reprojection_enabled(true);
    const auto first = render(reuse, indexed, 1);
    require(render(reuse, indexed, 3) == first, "Frame reset changed pixels");
    ge_test_disable_skin_reuse();
    require(render(false, indexed, 5) == first, "Reuse changed offscreen pixels");
}
} // namespace vcs
