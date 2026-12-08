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
    float font_cell_px{1.0f};
    float font_cell_w_px{1.0f};
    std::uint32_t drawn_meshes{0u}, drawn_triangles{0u}, drawn_quads{0u};
    // The scene camera of the last drawn frame (render_camera).
    bool camera_valid{false};
    std::array<float, 16> camera_view{};
    std::array<float, 16> camera_clip{};
    std::array<float, 6> camera_viewport{};  // scale x/y, centre x/y, offset x/y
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
void mod_upload_textures(Dx12GeState &s) noexcept {
    ModRenderState &m = mod_render();
    for (auto &[id, texture] : m.textures) {
        if (texture.uploaded || texture.pending.width <= 0 || texture.pending.height <= 0) continue;
        const mod::Image &image = texture.pending;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = static_cast<UINT64>(image.width);
        desc.Height = static_cast<UINT>(image.height);
        desc.DepthOrArraySize = 1u;
        desc.MipLevels = 1u;
        desc.Format = kColorFormat;
        desc.SampleDesc.Count = 1u;
        desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        if (FAILED(s.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
                                                     nullptr, IID_PPV_ARGS(&texture.image)))) {
            texture.pending = {};
            continue;
        }
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT rows = 0u;
        UINT64 row_size = 0u, total = 0u;
        s.device->GetCopyableFootprints(&desc, 0u, 1u, 0u, &footprint, &rows, &row_size, &total);
        ModUploadBuffer staging;
        if (!mod_ensure_upload(s, staging, static_cast<std::size_t>(total))) {
            texture.image.Reset();
            texture.pending = {};
            continue;
        }
        for (UINT row = 0; row < rows; ++row)
            std::memcpy(staging.mapped + footprint.Offset + static_cast<std::size_t>(row) * footprint.Footprint.RowPitch,
                        image.rgba.data() + static_cast<std::size_t>(row) * image.width * 4u,
                        static_cast<std::size_t>(image.width) * 4u);
        D3D12_TEXTURE_COPY_LOCATION destination{};
        destination.pResource = texture.image.Get();
        destination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        destination.SubresourceIndex = 0u;
        D3D12_TEXTURE_COPY_LOCATION source{};
        source.pResource = staging.buffer.Get();
        source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        source.PlacedFootprint = footprint;
        s.list->CopyTextureRegion(&destination, 0u, 0u, 0u, &source, nullptr);
        transition(s.list.Get(), texture.image.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        s.frames[s.frame_cursor].transient_resources.push_back(staging.buffer);
        texture.srv = allocate_texture_srv(s);
        if (texture.srv == 0u) {
            texture.image.Reset();
            texture.pending = {};
            continue;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Format = kColorFormat;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels = 1u;
        s.device->CreateShaderResourceView(texture.image.Get(), &srv, srv_cpu(s, texture.srv));
        texture.uploaded = true;
        texture.pending = {};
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

// The camera the scene is being drawn with -- including a smooth-look turn
// or an interpolated position during replays -- taken from a static world
// batch: clip_from_world = model_to_clip * inverse(model_to_view) * view.
ModCamera mod_find_camera(const Dx12GeState &s) noexcept {
    ModCamera camera;
    if (!dominant_scene_view(s.batches, camera.view, camera.target)) return camera;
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
        const float current = camera.reference != nullptr ? distance(camera.view) : 1e30f;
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
                return camera;
            }
        }
    }
    if (camera.reference == nullptr) return camera;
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

// Records the mod meshes into the scene target (which the caller has bound).
// Afterwards every cached binding of the caller is stale.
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
    const auto bind = [&](std::uint32_t static_id) -> std::uint32_t {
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
    // Opaque first, then blended.
    for (int pass = 0; pass < 2; ++pass) {
        for (const ModMeshDraw &d : m.draws) {
            if (d.blend != (pass == 1) || d.index_count == 0u) continue;
            if (bind(d.static_id) == 0u) continue;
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
            draw.depth_test_enabled = true;
            draw.depth_write_enabled = !d.blend;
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
    for (std::size_t i = 0; i < vertex_count; ++i) {
        const DrawVertex &v = vertices[i];
        m.vertices.push_back(Dx12UploadVertex{v.x, v.y, v.z, 1.0f, v.rgba, v.u, v.v, 1.0f, 1.0f});
    }
    for (std::size_t i = 0; i < draw.index_count; ++i) {
        if (indices[i] >= vertex_count) throw std::runtime_error("mesh index out of range");
        m.indices.push_back(indices[i]);
    }
    m.draws.push_back(draw);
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

void render_static(std::uint32_t id, const Mat4 &world, std::uint32_t texture, bool blend) {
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

float hud_text_width(const std::string &text, float size) {
    ModRenderState &m = mod_render();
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

void hud_text(float x, float y, const std::string &text, float size, std::uint32_t rgba, int align) {
    ModRenderState &m = mod_render();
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
    for (const std::uint32_t id : ids) render_free_texture(id);
    std::vector<std::uint32_t> statics;
    for (const auto &[id, mesh] : m.statics) statics.push_back(id);
    for (const std::uint32_t id : statics) render_free_static(id);
}

CameraInfo render_camera() {
    const ModRenderState &m = mod_render();
    CameraInfo info;
    if (!m.camera_valid) return info;
    info.valid = true;
    info.view_from_world.m = m.camera_view;
    info.clip_from_world.m = m.camera_clip;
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
        ", hint age " + std::to_string(m.hint_age);
}

} // namespace mod

namespace {
