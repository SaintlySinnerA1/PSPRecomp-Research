// Mod drawing in the DX12 backend (see mod_render.hpp). Included by
// ge_gpu_backend_dx12.cpp inside `namespace vcs { namespace {`, after every
// helper it uses, so it shares the backend's state and pipelines.

struct ModTexture {
    mod::Image pending;  // until uploaded
    ComPtr<ID3D12Resource> image;
    std::uint32_t srv{0u};
    bool uploaded{false};
};

struct ModMeshDraw {
    std::uint32_t static_id{0u};  // 0 = this frame's vertex list
    std::uint32_t first_vertex{0u};
    std::uint32_t first_index{0u};
    std::uint32_t index_count{0u};
    std::array<float, 16> world{};
    std::uint32_t texture{0u};
    bool blend{false};
    bool lines{false};
    bool sky{false};
    bool additive{false};  // blended as src alpha + dest (render_sprite)
    std::uint32_t terrain{0u};  // render_create_terrain material, drawn with the terrain shader
    std::uint32_t skin_mesh{0u};  // render_skinned: vertices from the skinning output, indices from this mesh
};

struct ModTerrain {
    std::uint32_t palette{0u}, mask_a{0u}, mask_b{0u};
    std::array<float, 16> constants{};  // the shader's b1, framebuffer format filled in per draw
};

struct ModHudQuad {
    float x, y, w, h;
    std::uint32_t rgba;
    std::uint32_t texture;
    float u0, v0, u1, v1;
};

struct ModGlyph {
    float u0, v0, u1, v1;
    float advance;  // pixels at the atlas size
};

struct ModUploadBuffer {
    ComPtr<ID3D12Resource> buffer;
    std::byte *mapped{nullptr};
    std::size_t capacity{0u};
};

struct ModStaticMesh {
    std::vector<Dx12UploadVertex> vertices;  // until uploaded
    std::vector<std::uint32_t> indices;
    ModUploadBuffer gpu;
    std::size_t vertex_bytes{0u}, index_offset{0u};
    std::uint32_t index_count{0u};
    bool uploaded{false};
};

// A skinned mesh's bind pose (render_create_skin_mesh): SkinVertex data,
// then the indices, in one buffer.
struct ModSkinMesh {
    std::vector<mod::SkinVertex> vertices;  // until uploaded
    std::vector<std::uint32_t> indices;
    ModUploadBuffer gpu;
    std::size_t index_offset{0u};
    std::uint32_t vertex_count{0u}, index_count{0u};
    bool uploaded{false};
};

// One render_skinned call: the compute shader's constants (b0), laid out as
// the HLSL cbuffer below.
struct ModSkinJob {
    std::uint32_t mesh{0u};
    std::uint32_t count{0u}, joint_count{0u}, joint_base{0u}, out_base{0u};
    float ambient{0.55f}, lit{1.0f}, pad0{0.0f}, pad1{0.0f};
    float color[4]{};
    float light[4]{};
    float world[12]{};  // rows of the placement's 3x3 (xyz, w unused)
};

struct ModRenderState {
    std::map<std::uint32_t, ModStaticMesh> statics;
    std::uint32_t next_static{1u};
    std::vector<Dx12UploadVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<ModMeshDraw> draws;
    std::vector<ModHudQuad> hud;
    std::map<std::uint32_t, ModTexture> textures;
    std::uint32_t next_texture{1u};
    std::array<ModUploadBuffer, kFrameCount> world_upload;
    std::array<ModUploadBuffer, kFrameCount> hud_upload;
    ComPtr<ID3D12PipelineState> hud_pipeline;
    bool hud_pipeline_failed{false};
    std::uint32_t font_texture{0u};
    bool font_tried{false};
    std::array<ModGlyph, 96> glyphs{};
    std::array<mod::HudFont, mod::kHudFontSlots> fonts{};  // slot 0 unused: the built-in font above
    float font_cell_px{1.0f};
    float font_cell_w_px{1.0f};
    std::uint32_t drawn_meshes{0u}, drawn_triangles{0u}, drawn_quads{0u};
    // The scene camera of the last drawn frame (render_camera).
    bool camera_valid{false};
    std::array<float, 16> camera_view{};
    std::array<float, 16> camera_clip{};
    std::array<float, 6> camera_viewport{};  // scale x/y, centre x/y, offset x/y
    float camera_near{0.0f}, camera_far{0.0f};  // view distances (the far one as drawn)
    float far_override{0.0f};                   // render_set_far: 0 = the game's
    mod::Vec3 hint{};
    // Views the guest loaded this frame (ge_gpu_backend_note_view).
    struct NotedView {
        std::array<float, 12> view;
        std::array<float, 16> projection;
    };
    std::vector<NotedView> noted_views;
    std::vector<NotedView> frame_views;  // the last frame's, reused by replays of it
    // Diagnostics (render_stats): views noted last frame, nearest distance, camera kind.
    std::uint32_t diag_noted{0u};
    float diag_nearest{-1.0f};
    int diag_camera{0};  // 0 none, 1 from batches, 2 from a noted view
    std::uint32_t hint_age{~0u};  // frames since render_camera_hint
    // Terrain materials and their shader.
    std::map<std::uint32_t, ModTerrain> terrains;
    std::uint32_t next_terrain{1u};
    ComPtr<ID3D12RootSignature> terrain_root;
    ComPtr<ID3DBlob> terrain_pixel;
    std::map<std::uint64_t, ComPtr<ID3D12PipelineState>> terrain_pipelines;
    bool terrain_failed{false};
    // GPU skinning (render_skinned): bind poses, this frame's jobs and joint
    // matrices (3 float4 rows each), and the posed vertices they make.
    std::map<std::uint32_t, ModSkinMesh> skin_meshes;
    std::uint32_t next_skin_mesh{1u};
    std::vector<ModSkinJob> skin_jobs;
    std::vector<float> skin_joints;
    std::uint32_t skin_out_count{0u};
    std::array<ModUploadBuffer, kFrameCount> skin_joint_upload;
    ComPtr<ID3D12Resource> skin_out;
    std::size_t skin_out_capacity{0u};
    D3D12_RESOURCE_STATES skin_out_state{D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
    // Replays of a game frame draw its lists again: skin once per list.
    std::uint64_t skin_generation{1u}, skin_done_generation{0u};
    ComPtr<ID3D12RootSignature> skin_root;
    ComPtr<ID3D12PipelineState> skin_pipeline;
    int skin_ready{0};  // 0 not tried, 1 ready, -1 failed or turned off
    std::uint32_t skinned_vertices{0u};  // last list, for render_stats
};

ModRenderState &mod_render() {
    static ModRenderState instance;
    return instance;
}

std::array<float, 16> mod_from_ge_view(const std::array<float, 12> &v) noexcept {
    return {v[0], v[1], v[2], 0.0f, v[3], v[4], v[5], 0.0f, v[6], v[7], v[8], 0.0f, v[9], v[10], v[11], 1.0f};
}

// Inverse of an affine column-major 4x4 (any 3x3 part, not only rotations).
std::array<float, 16> mod_affine_inverse(const std::array<float, 16> &m) noexcept {
    const float a = m[0], b = m[4], c = m[8];
    const float d = m[1], e = m[5], f = m[9];
    const float g = m[2], h = m[6], i = m[10];
    const float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    float det = a * A + b * B + c * C;
    if (std::abs(det) < 1.0e-20f) det = 1.0e-20f;
    const float inv = 1.0f / det;
    std::array<float, 16> r{};
    r[0] = A * inv;
    r[1] = B * inv;
    r[2] = C * inv;
    r[4] = -(b * i - c * h) * inv;
    r[5] = (a * i - c * g) * inv;
    r[6] = -(a * h - b * g) * inv;
    r[8] = (b * f - c * e) * inv;
    r[9] = -(a * f - c * d) * inv;
    r[10] = (a * e - b * d) * inv;
    r[15] = 1.0f;
    const float tx = m[12], ty = m[13], tz = m[14];
    r[12] = -(r[0] * tx + r[4] * ty + r[8] * tz);
    r[13] = -(r[1] * tx + r[5] * ty + r[9] * tz);
    r[14] = -(r[2] * tx + r[6] * ty + r[10] * tz);
    return r;
}

bool mod_ensure_upload(Dx12GeState &s, ModUploadBuffer &upload, std::size_t needed, bool exact = false) noexcept {
    if (upload.capacity >= needed && upload.buffer) return true;
    std::size_t capacity = exact ? needed : std::max<std::size_t>({needed, upload.capacity * 2u, 1u << 20u});
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = capacity;
    desc.Height = 1u;
    desc.DepthOrArraySize = 1u;
    desc.MipLevels = 1u;
    desc.SampleDesc.Count = 1u;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> buffer;
    if (FAILED(s.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ,
                                                 nullptr, IID_PPV_ARGS(&buffer))))
        return false;
    void *mapped = nullptr;
    const D3D12_RANGE none{0u, 0u};
    if (FAILED(buffer->Map(0u, &none, &mapped))) return false;
    // This slot's previous use finished (its fence was waited for), so the
    // old buffer can go.
    upload.buffer = buffer;
    upload.mapped = static_cast<std::byte *>(mapped);
    upload.capacity = capacity;
    return true;
}

std::uint32_t mod_sampler(Dx12GeState &s) noexcept {
    GeGpuDrawDescriptor draw{};
    draw.texture_enabled = true;
    draw.texture_linear = true;
    draw.texture_min_linear = true;
    draw.texture_mag_linear = true;
    draw.texture_mipmap_enabled = true;  // mod textures carry full mip chains
    draw.texture_mipmap_linear = true;
    draw.texture_max_level = 15u;
    return ensure_sampler(s, draw);
}

// Builds the font atlas with GDI the first time text is drawn.
void mod_build_font(Dx12GeState &) noexcept {
    ModRenderState &m = mod_render();
    if (m.font_tried) return;
    m.font_tried = true;
    constexpr int kCell = 64, kColumns = 16, kRows = 6;
    constexpr int kWidth = kCell * kColumns, kHeight = kCell * kRows;
    HDC dc = CreateCompatibleDC(nullptr);
    if (dc == nullptr) return;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = kWidth;
    info.bmiHeader.biHeight = -kHeight;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HFONT font = CreateFontW(-48, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    if (bitmap == nullptr || bits == nullptr || font == nullptr) {
        if (font) DeleteObject(font);
        if (bitmap) DeleteObject(bitmap);
        DeleteDC(dc);
        return;
    }
    HGDIOBJ old_bitmap = SelectObject(dc, bitmap);
    HGDIOBJ old_font = SelectObject(dc, font);
    std::memset(bits, 0, static_cast<std::size_t>(kWidth) * kHeight * 4u);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    for (int i = 0; i < 96; ++i) {
        const wchar_t ch = static_cast<wchar_t>(32 + i);
        const int cx = (i % kColumns) * kCell, cy = (i / kColumns) * kCell;
        TextOutW(dc, cx + 4, cy + 2, &ch, 1);
        SIZE size{};
        GetTextExtentPoint32W(dc, &ch, 1, &size);
        m.glyphs[i] = {static_cast<float>(cx) / kWidth, static_cast<float>(cy) / kHeight,
                       static_cast<float>(cx + kCell) / kWidth, static_cast<float>(cy + kCell) / kHeight,
                       static_cast<float>(size.cx)};
    }
    GdiFlush();
    mod::Image image;
    image.width = kWidth;
    image.height = kHeight;
    image.rgba.resize(static_cast<std::size_t>(kWidth) * kHeight * 4u);
    const auto *source = static_cast<const std::uint8_t *>(bits);
    for (std::size_t p = 0; p < static_cast<std::size_t>(kWidth) * kHeight; ++p) {
        const std::uint8_t coverage = std::max({source[p * 4u], source[p * 4u + 1u], source[p * 4u + 2u]});
        image.rgba[p * 4u] = image.rgba[p * 4u + 1u] = image.rgba[p * 4u + 2u] = 255u;
        image.rgba[p * 4u + 3u] = coverage;
    }
    SelectObject(dc, old_font);
    SelectObject(dc, old_bitmap);
    DeleteObject(font);
    DeleteObject(bitmap);
    DeleteDC(dc);
    m.font_cell_px = static_cast<float>(kCell);
    m.font_cell_w_px = static_cast<float>(kCell);
    m.font_texture = mod::render_create_texture(image);
}

// Copies new textures to the GPU; needs an open command list.
// The next mip level of an RGBA8 picture (2x2 box filter, colour weighted by
// alpha so cut-out edges do not darken).
mod::Image mod_half_image(const mod::Image &image) noexcept {
    mod::Image half;
    half.width = std::max(1, image.width / 2);
    half.height = std::max(1, image.height / 2);
    half.rgba.resize(static_cast<std::size_t>(half.width) * half.height * 4u);
    for (int y = 0; y < half.height; ++y)
        for (int x = 0; x < half.width; ++x) {
            unsigned sum[4]{}, weighted[3]{};
            for (int dy = 0; dy < 2; ++dy)
                for (int dx = 0; dx < 2; ++dx) {
                    const int sx = std::min(image.width - 1, x * 2 + dx), sy = std::min(image.height - 1, y * 2 + dy);
                    const std::uint8_t *p = image.rgba.data() + (static_cast<std::size_t>(sy) * image.width + sx) * 4u;
                    for (int c = 0; c < 4; ++c) sum[c] += p[c];
                    for (int c = 0; c < 3; ++c) weighted[c] += p[c] * p[3];
                }
            std::uint8_t *out = half.rgba.data() + (static_cast<std::size_t>(y) * half.width + x) * 4u;
            for (int c = 0; c < 3; ++c)
                out[c] = static_cast<std::uint8_t>(sum[3] != 0u ? (weighted[c] + sum[3] / 2u) / sum[3] : (sum[c] + 2u) / 4u);
            out[3] = static_cast<std::uint8_t>((sum[3] + 2u) / 4u);
        }
    return half;
}

void mod_upload_textures(Dx12GeState &s) noexcept {
    ModRenderState &m = mod_render();
    for (auto &[id, texture] : m.textures) {
        if (texture.uploaded || texture.pending.width <= 0 || texture.pending.height <= 0) continue;
        // The full mip chain, so distant and tiled textures do not shimmer.
        std::vector<mod::Image> levels;
        levels.push_back(std::move(texture.pending));
        while (levels.back().width > 1 || levels.back().height > 1) levels.push_back(mod_half_image(levels.back()));
        const UINT mip_count = static_cast<UINT>(levels.size());
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = static_cast<UINT64>(levels[0].width);
        desc.Height = static_cast<UINT>(levels[0].height);
        desc.DepthOrArraySize = 1u;
        desc.MipLevels = static_cast<UINT16>(mip_count);
        desc.Format = kColorFormat;
        desc.SampleDesc.Count = 1u;
        desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        texture.pending = {};
        if (FAILED(s.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
                                                     nullptr, IID_PPV_ARGS(&texture.image))))
            continue;
        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(mip_count);
        std::vector<UINT> rows(mip_count);
        std::vector<UINT64> row_sizes(mip_count);
        UINT64 total = 0u;
        s.device->GetCopyableFootprints(&desc, 0u, mip_count, 0u, footprints.data(), rows.data(), row_sizes.data(), &total);
        ModUploadBuffer staging;
        if (!mod_ensure_upload(s, staging, static_cast<std::size_t>(total), true)) {
            texture.image.Reset();
            continue;
        }
        for (UINT level = 0; level < mip_count; ++level) {
            const mod::Image &image = levels[level];
            for (UINT row = 0; row < rows[level]; ++row)
                std::memcpy(staging.mapped + footprints[level].Offset + static_cast<std::size_t>(row) * footprints[level].Footprint.RowPitch,
                            image.rgba.data() + static_cast<std::size_t>(row) * image.width * 4u,
                            static_cast<std::size_t>(image.width) * 4u);
            D3D12_TEXTURE_COPY_LOCATION destination{};
            destination.pResource = texture.image.Get();
            destination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            destination.SubresourceIndex = level;
            D3D12_TEXTURE_COPY_LOCATION source{};
            source.pResource = staging.buffer.Get();
            source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            source.PlacedFootprint = footprints[level];
            s.list->CopyTextureRegion(&destination, 0u, 0u, 0u, &source, nullptr);
        }
        transition(s.list.Get(), texture.image.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        s.frames[s.frame_cursor].transient_resources.push_back(staging.buffer);
        texture.srv = allocate_texture_srv(s);
        if (texture.srv == 0u) {
            texture.image.Reset();
            continue;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Format = kColorFormat;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels = mip_count;
        s.device->CreateShaderResourceView(texture.image.Get(), &srv, srv_cpu(s, texture.srv));
        texture.uploaded = true;
    }
}

std::uint32_t mod_texture_srv(std::uint32_t id) noexcept {
    ModRenderState &m = mod_render();
    const auto found = m.textures.find(id);
    return found != m.textures.end() && found->second.uploaded ? found->second.srv : 0u;
}

void mod_note_view(const std::array<float, 12> &view, const std::array<float, 16> &projection) noexcept {
    ModRenderState &m = mod_render();
    if (m.hint_age >= 30u) return;
    for (auto &noted : m.noted_views)
        if (noted.view == view) {
            noted.projection = projection;
            return;
        }
    if (m.noted_views.size() >= 32u) m.noted_views.erase(m.noted_views.begin());
    m.noted_views.push_back({view, projection});
}

struct ModCamera {
    bool valid{false};
    GeGpuHardwareTransform transform{};  // the reference's, or one built from a noted view
    std::uint32_t target{0u};
    std::array<float, 16> clip_from_world{};
    std::array<float, 16> view_from_world{};
    const Dx12Batch *reference{nullptr};
    bool synthetic{false};  // built from a noted view (no world batches use it)
    std::array<float, 12> view{};
};

// render_set_far: the depth row of the projection rebuilt so the game's near
// plane stays where it is and the far plane moves out to m.far_override.
// Depth after the viewport is A + B / w (w = distance along the view axis
// for the PSP's projection, clip w = c * view z); A and B are solved again
// from the two planes. Only rows 2 of the projection changes, so x, y and
// screen positions are untouched. Depth is 32-bit float: no precision worry.
void mod_extend_far(ModCamera &camera, ModRenderState &m) noexcept {
    m.camera_near = m.camera_far = 0.0f;
    const std::array<float, 16> view_inverse = mod_affine_inverse(camera.view_from_world);
    std::array<float, 16> p = mat4_multiply(camera.clip_from_world, view_inverse);  // clip from view
    const float za = camera.transform.viewport_scale_z / 65535.0f, zb = camera.transform.viewport_center_z / 65535.0f;
    const float a = p[10], b = p[14], c = p[11];
    if (std::fabs(c) < 1e-6f || std::fabs(za) < 1e-9f || std::fabs(p[2]) > 1e-4f || std::fabs(p[6]) > 1e-4f) return;
    const float A = za * a / c + zb, B = za * b;
    if (std::fabs(A) < 1e-9f || std::fabs(1.0f - A) < 1e-9f) return;
    const float w0 = -B / A, w1 = B / (1.0f - A);  // where depth is 0 and 1
    if (!(w0 > 0.0f) || !(w1 > 0.0f)) return;
    const bool near_is_0 = w0 < w1;
    const float plane_n = near_is_0 ? w0 : w1, plane_f = near_is_0 ? w1 : w0;
    m.camera_near = plane_n;
    m.camera_far = plane_f;
    if (!(m.far_override > plane_f)) return;
    const float d_near = near_is_0 ? 0.0f : 1.0f, d_far = 1.0f - d_near;
    const float B2 = (d_near - d_far) / (1.0f / plane_n - 1.0f / m.far_override);
    const float A2 = d_near - B2 / plane_n;
    p[14] = B2 / za;
    p[10] = (A2 - zb) * c / za;
    camera.clip_from_world = mat4_multiply(p, camera.view_from_world);
    m.camera_clip = camera.clip_from_world;
    m.camera_far = m.far_override;
}

// PSPRECOMP_MODCAM_DIAG=1: one stderr line per camera pick -- the kind
// (0 no scene view, 1 from a world batch, 2 from a noted view, 3 none), the
// camera's position and its distance from the hint, clip_from_world[0] and
// [5] and the reference batch's size -- to catch a frame that picks wrong.
void mod_camera_diag(const Dx12GeState &s, const ModCamera &camera, int kind) noexcept {
    static const bool on = std::getenv("PSPRECOMP_MODCAM_DIAG") != nullptr;
    if (!on) return;
    const ModRenderState &m = mod_render();
    const std::array<float, 16> world = mod_affine_inverse(camera.view_from_world);
    const float dx = world[12] - m.hint.x, dy = world[13] - m.hint.y, dz = world[14] - m.hint.z;
    std::uint32_t count = 0u;
    if (camera.reference != nullptr) count = camera.reference->indexed ? camera.reference->index_count : camera.reference->vertex_count;
    std::cerr << "[modcam] f=" << s.frame_serial << " kind=" << kind << " pos=" << world[12] << "," << world[13] << ","
              << world[14] << " hint_d=" << std::sqrt(dx * dx + dy * dy + dz * dz) << " fwd=" << world[8] << ","
              << world[9] << "," << world[10] << " p0=" << camera.clip_from_world[0] << " p5="
              << camera.clip_from_world[5] << " ref=" << count << " batches=" << s.batches.size()
              << " noted=" << m.frame_views.size() << '\n';
}

// The camera the scene is being drawn with -- including a smooth-look turn
// or an interpolated position during replays -- taken from a static world
// batch: clip_from_world = model_to_clip * inverse(model_to_view) * view.
ModCamera mod_find_camera(const Dx12GeState &s) noexcept {
    ModCamera camera;
    if (!dominant_scene_view(s.batches, camera.view, camera.target)) {
        mod_camera_diag(s, camera, 0);
        return camera;
    }
    const ModRenderState &hinted = mod_render();
    if (hinted.hint_age < 30u) {
        // The scene view whose camera is nearest the hint.
        float best = 1e30f;
        for (const Dx12Batch &batch : s.batches) {
            if (!batch.hardware_transform || batch.draw.through || batch.draw.clear_mode || !batch.draw.depth_test_enabled)
                continue;
            const std::array<float, 16> world = mod_affine_inverse(mod_from_ge_view(batch.transform.view));
            const float dx = world[12] - hinted.hint.x, dy = world[13] - hinted.hint.y, dz = world[14] - hinted.hint.z;
            const float d = dx * dx + dy * dy + dz * dz;
            if (d < best) {
                best = d;
                camera.view = batch.transform.view;
                camera.target = batch.draw.framebuffer_address & 0x001FFFF0u;
            }
        }
    }
    std::uint32_t best_count = 0u;
    for (const Dx12Batch &batch : s.batches) {
        if (!batch.hardware_transform || batch.draw.through || batch.draw.clear_mode || !batch.draw.depth_test_enabled ||
            !batch.draw.depth_write_enabled || batch.transform.view != camera.view ||
            (batch.draw.framebuffer_address & 0x001FFFF0u) != camera.target)
            continue;
        const std::uint32_t count = batch.indexed ? batch.index_count : batch.vertex_count;
        if (camera.reference == nullptr || count > best_count) {
            camera.reference = &batch;
            best_count = count;
        }
    }
    // A small batch is no world: with the game's own world hidden (the DAO
    // arena) a muzzle flash, spark or tracer can be the only depth-writing
    // batch with the scene view, and its transform -- a sprite, reprojected
    // on its own during replays -- gave a camera whose projection jumped for
    // as long as it was on screen (the world "teleported" and shook on every
    // pistol shot). Prefer a noted view then, as when there is no batch.
    constexpr std::uint32_t kMinWorldReference = 512u;
    const bool weak_reference = camera.reference != nullptr && best_count < kMinWorldReference;
    // With the game's own world hidden nothing may be drawn with the scene
    // view: build the camera from the nearest view the guest loaded, with
    // any depth-tested batch on the same screen as the draw-state reference.
    ModRenderState &noted = mod_render();
    if (!noted.noted_views.empty()) {
        noted.frame_views.swap(noted.noted_views);
        noted.noted_views.clear();
    }
    const std::vector<ModRenderState::NotedView> &views = noted.frame_views;
    noted.diag_noted = static_cast<std::uint32_t>(views.size());
    noted.diag_camera = camera.reference != nullptr ? 1 : 0;
    noted.diag_nearest = -1.0f;
    if (noted.hint_age < 30u && !views.empty()) {
        const auto distance = [&](const std::array<float, 12> &v) {
            const std::array<float, 16> world = mod_affine_inverse(mod_from_ge_view(v));
            const float dx = world[12] - noted.hint.x, dy = world[13] - noted.hint.y, dz = world[14] - noted.hint.z;
            return dx * dx + dy * dy + dz * dz;
        };
        const float current = camera.reference != nullptr && !weak_reference ? distance(camera.view) : 1e30f;
        const ModRenderState::NotedView *best = nullptr;
        float best_d = current;
        for (const auto &v : views) {
            const float d = distance(v.view);
            if (noted.diag_nearest < 0.0f || d < noted.diag_nearest * noted.diag_nearest) noted.diag_nearest = std::sqrt(d);
            if (d < best_d * 0.25f && d < 40.0f * 40.0f) {
                best_d = d;
                best = &v;
            }
        }
        if (best != nullptr) {
            const Dx12Batch *reference = nullptr;
            std::uint32_t best_count = 0u;
            for (const Dx12Batch &batch : s.batches) {
                if (!batch.hardware_transform || batch.draw.through || batch.draw.clear_mode || !batch.draw.depth_test_enabled)
                    continue;
                const std::uint32_t count = batch.indexed ? batch.index_count : batch.vertex_count;
                if (reference == nullptr || count > best_count) {
                    reference = &batch;
                    best_count = count;
                }
            }
            if (reference != nullptr) {
                camera.reference = reference;
                camera.view = best->view;
                camera.target = reference->draw.framebuffer_address & 0x001FFFF0u;
                camera.transform = reference->transform;
                camera.transform.view = best->view;
                camera.transform.view_to_clip = best->projection;
                const std::array<float, 16> view4 = mod_from_ge_view(best->view);
                camera.clip_from_world = mat4_multiply(best->projection, view4);
                camera.view_from_world = view4;
                camera.valid = true;
                camera.synthetic = true;
                noted.diag_camera = 2;
                noted.camera_valid = true;
                noted.camera_view = camera.view_from_world;
                noted.camera_clip = camera.clip_from_world;
                const GeGpuHardwareTransform &t = camera.transform;
                noted.camera_viewport = {t.viewport_scale_x, t.viewport_scale_y, t.viewport_center_x,
                                         t.viewport_center_y, t.viewport_offset_x, t.viewport_offset_y};
                mod_extend_far(camera, noted);
                mod_camera_diag(s, camera, 2);
                return camera;
            }
        }
    }
    if (camera.reference == nullptr) {
        mod_camera_diag(s, camera, 3);
        return camera;
    }
    camera.transform = camera.reference->transform;
    const GeGpuHardwareTransform &t = camera.reference->transform;
    const std::array<float, 16> view = mod_from_ge_view(camera.view);
    const std::array<float, 16> clip_from_view = mat4_multiply(t.model_to_clip, mod_affine_inverse(t.model_to_view));
    camera.clip_from_world = mat4_multiply(clip_from_view, view);
    camera.view_from_world = view;
    camera.valid = true;
    ModRenderState &m = mod_render();
    m.camera_valid = true;
    m.camera_view = camera.view_from_world;
    m.camera_clip = camera.clip_from_world;
    m.camera_viewport = {t.viewport_scale_x, t.viewport_scale_y, t.viewport_center_x,
                         t.viewport_center_y, t.viewport_offset_x, t.viewport_offset_y};
    mod_extend_far(camera, m);
    mod_camera_diag(s, camera, 1);
    return camera;
}

// Whether the mod meshes go in before this batch: the scene's world has been
// drawn and the batch starts what comes after it on the scene target (the
// weapon's own camera, a depth clear, screen-space HUD or effects).
bool mod_world_boundary(const ModCamera &camera, const Dx12Batch &batch, bool scene_seen) noexcept {
    // A camera from a noted view has no world batches: go in before the
    // first 3D batch on its screen (the weapon or effects; the frame clear
    // and the full-screen backdrop come before it).
    if (camera.valid && camera.synthetic)
        return batch.hardware_transform && !batch.draw.clear_mode && !batch.draw.through &&
               (batch.draw.framebuffer_address & 0x001FFFF0u) == camera.target;
    if (!camera.valid || !scene_seen) return false;
    if ((batch.draw.framebuffer_address & 0x001FFFF0u) != camera.target) return false;
    return batch.draw.clear_mode || batch.draw.through || !batch.hardware_transform || batch.transform.view != camera.view;
}

bool mod_is_scene_batch(const ModCamera &camera, const Dx12Batch &batch) noexcept {
    return camera.valid && batch.hardware_transform && !batch.draw.through && batch.transform.view == camera.view &&
        (batch.draw.framebuffer_address & 0x001FFFF0u) == camera.target;
}

// --- Terrain (render_create_terrain): a palette atlas blended per pixel ----

const char *kModTerrainShader = R"HLSL(
Texture2D<float4> PaletteTexture : register(t0);
Texture2D<float4> MaskATexture : register(t1);
Texture2D<float4> MaskBTexture : register(t2);
SamplerState TileSampler : register(s0);
SamplerState MaskSampler : register(s1);
cbuffer Terrain : register(b1) {
    float4 RepeatA;    // tiles in atlas column 0, rows 0..3
    float4 RepeatB;    // column 1
    float4 Inner;      // inset u, v; tiling size u, v (atlas units)
    float2 TileSize;   // one atlas cell
    uint FramebufferFormat;
    float Unused;
};
struct VSOut {
    float4 position : SV_POSITION;
    float4 color : COLOR0;
    float2 uv : TEXCOORD0;
    float q : TEXCOORD1;
    float fogFactor : FOG0;
};
float Quantize(float value, float levels) { return floor(saturate(value) * levels + 0.5) / levels; }
float4 QuantizeFramebuffer(float4 color, uint format) {
    color = saturate(color);
    if ((format & 3u) == 0u) {
        color.rgb = float3(Quantize(color.r, 31.0), Quantize(color.g, 63.0), Quantize(color.b, 31.0));
        color.a = 1.0;
    } else if ((format & 3u) == 1u) {
        color.rgb = float3(Quantize(color.r, 31.0), Quantize(color.g, 31.0), Quantize(color.b, 31.0));
        color.a = color.a >= 0.5 ? 1.0 : 0.0;
    } else if ((format & 3u) == 2u) {
        color = float4(Quantize(color.r, 15.0), Quantize(color.g, 15.0), Quantize(color.b, 15.0), Quantize(color.a, 15.0));
    }
    return color;
}
float3 TileColor(float2 cell, float repeat, float2 uv, float2 gx, float2 gy) {
    float2 t = frac(uv * repeat);
    float2 scale = repeat * Inner.zw;
    return PaletteTexture.SampleGrad(TileSampler, cell + Inner.xy + t * Inner.zw, gx * scale, gy * scale).rgb;
}
float4 TerrainPS(VSOut input) : SV_TARGET {
    float2 uv = input.uv;
    float2 gx = ddx(uv), gy = ddy(uv);
    float4 a = MaskATexture.Sample(MaskSampler, uv);
    float4 b = MaskBTexture.Sample(MaskSampler, uv);
    float3 sum = float3(0.0, 0.0, 0.0);
    float total = 0.0;
    [unroll] for (int k = 0; k < 4; ++k) {
        float2 row = float2(0.0, k * TileSize.y);
        if (a[k] > 0.003) { sum += a[k] * TileColor(row, RepeatA[k], uv, gx, gy); total += a[k]; }
        if (b[k] > 0.003) { sum += b[k] * TileColor(row + float2(TileSize.x, 0.0), RepeatB[k], uv, gx, gy); total += b[k]; }
    }
    float3 albedo = total > 0.0 ? sum / total : float3(0.5, 0.5, 0.5);
    return QuantizeFramebuffer(float4(saturate(input.color.rgb) * albedo, 1.0), FramebufferFormat);
}
)HLSL";

bool mod_ensure_terrain_shader(Dx12GeState &s) noexcept {
    ModRenderState &m = mod_render();
    if (m.terrain_root && m.terrain_pixel) return true;
    if (m.terrain_failed) return false;
    m.terrain_failed = true;
    ComPtr<ID3DBlob> errors;
    if (FAILED(vcs::cached_d3d_compile(kModTerrainShader, std::strlen(kModTerrainShader), "ModTerrain", nullptr, nullptr, "TerrainPS",
                          "ps_5_1", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0u, &m.terrain_pixel, &errors))) {
        if (errors) OutputDebugStringA(static_cast<const char *>(errors->GetBufferPointer()));
        return false;
    }
    D3D12_DESCRIPTOR_RANGE ranges[3]{};
    D3D12_ROOT_PARAMETER parameters[5]{};
    for (UINT i = 0; i < 3u; ++i) {
        ranges[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        ranges[i].NumDescriptors = 1u;
        ranges[i].BaseShaderRegister = i;
        parameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[i].DescriptorTable.NumDescriptorRanges = 1u;
        parameters[i].DescriptorTable.pDescriptorRanges = &ranges[i];
        parameters[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    }
    parameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;  // the GE vertex shader's b0
    parameters[3].Constants.ShaderRegister = 0u;
    parameters[3].Constants.Num32BitValues = 40u;
    parameters[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    parameters[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[4].Constants.ShaderRegister = 1u;
    parameters[4].Constants.Num32BitValues = 16u;
    parameters[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC samplers[2]{};
    for (UINT i = 0; i < 2u; ++i) {
        samplers[i].AddressU = samplers[i].AddressV = samplers[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[i].MaxLOD = D3D12_FLOAT32_MAX;
        samplers[i].ShaderRegister = i;
        samplers[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        samplers[i].ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    }
    samplers[0].Filter = D3D12_FILTER_ANISOTROPIC;
    samplers[0].MaxAnisotropy = 8u;
    samplers[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = 5u;
    desc.pParameters = parameters;
    desc.NumStaticSamplers = 2u;
    desc.pStaticSamplers = samplers;
    desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ComPtr<ID3DBlob> blob;
    if (FAILED(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors))) return false;
    if (FAILED(s.device->CreateRootSignature(0u, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&m.terrain_root))))
        return false;
    m.terrain_failed = false;
    return true;
}

ID3D12PipelineState *mod_terrain_pipeline(Dx12GeState &s, const GeGpuDrawDescriptor &draw) noexcept {
    ModRenderState &m = mod_render();
    if (!mod_ensure_terrain_shader(s)) return nullptr;
    const std::uint64_t key = pipeline_key(draw);
    if (const auto found = m.terrain_pipelines.find(key); found != m.terrain_pipelines.end()) return found->second.Get();
    std::string error;
    ComPtr<ID3D12PipelineState> pipeline =
        create_pipeline(s, draw, false, false, false, error, m.terrain_root.Get(), m.terrain_pixel.Get());
    if (!pipeline) return nullptr;
    ID3D12PipelineState *raw = pipeline.Get();
    m.terrain_pipelines.emplace(key, std::move(pipeline));
    return raw;
}

// Records the mod meshes into the scene target (which the caller has bound).
// Afterwards every cached binding of the caller is stale.
const char *kModSkinShader = R"HLSL(
struct SkinVertex { float3 p; float3 n; float2 uv; uint2 j; float4 w; };
struct OutVertex { float x; float y; float z; float w; uint rgba; float u; float v; float fog; float q; };
StructuredBuffer<SkinVertex> Source : register(t0);
StructuredBuffer<float4> Joints : register(t1);
RWStructuredBuffer<OutVertex> Output : register(u0);
cbuffer Job : register(b0) {
    uint Count; uint JointCount; uint JointBase; uint OutBase;
    float Ambient; float Lit; float Pad0; float Pad1;
    float4 Color;
    float4 Light;
    float4 World0; float4 World1; float4 World2;
};
uint Channel(float value, uint shift) { return (uint)(saturate(value) * 255.0 + 0.5) << shift; }
[numthreads(64, 1, 1)]
void SkinCS(uint3 id : SV_DispatchThreadID) {
    if (id.x >= Count) return;
    const SkinVertex v = Source[id.x];
    const uint js[4] = { v.j.x & 0xFFFFu, v.j.x >> 16, v.j.y & 0xFFFFu, v.j.y >> 16 };
    const float ws[4] = { v.w.x, v.w.y, v.w.z, v.w.w };
    float4 r0 = 0, r1 = 0, r2 = 0;
    float total = 0;
    [unroll] for (int k = 0; k < 4; ++k) {
        if (ws[k] > 0 && js[k] < JointCount) {
            const uint b = JointBase + js[k] * 3;
            r0 += Joints[b] * ws[k]; r1 += Joints[b + 1] * ws[k]; r2 += Joints[b + 2] * ws[k];
            total += ws[k];
        }
    }
    if (total > 0) {
        r0 /= total; r1 /= total; r2 /= total;
    } else {  // no weights (or a rigid mesh): the fallback matrix after the joints
        const uint b = JointBase + JointCount * 3;
        r0 = Joints[b]; r1 = Joints[b + 1]; r2 = Joints[b + 2];
    }
    const float4 p = float4(v.p, 1);
    const float3 n = float3(dot(r0.xyz, v.n), dot(r1.xyz, v.n), dot(r2.xyz, v.n));
    float shade = 1;
    if (Lit > 0) {
        const float3 wn = float3(dot(World0.xyz, n), dot(World1.xyz, n), dot(World2.xyz, n));
        const float len = length(wn);
        const float d = len > 0 ? dot(wn, Light.xyz) / len : 1;
        shade = Ambient + (1 - Ambient) * max(0, d);
    }
    OutVertex o;
    o.x = dot(r0, p); o.y = dot(r1, p); o.z = dot(r2, p); o.w = 1;
    o.rgba = Channel(Color.r * shade, 0) | Channel(Color.g * shade, 8) | Channel(Color.b * shade, 16) | Channel(Color.a, 24);
    o.u = v.uv.x; o.v = v.uv.y; o.fog = 1; o.q = 1;
    Output[OutBase + id.x] = o;
}
)HLSL";

bool mod_ensure_skin_pipeline(Dx12GeState &s) noexcept {
    ModRenderState &m = mod_render();
    if (m.skin_ready != 0) return m.skin_ready > 0;
    m.skin_ready = -1;
    if (!s.device) {
        m.skin_ready = 0;  // try again once the device exists
        return false;
    }
    if (const char *env = std::getenv("PSPRECOMP_GPU_SKIN"); env != nullptr && std::strcmp(env, "0") == 0) return false;
    ComPtr<ID3DBlob> code, errors;
    if (FAILED(vcs::cached_d3d_compile(kModSkinShader, std::strlen(kModSkinShader), "ModSkin", nullptr, nullptr, "SkinCS", "cs_5_0",
                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0u, &code, &errors))) {
        std::fprintf(stderr, "[mod] skinning shader failed: %s\n",
                     errors ? static_cast<const char *>(errors->GetBufferPointer()) : "?");
        return false;
    }
    D3D12_ROOT_PARAMETER parameters[4]{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[0].Descriptor.ShaderRegister = 0u;
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[1].Descriptor.ShaderRegister = 1u;
    parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    parameters[2].Descriptor.ShaderRegister = 0u;
    parameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[3].Constants.ShaderRegister = 0u;
    parameters[3].Constants.Num32BitValues = sizeof(ModSkinJob) / 4u - 1u;  // all but the mesh id
    for (D3D12_ROOT_PARAMETER &p : parameters) p.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = 4u;
    desc.pParameters = parameters;
    ComPtr<ID3DBlob> blob;
    if (FAILED(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors))) return false;
    if (FAILED(s.device->CreateRootSignature(0u, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&m.skin_root))))
        return false;
    D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = m.skin_root.Get();
    pso.CS = {code->GetBufferPointer(), code->GetBufferSize()};
    if (FAILED(s.device->CreateComputePipelineState(&pso, IID_PPV_ARGS(&m.skin_pipeline)))) return false;
    m.skin_ready = 1;
    return true;
}

// Poses this list's skinned meshes into skin_out (once per game frame; the
// replays between game frames reuse it).
void mod_run_skinning(Dx12GeState &s) noexcept {
    ModRenderState &m = mod_render();
    if (m.skin_jobs.empty() || m.skin_done_generation == m.skin_generation) return;
    if (!mod_ensure_skin_pipeline(s)) return;
    for (auto &[id, mesh] : m.skin_meshes) {
        if (mesh.uploaded) continue;
        const std::size_t vertex_bytes = mesh.vertices.size() * sizeof(mod::SkinVertex);
        mesh.index_offset = (vertex_bytes + 255u) & ~std::size_t{255u};
        const std::size_t bytes = mesh.index_offset + mesh.indices.size() * sizeof(std::uint32_t);
        if (!mod_ensure_upload(s, mesh.gpu, bytes, true)) continue;
        std::memcpy(mesh.gpu.mapped, mesh.vertices.data(), vertex_bytes);
        std::memcpy(mesh.gpu.mapped + mesh.index_offset, mesh.indices.data(), mesh.indices.size() * sizeof(std::uint32_t));
        mesh.vertices = {};
        mesh.indices = {};
        mesh.uploaded = true;
    }
    const std::size_t out_bytes = std::size_t{m.skin_out_count} * sizeof(Dx12UploadVertex);
    if (out_bytes == 0u) return;
    if (out_bytes > m.skin_out_capacity) {
        if (m.skin_out)
            for (Dx12FrameResources &frame : s.frames) frame.transient_resources.push_back(m.skin_out);
        m.skin_out.Reset();
        m.skin_out_capacity = 0u;
        const std::size_t capacity = std::max<std::size_t>(out_bytes + out_bytes / 2u, std::size_t{4u} << 20u);
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = capacity;
        desc.Height = 1u;
        desc.DepthOrArraySize = 1u;
        desc.MipLevels = 1u;
        desc.SampleDesc.Count = 1u;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        if (FAILED(s.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                     D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                                                     IID_PPV_ARGS(&m.skin_out))))
            return;
        m.skin_out_capacity = capacity;
        m.skin_out_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    }
    ModUploadBuffer &joints = m.skin_joint_upload[s.frame_cursor];
    const std::size_t joint_bytes = m.skin_joints.size() * sizeof(float);
    if (joint_bytes == 0u || !mod_ensure_upload(s, joints, joint_bytes)) return;
    std::memcpy(joints.mapped, m.skin_joints.data(), joint_bytes);
    transition(s.list.Get(), m.skin_out.Get(), m.skin_out_state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    m.skin_out_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    s.list->SetComputeRootSignature(m.skin_root.Get());
    s.list->SetPipelineState(m.skin_pipeline.Get());
    s.list->SetComputeRootShaderResourceView(1u, joints.buffer->GetGPUVirtualAddress());
    s.list->SetComputeRootUnorderedAccessView(2u, m.skin_out->GetGPUVirtualAddress());
    std::uint32_t bound_mesh = 0u;
    for (const ModSkinJob &job : m.skin_jobs) {
        const auto found = m.skin_meshes.find(job.mesh);
        if (found == m.skin_meshes.end() || !found->second.uploaded) continue;
        if (bound_mesh != job.mesh) {
            s.list->SetComputeRootShaderResourceView(0u, found->second.gpu.buffer->GetGPUVirtualAddress());
            bound_mesh = job.mesh;
        }
        s.list->SetComputeRoot32BitConstants(3u, sizeof(ModSkinJob) / 4u - 1u, &job.count, 0u);
        s.list->Dispatch((job.count + 63u) / 64u, 1u, 1u);
    }
    transition(s.list.Get(), m.skin_out.Get(), m.skin_out_state, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    m.skin_out_state = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
    m.skin_done_generation = m.skin_generation;
}

void mod_record_world(Dx12GeState &s, const ModCamera &camera, Dx12FramebufferTarget &target) noexcept {
    ModRenderState &m = mod_render();
    if (m.draws.empty() || !camera.valid) return;
    mod_upload_textures(s);
    // Static meshes go up once.
    for (auto &[id, mesh] : m.statics) {
        if (mesh.uploaded) continue;
        mesh.vertex_bytes = mesh.vertices.size() * sizeof(Dx12UploadVertex);
        mesh.index_offset = (mesh.vertex_bytes + 255u) & ~std::size_t{255u};
        const std::size_t bytes = mesh.index_offset + mesh.indices.size() * sizeof(std::uint32_t);
        if (!mod_ensure_upload(s, mesh.gpu, bytes, true)) continue;
        std::memcpy(mesh.gpu.mapped, mesh.vertices.data(), mesh.vertex_bytes);
        std::memcpy(mesh.gpu.mapped + mesh.index_offset, mesh.indices.data(), mesh.indices.size() * sizeof(std::uint32_t));
        mesh.index_count = static_cast<std::uint32_t>(mesh.indices.size());
        mesh.vertices = {};
        mesh.indices = {};
        mesh.uploaded = true;
    }
    mod_run_skinning(s);
    const bool skinned_ready = m.skin_done_generation == m.skin_generation && m.skin_out;
    ModUploadBuffer &upload = m.world_upload[s.frame_cursor];
    const std::size_t vertex_bytes = m.vertices.size() * sizeof(Dx12UploadVertex);
    const std::size_t index_offset = (vertex_bytes + 255u) & ~std::size_t{255u};
    const std::size_t index_bytes = m.indices.size() * sizeof(std::uint32_t);
    const bool dynamic = vertex_bytes != 0u && index_bytes != 0u;
    if (dynamic) {
        if (!mod_ensure_upload(s, upload, index_offset + index_bytes)) return;
        std::memcpy(upload.mapped, m.vertices.data(), vertex_bytes);
        std::memcpy(upload.mapped + index_offset, m.indices.data(), index_bytes);
    }
    // Binds the vertex/index buffers of a draw when they differ from the last.
    std::uint32_t bound = ~0u;
    const auto bind_skinned = [&](std::uint32_t mesh_id) -> std::uint32_t {
        if (!skinned_ready) return 0u;
        const auto found = m.skin_meshes.find(mesh_id);
        if (found == m.skin_meshes.end() || !found->second.uploaded) return 0u;
        const std::uint32_t key = 0x80000000u | mesh_id;
        if (bound != key) {
            const ModSkinMesh &mesh = found->second;
            const D3D12_VERTEX_BUFFER_VIEW vb{m.skin_out->GetGPUVirtualAddress(), static_cast<UINT>(m.skin_out_capacity),
                                              static_cast<UINT>(sizeof(Dx12UploadVertex))};
            const D3D12_INDEX_BUFFER_VIEW ib{mesh.gpu.buffer->GetGPUVirtualAddress() + mesh.index_offset,
                                             static_cast<UINT>(mesh.index_count * sizeof(std::uint32_t)), DXGI_FORMAT_R32_UINT};
            s.list->IASetVertexBuffers(0u, 1u, &vb);
            s.list->IASetIndexBuffer(&ib);
            bound = key;
        }
        return found->second.index_count;
    };
    const auto bind = [&](const ModMeshDraw &d) -> std::uint32_t {
        if (d.skin_mesh != 0u) return bind_skinned(d.skin_mesh);
        const std::uint32_t static_id = d.static_id;
        if (static_id == 0u) {
            if (!dynamic) return 0u;
            if (bound != 0u) {
                const D3D12_VERTEX_BUFFER_VIEW vb{upload.buffer->GetGPUVirtualAddress(), static_cast<UINT>(vertex_bytes),
                                                  static_cast<UINT>(sizeof(Dx12UploadVertex))};
                const D3D12_INDEX_BUFFER_VIEW ib{upload.buffer->GetGPUVirtualAddress() + index_offset,
                                                 static_cast<UINT>(index_bytes), DXGI_FORMAT_R32_UINT};
                s.list->IASetVertexBuffers(0u, 1u, &vb);
                s.list->IASetIndexBuffer(&ib);
                bound = 0u;
            }
            return 1u;
        }
        const auto found = m.statics.find(static_id);
        if (found == m.statics.end() || !found->second.uploaded) return 0u;
        if (bound != static_id) {
            const ModStaticMesh &mesh = found->second;
            const D3D12_VERTEX_BUFFER_VIEW vb{mesh.gpu.buffer->GetGPUVirtualAddress(), static_cast<UINT>(mesh.vertex_bytes),
                                              static_cast<UINT>(sizeof(Dx12UploadVertex))};
            const D3D12_INDEX_BUFFER_VIEW ib{mesh.gpu.buffer->GetGPUVirtualAddress() + mesh.index_offset,
                                             static_cast<UINT>(mesh.index_count * sizeof(std::uint32_t)), DXGI_FORMAT_R32_UINT};
            s.list->IASetVertexBuffers(0u, 1u, &vb);
            s.list->IASetIndexBuffer(&ib);
            bound = static_id;
        }
        return found->second.index_count;
    };
    s.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const D3D12_RESOURCE_DESC target_desc = target.color->GetDesc();
    const D3D12_RECT scissor{0, 0, static_cast<LONG>(target_desc.Width), static_cast<LONG>(target_desc.Height)};
    s.list->RSSetScissorRects(1u, &scissor);
    const std::uint32_t sampler = mod_sampler(s);
    s.list->SetGraphicsRootDescriptorTable(1u, sampler_gpu(s, sampler));
    const std::uint32_t logical_width = target.logical_width != 0u ? target.logical_width : kReferenceWidth;
    const std::uint32_t logical_height = target.logical_height != 0u ? target.logical_height : kReferenceHeight;
    m.drawn_meshes = 0u;
    m.drawn_triangles = 0u;
    // Terrain draws switch to the terrain root signature; the next ordinary
    // draw (and the end) switches back.
    bool terrain_bound = false;
    const auto record_terrain = [&](const ModMeshDraw &d) -> bool {
        const auto found = m.terrains.find(d.terrain);
        if (found == m.terrains.end()) return false;
        const ModTerrain &material = found->second;
        const std::uint32_t palette = mod_texture_srv(material.palette), mask_a = mod_texture_srv(material.mask_a),
                            mask_b = mod_texture_srv(material.mask_b);
        if (palette == 0u || mask_a == 0u || mask_b == 0u) return false;
        GeGpuDrawDescriptor draw = camera.reference->draw;
        draw.texture_enabled = true;
        draw.alpha_test_enabled = false;
        draw.blend_enabled = false;
        draw.depth_test_enabled = true;
        draw.depth_write_enabled = true;
        draw.color_write_mask = 0u;
        draw.fog_enabled = false;
        ID3D12PipelineState *pipeline = mod_terrain_pipeline(s, draw);
        if (pipeline == nullptr) return false;
        if (!terrain_bound) {
            s.list->SetGraphicsRootSignature(m.terrain_root.Get());
            terrain_bound = true;
        }
        s.list->SetPipelineState(pipeline);
        s.list->SetGraphicsRootDescriptorTable(0u, srv_gpu(s, palette));
        s.list->SetGraphicsRootDescriptorTable(1u, srv_gpu(s, mask_a));
        s.list->SetGraphicsRootDescriptorTable(2u, srv_gpu(s, mask_b));
        Dx12Batch batch{};
        batch.hardware_transform = true;
        batch.transform = camera.transform;
        GeGpuHardwareTransform &t = batch.transform;
        t.model_to_clip = mat4_multiply(camera.clip_from_world, d.world);
        const std::array<float, 16> model_to_view = mat4_multiply(camera.view_from_world, d.world);
        t.model_to_view_z = {model_to_view[2], model_to_view[6], model_to_view[10], model_to_view[14]};
        t.uv_scale_u = t.uv_scale_v = 1.0f;
        t.uv_offset_u = t.uv_offset_v = 0.0f;
        t.vertex_color_affine = false;
        t.primitive = 3u;
        const Dx12TransformConstants constants = make_transform_constants(batch, logical_width, logical_height);
        s.list->SetGraphicsRoot32BitConstants(3u, 40u, &constants, 0u);
        std::array<float, 16> pixel = material.constants;
        const std::uint32_t format = make_pixel_constants(draw, true).framebuffer_format;
        std::memcpy(&pixel[14], &format, sizeof format);
        s.list->SetGraphicsRoot32BitConstants(4u, 16u, pixel.data(), 0u);
        s.list->DrawIndexedInstanced(d.index_count, 1u, d.first_index, static_cast<INT>(d.first_vertex), 0u);
        return true;
    };
    // Sky first (in the order given), then opaque, then blended.
    for (int pass = 0; pass < 3; ++pass) {
        for (const ModMeshDraw &d : m.draws) {
            if (d.index_count == 0u || d.sky != (pass == 0)) continue;
            if (pass != 0 && d.blend != (pass == 2)) continue;
            if (bind(d) == 0u) continue;
            if (d.terrain != 0u) {
                if (!record_terrain(d)) continue;
                ++m.drawn_meshes;
                m.drawn_triangles += d.index_count / 3u;
                continue;
            }
            if (terrain_bound) {
                s.list->SetGraphicsRootSignature(s.root_signature.Get());
                s.list->SetGraphicsRootDescriptorTable(1u, sampler_gpu(s, sampler));
                terrain_bound = false;
            }
            const std::uint32_t srv = mod_texture_srv(d.texture);
            GeGpuDrawDescriptor draw = camera.reference->draw;
            draw.texture_enabled = srv != 0u;
            draw.texture_function = 0u;  // modulate
            draw.texture_use_alpha = true;
            draw.texture_double_color = false;
            draw.alpha_test_enabled = false;
            draw.blend_enabled = d.blend;
            draw.blend_equation = 0u;
            draw.blend_source_factor = 2u;
            draw.blend_dest_factor = 3u;
            if (d.additive) {
                draw.blend_dest_factor = 10u;  // FIX white: src alpha, one
                draw.blend_fix_dest = 0x00FFFFFFu;
            }
            draw.depth_test_enabled = true;
            draw.depth_write_enabled = !d.blend && !d.sky;
            draw.color_write_mask = 0u;
            if (d.lines || d.static_id != 0u) draw.fog_enabled = false;  // imported levels bring their own distances
            std::string error;
            ID3D12PipelineState *pipeline = pipeline_for(s, draw, false, false, false, error);
            if (pipeline == nullptr) continue;
            s.list->SetPipelineState(pipeline);
            s.list->SetGraphicsRootDescriptorTable(0u, srv_gpu(s, srv));
            Dx12Batch batch{};
            batch.hardware_transform = true;
            batch.transform = camera.transform;
            GeGpuHardwareTransform &t = batch.transform;
            t.model_to_clip = mat4_multiply(camera.clip_from_world, d.world);
            const std::array<float, 16> model_to_view = mat4_multiply(camera.view_from_world, d.world);
            t.model_to_view_z = {model_to_view[2], model_to_view[6], model_to_view[10], model_to_view[14]};
            t.uv_scale_u = t.uv_scale_v = 1.0f;
            t.uv_offset_u = t.uv_offset_v = 0.0f;
            t.vertex_color_affine = false;
            t.primitive = 3u;
            const Dx12TransformConstants constants = make_transform_constants(batch, logical_width, logical_height);
            s.list->SetGraphicsRoot32BitConstants(2u, 40u, &constants, 0u);
            const Dx12PixelConstants pixel = make_pixel_constants(draw, srv != 0u);
            s.list->SetGraphicsRoot32BitConstants(3u, 5u, &pixel, 0u);
            s.list->DrawIndexedInstanced(d.index_count, 1u, d.first_index, static_cast<INT>(d.first_vertex), 0u);
            ++m.drawn_meshes;
            m.drawn_triangles += d.index_count / 3u;
        }
    }
    if (terrain_bound) {
        s.list->SetGraphicsRootSignature(s.root_signature.Get());
        s.list->SetGraphicsRootDescriptorTable(1u, sampler_gpu(s, sampler));
    }
}

bool mod_ensure_hud_pipeline(Dx12GeState &s) noexcept {
    ModRenderState &m = mod_render();
    if (m.hud_pipeline) return true;
    if (m.hud_pipeline_failed) return false;
    static const D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0u, DXGI_FORMAT_R32G32B32A32_FLOAT, 0u, static_cast<UINT>(offsetof(Dx12UploadVertex, x)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"COLOR", 0u, DXGI_FORMAT_R8G8B8A8_UNORM, 0u, static_cast<UINT>(offsetof(Dx12UploadVertex, rgba)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"TEXCOORD", 0u, DXGI_FORMAT_R32G32_FLOAT, 0u, static_cast<UINT>(offsetof(Dx12UploadVertex, u)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"TEXCOORD", 1u, DXGI_FORMAT_R32_FLOAT, 0u, static_cast<UINT>(offsetof(Dx12UploadVertex, q)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"FOG", 0u, DXGI_FORMAT_R32_FLOAT, 0u, static_cast<UINT>(offsetof(Dx12UploadVertex, fog_factor)),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
    };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = s.root_signature.Get();
    pso.VS = {s.vertex_shader->GetBufferPointer(), s.vertex_shader->GetBufferSize()};
    pso.PS = {s.pixel_shader->GetBufferPointer(), s.pixel_shader->GetBufferSize()};
    pso.InputLayout = {layout, static_cast<UINT>(std::size(layout))};
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    D3D12_RENDER_TARGET_BLEND_DESC blend{};
    blend.BlendEnable = TRUE;
    blend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOp = D3D12_BLEND_OP_ADD;
    blend.SrcBlendAlpha = D3D12_BLEND_ONE;
    blend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.BlendState.RenderTarget[0] = blend;
    pso.DepthStencilState.DepthEnable = FALSE;
    pso.DepthStencilState.StencilEnable = FALSE;
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1u;
    pso.RTVFormats[0] = kColorFormat;
    pso.DSVFormat = DXGI_FORMAT_UNKNOWN;
    pso.SampleDesc.Count = 1u;
    if (FAILED(s.device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m.hud_pipeline)))) {
        m.hud_pipeline_failed = true;
        runtime_log_error("dx12 mod hud", "CreateGraphicsPipelineState failed");
        return false;
    }
    return true;
}

// Draws the HUD lists over the presented picture (the back buffer is bound).
void mod_record_hud(Dx12GeState &s, const PresentationRectangle &rect) noexcept {
    ModRenderState &m = mod_render();
    m.drawn_quads = 0u;
    if (m.hud.empty() || s.swap_width == 0u || s.swap_height == 0u) return;
    if (!mod_ensure_hud_pipeline(s)) return;
    mod_upload_textures(s);
    std::vector<Dx12UploadVertex> vertices;
    vertices.reserve(m.hud.size() * 6u);
    const float sw = static_cast<float>(s.swap_width), sh = static_cast<float>(s.swap_height);
    const float px = static_cast<float>(rect.x), py = static_cast<float>(rect.y);
    const float pw = static_cast<float>(std::max(1, rect.width)), ph = static_cast<float>(std::max(1, rect.height));
    const auto to_ndc_x = [&](float x) { return (px + x / 480.0f * pw) / sw * 2.0f - 1.0f; };
    const auto to_ndc_y = [&](float y) { return 1.0f - (py + y / 272.0f * ph) / sh * 2.0f; };
    for (const ModHudQuad &q : m.hud) {
        const float x0 = to_ndc_x(q.x), x1 = to_ndc_x(q.x + q.w);
        const float y0 = to_ndc_y(q.y), y1 = to_ndc_y(q.y + q.h);
        const Dx12UploadVertex a{x0, y0, 0.0f, 1.0f, q.rgba, q.u0, q.v0, 1.0f, 1.0f};
        const Dx12UploadVertex b{x1, y0, 0.0f, 1.0f, q.rgba, q.u1, q.v0, 1.0f, 1.0f};
        const Dx12UploadVertex c{x1, y1, 0.0f, 1.0f, q.rgba, q.u1, q.v1, 1.0f, 1.0f};
        const Dx12UploadVertex d{x0, y1, 0.0f, 1.0f, q.rgba, q.u0, q.v1, 1.0f, 1.0f};
        vertices.insert(vertices.end(), {a, b, c, a, c, d});
    }
    ModUploadBuffer &upload = m.hud_upload[s.frame_cursor];
    const std::size_t bytes = vertices.size() * sizeof(Dx12UploadVertex);
    if (!mod_ensure_upload(s, upload, bytes)) return;
    std::memcpy(upload.mapped, vertices.data(), bytes);
    const D3D12_VERTEX_BUFFER_VIEW vb{upload.buffer->GetGPUVirtualAddress(), static_cast<UINT>(bytes),
                                      static_cast<UINT>(sizeof(Dx12UploadVertex))};
    const D3D12_VIEWPORT viewport{0.0f, 0.0f, sw, sh, 0.0f, 1.0f};
    const D3D12_RECT scissor{0, 0, static_cast<LONG>(s.swap_width), static_cast<LONG>(s.swap_height)};
    s.list->RSSetViewports(1u, &viewport);
    s.list->RSSetScissorRects(1u, &scissor);
    s.list->SetPipelineState(m.hud_pipeline.Get());
    s.list->SetGraphicsRootSignature(s.root_signature.Get());
    ID3D12DescriptorHeap *heaps[]{s.srv_heap.Get(), s.sampler_heap.Get()};
    s.list->SetDescriptorHeaps(2u, heaps);
    s.list->SetGraphicsRootDescriptorTable(1u, sampler_gpu(s, mod_sampler(s)));
    s.list->IASetVertexBuffers(0u, 1u, &vb);
    s.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    Dx12TransformConstants constants{};
    constants.control = {0u, 0u, 0u, 0u};  // positions are already clip space
    s.list->SetGraphicsRoot32BitConstants(2u, 40u, &constants, 0u);
    std::size_t start = 0u;
    while (start < m.hud.size()) {
        std::size_t end = start + 1u;
        while (end < m.hud.size() && m.hud[end].texture == m.hud[start].texture) ++end;
        const std::uint32_t srv = mod_texture_srv(m.hud[start].texture);
        GeGpuDrawDescriptor draw{};
        draw.texture_function = 0u;
        draw.texture_use_alpha = true;
        draw.framebuffer_format = 3u;
        const Dx12PixelConstants pixel = make_pixel_constants(draw, srv != 0u);
        s.list->SetGraphicsRoot32BitConstants(3u, 5u, &pixel, 0u);
        s.list->SetGraphicsRootDescriptorTable(0u, srv_gpu(s, srv));
        s.list->DrawInstanced(static_cast<UINT>((end - start) * 6u), 1u, static_cast<UINT>(start * 6u), 0u);
        start = end;
    }
    m.drawn_quads = static_cast<std::uint32_t>(m.hud.size());
}

} // namespace (backend internals)

namespace mod {

std::uint32_t render_create_texture(const Image &image) {
    ModRenderState &m = mod_render();
    if (image.width <= 0 || image.height <= 0 || image.rgba.size() < static_cast<std::size_t>(image.width) * image.height * 4u)
        return 0u;
    if (image.width > 8192 || image.height > 8192) throw std::runtime_error("texture larger than 8192x8192");
    const std::uint32_t id = m.next_texture++;
    m.textures[id].pending = image;
    return id;
}

void render_free_texture(std::uint32_t id) {
    ModRenderState &m = mod_render();
    const auto found = m.textures.find(id);
    if (found == m.textures.end()) return;
    Dx12GeState &s = state();
    if (found->second.image) {
        for (Dx12FrameResources &frame : s.frames) frame.transient_resources.push_back(found->second.image);
    }
    if (found->second.srv != 0u) retire_texture_srv(s, found->second.srv);
    m.textures.erase(found);
}

void render_camera_hint(const Vec3 &position) {
    ModRenderState &m = mod_render();
    m.hint = position;
    m.hint_age = 0u;
}

void render_begin_frame() {
    ModRenderState &m = mod_render();
    if (m.hint_age != ~0u) ++m.hint_age;
    m.vertices.clear();
    m.indices.clear();
    m.draws.clear();
    m.hud.clear();
    m.skin_jobs.clear();
    m.skin_joints.clear();
    m.skinned_vertices = m.skin_out_count;
    m.skin_out_count = 0u;
    ++m.skin_generation;
}

bool render_gpu_skinning() {
    ModRenderState &m = mod_render();
    if (m.skin_ready == 0) mod_ensure_skin_pipeline(state());
    return m.skin_ready > 0;
}

std::uint32_t render_create_skin_mesh(const SkinVertex *vertices, std::size_t vertex_count, const std::uint32_t *indices,
                                      std::size_t index_count) {
    ModRenderState &m = mod_render();
    if (vertex_count == 0u || index_count < 3u) return 0u;
    ModSkinMesh mesh;
    mesh.vertices.assign(vertices, vertices + vertex_count);
    mesh.indices.assign(indices, indices + index_count / 3u * 3u);
    for (const std::uint32_t index : mesh.indices)
        if (index >= vertex_count) throw std::runtime_error("skinned mesh index out of range");
    mesh.vertex_count = static_cast<std::uint32_t>(vertex_count);
    mesh.index_count = static_cast<std::uint32_t>(mesh.indices.size());
    const std::uint32_t id = m.next_skin_mesh++;
    m.skin_meshes.emplace(id, std::move(mesh));
    return id;
}

void render_free_skin_mesh(std::uint32_t id) {
    ModRenderState &m = mod_render();
    const auto found = m.skin_meshes.find(id);
    if (found == m.skin_meshes.end()) return;
    if (found->second.gpu.buffer) {
        Dx12GeState &s = state();
        for (Dx12FrameResources &frame : s.frames) frame.transient_resources.push_back(found->second.gpu.buffer);
    }
    m.skin_meshes.erase(found);
}

void render_skinned(std::uint32_t mesh_id, const Mat4 *joints, std::size_t joint_count, const Mat4 &fallback,
                    const Mat4 &world, const SkinShading &shading, std::uint32_t texture, bool blend) {
    ModRenderState &m = mod_render();
    const auto found = m.skin_meshes.find(mesh_id);
    if (found == m.skin_meshes.end() || joint_count > 0xFFFFu) return;
    const ModSkinMesh &mesh = found->second;
    if (std::size_t{m.skin_out_count} + mesh.vertex_count > 8'000'000u)
        throw std::runtime_error("too many skinned vertices drawn this frame");
    ModSkinJob job;
    job.mesh = mesh_id;
    job.count = mesh.vertex_count;
    job.joint_count = static_cast<std::uint32_t>(joint_count);
    job.joint_base = static_cast<std::uint32_t>(m.skin_joints.size() / 4u);
    job.out_base = m.skin_out_count;
    job.ambient = shading.ambient;
    job.lit = shading.lit ? 1.0f : 0.0f;
    for (int c = 0; c < 4; ++c) job.color[c] = shading.color[c];
    job.light[0] = shading.light.x;
    job.light[1] = shading.light.y;
    job.light[2] = shading.light.z;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) job.world[row * 4 + col] = world.m[col * 4 + row];
    const auto push = [&](const Mat4 &j) {
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 4; ++col) m.skin_joints.push_back(j.m[col * 4 + row]);
    };
    for (std::size_t i = 0; i < joint_count; ++i) push(joints[i]);
    push(fallback);
    m.skin_jobs.push_back(job);
    ModMeshDraw draw;
    draw.skin_mesh = mesh_id;
    draw.first_vertex = m.skin_out_count;
    draw.first_index = 0u;
    draw.index_count = mesh.index_count;
    draw.world = world.m;
    draw.texture = texture;
    draw.blend = blend;
    m.draws.push_back(draw);
    m.skin_out_count += mesh.vertex_count;
}

void render_mesh(const DrawVertex *vertices, std::size_t vertex_count, const std::uint32_t *indices,
                 std::size_t index_count, const Mat4 &world, std::uint32_t texture, bool blend) {
    ModRenderState &m = mod_render();
    if (vertex_count == 0u || index_count < 3u) return;
    if (m.vertices.size() + vertex_count > 4'000'000u) throw std::runtime_error("too many vertices drawn this frame");
    ModMeshDraw draw;
    draw.first_vertex = static_cast<std::uint32_t>(m.vertices.size());
    draw.first_index = static_cast<std::uint32_t>(m.indices.size());
    draw.index_count = static_cast<std::uint32_t>(index_count / 3u * 3u);
    draw.world = world.m;
    draw.texture = texture;
    draw.blend = blend;
    std::uint32_t highest = 0u;
    for (std::size_t i = 0; i < draw.index_count; ++i) highest = std::max(highest, indices[i]);
    if (highest >= vertex_count) throw std::runtime_error("mesh index out of range");
    // Bulk copies: crowds of skinned models submit hundreds of thousands of
    // vertices a frame.
    m.indices.insert(m.indices.end(), indices, indices + draw.index_count);
    const std::size_t vbase = m.vertices.size();
    m.vertices.resize(vbase + vertex_count);
    Dx12UploadVertex *out = m.vertices.data() + vbase;
    for (std::size_t i = 0; i < vertex_count; ++i) {
        const DrawVertex &v = vertices[i];
        out[i] = Dx12UploadVertex{v.x, v.y, v.z, 1.0f, v.rgba, v.u, v.v, 1.0f, 1.0f};
    }
    m.draws.push_back(draw);
}

void render_sprite(const Vec3 &c, float size, std::uint32_t texture, std::uint32_t rgba, float rotation,
                   float u0, float v0, float u1, float v1, bool additive) {
    const CameraInfo camera = render_camera();
    if (!camera.valid || !(size > 0.0f)) return;
    const float cs = std::cos(rotation) * size * 0.5f, sn = std::sin(rotation) * size * 0.5f;
    const Vec3 &r = camera.right, &u = camera.up;
    const Vec3 ax{r.x * cs + u.x * sn, r.y * cs + u.y * sn, r.z * cs + u.z * sn};
    const Vec3 ay{u.x * cs - r.x * sn, u.y * cs - r.y * sn, u.z * cs - r.z * sn};
    const DrawVertex v[4] = {
        {c.x - ax.x - ay.x, c.y - ax.y - ay.y, c.z - ax.z - ay.z, u0, v1, rgba},
        {c.x + ax.x - ay.x, c.y + ax.y - ay.y, c.z + ax.z - ay.z, u1, v1, rgba},
        {c.x + ax.x + ay.x, c.y + ax.y + ay.y, c.z + ax.z + ay.z, u1, v0, rgba},
        {c.x - ax.x + ay.x, c.y - ax.y + ay.y, c.z - ax.z + ay.z, u0, v0, rgba},
    };
    const std::uint32_t indices[6] = {0u, 1u, 2u, 0u, 2u, 3u};
    render_mesh(v, 4u, indices, 6u, Mat4{}, texture, true);
    mod_render().draws.back().additive = additive;
}

std::uint32_t render_create_static(const DrawVertex *vertices, std::size_t vertex_count, const std::uint32_t *indices,
                                   std::size_t index_count) {
    ModRenderState &m = mod_render();
    if (vertex_count == 0u || index_count < 3u) return 0u;
    ModStaticMesh mesh;
    mesh.vertices.reserve(vertex_count);
    for (std::size_t i = 0; i < vertex_count; ++i) {
        const DrawVertex &v = vertices[i];
        mesh.vertices.push_back(Dx12UploadVertex{v.x, v.y, v.z, 1.0f, v.rgba, v.u, v.v, 1.0f, 1.0f});
    }
    mesh.indices.assign(indices, indices + index_count / 3u * 3u);
    for (const std::uint32_t index : mesh.indices)
        if (index >= vertex_count) throw std::runtime_error("static mesh index out of range");
    const std::uint32_t id = m.next_static++;
    m.statics.emplace(id, std::move(mesh));
    return id;
}

void render_free_static(std::uint32_t id) {
    ModRenderState &m = mod_render();
    const auto found = m.statics.find(id);
    if (found == m.statics.end()) return;
    if (found->second.gpu.buffer) {
        Dx12GeState &s = state();
        for (Dx12FrameResources &frame : s.frames) frame.transient_resources.push_back(found->second.gpu.buffer);
    }
    m.statics.erase(found);
}

void render_static(std::uint32_t id, const Mat4 &world, std::uint32_t texture, bool blend, bool sky) {
    ModRenderState &m = mod_render();
    const auto found = m.statics.find(id);
    if (found == m.statics.end()) return;
    ModMeshDraw draw;
    draw.static_id = id;
    draw.index_count = found->second.uploaded ? found->second.index_count
                                              : static_cast<std::uint32_t>(found->second.indices.size());
    draw.world = world.m;
    draw.texture = texture;
    draw.blend = blend;
    draw.sky = sky;
    m.draws.push_back(draw);
}

std::uint32_t render_create_terrain(const TerrainMaterial &material) {
    ModRenderState &m = mod_render();
    ModTerrain terrain;
    terrain.palette = material.palette;
    terrain.mask_a = material.mask_a;
    terrain.mask_b = material.mask_b;
    for (int row = 0; row < 4; ++row) {
        terrain.constants[row] = material.repeat[row * 2];
        terrain.constants[4 + row] = material.repeat[row * 2 + 1];
    }
    terrain.constants[8] = material.inset_u;
    terrain.constants[9] = material.inset_v;
    terrain.constants[10] = material.inner_u;
    terrain.constants[11] = material.inner_v;
    terrain.constants[12] = material.cell_u;
    terrain.constants[13] = material.cell_v;
    const std::uint32_t id = m.next_terrain++;
    m.terrains.emplace(id, terrain);
    return id;
}

void render_free_terrain(std::uint32_t id) { mod_render().terrains.erase(id); }

void render_terrain(std::uint32_t id, const Mat4 &world, std::uint32_t terrain) {
    ModRenderState &m = mod_render();
    const auto found = m.statics.find(id);
    if (found == m.statics.end()) return;
    ModMeshDraw draw;
    draw.static_id = id;
    draw.index_count = found->second.uploaded ? found->second.index_count
                                              : static_cast<std::uint32_t>(found->second.indices.size());
    draw.world = world.m;
    draw.terrain = terrain;
    m.draws.push_back(draw);
}

void render_line(const Vec3 &a, const Vec3 &b, std::uint32_t rgba, float width) {
    ModRenderState &m = mod_render();
    Vec3 axis{b.x - a.x, b.y - a.y, b.z - a.z};
    const float length = std::sqrt(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
    if (length <= 0.0f) return;
    axis = {axis.x / length, axis.y / length, axis.z / length};
    // Two directions across the line.
    Vec3 helper = std::abs(axis.y) < 0.9f ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    Vec3 u{axis.y * helper.z - axis.z * helper.y, axis.z * helper.x - axis.x * helper.z, axis.x * helper.y - axis.y * helper.x};
    float ul = std::sqrt(u.x * u.x + u.y * u.y + u.z * u.z);
    u = {u.x / ul * width * 0.5f, u.y / ul * width * 0.5f, u.z / ul * width * 0.5f};
    Vec3 v{axis.y * u.z - axis.z * u.y, axis.z * u.x - axis.x * u.z, axis.x * u.y - axis.y * u.x};
    // Lines share one draw while they come one after another.
    if (m.draws.empty() || !m.draws.back().lines) {
        ModMeshDraw draw;
        draw.first_vertex = static_cast<std::uint32_t>(m.vertices.size());
        draw.first_index = static_cast<std::uint32_t>(m.indices.size());
        draw.world = Mat4{}.m;
        draw.lines = true;
        m.draws.push_back(draw);
    }
    ModMeshDraw &draw = m.draws.back();
    const std::uint32_t base = static_cast<std::uint32_t>(m.vertices.size()) - draw.first_vertex;
    const Vec3 corners[4] = {{u.x + v.x, u.y + v.y, u.z + v.z}, {u.x - v.x, u.y - v.y, u.z - v.z},
                             {-u.x - v.x, -u.y - v.y, -u.z - v.z}, {-u.x + v.x, -u.y + v.y, -u.z + v.z}};
    for (const Vec3 &end : {a, b})
        for (const Vec3 &c : corners)
            m.vertices.push_back(Dx12UploadVertex{end.x + c.x, end.y + c.y, end.z + c.z, 1.0f, rgba, 0.0f, 0.0f, 1.0f, 1.0f});
    for (std::uint32_t side = 0; side < 4u; ++side) {
        const std::uint32_t next = (side + 1u) % 4u;
        const std::uint32_t q[6] = {side, next, 4u + next, side, 4u + next, 4u + side};
        for (const std::uint32_t index : q) m.indices.push_back(base + index);
    }
    draw.index_count += 24u;
}

void hud_rect(float x, float y, float w, float h, std::uint32_t rgba) {
    mod_render().hud.push_back(ModHudQuad{x, y, w, h, rgba, 0u, 0.0f, 0.0f, 1.0f, 1.0f});
}

void hud_image(std::uint32_t texture, float x, float y, float w, float h, std::uint32_t rgba, float u0, float v0,
               float u1, float v1) {
    mod_render().hud.push_back(ModHudQuad{x, y, w, h, rgba, texture, u0, v0, u1, v1});
}

void hud_set_font(int slot, const HudFont &font) {
    if (slot > 0 && slot < kHudFontSlots) mod_render().fonts[static_cast<std::size_t>(slot)] = font;
}

bool hud_has_font(int slot) {
    return slot > 0 && slot < kHudFontSlots && mod_render().fonts[static_cast<std::size_t>(slot)].texture != 0u;
}

namespace {
// A bitmap font's scale: size 10 draws a 16 px face at its own size.
float bitmap_scale(const HudFont &f, float size) { return size * 1.6f / f.cell_h; }

float bitmap_width(const HudFont &f, const std::string &text, float size) {
    const float scale = bitmap_scale(f, size);
    float width = 0.0f;
    for (const char c : text) {
        const unsigned index = static_cast<unsigned char>(c) - 32u;
        if (index >= 96u) continue;
        const HudFontGlyph &g = f.glyphs[index];
        width += (c == ' ' || !g.present ? f.space : g.advance) * scale;
    }
    return width;
}
} // namespace

float hud_text_width(const std::string &text, float size, int font) {
    ModRenderState &m = mod_render();
    if (hud_has_font(font)) return bitmap_width(m.fonts[static_cast<std::size_t>(font)], text, size);
    mod_build_font(state());
    if (m.font_texture == 0u) return 0.0f;
    // The cell holds the line; glyphs are ~0.75 of it in height.
    const float scale = size / (m.font_cell_px * 0.75f);
    float width = 0.0f;
    for (const char c : text) {
        const unsigned index = static_cast<unsigned char>(c) - 32u;
        if (index < 96u) width += m.glyphs[index].advance * scale;
    }
    return width;
}

void hud_text(float x, float y, const std::string &text, float size, std::uint32_t rgba, int align, int font) {
    ModRenderState &m = mod_render();
    if (hud_has_font(font)) {
        const HudFont &f = m.fonts[static_cast<std::size_t>(font)];
        if (align == 1) x -= bitmap_width(f, text, size) * 0.5f;
        else if (align == 2) x -= bitmap_width(f, text, size);
        const float scale = bitmap_scale(f, size);
        // The game puts a glyph's cell at the pen; letters sit ~3/16 down it.
        const float top = y - f.cell_h * scale * 0.1875f;
        float pen = x;
        for (const char c : text) {
            const unsigned index = static_cast<unsigned char>(c) - 32u;
            if (index >= 96u) continue;
            const HudFontGlyph &g = f.glyphs[index];
            if (c == ' ' || !g.present) { pen += f.space * scale; continue; }
            m.hud.push_back(ModHudQuad{pen, top, f.cell_w * scale, f.cell_h * scale, rgba, f.texture, g.u0, g.v0, g.u1, g.v1});
            pen += g.advance * scale;
        }
        return;
    }
    mod_build_font(state());
    if (m.font_texture == 0u) return;
    const float scale = size / (m.font_cell_px * 0.75f);
    if (align == 1) x -= hud_text_width(text, size) * 0.5f;
    else if (align == 2) x -= hud_text_width(text, size);
    float pen = x;
    const float cell = m.font_cell_px * scale;
    for (const char c : text) {
        const unsigned index = static_cast<unsigned char>(c) - 32u;
        if (index >= 96u) continue;
        const ModGlyph &g = m.glyphs[index];
        if (c != ' ')
            m.hud.push_back(ModHudQuad{pen - 4.0f * scale, y - 2.0f * scale, cell, cell, rgba, m.font_texture, g.u0, g.v0,
                                       g.u1, g.v1});
        pen += g.advance * scale;
    }
}

void render_reset() {
    ModRenderState &m = mod_render();
    render_begin_frame();
    std::vector<std::uint32_t> ids;
    for (const auto &[id, texture] : m.textures)
        if (id != m.font_texture) ids.push_back(id);
    m.fonts = {};  // their textures go with the rest; game_font_forget rebuilds them
    for (const std::uint32_t id : ids) render_free_texture(id);
    std::vector<std::uint32_t> statics;
    for (const auto &[id, mesh] : m.statics) statics.push_back(id);
    for (const std::uint32_t id : statics) render_free_static(id);
    std::vector<std::uint32_t> skins;
    for (const auto &[id, mesh] : m.skin_meshes) skins.push_back(id);
    for (const std::uint32_t id : skins) render_free_skin_mesh(id);
    m.terrains.clear();
    m.far_override = 0.0f;
}

void render_set_far(float distance) { mod_render().far_override = distance > 0.0f ? distance : 0.0f; }

CameraInfo render_camera() {
    const ModRenderState &m = mod_render();
    CameraInfo info;
    if (!m.camera_valid) return info;
    info.valid = true;
    info.view_from_world.m = m.camera_view;
    info.clip_from_world.m = m.camera_clip;
    info.near_distance = m.camera_near;
    info.far_distance = m.camera_far;
    const std::array<float, 16> inverse = mod_affine_inverse(m.camera_view);
    info.position = {inverse[12], inverse[13], inverse[14]};
    const auto unit = [](Vec3 v) {
        const float length = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        return length > 0.0f ? Vec3{v.x / length, v.y / length, v.z / length} : v;
    };
    // View space looks down -Z with +X to the right.
    info.right = unit({inverse[0], inverse[1], inverse[2]});
    info.up = unit({inverse[4], inverse[5], inverse[6]});
    info.forward = unit({-inverse[8], -inverse[9], -inverse[10]});
    return info;
}

bool render_to_screen(const Vec3 &p, float &x, float &y) {
    const ModRenderState &m = mod_render();
    if (!m.camera_valid) return false;
    const auto &c = m.camera_clip;
    const float cx = c[0] * p.x + c[4] * p.y + c[8] * p.z + c[12];
    const float cy = c[1] * p.x + c[5] * p.y + c[9] * p.z + c[13];
    const float cw = c[3] * p.x + c[7] * p.y + c[11] * p.z + c[15];
    if (!(cw > 1.0e-4f)) return false;
    const auto &v = m.camera_viewport;
    x = v[0] * (cx / cw) + v[2] - v[4];
    y = v[1] * (cy / cw) + v[3] - v[5];
    return std::isfinite(x) && std::isfinite(y);
}

std::string render_stats() {
    const ModRenderState &m = mod_render();
    return std::to_string(m.drawn_meshes) + " meshes, " + std::to_string(m.drawn_triangles) + " triangles, " +
        std::to_string(m.drawn_quads) + " HUD quads, " + std::to_string(m.textures.size()) + " textures, camera " +
        std::to_string(m.diag_camera) + ", noted " + std::to_string(m.diag_noted) + " nearest " + std::to_string(m.diag_nearest) +
        ", hint age " + std::to_string(m.hint_age) + ", " + std::to_string(m.skinned_vertices) + " vertices skinned on the GPU";
}

} // namespace mod

namespace {
