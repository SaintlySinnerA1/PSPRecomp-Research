// The sun's shadows (GePictureLook::sun): the scene drawn once more from where the sun
// is, for its depth alone, and each point of the picture asks whether the sun sees it
// (ge_picture_shade_dx12.inl). Included by ge_gpu_backend_dx12.cpp inside its unnamed
// namespace, after ge_picture_lights_dx12.inl and before ge_picture_shade_dx12.inl.
//
// Two of them. The far one holds the place itself: its houses, walls and trees. A game
// draws only what its camera sees, and a house behind the camera still has a shadow, so
// each piece is kept as it is first drawn, with its points as the game has them, until
// the place changes. It is drawn again only when a piece is new or the camera has gone
// some way. The near one holds what moves, people above all, and is drawn for each of
// the game's pictures.
//
// The place is told by its matrix: most of the scene's points are drawn with one that
// has nothing but the camera and the place's own size in it. Without the size it is the
// way from the place to the camera.

constexpr UINT kSunFarSize = 4096u, kSunNearSize = 4096u;
// (The near one reaches some 5250 ahead: at 2600 a wyvern a little way off had a cut-off shadow, or none.)
constexpr float kSunFarHalf = 6144.0f, kSunFarDeep = 9000.0f, kSunNearHalf = 3000.0f, kSunNearDeep = 6500.0f;
constexpr std::size_t kSunDataBytes = 16u << 20u, kSunRefs = 1u << 20u, kSunIndices = 1u << 20u, kSunBytes = kSunDataBytes + kSunRefs * 8u + kSunIndices * 4u;
constexpr DXGI_FORMAT kSunDepth = DXGI_FORMAT_D16_UNORM;
constexpr float kSunLargest = 9000.0f;            // across: what is larger is no thing in the place but goes round it
constexpr float kSunStill = 2.0f, kSunStep = 300.0f;   // a mesh seen this near to where it was has not moved; from there to a step it has
constexpr std::uint32_t kSunPictures = 15u;       // in one spot for so long: it stands there; missing for so long: it is gone
constexpr std::size_t kSunSpots = 64u;
const bool kSunMeshDiag = std::getenv("PSPRECOMP_GE_SUN_DIAG") != nullptr;
constexpr std::array<float, 16> kNoMatrix{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
using Row = std::array<float, 4>;

float dot3(const std::array<float, 3> &a, const std::array<float, 3> &b) noexcept { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

void forget_sun_pieces(Dx12GeState::Sun &sun) {
    sun.pieces.clear();
    sun.known.clear();
    sun.meshes.clear();
    sun.not_near.clear();
    sun.data_used = sun.refs_used = sun.indices_used = 0u;
    sun.far_drawn = sun.full = sun.placed = false;
}

bool ensure_sun(Dx12GeState &s) noexcept {
    Dx12GeState::Sun &sun = s.sun;
    if (sun.ready) return true;
    if (sun.failed) return false;
    sun.failed = true;   // unless all of it works
    const auto fail = [&](HRESULT hr, const char *what) { runtime_log_error("dx12 sun", hr_text(hr, what)); return false; };
    if (!s.sun_pixel_shader || s.next_dsv + 2u > kFramebufferTargetCapacity || s.next_srv + 3u > kSrvCapacity) return false;
    static const D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0u, DXGI_FORMAT_R32G32B32A32_FLOAT, 0u, static_cast<UINT>(offsetof(Dx12UploadVertex, x)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"COLOR", 0u, DXGI_FORMAT_R8G8B8A8_UNORM, 0u, static_cast<UINT>(offsetof(Dx12UploadVertex, rgba)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"TEXCOORD", 0u, DXGI_FORMAT_R32G32_FLOAT, 0u, static_cast<UINT>(offsetof(Dx12UploadVertex, u)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"TEXCOORD", 1u, DXGI_FORMAT_R32_FLOAT, 0u, static_cast<UINT>(offsetof(Dx12UploadVertex, q)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        {"FOG", 0u, DXGI_FORMAT_R32_FLOAT, 0u, static_cast<UINT>(offsetof(Dx12UploadVertex, fog_factor)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u}};
    static const D3D12_INPUT_ELEMENT_DESC skin_layout[] = {{"TEXCOORD", 3u, DXGI_FORMAT_R32G32_UINT, 0u, 0u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u}};
    for (std::size_t k = 0u; k < 2u; ++k) {   // 1: the points as the game has them
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = s.root_signature.Get();
        ID3DBlob *vs = k == 1u ? s.skin_vertex_shader.Get() : s.vertex_shader.Get();
        pso.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        pso.PS = {s.sun_pixel_shader->GetBufferPointer(), s.sun_pixel_shader->GetBufferSize()};
        pso.InputLayout = k == 1u ? D3D12_INPUT_LAYOUT_DESC{skin_layout, 1u} : D3D12_INPUT_LAYOUT_DESC{layout, static_cast<UINT>(std::size(layout))};
        pso.SampleMask = UINT_MAX;
        pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;   // many a wall has one side only
        pso.RasterizerState.DepthClipEnable = TRUE;
        pso.RasterizerState.DepthBias = 12;
        pso.RasterizerState.SlopeScaledDepthBias = 2.5f;
        pso.DepthStencilState.DepthEnable = TRUE;
        pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pso.DSVFormat = kSunDepth;
        pso.SampleDesc.Count = 1u;
        if (const HRESULT hr = s.device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&sun.pipelines[k])); FAILED(hr)) return fail(hr, "a pipeline");
    }
    const UINT srv = s.next_srv;   // the two side by side: one table
    for (std::size_t k = 0u; k < 2u; ++k) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC image{};
        image.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        image.Width = image.Height = k == 0u ? kSunFarSize : kSunNearSize;
        image.DepthOrArraySize = image.MipLevels = 1u;
        image.Format = readable_depth(kSunDepth).resource;
        image.SampleDesc.Count = 1u;
        image.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE clear{};
        clear.Format = kSunDepth;
        clear.DepthStencil.Depth = 1.0f;
        if (const HRESULT hr = s.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &image, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear, IID_PPV_ARGS(&sun.maps[k])); FAILED(hr)) return fail(hr, "a map");
        D3D12_DEPTH_STENCIL_VIEW_DESC depth{};
        depth.Format = kSunDepth;
        depth.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        sun.dsv[k] = s.next_dsv++;
        s.device->CreateDepthStencilView(sun.maps[k].Get(), &depth, dsv_cpu(s, sun.dsv[k]));
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format = readable_depth(kSunDepth).view;
        view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Texture2D.MipLevels = 1u;
        s.device->CreateShaderResourceView(sun.maps[k].Get(), &view, srv_cpu(s, srv + static_cast<UINT>(k)));
    }
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC buffer{};
    buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buffer.Width = kSunBytes;
    buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1u;
    buffer.SampleDesc.Count = 1u;
    buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (const HRESULT hr = s.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&sun.buffer)); FAILED(hr)) return fail(hr, "the pieces' room");
    void *mapped = nullptr;
    const D3D12_RANGE none{0u, 0u};
    if (const HRESULT hr = sun.buffer->Map(0u, &none, &mapped); FAILED(hr)) return fail(hr, "the pieces' room, mapped");
    sun.mapped = static_cast<std::byte *>(mapped);
    D3D12_SHADER_RESOURCE_VIEW_DESC raw{};
    raw.Format = DXGI_FORMAT_R32_TYPELESS;
    raw.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    raw.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    raw.Buffer.NumElements = static_cast<UINT>(kSunDataBytes / 4u);
    raw.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
    s.device->CreateShaderResourceView(sun.buffer.Get(), &raw, srv_cpu(s, srv + 2u));
    sun.srv = srv;
    s.next_srv += 3u;
    sun.failed = false;
    return sun.ready = true;
}

// Copies one draw's points into the pieces' room, within what nothing drawn before reads.
// (Only a new place starts from its beginning.) Its number, or -1: no room.
std::int32_t keep_sun_piece(Dx12GeState &s, const Dx12Batch &b, const Dx12GeState::SkinDraw &d, const std::array<float, 16> &to_place) {
    Dx12GeState::Sun &sun = s.sun;
    if (sun.full) return -1;
    if (sun.data_used + d.record_bytes + d.raw_bytes > kSunDataBytes || sun.refs_used + d.vertex_count > kSunRefs || sun.indices_used + d.index_count > kSunIndices) {
        runtime_log_error("dx12 sun", "no room for more pieces of this place");
        sun.full = true;
        return -1;
    }
    const std::size_t record = sun.data_used, raw = record + d.record_bytes;
    std::memcpy(sun.mapped + record, s.skin_data.data() + d.record_at, d.record_bytes);
    std::memcpy(sun.mapped + raw, s.skin_data.data() + d.raw_at, d.raw_bytes);
    std::vector<std::uint32_t> refs(std::size_t{d.vertex_count} * 2u);
    for (std::size_t k = 0u; k < d.vertex_count; ++k) {
        refs[2u * k] = static_cast<std::uint32_t>(record);
        refs[2u * k + 1u] = static_cast<std::uint32_t>(s.skin_refs[(d.first_vertex + k) * 2u + 1u] - d.raw_at + raw);
    }
    std::memcpy(sun.mapped + kSunDataBytes + sun.refs_used * 8u, refs.data(), refs.size() * 4u);
    if (d.index_count != 0u) {
        std::vector<std::uint32_t> indices(s.indices.begin() + d.first_index, s.indices.begin() + d.first_index + d.index_count);
        for (std::uint32_t &i : indices) i -= d.first_vertex - b.first_vertex;   // (a batch counts from its own first)
        std::memcpy(sun.mapped + kSunDataBytes + kSunRefs * 8u + sun.indices_used * 4u, indices.data(), indices.size() * 4u);
    }
    Dx12GeState::SunPiece p;
    p.draw = b.draw;
    p.first_vertex = static_cast<std::uint32_t>(sun.refs_used), p.vertex_count = d.vertex_count;
    p.first_index = static_cast<std::uint32_t>(sun.indices_used), p.index_count = d.index_count;
    p.strip = b.transform.primitive == 4u;
    p.uv = {b.transform.uv_scale_u, b.transform.uv_scale_v, b.transform.uv_offset_u, b.transform.uv_offset_v};
    p.to_place = to_place;
    sun.pieces.push_back(p);
    sun.data_used = (raw + d.raw_bytes + 3u) & ~std::size_t{3u};
    sun.refs_used += d.vertex_count;
    sun.indices_used += d.index_count;
    sun.far_drawn = false;
    return static_cast<std::int32_t>(sun.pieces.size()) - 1;
}

// How far apart one box is at two places: the most any of its points can have gone.
float sun_apart(const Dx12GeState::SunMesh &mesh, const std::array<float, 16> &a, const std::array<float, 16> &b) noexcept {
    float most = 0.0f;
    for (std::size_t r = 0u; r < 3u; ++r) {
        float at_low = a[12u + r] - b[12u + r], at_high = at_low;
        for (std::size_t c = 0u; c < 3u; ++c) {
            const float by = a[4u * c + r] - b[4u * c + r];
            at_low += std::min(by * mesh.low[c], by * mesh.high[c]);
            at_high += std::max(by * mesh.low[c], by * mesh.high[c]);
        }
        most = std::max({most, std::fabs(at_low), std::fabs(at_high)});
    }
    return most;
}

// One draw with a matrix of its own. True: it is in the far map, or too large for any (the
// dome of clouds goes round the place and would cover all of it).
bool follow_sun_mesh(Dx12GeState &s, const Dx12Batch &b, const Dx12GeState::SkinDraw &d, std::uint64_t key) {
    Dx12GeState::Sun &sun = s.sun;
    const auto [found, fresh] = sun.meshes.try_emplace(key);
    Dx12GeState::SunMesh &mesh = found->second;
    if (fresh) {
        mesh.low.fill(1e9f), mesh.high.fill(-1e9f);
        Dx12UploadVertex v{};
        for (std::size_t k = 0u; k < d.vertex_count; ++k) {
            if (!skin_corner(s, d.first_vertex + k, v)) continue;
            const std::array<float, 3> p{v.x, v.y, v.z};
            for (std::size_t c = 0u; c < 3u; ++c) mesh.low[c] = std::min(mesh.low[c], p[c]), mesh.high[c] = std::max(mesh.high[c], p[c]);
        }
    }
    if (mesh.low[0] > mesh.high[0]) return true;   // no points
    const std::array<float, 16> &m = b.transform.model_to_view;
    float across = 0.0f;
    for (std::size_t c = 0u; c < 3u; ++c) across = std::max(across, (mesh.high[c] - mesh.low[c]) * std::hypot(m[4u * c], m[4u * c + 1u], m[4u * c + 2u]));
    // From its own points to the place: back out of the camera.
    std::array<float, 16> at = kNoMatrix;
    for (std::size_t r = 0u; r < 3u; ++r) {
        for (std::size_t c = 0u; c < 3u; ++c) at[4u * c + r] = sun.view[4u * r] * m[4u * c] + sun.view[4u * r + 1u] * m[4u * c + 1u] + sun.view[4u * r + 2u] * m[4u * c + 2u];
        at[12u + r] = sun.view[4u * r] * (m[12] - sun.view[12]) + sun.view[4u * r + 1u] * (m[13] - sun.view[13]) + sun.view[4u * r + 2u] * (m[14] - sun.view[14]);
    }
    if (fresh && kSunMeshDiag) std::fprintf(stderr, "[ge-sun] mesh %08X tex %08X, %u corners, %.0f across, at %.0f %.0f %.0f, points %.0f..%.0f %.0f..%.0f %.0f..%.0f\n", d.vertex_address, b.draw.texture_address, d.vertex_count, static_cast<double>(across), static_cast<double>(at[12]), static_cast<double>(at[13]), static_cast<double>(at[14]),
        static_cast<double>(mesh.low[0] * at[0]), static_cast<double>(mesh.high[0] * at[0]), static_cast<double>(mesh.low[1] * at[5]), static_cast<double>(mesh.high[1] * at[5]), static_cast<double>(mesh.low[2] * at[10]), static_cast<double>(mesh.high[2] * at[10]));
    if (across > kSunLargest) return true;
    if (mesh.moves) return false;
    Dx12GeState::SunSpot *spot = nullptr;
    float nearest = 1e9f;
    for (Dx12GeState::SunSpot &o : mesh.spots)
        if (const float apart = sun_apart(mesh, o.at, at); apart < nearest) nearest = apart, spot = &o;
    if (nearest > kSunStill) {
        if (mesh.spots.size() < kSunSpots) mesh.spots.push_back({at, 0u, 0u, -1, true, false, true});
        return false;
    }
    spot->here = true;
    spot->unseen = 0u;
    if (spot->piece < 0) {
        if (++spot->seen < kSunPictures) return false;
        spot->piece = keep_sun_piece(s, b, d, spot->at);
        return spot->piece >= 0;
    }
    Dx12GeState::SunPiece &p = sun.pieces[static_cast<std::size_t>(spot->piece)];
    if (p.off) p.off = false, sun.far_drawn = false;   // back again
    return true;
}

// Keeps the pieces of the place that are new in this picture, and follows what has a matrix of its own.
void keep_sun_pieces(Dx12GeState &s, const std::array<float, 16> &map) {
    Dx12GeState::Sun &sun = s.sun;
    sun.not_near.assign(s.batches.size(), 0u);
    for (auto &[key, mesh] : sun.meshes) for (Dx12GeState::SunSpot &o : mesh.spots) o.before = o.here, o.here = o.fresh = false;
    std::array<float, 16> size = kNoMatrix;
    for (std::size_t c = 0u; c < 3u; ++c) size[5u * c] = sun.sizes[c];
    std::array<float, 16> clip{};
    std::size_t next = 0u;
    for (std::size_t i = 0u, scene = scene_batches(s).size(); i < scene; ++i) {
        const Dx12Batch &b = s.batches[i];
        if (!b.skin) continue;
        const std::uint32_t end = b.first_vertex + b.vertex_count;
        const bool wanted = (b.draw.framebuffer_address & 0x001FFFF0u) == s.display_framebuffer && (b.draw.vertex_type & 0x600u) == 0u && b.transform.model_to_view != kNoMatrix && solid_in_the_scene(b);
        const bool place = b.transform.model_to_view == map;
        if (wanted && place) clip = b.transform.view_to_clip;
        bool all = wanted && !place;
        for (; next < s.skin_draws.size() && s.skin_draws[next].first_vertex < end; ++next) {
            const Dx12GeState::SkinDraw &d = s.skin_draws[next];
            if (!wanted || d.first_vertex < b.first_vertex) continue;
            std::uint64_t key = d.vertex_address;
            for (const std::uint64_t v : {std::uint64_t{b.draw.texture_address}, std::uint64_t{d.vertex_count}, std::uint64_t{d.index_count}}) key = key * 1099511628211ull + v;
            if (!place) all = follow_sun_mesh(s, b, d, key) && all;
            else if (!sun.full && sun.known.insert(key).second) (void)keep_sun_piece(s, b, d, size);
        }
        sun.not_near[i] = all ? 1u : 0u;
    }
    // New near a spot that was there in the last picture and is empty in this one: it moves.
    // (Two flowers of one kind side by side are both there.)
    for (auto &[key, mesh] : sun.meshes) {
        const auto went = [&, &one = mesh](const Dx12GeState::SunSpot &o) {
            return o.fresh && std::any_of(one.spots.begin(), one.spots.end(), [&](const Dx12GeState::SunSpot &was) { return was.before && !was.here && sun_apart(one, was.at, o.at) < kSunStep; });
        };
        if (mesh.spots.size() < kSunSpots && std::none_of(mesh.spots.begin(), mesh.spots.end(), went)) continue;
        if (kSunMeshDiag)
            for (const Dx12GeState::SunSpot &o : mesh.spots)
                if (o.fresh || !o.here) std::fprintf(stderr, "[ge-sun] vblank %llu: a mesh of %zu spots moves, %s %.1f %.1f %.1f, seen %u\n", static_cast<unsigned long long>(s.current_vblank), mesh.spots.size(), o.fresh ? "to" : "from", static_cast<double>(o.at[12]), static_cast<double>(o.at[13]), static_cast<double>(o.at[14]), o.seen);
        mesh.moves = true;
        for (const Dx12GeState::SunSpot &o : mesh.spots)
            if (o.piece >= 0) sun.pieces[static_cast<std::size_t>(o.piece)].off = true, sun.far_drawn = false;
        mesh.spots.clear();
    }
    // A thing kept that should be in the middle of the picture, close by, and is not drawn is gone.
    for (auto &[key, mesh] : sun.meshes)
        for (Dx12GeState::SunSpot &o : mesh.spots) {
            if (o.here || o.piece < 0 || sun.pieces[static_cast<std::size_t>(o.piece)].off) continue;
            std::array<float, 4> p{0.0f, 0.0f, 0.0f, 1.0f};
            const auto through = [&p](const std::array<float, 16> &m) {
                std::array<float, 4> out{};
                for (std::size_t r = 0u; r < 4u; ++r) out[r] = m[r] * p[0] + m[4u + r] * p[1] + m[8u + r] * p[2] + m[12u + r] * p[3];
                p = out;
            };
            for (std::size_t c = 0u; c < 3u; ++c) p[c] = 0.5f * (mesh.low[c] + mesh.high[c]);
            through(o.at), through(sun.view), through(clip);
            const bool in_sight = p[3] > 100.0f && p[3] < 2500.0f && std::fabs(p[0]) < 0.5f * p[3] && std::fabs(p[1]) < 0.5f * p[3];
            if (!in_sight) o.unseen = 0u;
            else if (++o.unseen >= kSunPictures) sun.pieces[static_cast<std::size_t>(o.piece)].off = true, sun.far_drawn = false;
        }
}

// Across, up and away from the sun, in the place's own space.
std::array<std::array<float, 3>, 3> sun_axes(const GePictureLook &look) noexcept {
    std::array<float, 3> away{-look.sun_from[0], -look.sun_from[1], -look.sun_from[2]};
    const float size = std::max(1e-6f, std::sqrt(dot3(away, away)));
    for (float &c : away) c /= size;
    std::array<float, 3> across{away[2], 0.0f, -away[0]};
    const float flat = std::sqrt(dot3(across, across));
    if (flat > 1e-4f) for (float &c : across) c /= flat; else across = {1.0f, 0.0f, 0.0f};
    return {across, {away[1] * across[2] - away[2] * across[1], away[2] * across[0] - away[0] * across[2], away[0] * across[1] - away[1] * across[0]}, away};
}

// PSPRECOMP_GE_SUN_DIAG=<vblanks>: every so often, the lights the game puts on people, by how
// many of its draws have them, turned into the place's own space. The one that stays the
// same wherever they stand and the camera looks is the place's sun.
void sun_diag(const Dx12GeState &s) {
    static const std::uint64_t every = [] { const char *e = std::getenv("PSPRECOMP_GE_SUN_DIAG"); return e != nullptr ? std::strtoull(e, nullptr, 10) : 0ull; }();
    static std::uint64_t last = 0u;
    if (every == 0u || s.current_vblank / every == last) return;
    last = s.current_vblank / every;
    std::vector<std::pair<std::array<float, 3>, int>> lights;
    for (const Dx12Batch &b : scene_batches(s)) {
        if (!b.skin || !solid_in_the_scene(b)) continue;
        const std::size_t rec = s.skin_refs[std::size_t{b.first_vertex} * 2u];
        const auto word = [&](std::size_t at) { std::uint32_t v = 0u; if (at + 4u <= s.skin_data.size()) std::memcpy(&v, s.skin_data.data() + at, 4u); return v; };
        const std::uint32_t flags = word(rec);
        if ((flags & 1u) == 0u || ((flags >> 12u) & 7u) == 0u) continue;
        const std::size_t at = rec + 80u + ((flags & 2u) != 0u ? ((flags >> 8u) & 15u) * 48u : 0u);
        const std::array<float, 3> to{std::bit_cast<float>(word(at)), std::bit_cast<float>(word(at + 4u)), std::bit_cast<float>(word(at + 8u))};
        const auto same = std::find_if(lights.begin(), lights.end(), [&](const auto &o) { return o.first == to; });
        if (same == lights.end()) lights.push_back({to, 1}); else ++same->second;
    }
    std::sort(lights.begin(), lights.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
    const std::array<float, 3> away = sun_axes(s.look)[2];
    std::fprintf(stderr, "[ge-sun] vblank %llu: %zu pieces of the place, %zu KB, %llu moving, the far map drawn %llu times, %llu textures missing, %llu shaded; from (%.3f %.3f %.3f); the first light on people:", static_cast<unsigned long long>(s.current_vblank), s.sun.pieces.size(), (s.sun.data_used + s.sun.refs_used * 8u + s.sun.indices_used * 4u) >> 10u, static_cast<unsigned long long>(s.look_counts.sun_moving), static_cast<unsigned long long>(s.look_counts.sun_far), static_cast<unsigned long long>(s.look_counts.sun_missing), static_cast<unsigned long long>(s.look_counts.shaded), static_cast<double>(-away[0]), static_cast<double>(-away[1]), static_cast<double>(-away[2]));
    for (std::size_t k = 0u; k < std::min<std::size_t>(3u, lights.size()); ++k) {
        const auto &l = lights[k].first;
        const auto &v = s.sun.view;
        std::fprintf(stderr, " (%.3f %.3f %.3f) of %d draws", static_cast<double>(v[0] * l[0] + v[1] * l[1] + v[2] * l[2]), static_cast<double>(v[4] * l[0] + v[5] * l[1] + v[6] * l[2]), static_cast<double>(v[8] * l[0] + v[9] * l[1] + v[10] * l[2]), lights[k].second);
    }
    std::fputc('\n', stderr);
}

// The sun, the camera and the pieces of this picture, as the game drew it. Before the
// picture is turned to where the mouse is by now: turn_sun.
void follow_sun(Dx12GeState &s) {
    Dx12GeState::Sun &sun = s.sun;
    sun.on = false;
    if (!s.look.on || s.look.sun <= 0.0f || !ensure_sun(s)) return;
    if (s.look.place != sun.place) {
        if (!sun.pieces.empty()) { std::string ignored; (void)wait_for_gpu(s, ignored); }   // its room is written anew
        forget_sun_pieces(sun);
        sun.place = s.look.place;
    }
    std::vector<std::pair<const std::array<float, 16> *, std::uint64_t>> by_matrix;
    for (const Dx12Batch &b : scene_batches(s)) {
        if ((b.draw.framebuffer_address & 0x001FFFF0u) != s.display_framebuffer || !solid_in_the_scene(b) || (b.draw.vertex_type & 0x600u) != 0u || b.transform.model_to_view == kNoMatrix) continue;
        const std::uint64_t points = b.indexed ? b.index_count : b.vertex_count;
        const auto same = std::find_if(by_matrix.begin(), by_matrix.end(), [&](const auto &o) { return *o.first == b.transform.model_to_view; });
        if (same == by_matrix.end()) by_matrix.push_back({&b.transform.model_to_view, points}); else same->second += points;
    }
    if (by_matrix.empty()) return;
    const std::array<float, 16> map = *std::max_element(by_matrix.begin(), by_matrix.end(), [](const auto &a, const auto &b) { return a.second < b.second; })->first;
    std::array<float, 3> sizes{};
    std::array<float, 16> view = map;
    for (std::size_t c = 0u; c < 3u; ++c) {
        sizes[c] = std::sqrt(map[4u * c] * map[4u * c] + map[4u * c + 1u] * map[4u * c + 1u] + map[4u * c + 2u] * map[4u * c + 2u]);
        if (!(sizes[c] > 1e-6f)) return;
        for (std::size_t r = 0u; r < 3u; ++r) view[4u * c + r] /= sizes[c];
    }
    // One place has one size: a crate with a matrix of its own, close to the eye, is not it.
    if (sun.placed && std::fabs(sizes[0] / sun.sizes[0] - 1.0f) + std::fabs(sizes[1] / sun.sizes[1] - 1.0f) + std::fabs(sizes[2] / sun.sizes[2] - 1.0f) > 1e-3f) return;
    if (!sun.placed) sun.sizes = sizes;
    sun.placed = sun.on = true;
    sun.map = map;
    sun.view = view;
    keep_sun_pieces(s, map);
    sun_diag(s);
}

void turn_sun(Dx12GeState::Sun &sun, const std::array<float, 16> &turn) noexcept {
    if (!sun.on) return;
    sun.view = mat4_multiply(turn, sun.view);
    sun.map = mat4_multiply(turn, sun.map);
}

// From the place to one of the maps: x and y from -1 to 1, z from 0 to 1.
std::array<Row, 3> sun_rows(const std::array<std::array<float, 3>, 3> &axes, const std::array<float, 3> &centre, float half, float deep) noexcept {
    std::array<Row, 3> rows;
    for (std::size_t r = 0u; r < 3u; ++r) {
        const float by = r == 2u ? 0.5f / deep : 1.0f / half;
        rows[r] = {axes[r][0] * by, axes[r][1] * by, axes[r][2] * by, -centre[r] * by + (r == 2u ? 0.5f : 0.0f)};
    }
    return rows;
}
// The same from the camera's space.
std::array<Row, 3> rows_from_view(const std::array<Row, 3> &rows, const std::array<float, 16> &view) noexcept {
    std::array<Row, 3> out;
    for (std::size_t r = 0u; r < 3u; ++r) {
        for (std::size_t c = 0u; c < 3u; ++c) out[r][c] = view[c] * rows[r][0] + view[4u + c] * rows[r][1] + view[8u + c] * rows[r][2];
        out[r][3] = rows[r][3] - (out[r][0] * view[12] + out[r][1] * view[13] + out[r][2] * view[14]);
    }
    return out;
}

Row row_through(const Row &r, const std::array<float, 16> &m) noexcept {
    Row out{};
    for (std::size_t c = 0u; c < 4u; ++c) out[c] = r[0] * m[4u * c] + r[1] * m[4u * c + 1u] + r[2] * m[4u * c + 2u] + r[3] * m[4u * c + 3u];
    return out;
}

// Draws the maps: the far one if it must be, the near one. Before the picture itself;
// what it sets it does not put back, but for the target's.
void record_sun_maps(Dx12GeState &s, const Dx12FrameResources &frame, const D3D12_VERTEX_BUFFER_VIEW &vb, const D3D12_VERTEX_BUFFER_VIEW &skin_vb, const D3D12_INDEX_BUFFER_VIEW &ib) {
    Dx12GeState::Sun &sun = s.sun;
    const auto axes = sun_axes(s.look);
    std::array<float, 3> eye{}, ahead{};
    for (std::size_t c = 0u; c < 3u; ++c) {
        eye[c] = -(sun.view[4u * c] * sun.view[12] + sun.view[4u * c + 1u] * sun.view[13] + sun.view[4u * c + 2u] * sun.view[14]);
        ahead[c] = -sun.view[4u * c + 2u];
    }
    // Only by whole points of the map: or the edges of the shadows would crawl.
    const auto centre_at = [&](const std::array<float, 3> &p, float point) {
        return std::array<float, 3>{std::round(dot3(axes[0], p) / point) * point, std::round(dot3(axes[1], p) / point) * point, std::round(dot3(axes[2], p) / 64.0f) * 64.0f};
    };
    const float flat = std::max(0.2f, std::hypot(ahead[0], ahead[2]));
    const std::array<float, 3> middle{eye[0] + ahead[0] / flat * 0.75f * kSunNearHalf, eye[1] - 200.0f, eye[2] + ahead[2] / flat * 0.75f * kSunNearHalf};
    const std::array<float, 3> here = centre_at(eye, 2.0f * kSunFarHalf / kSunFarSize);
    bool far_wanted = !sun.far_drawn || sun.far_from != s.look.sun_from;
    for (std::size_t c = 0u; c < 3u; ++c) far_wanted = far_wanted || std::fabs(here[c] - sun.far_centre[c]) > kSunFarHalf / 8.0f;
    if (far_wanted) sun.far_centre = here;
    sun.near_centre = centre_at(middle, 2.0f * kSunNearHalf / kSunNearSize);
    sun.far_rows = sun_rows(axes, sun.far_centre, kSunFarHalf, kSunFarDeep);
    sun.near_rows = sun_rows(axes, sun.near_centre, kSunNearHalf, kSunNearDeep);

    s.list->SetGraphicsRootSignature(s.root_signature.Get());
    std::uint32_t bound = 0xFFFFFFFFu;
    // False: its texture is not there; it would come out as a solid board.
    const auto put_texture = [&](const GeGpuDrawDescriptor &draw) {
        Dx12PixelConstants pixel = make_pixel_constants(draw, draw.texture_enabled);
        s.list->SetGraphicsRoot32BitConstants(3u, 5u, &pixel, 0u);
        if (!draw.texture_enabled) return true;
        const Dx12Texture *t = find_cached_texture(s, texture_key(draw));
        if (t == nullptr || !t->image) return false;
        if (t->srv_index != bound) {
            s.list->SetGraphicsRootDescriptorTable(0u, srv_gpu(s, t->srv_index));
            s.list->SetGraphicsRootDescriptorTable(1u, sampler_gpu(s, t->sampler_index));
            bound = t->srv_index;
        }
        return true;
    };
    const auto begin = [&](std::size_t which) {
        const float size = static_cast<float>(which == 0u ? kSunFarSize : kSunNearSize);
        transition(s.list.Get(), sun.maps[which].Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        const D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsv_cpu(s, sun.dsv[which]);
        s.list->OMSetRenderTargets(0u, nullptr, FALSE, &dsv);
        s.list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0u, 0u, nullptr);
        const D3D12_VIEWPORT viewport{0.0f, 0.0f, size, size, 0.0f, 1.0f};
        const D3D12_RECT all{0, 0, static_cast<LONG>(size), static_cast<LONG>(size)};
        s.list->RSSetViewports(1u, &viewport);
        s.list->RSSetScissorRects(1u, &all);
    };
    const auto end = [&](std::size_t which) { transition(s.list.Get(), sun.maps[which].Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); };
    Dx12TransformConstants t{};
    t.row3 = {0.0f, 0.0f, 0.0f, 1.0f};
    if (far_wanted) {
        begin(0u);
        s.list->SetPipelineState(sun.pipelines[1].Get());
        const D3D12_GPU_VIRTUAL_ADDRESS at = sun.buffer->GetGPUVirtualAddress();
        const D3D12_VERTEX_BUFFER_VIEW refs{at + kSunDataBytes, static_cast<UINT>(kSunRefs * 8u), 8u};
        const D3D12_INDEX_BUFFER_VIEW indices{at + kSunDataBytes + kSunRefs * 8u, static_cast<UINT>(kSunIndices * 4u), DXGI_FORMAT_R32_UINT};
        s.list->IASetVertexBuffers(0u, 1u, &refs);
        s.list->IASetIndexBuffer(&indices);
        s.list->SetGraphicsRootDescriptorTable(4u, srv_gpu(s, sun.srv + 2u));
        t.control = {1u, 1u, 0u, 0u};   // cut off: a mountain far off towards the sun shades nothing
        std::uint64_t missing = 0u;
        for (const Dx12GeState::SunPiece &p : sun.pieces) {
            if (p.off) continue;
            if (!put_texture(p.draw)) { ++missing; continue; }
            t.row0 = row_through(sun.far_rows[0], p.to_place), t.row1 = row_through(sun.far_rows[1], p.to_place), t.row2 = row_through(sun.far_rows[2], p.to_place);
            t.uv = p.uv;
            s.list->SetGraphicsRoot32BitConstants(2u, 40u, &t, 0u);
            s.list->IASetPrimitiveTopology(p.strip ? D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            if (p.index_count != 0u) s.list->DrawIndexedInstanced(p.index_count, 1u, p.first_index, static_cast<INT>(p.first_vertex), 0u);
            else s.list->DrawInstanced(p.vertex_count, 1u, p.first_vertex, 0u);
        }
        end(0u);
        sun.far_drawn = true;
        sun.far_from = s.look.sun_from;
        ++s.look_counts.sun_far;
        s.look_counts.sun_missing = missing;
    }
    begin(1u);
    const std::array<Row, 3> from_view = rows_from_view(sun.near_rows, sun.view);
    if (frame.skin_srv_index != 0u) s.list->SetGraphicsRootDescriptorTable(4u, srv_gpu(s, frame.skin_srv_index));
    if (ib.SizeInBytes != 0u) s.list->IASetIndexBuffer(&ib);
    t.control = {1u, 0u, 0u, 0u};   // what is nearer to the sun than the map reaches lies on its front
    int layout = -1;
    std::uint64_t moving = 0u;
    for (std::size_t i = 0u, scene = scene_batches(s).size(); i < scene; ++i) {
        const Dx12Batch &b = s.batches[i];
        if ((i < sun.not_near.size() && sun.not_near[i] != 0u) || (b.draw.framebuffer_address & 0x001FFFF0u) != s.display_framebuffer || b.transform.model_to_view == sun.map || b.packed_0115 || b.framebuffer_feedback || !solid_in_the_scene(b)) continue;
        if (b.skin && frame.skin_srv_index == 0u) continue;
        if (!put_texture(b.draw)) continue;
        if (layout != (b.skin ? 1 : 0)) {
            layout = b.skin ? 1 : 0;
            s.list->SetPipelineState(sun.pipelines[b.skin ? 1u : 0u].Get());
            s.list->IASetVertexBuffers(0u, 1u, b.skin ? &skin_vb : &vb);
        }
        const std::array<float, 16> &m = b.transform.model_to_view;
        // (Its points are not looked at: a dome of clouds would cover the place.)
        if (!b.skin && std::max({std::hypot(m[0], m[1], m[2]), std::hypot(m[4], m[5], m[6]), std::hypot(m[8], m[9], m[10])}) > kSunLargest) continue;
        t.row0 = row_through(from_view[0], m), t.row1 = row_through(from_view[1], m), t.row2 = row_through(from_view[2], m);
        t.uv = {b.transform.uv_scale_u, b.transform.uv_scale_v, b.transform.uv_offset_u, b.transform.uv_offset_v};
        s.list->SetGraphicsRoot32BitConstants(2u, 40u, &t, 0u);
        s.list->IASetPrimitiveTopology(b.transform.primitive == 4u ? D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        if (b.indexed) s.list->DrawIndexedInstanced(b.index_count, 1u, b.first_index, static_cast<INT>(b.first_vertex), 0u);
        else s.list->DrawInstanced(b.vertex_count, 1u, b.first_vertex, 0u);
        ++moving;
    }
    end(1u);
    s.look_counts.sun_pieces = sun.pieces.size();
    s.look_counts.sun_moving = moving;
}

// What the shade pass reads. `at` is a point as the camera sees it.
struct Dx12SunConstants { std::array<Row, 3> far_map, near_map; Row to_sun, light, dark; std::array<Row, 3> sky; };
Dx12SunConstants sun_constants(const Dx12GeState &s) noexcept {
    const Dx12GeState::Sun &sun = s.sun;
    Dx12SunConstants out{};
    if (!sun.on) return out;
    const auto rows = [&](const std::array<Row, 3> &from) {
        std::array<Row, 3> r = rows_from_view(from, sun.view);
        for (float &c : r[0]) c *= 0.5f;
        for (float &c : r[1]) c *= -0.5f;
        r[0][3] += 0.5f, r[1][3] += 0.5f;
        return r;
    };
    out.far_map = rows(sun.far_rows);
    out.near_map = rows(sun.near_rows);
    const auto axes = sun_axes(s.look);
    for (std::size_t r = 0u; r < 3u; ++r) out.to_sun[r] = -(sun.view[r] * axes[2][0] + sun.view[4u + r] * axes[2][1] + sun.view[8u + r] * axes[2][2]);
    out.to_sun[3] = 1.0f;
    for (std::size_t c = 0u; c < 3u; ++c) {
        out.light[c] = 1.0f + s.look.sun * s.look.sun_light[c];
        out.dark[c] = 1.0f - std::min(0.95f, s.look.sun * s.look.sun_dark[c]);
    }
    if (const auto [x, z, out_there, lean] = s.look.sky_wall; out_there > 0.0f)
        out.sky = rows_from_view({Row{1.0f / out_there, 0.0f, 0.0f, -x / out_there}, Row{0.0f, lean / out_there, 0.0f, 0.0f}, Row{0.0f, 0.0f, 1.0f / out_there, -z / out_there}}, sun.view);
    return out;
}
