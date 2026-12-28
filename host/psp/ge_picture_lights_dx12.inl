// The lights of a picture (GePictureLook::fires): what glows in it, flames and the
// halos of lamps, found in the scene's own draws, so that they light what stands
// round them. Included by ge_gpu_backend_dx12.cpp inside its unnamed namespace,
// before ge_picture_shade_dx12.inl.
//
// What glows is added to the picture (its alpha times it, plus what is there), is
// tested against the depth and small. Its colour is the texture's own, on average,
// times its corners'.

bool glows_in_the_scene(const Dx12Batch &b) noexcept {
    return b.hardware_transform && !b.draw.through && !b.draw.clear_mode && b.transform.view_to_clip[15] == 0.0f && b.draw.blend_enabled &&
           b.draw.blend_equation == 0u && b.draw.blend_source_factor == 2u && b.draw.blend_dest_factor == 10u &&
           (b.draw.blend_fix_dest & 0xFFFFFFu) == 0xFFFFFFu && b.draw.depth_test_enabled && b.draw.depth_function != 1u && b.draw.texture_enabled &&
           !b.framebuffer_feedback && !b.packed_0115;
}

// One corner of a draw whose points are still as the game has them, as VSMainSkin reads them
// (where it stands is right for a lit one too, its colour is not looked for: what glows has none). False: not there.
bool skin_corner(const Dx12GeState &s, std::size_t which, Dx12UploadVertex &v) noexcept {
    if (which * 2u + 1u >= s.skin_refs.size()) return false;
    const std::size_t rec = s.skin_refs[which * 2u], vtx = s.skin_refs[which * 2u + 1u];
    const auto have = [&](std::size_t at, std::size_t bytes) { return at + bytes <= s.skin_data.size(); };
    const auto read = [&]<typename T>(std::size_t at, T) { T out{}; if (have(at, sizeof(T))) std::memcpy(&out, reinterpret_cast<const std::uint8_t *>(s.skin_data.data()) + at, sizeof(T)); return out; };
    if (!have(rec, 80u) || !have(vtx, 4u)) return false;
    const std::uint32_t flags = read(rec, std::uint32_t{}), offsets = read(rec + 4u, std::uint32_t{}), material = read(rec + 12u, std::uint32_t{});
    const std::uint32_t colour_type = (flags >> 18u) & 7u, position_type = (flags >> 23u) & 3u;
    const std::size_t colour_at = vtx + ((offsets >> 8u) & 0xFFu), at = vtx + (offsets >> 24u);
    v.rgba = material;
    if (colour_type == 7u) v.rgba = read(colour_at, std::uint32_t{});
    else if (colour_type >= 4u) {
        const std::uint32_t c = read(colour_at, std::uint16_t{});
        const auto wide = [&](std::uint32_t shift, std::uint32_t bits) { const std::uint32_t most = (1u << bits) - 1u; return ((c >> shift) & most) * 255u / most; };
        v.rgba = colour_type == 4u ? wide(0u, 5u) | wide(5u, 6u) << 8u | wide(11u, 5u) << 16u | 0xFF000000u
               : colour_type == 5u ? wide(0u, 5u) | wide(5u, 5u) << 8u | wide(10u, 5u) << 16u | ((c & 0x8000u) != 0u ? 0xFF000000u : 0u)
                                   : wide(0u, 4u) | wide(4u, 4u) << 8u | wide(8u, 4u) << 16u | wide(12u, 4u) << 24u;
    }
    std::array<float, 3> p{};
    for (std::size_t c = 0u; c < 3u; ++c)
        p[c] = position_type == 1u ? static_cast<float>(read(at + c, std::int8_t{})) / 128.0f
             : position_type == 2u ? static_cast<float>(read(at + 2u * c, std::int16_t{})) / 32768.0f : read(at + 4u * c, float{});
    if ((flags & 2u) != 0u) {
        const std::size_t weights = vtx + (read(rec + 8u, std::uint32_t{}) & 0xFFu), bones = (flags >> 8u) & 15u;
        std::array<float, 3> moved{};
        for (std::size_t bone = 0u; bone < bones; ++bone) {
            const float weight = static_cast<float>(read(weights + bone, std::uint8_t{})) / 128.0f;
            if (weight == 0.0f) continue;
            for (std::size_t c = 0u; c < 3u; ++c) {
                const auto m = [&](std::size_t k) { return read(rec + 80u + bone * 48u + 4u * k, float{}); };
                moved[c] += weight * (m(c) * p[0] + m(3u + c) * p[1] + m(6u + c) * p[2] + m(9u + c));
            }
        }
        p = moved;
    }
    if ((flags & 1u) != 0u) {   // lit by the game's lamps: the draw's own matrix is only the view, its place is in the record
        std::array<float, 3> placed{};
        for (std::size_t c = 0u; c < 3u; ++c) {
            const auto m = [&](std::size_t k) { return read(rec + 32u + 4u * k, float{}); };
            placed[c] = m(c) * p[0] + m(3u + c) * p[1] + m(6u + c) * p[2] + m(9u + c);
        }
        p = placed;
    }
    v.x = p[0], v.y = p[1], v.z = p[2];
    return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
}

// What a texture adds on average: its colours times their alpha.
std::array<float, 3> texture_glow(Dx12GeState &s, const GeGpuDrawDescriptor &draw) {
    const std::uint64_t key = texture_key(draw);
    const Dx12Texture *t = find_cached_texture(s, key);
    if (t == nullptr) return {};
    if (const auto found = s.texture_glows.find(key); found != s.texture_glows.end() && found->second.first == t->checksum) return found->second.second;
    if ( t->rgba8.size() < std::size_t{t->width} * t->height * 4u || t->width == 0u || t->height == 0u) return {};
    std::array<double, 3> sum{};
    const std::size_t pixels = std::size_t{t->width} * t->height;
    for (std::size_t k = 0u; k < pixels; ++k) {
        const auto *p = reinterpret_cast<const std::uint8_t *>(t->rgba8.data()) + 4u * k;
        for (std::size_t c = 0u; c < 3u; ++c) sum[c] += static_cast<double>(p[c]) * p[3];
    }
    std::array<float, 3> glow{};
    for (std::size_t c = 0u; c < 3u; ++c) glow[c] = static_cast<float>(sum[c] / (255.0 * 255.0 * static_cast<double>(pixels)));
    if (s.texture_glows.size() > 512u) s.texture_glows.clear();
    s.texture_glows[key] = {t->checksum, glow};
    return glow;
}

constexpr float kLightTogether = 160.0f;   // what glows so near to a light is part of it
constexpr float kLargest = 2.5e6f;         // no fire, but a sheet of haze across the place (a pool of lava has up to 2.1e6)

bool light_diag_now(const Dx12GeState &s);
// Piece by piece (triangles that share corners: one flame, one halo), then what is
// together: a flame of ten pieces in its halo is one light.
void find_scene_lights(Dx12GeState &s, std::vector<SceneLight> &lights) {
    struct Triangle { std::array<std::array<float, 3>, 3> p; std::array<float, 3> tint, at; float area; std::uint32_t piece; };
    std::vector<Triangle> triangles;
    std::vector<std::uint32_t> above;   // union-find over the triangles of a draw
    std::vector<SceneLight> pieces;
    const auto top = [&](std::uint32_t k) { while (above[k] != k) k = above[k] = above[above[k]]; return k; };
    std::size_t budget = 6000u;
    for (const Dx12Batch &b : scene_batches(s)) {
        if ((b.draw.framebuffer_address & 0x001FFFF0u) != s.display_framebuffer) continue;
        if (!glows_in_the_scene(b)) continue;
        const std::array<float, 3> glow = texture_glow(s, b.draw);
        const std::uint32_t count = b.indexed ? b.index_count : b.vertex_count;
        if (count < 3u || glow[0] + glow[1] + glow[2] <= 0.0f || count > budget || (b.indexed && std::size_t{b.first_index} + count > s.indices.size())) continue;
        budget -= count;
        const bool strip = b.transform.primitive == 4u;
        const auto &m = b.transform.model_to_view;
        triangles.clear();
        above.clear();
        std::map<std::array<std::int32_t, 3>, std::uint32_t> corners;
        for (std::uint32_t k = 0u; k + 2u < count; k += strip ? 1u : 3u) {
            Triangle t{};
            bool good = true;
            for (std::uint32_t j = 0u; good && j < 3u; ++j) {
                const std::uint32_t i = b.first_vertex + (b.indexed ? s.indices[b.first_index + k + j] : k + j);
                Dx12UploadVertex v;
                if (b.skin) good = skin_corner(s, i, v);
                else if (i < s.vertices.size()) v = s.vertices[i];
                else good = false;
                for (std::size_t c = 0u; c < 3u; ++c) {
                    t.p[j][c] = m[c] * v.x + m[4u + c] * v.y + m[8u + c] * v.z + m[12u + c];
                    t.at[c] += t.p[j][c] / 3.0f;
                    t.tint[c] += static_cast<float>((v.rgba >> (8u * c)) & 0xFFu) / 255.0f * static_cast<float>(v.rgba >> 24u) / 255.0f / 3.0f;
                }
            }
            if (!good) break;
            const auto &p = t.p;
            const float ax = p[1][0] - p[0][0], ay = p[1][1] - p[0][1], az = p[1][2] - p[0][2], bx = p[2][0] - p[0][0], by = p[2][1] - p[0][1], bz = p[2][2] - p[0][2];
            const float cx = ay * bz - az * by, cy = az * bx - ax * bz, cz = ax * by - ay * bx;
            t.area = 0.5f * std::sqrt(cx * cx + cy * cy + cz * cz);
            if (!(t.area > 0.01f) || !std::isfinite(t.area)) continue;
            const std::uint32_t me = static_cast<std::uint32_t>(triangles.size());
            above.push_back(me);
            for (const auto &corner : p) {
                const auto [found, fresh] = corners.try_emplace({static_cast<std::int32_t>(std::lround(corner[0])), static_cast<std::int32_t>(std::lround(corner[1])), static_cast<std::int32_t>(std::lround(corner[2]))}, me);
                if (!fresh) above[top(me)] = top(found->second);
            }
            triangles.push_back(t);
        }
        const std::size_t first = pieces.size();
        std::vector<std::uint32_t> piece_of(triangles.size(), ~0u);
        for (std::uint32_t k = 0u; k < triangles.size(); ++k) {
            std::uint32_t &piece = piece_of[top(k)];
            if (piece == ~0u) { piece = static_cast<std::uint32_t>(pieces.size()); pieces.emplace_back(); }
            SceneLight &l = pieces[piece];
            const Triangle &t = triangles[k];
            for (std::size_t c = 0u; c < 3u; ++c) l.at[c] += t.at[c] * t.area, l.colour[c] += t.tint[c] * glow[c] * t.area;
            l.area += t.area;
            ++l.parts;
        }
        for (std::size_t k = first; k < pieces.size(); ++k) for (float &c : pieces[k].at) c /= pieces[k].area;
    }
    // The strongest first, each taking in what is near it; the place is where most of the light is.
    const auto bright = [](const SceneLight &l) { return l.colour[0] + l.colour[1] + l.colour[2]; };
    std::sort(pieces.begin(), pieces.end(), [&](const SceneLight &a, const SceneLight &b) { return bright(a) > bright(b); });
    lights.clear();
    for (const SceneLight &p : pieces) {
        if (!(bright(p) > 1.0f)) break;
        if (p.area > kLargest) continue;
        const auto near_ = std::find_if(lights.begin(), lights.end(), [&](const SceneLight &l) { return std::hypot(l.at[0] - p.at[0], l.at[1] - p.at[1], l.at[2] - p.at[2]) < kLightTogether; });
        if (near_ == lights.end()) { if (lights.size() < 128u) lights.push_back(p); continue; }
        const float part = bright(p) / (bright(*near_) + bright(p));
        for (std::size_t c = 0u; c < 3u; ++c) near_->at[c] += (p.at[c] - near_->at[c]) * part, near_->colour[c] += p.colour[c];
        near_->area += p.area;
        near_->parts += p.parts;
    }
}

// PSPRECOMP_GE_LIGHT_DIAG=vblank[,vblank...]: what was found then.
bool light_diag_now(const Dx12GeState &s) {
    static const char *diag = std::getenv("PSPRECOMP_GE_LIGHT_DIAG");
    for (const char *t = diag; t != nullptr && *t != '\0'; t = std::strchr(t, ','), t = t != nullptr ? t + 1 : nullptr) {
        const std::uint64_t v = std::strtoull(t, nullptr, 10);
        if (s.current_vblank == v || s.current_vblank == v + 1u) return true;
    }
    return false;
}

std::array<float, 3> through(const std::array<float, 16> &m, const float (&p)[3]) noexcept {
    return {m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12], m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13], m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
}
// Back through a matrix whose three columns stand upright on each other, whatever their lengths.
std::array<float, 3> back_through(const std::array<float, 16> &m, const float (&p)[3]) noexcept {
    std::array<float, 3> out{};
    for (std::size_t c = 0u; c < 3u; ++c) {
        const float *a = m.data() + 4u * c, size = a[0] * a[0] + a[1] * a[1] + a[2] * a[2];
        out[c] = (a[0] * (p[0] - m[12]) + a[1] * (p[1] - m[13]) + a[2] * (p[2] - m[14])) / std::max(1e-12f, size);
    }
    return out;
}

// How the camera went from the last picture to this one, told by the place itself: the
// same mesh drawn in both has moved by just that. (MHFU puts its camera into each mesh's
// own matrix, and the chip's stays empty; so there is no other to ask.) What walks is
// outvoted by the ground and the walls. False: another place, or a cut.
struct ViewMotion { std::array<float, 16> was{}, is{}; };
bool view_motion(Dx12GeState &s, ViewMotion &motion, std::array<float, 16> &projection) {
    static constexpr std::array<float, 16> kNone{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    std::vector<Dx12GeState::ScenePiece> now;
    std::uint64_t most = 0u, in_all = 0u, in_all_before = 0u;
    for (const Dx12Batch &b : scene_batches(s)) {
        // (Weights in the vertices: a body, whose matrix is not where it stands.)
        if ((b.draw.framebuffer_address & 0x001FFFF0u) != s.display_framebuffer || !solid_in_the_scene(b) || (b.draw.vertex_type & 0x600u) != 0u) continue;
        const std::uint64_t weight = b.indexed ? b.index_count : b.vertex_count;
        if (weight > most) most = weight, projection = b.transform.view_to_clip;
        std::uint64_t key = b.draw.vertex_address;
        for (const std::uint64_t v : {std::uint64_t{b.draw.texture_address}, std::uint64_t{b.vertex_count}, std::uint64_t{b.index_count}}) key = key * 1099511628211ull + v;
        // (No matrix: it was placed before it came here, by the processor or in its record.)
        if (now.size() < 1024u && b.transform.model_to_view != kNone) now.push_back({key, weight, b.transform.model_to_view}), in_all += weight;
    }
    for (const auto &p : s.scene_pieces) in_all_before += p.weight;
    // By the mesh; those of one mesh in the order they were drawn.
    std::stable_sort(now.begin(), now.end(), [](const auto &a, const auto &b) { return a.key < b.key; });
    struct Vote { std::array<std::array<float, 3>, 3> to; std::uint64_t weight, own; const Dx12GeState::ScenePiece *was, *is; };
    std::vector<Vote> votes;
    std::uint64_t all = 0u;
    static constexpr float kPoints[3][3]{{0.0f, 0.0f, -300.0f}, {600.0f, 0.0f, -900.0f}, {-600.0f, 300.0f, -900.0f}};
    for (std::size_t i = 0u, j = 0u; i < now.size() && j < s.scene_pieces.size();) {
        if (now[i].key < s.scene_pieces[j].key) { ++i; continue; }
        if (now[i].key > s.scene_pieces[j].key) { ++j; continue; }
        const auto &is = now[i++], &was = s.scene_pieces[j++];
        Vote v{{}, is.weight, is.weight, &was, &is};
        bool good = true;
        for (std::size_t k = 0u; k < 3u; ++k) {
            const std::array<float, 3> p = back_through(was.map, kPoints[k]);
            v.to[k] = through(is.map, {p[0], p[1], p[2]});
            for (const float c : v.to[k]) good = good && std::isfinite(c);
        }
        if (!good) continue;
        all += is.weight;
        const auto same = std::find_if(votes.begin(), votes.end(), [&](const Vote &o) {
            for (std::size_t k = 0u; k < 3u; ++k)
                if (std::fabs(o.to[k][0] - v.to[k][0]) + std::fabs(o.to[k][1] - v.to[k][1]) + std::fabs(o.to[k][2] - v.to[k][2]) > 6.0f) return false;
            return true;
        });
        if (same == votes.end()) { if (votes.size() < 256u) votes.push_back(v); continue; }
        same->weight += v.weight;
        if (v.own > same->own) same->own = v.own, same->was = v.was, same->is = v.is;
    }
    const auto best = std::max_element(votes.begin(), votes.end(), [](const Vote &a, const Vote &b) { return a.weight < b.weight; });
    // (And enough of the place must be the same: a crate that stands in both is not the place.)
    const bool known = best != votes.end() && best->weight * 3u > all && all * 4u > std::min(in_all, in_all_before);
    if (known) motion = {best->was->map, best->is->map};
    if (light_diag_now(s))
        std::fprintf(stderr, "[ge-lights] vblank %llu: %zu pieces, %zu before, %zu motions, the camera's has %llu of %llu%s\n", static_cast<unsigned long long>(s.current_vblank), now.size(), s.scene_pieces.size(), votes.size(),
                     static_cast<unsigned long long>(known ? best->weight : 0u), static_cast<unsigned long long>(all), known ? "" : ": a cut");
    s.scene_pieces = std::move(now);
    return known;
}

// The lights of this picture: those it shows, and those beside and behind the camera that
// were seen before. They go with the place as the camera moves, so that turning away from a
// fire does not put it out; one that should be in the picture and is not has gone out.
void follow_scene_lights(Dx12GeState &s) {
    static constexpr float kSame = 160.0f, kFurthest = 3500.0f;
    s.lights.clear();
    if (!s.look.on || s.look.fires <= 0.0f) { s.kept_lights.clear(); s.scene_pieces.clear(); return; }
    ViewMotion motion;
    std::array<float, 16> projection{};
    const bool known = view_motion(s, motion, projection);
    if (s.scene_pieces.empty()) { s.kept_lights.clear(); return; }   // no scene
    const bool cut = !known;
    if (cut) s.kept_lights.clear();
    else if (motion.was != motion.is)
        for (Dx12GeState::KeptLight &k : s.kept_lights) {
            const std::array<float, 3> p = back_through(motion.was, {k.at[0], k.at[1], k.at[2]});
            k.at = through(motion.is, {p[0], p[1], p[2]});
        }
    std::vector<SceneLight> found;
    find_scene_lights(s, found);
    for (Dx12GeState::KeptLight &k : s.kept_lights) k.seen = false;
    // Which was which: the closest two first, so that neighbours do not change places.
    struct Pair { float apart; std::size_t found, kept; };
    std::vector<Pair> pairs;
    for (std::size_t i = 0u; i < found.size(); ++i)
        for (std::size_t j = 0u; j < s.kept_lights.size(); ++j) {
            const auto &k = s.kept_lights[j].at;
            if (const float apart = std::hypot(k[0] - found[i].at[0], k[1] - found[i].at[1], k[2] - found[i].at[2]); apart < kSame) pairs.push_back({apart, i, j});
        }
    std::sort(pairs.begin(), pairs.end(), [](const Pair &a, const Pair &b) { return a.apart < b.apart; });
    std::vector<std::size_t> was(found.size(), ~std::size_t{0});
    std::vector<bool> taken(s.kept_lights.size(), false);
    for (const Pair &p : pairs)
        if (was[p.found] == ~std::size_t{0} && !taken[p.kept]) was[p.found] = p.kept, taken[p.kept] = true;
    for (std::size_t i = 0u; i < found.size(); ++i) {
        const SceneLight &l = found[i];
        const float most = std::max({l.colour[0], l.colour[1], l.colour[2]});
        // Fire and lamps are warm; what is blue or white is the sky's, water's or a spell's.
        const bool warm = l.colour[0] >= l.colour[1] && l.colour[0] > 1.2f * l.colour[2];
        if (light_diag_now(s))
            std::fprintf(stderr, "[ge-lights] vblank %llu: (%.0f, %.0f, %.0f) %u parts, area %.0f, light %.0f %.0f %.0f%s\n", static_cast<unsigned long long>(s.current_vblank), static_cast<double>(l.at[0]), static_cast<double>(l.at[1]),
                         static_cast<double>(l.at[2]), l.parts, static_cast<double>(l.area), static_cast<double>(l.colour[0]), static_cast<double>(l.colour[1]), static_cast<double>(l.colour[2]), warm ? "" : ", not warm");
        if (!warm || most < 100.0f || std::hypot(l.at[0], l.at[1], l.at[2]) > kFurthest) continue;
        const float (&at)[3] = l.at;
        Dx12GeState::KeptLight *same = was[i] != ~std::size_t{0} ? &s.kept_lights[was[i]] : nullptr;
        if (same == nullptr) {
            if (s.kept_lights.size() >= 64u) continue;
            same = &s.kept_lights.emplace_back();
            same->own = static_cast<float>(s.lights_known++ % 97u);
            for (std::size_t c = 0u; c < 3u; ++c) same->at[c] = at[c], same->colour[c] = l.colour[c];
            same->there = cut ? 1.0f : 0.0f;
        }
        same->seen = true;
        same->there = std::min(1.0f, same->there + 0.1f);
        // (A flame jumps about its place; a ball of fire flies.)
        const float gone = std::hypot(at[0] - same->at[0], at[1] - same->at[1], at[2] - same->at[2]), follow = std::clamp(gone / 80.0f, 0.2f, 1.0f);
        same->still = gone < 40.0f ? std::min(same->still + 1u, 1000u) : 0u;
        for (std::size_t c = 0u; c < 3u; ++c) same->at[c] += (at[c] - same->at[c]) * follow, same->colour[c] += (l.colour[c] - same->colour[c]) * 0.2f;
    }
    for (Dx12GeState::KeptLight &k : s.kept_lights) {
        const std::array<float, 3> &v = k.at;
        if (k.seen) continue;
        if (std::hypot(v[0], v[1], v[2]) > 1.3f * kFurthest) k.there = 0.0f;
        const float w = projection[3] * v[0] + projection[7] * v[1] + projection[11] * v[2] + projection[15];
        const float x = projection[0] * v[0] + projection[4] * v[1] + projection[8] * v[2] + projection[12], y = projection[1] * v[0] + projection[5] * v[1] + projection[9] * v[2] + projection[13];
        if (w > 0.0f && std::fabs(x) < 0.9f * w && std::fabs(y) < 0.9f * w) k.there -= 0.07f;
        else if (k.still < 45u) k.there -= 0.07f;   // no lamp: a burst, a spark
    }
    std::erase_if(s.kept_lights, [](const Dx12GeState::KeptLight &k) { return k.there <= 0.0f; });
    // The eight that count most have a place each. Who is to go fades out before another
    // comes in, and needs to be clearly the weaker: no light jumps, whatever comes and goes.
    const auto size_of = [](const Dx12GeState::KeptLight &k) { return std::sqrt(std::max({k.colour[0], k.colour[1], k.colour[2], 1.0f})); };
    const auto reach_of = [&](const Dx12GeState::KeptLight &k) { return std::clamp(220.0f + 4.5f * size_of(k), 250.0f, 1000.0f); };
    std::vector<std::pair<float, Dx12GeState::KeptLight *>> order;
    std::size_t places = 0u;
    for (Dx12GeState::KeptLight &k : s.kept_lights) {
        const float reach = reach_of(k), away = std::hypot(k.at[0], k.at[1], k.at[2]);
        const float before = std::clamp((reach - k.at[2]) / reach, 0.0f, 1.0f);   // 0: all of its light is behind the camera
        const float counts = away - reach > kFurthest ? 0.0f : reach / std::max(200.0f, away) * before * k.there;
        order.emplace_back(counts * (k.shown > 0.0f ? 1.25f : 1.0f), &k);
        if (k.shown > 0.0f) ++places;
    }
    std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    for (std::size_t i = 0u; i < order.size(); ++i) {
        Dx12GeState::KeptLight &k = *order[i].second;
        if (i >= 8u || order[i].first <= 0.0f) k.shown = std::max(0.0f, k.shown - 0.1f);
        else if (k.shown > 0.0f) k.shown = std::min(1.0f, k.shown + 0.1f);
        else if (places < 8u) ++places, k.shown = cut ? 1.0f : 0.1f;
    }
    const float time = static_cast<float>(s.current_vblank % 216000u) / 60.0f;
    for (const Dx12GeState::KeptLight &k : s.kept_lights) {
        if (k.shown <= 0.0f) continue;
        const std::array<float, 3> &v = k.at;
        SceneLight l;
        const float size = size_of(k), most = size * size;
        const float own = k.own;   // each wavers in its own time
        const float waver = 0.5f * std::sin(11.9f * time + own) + 0.3f * std::sin(27.1f * time + 2.0f * own) + 0.2f * std::sin(48.7f * time + 5.0f * own);
        for (std::size_t c = 0u; c < 3u; ++c) {
            l.at[c] = v[c];
            l.colour[c] = std::pow(k.colour[c] / most, 1.3f) * s.look.fires * std::min(1.0f, 0.25f + size / 120.0f) * k.there * k.shown * (1.0f + s.look.flicker * waver);
        }
        l.at[1] += 6.0f * s.look.flicker * std::sin(19.3f * time + 3.0f * own);
        l.reach = reach_of(k);
        s.lights.push_back(l);
    }
    if (light_diag_now(s))
        for (const SceneLight &l : s.lights)
            std::fprintf(stderr, "[ge-lights] vblank %llu lights: (%.0f, %.0f, %.0f) reach %.0f, %.2f %.2f %.2f\n", static_cast<unsigned long long>(s.current_vblank), static_cast<double>(l.at[0]), static_cast<double>(l.at[1]), static_cast<double>(l.at[2]),
                         static_cast<double>(l.reach), static_cast<double>(l.colour[0]), static_cast<double>(l.colour[1]), static_cast<double>(l.colour[2]));
    s.look_counts.lights = s.lights.size();
}

void turn_lights(std::vector<SceneLight> &lights, const std::array<float, 16> &turn) noexcept {
    for (SceneLight &l : lights) {
        const std::array<float, 3> at = through(turn, l.at);
        for (std::size_t c = 0u; c < 3u; ++c) l.at[c] = at[c];
    }
}

void put_lights(const Dx12GeState &s, float (&where)[8][4], std::uint32_t (&colours)[8]) noexcept {
    for (std::size_t k = 0u; k < std::min<std::size_t>(8u, s.lights.size()); ++k) {
        const SceneLight &l = s.lights[k];
        for (std::size_t c = 0u; c < 3u; ++c) where[k][c] = l.at[c];
        where[k][3] = l.reach;
        for (std::size_t c = 0u; c < 3u; ++c) colours[k] |= static_cast<std::uint32_t>(std::clamp(l.colour[c] * 511.5f, 0.0f, 1023.0f)) << (10u * c);
    }
}
