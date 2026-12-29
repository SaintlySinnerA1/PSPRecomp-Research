// Round shadows that lie on the ground (GePictureLook::ground_shadow). The game
// draws the shadow under a large creature as a flat, level card: on a slope one
// half of it is in the ground, with a straight edge, and the other hangs over it.
// Here the same card, with its own picture, is laid on what is under it, point by
// point, from the depth. Three steps: before the first body is drawn, how far away the
// place is; after the last one, the same again; and where the game draws its first card
// (after the patches of snow and moss that it lays over the ground), the shadows. What
// the bodies changed is a body, and nobody's legs are painted. Included by ge_gpu_backend_dx12.cpp inside
// its unnamed namespace, after ge_picture_shade_dx12.inl.

constexpr const char *kGroundShadowShader = R"(
cbuffer Card : register(b0) {
    float4 along_x, along_y, along_z;  // from the eye's space to the card's middle: y up, all in the game's units
    float4 back;                       // x = w * (ndc.x * back.x + back.y), y the same with zw
    float depth_a; float depth_b;      // w = depth_a / (depth + depth_b)
    float2 full_size;
    float4 uv_along;                   // (u, v) = xy * x + zw * z + uv_middle
    float2 uv_middle; float2 half_size;
    float4 colour;                     // the card's; w: how opaque
    float3 fog_colour; float fog_end;
    float fog_slope; float full_to; float none_from;   // how far above or below the card
};
#if SAMPLES > 1
Texture2DMS<float> depth : register(t0);
#else
Texture2D<float> depth : register(t0);
#endif
Texture2D<float4> card : register(t1);
Texture2D<float2> place : register(t2);   // the farthest and the nearest of the samples, before the bodies
Texture2D<float2> bodies : register(t3);  // and after them
SamplerState smooth_ : register(s0);
float w_at(int2 at, int k) {
#if SAMPLES > 1
    const float d = depth.Load(at, k);
#else
    const float d = depth.Load(int3(at, 0));
#endif
    const float t = (d + depth_b) / depth_a;   // both may be below 0; the sky keeps the clear's depth
    return t > 1.0e-6 ? 1.0 / t : 1.0e6;
}
// What is drawn see-through before the hunter leaves some samples out: the ground behind it is
// the farthest one.
float2 PlacePS(float4 position : SV_Position) : SV_Target {
    float2 w = w_at(int2(position.xy), 0);
    [loop] for (int k = 1; k < SAMPLES; ++k) {
        const float one = w_at(int2(position.xy), k);
        w = float2(max(w.x, one), min(w.y, one));
    }
    return w;
}
float3 on_card(float2 at, float w) {
    const float2 ndc = float2(at.x / full_size.x * 2.0 - 1.0, 1.0 - at.y / full_size.y * 2.0);
    const float4 p = float4((ndc.x * back.x + back.y) * w, (ndc.y * back.z + back.w) * w, -w, 1.0);
    return float3(dot(along_x, p), dot(along_y, p), dot(along_z, p));
}
// How the place runs on from here: to the side that is less of a jump, and never out of the picture.
float3 runs(int2 at, int2 one) {
    const float w = place.Load(int3(at, 0)).x, before = place.Load(int3(at - one, 0)).x, after = place.Load(int3(at + one, 0)).x;
    const bool no_before = any(at - one < int2(0, 0)), no_after = any(at + one >= int2(full_size));
    const float3 p = on_card(at + 0.5, w);
    return no_before || (!no_after && abs(after - w) < abs(before - w)) ? on_card(at + one + 0.5, after) - p : p - on_card(at - one + 0.5, before);
}
float4 GroundPS(float4 position : SV_Position, uint sample_ : SV_SampleIndex) : SV_Target {
    const int2 at = int2(position.xy);
    const float w = w_at(at, sample_);
    // As far away as the bodies left it, and not as the place was: a body, a weapon. (On a slope a
    // pixel's samples lie anywhere between its nearest and its farthest.)
    const float2 bare = place.Load(int3(at, 0)), full = bodies.Load(int3(at, 0));
    const float same = 0.0005 * w;
    if ((w > bare.x + same || w < bare.y - same) && w < full.x + same && w > full.y - same) discard;
    const float3 p = on_card(at + 0.5, w);
    const float2 out_ = abs(p.xz) / half_size;
    // The game's own mesh has its corners cut off so.
    if (out_.x > 1.0 || out_.y > 1.0 || out_.x + out_.y > 1.62 || abs(p.y) >= none_from) discard;
    // On the ground, not down a wall.
    const float3 n = cross(runs(at, int2(1, 0)), runs(at, int2(0, 1)));
    const float upright = abs(n.y) / max(length(n), 1.0e-9);
    float4 c = card.SampleLevel(smooth_, uv_along.xy * p.x + uv_along.zw * p.z + uv_middle, 0.0) * colour;
    c.rgb = lerp(fog_colour, c.rgb, fog_slope > 0.0 ? saturate((fog_end - w) * fog_slope) : 1.0);
    c.a *= smoothstep(0.35, 0.6, upright) * (1.0 - smoothstep(full_to, none_from, abs(p.y)));
    return c;
}
)";
struct Dx12CardConstants {
    float along[3][4], back[4], depth_a, depth_b, full_size[2], uv_along[4], uv_middle[2], half_size[2], colour[4], fog_colour[3], fog_end, fog_slope, full_to, none_from, unused;
};
static_assert(sizeof(Dx12CardConstants) == 40u * 4u);

bool ensure_ground_shadow(Dx12GeState &s) noexcept {
    if (s.ground_pipelines[1]) return true;
    if (s.ground_failed) return false;
    s.ground_failed = true;   // unless all of it works
    if (s.next_rtv + 2u > kFramebufferTargetCapacity || s.next_srv + 2u > kSrvCapacity) return false;
    ComPtr<ID3DBlob> blob, errors;
    std::array<D3D12_DESCRIPTOR_RANGE, 4> ranges{};
    std::array<D3D12_ROOT_PARAMETER, 5> parameters{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[0].Constants.Num32BitValues = sizeof(Dx12CardConstants) / 4u;
    parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    for (UINT k = 0u; k < 4u; ++k) {
        ranges[k].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        ranges[k].NumDescriptors = 1u;
        ranges[k].BaseShaderRegister = k;
        parameters[k + 1u].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[k + 1u].DescriptorTable.NumDescriptorRanges = 1u;
        parameters[k + 1u].DescriptorTable.pDescriptorRanges = &ranges[k];
        parameters[k + 1u].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    }
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumStaticSamplers = 1u;
    desc.pStaticSamplers = &sampler;
    desc.NumParameters = static_cast<UINT>(parameters.size());
    desc.pParameters = parameters.data();
    HRESULT hr = D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors);
    if (SUCCEEDED(hr)) hr = s.device->CreateRootSignature(0u, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&s.ground_root_signature));
    if (FAILED(hr)) {
        runtime_log_error("dx12 ground shadow", hr_text(hr, "the root signature"));
        return false;
    }
    const std::string source = "#define SAMPLES " + std::to_string(s.sample_count) + "\n" + kGroundShadowShader;
    std::array<ComPtr<ID3D12PipelineState>, 2> made;
    for (std::size_t k = 0u; k < 2u; ++k) {   // the place's distances; the shadows, on the scene
        const char *entry = k == 0u ? "PlacePS" : "GroundPS";
        ComPtr<ID3DBlob> pixel;
        errors.Reset();
        hr = vcs::cached_d3d_compile(source.data(), source.size(), "GroundShadow", nullptr, nullptr, entry, "ps_5_1", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0u, &pixel, &errors);
        if (FAILED(hr)) {
            runtime_log_error("dx12 ground shadow", errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize()) : hr_text(hr, entry));
            return false;
        }
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = s.ground_root_signature.Get();
        pso.VS = {s.present_vertex_shader->GetBufferPointer(), s.present_vertex_shader->GetBufferSize()};
        pso.PS = {pixel->GetBufferPointer(), pixel->GetBufferSize()};
        pso.SampleMask = UINT_MAX;
        pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pso.RasterizerState.DepthClipEnable = TRUE;
        D3D12_RENDER_TARGET_BLEND_DESC &blend = pso.BlendState.RenderTarget[0];
        blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        if (k == 1u) {   // as the game blends it; the scene's alpha is the PSP's stencil
            blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE;
            blend.BlendEnable = TRUE;
            blend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            blend.SrcBlendAlpha = D3D12_BLEND_ZERO;
            blend.DestBlendAlpha = D3D12_BLEND_ONE;
        }
        pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pso.NumRenderTargets = 1u;
        pso.RTVFormats[0] = k == 0u ? DXGI_FORMAT_R32G32_FLOAT : kColorFormat;
        pso.SampleDesc.Count = k == 0u ? 1u : s.sample_count;
        pso.SampleDesc.Quality = k == 0u ? 0u : s.sample_quality;
        hr = s.device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&made[k]));
        if (FAILED(hr)) {
            runtime_log_error("dx12 ground shadow", hr_text(hr, entry));
            return false;
        }
    }
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC image{};
    image.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    image.Width = s.target_width;
    image.Height = s.target_height;
    image.DepthOrArraySize = image.MipLevels = 1u;
    image.Format = DXGI_FORMAT_R32G32_FLOAT;
    image.SampleDesc.Count = 1u;
    image.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    std::array<Dx12GeState::GlowTexture, 2> places;
    for (auto &p : places) {
        p.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        hr = s.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &image, p.state, nullptr, IID_PPV_ARGS(&p.image));
        if (FAILED(hr)) {
            runtime_log_error("dx12 ground shadow", hr_text(hr, "CreateCommittedResource"));
            return false;
        }
    }
    for (auto &p : places) {
        p.rtv = s.next_rtv++;
        p.srv = s.next_srv++;
        s.device->CreateRenderTargetView(p.image.Get(), nullptr, rtv_cpu(s, p.rtv));
        s.device->CreateShaderResourceView(p.image.Get(), nullptr, srv_cpu(s, p.srv));
    }
    s.ground_places = places;
    s.ground_pipelines = made;
    s.ground_failed = false;
    return true;
}

// The card of such a draw: a flat mesh of as many corners as the look says, its picture
// laid evenly over it, blended with what is there. False: something else, the game's own draw stays.
struct GroundCard { std::size_t batch = 0u; Dx12CardConstants numbers{}; std::uint32_t picture = 0u; D3D12_RECT where{}; };
bool ground_card(Dx12GeState &s, const Dx12Batch &b, GroundCard &card) noexcept {
    const GeGpuDrawDescriptor &d = b.draw;
    const std::uint32_t corners = b.indexed ? b.index_count : b.vertex_count;
    if (!b.skin || corners != s.look.ground_shadow || d.through || !d.texture_enabled || !d.texture_use_alpha || (d.texture_function & 7u) != 0u || d.texture_double_color || b.framebuffer_feedback ||
        !d.depth_test_enabled || d.depth_write_enabled || !d.blend_enabled || d.blend_equation != 0u || d.blend_source_factor != 2u || d.blend_dest_factor != 3u) return false;
    if ((std::size_t{b.first_vertex} + b.vertex_count) * 2u > s.skin_refs.size()) return false;
    const auto word = [&](std::size_t at) noexcept { std::uint32_t v = 0u; if (at + 4u <= s.skin_data.size()) std::memcpy(&v, s.skin_data.data() + at, 4u); return v; };
    const auto half = [&](std::size_t at) noexcept { std::uint16_t v = 0u; if (at + 2u <= s.skin_data.size()) std::memcpy(&v, s.skin_data.data() + at, 2u); return v; };
    // Its record (build_gpu_skin_record): no light, no weights, one colour, places and picture in halves of a word.
    const std::uint32_t record = s.skin_refs[2u * b.first_vertex], flags = word(record), offsets = word(record + 4u), colour = word(record + 12u);
    if ((flags & 3u) != 0u || ((flags >> 16u) & 3u) != 2u || ((flags >> 18u) & 7u) != 0u || ((flags >> 23u) & 3u) != 2u) return false;
    Dx12CardConstants &c = card.numbers;
    const auto &m = b.transform.model_to_view;
    float size[3];
    for (std::size_t k = 0u; k < 3u; ++k) {
        size[k] = std::hypot(m[4u * k], m[4u * k + 1u], m[4u * k + 2u]);
        if (!(size[k] > 1e-3f)) return false;
        for (std::size_t r = 0u; r < 3u; ++r) c.along[k][r] = m[4u * k + r] / size[k];
        c.along[k][3] = -(c.along[k][0] * m[12] + c.along[k][1] * m[13] + c.along[k][2] * m[14]);
    }
    struct Corner { float x, z, u, v; };
    const auto corner = [&](std::uint32_t i, Corner &out) noexcept {
        const std::size_t at = s.skin_refs[2u * (b.first_vertex + i) + 1u], place = at + (offsets >> 24u), picture = at + (offsets & 0xFFu);
        out = {static_cast<float>(static_cast<std::int16_t>(half(place))) / 32768.0f * size[0], static_cast<float>(static_cast<std::int16_t>(half(place + 4u))) / 32768.0f * size[2],
               static_cast<float>(half(picture)) / 32768.0f * b.transform.uv_scale_u + b.transform.uv_offset_u, static_cast<float>(half(picture + 2u)) / 32768.0f * b.transform.uv_scale_v + b.transform.uv_offset_v};
        return half(place + 2u) == 0u;
    };
    // How the picture lies: from its outermost corners along x and along z.
    Corner left{}, right{}, front{}, rear{};
    for (std::uint32_t i = 0u; i < b.vertex_count; ++i) {
        Corner k;
        if (!corner(i, k)) return false;
        if (i == 0u) left = right = front = rear = k;
        if (k.x < left.x) left = k;
        if (k.x > right.x) right = k;
        if (k.z < front.z) front = k;
        if (k.z > rear.z) rear = k;
    }
    const float a[2]{right.x - left.x, right.z - left.z}, f[2]{rear.x - front.x, rear.z - front.z}, area = a[0] * f[1] - a[1] * f[0];
    if (std::fabs(area) < 1.0f || std::fabs(left.x + right.x) > 0.02f * a[0] || std::fabs(front.z + rear.z) > 0.02f * f[1]) return false;
    const float du[2]{right.u - left.u, rear.u - front.u}, dv[2]{right.v - left.v, rear.v - front.v};
    c.uv_along[0] = (du[0] * f[1] - du[1] * a[1]) / area, c.uv_along[1] = (dv[0] * f[1] - dv[1] * a[1]) / area;
    c.uv_along[2] = (du[1] * a[0] - du[0] * f[0]) / area, c.uv_along[3] = (dv[1] * a[0] - dv[0] * f[0]) / area;
    c.uv_middle[0] = left.u - c.uv_along[0] * left.x - c.uv_along[2] * left.z, c.uv_middle[1] = left.v - c.uv_along[1] * left.x - c.uv_along[3] * left.z;
    for (std::uint32_t i = 0u; i < b.vertex_count; ++i) {
        Corner k;
        corner(i, k);
        if (std::fabs(c.uv_along[0] * k.x + c.uv_along[2] * k.z + c.uv_middle[0] - k.u) + std::fabs(c.uv_along[1] * k.x + c.uv_along[3] * k.z + c.uv_middle[1] - k.v) > 1e-3f) return false;
    }
    c.half_size[0] = a[0] * 0.5f, c.half_size[1] = f[1] * 0.5f;
    const float reach = std::max(c.half_size[0], c.half_size[1]);
    c.full_to = reach * 0.55f, c.none_from = reach * 0.9f;   // a slope of 30 degrees and more
    for (std::size_t k = 0u; k < 4u; ++k) c.colour[k] = static_cast<float>((colour >> (8u * k)) & 0xFFu) / 255.0f;
    for (std::size_t k = 0u; k < 3u; ++k) c.fog_colour[k] = static_cast<float>((d.fog_color >> (8u * k)) & 0xFFu) / 255.0f;
    const Dx12Texture *picture = find_cached_texture(s, texture_key(d));
    if (picture == nullptr || !picture->image) return false;
    card.picture = picture->srv_index;
    return true;
}

// When to do what, by the number of a draw (from 1); 0: no shadows to lay. A place that is
// drawn after its people keeps the game's cards.
struct GroundTimes { std::size_t first_body = 0u, last_solid = 0u; int step = 0; };
GroundTimes find_ground_cards(Dx12GeState &s, std::vector<GroundCard> &cards) noexcept {
    cards.clear();
    const auto scene = scene_batches(s);
    GroundTimes at;
    std::size_t before = 0u, after = 0u;
    for (std::size_t i = 0u; i < scene.size(); ++i) {
        const Dx12Batch &b = scene[i];
        if ((b.draw.framebuffer_address & 0x001FFFF0u) != s.display_framebuffer) continue;
        if (solid_in_the_scene(b)) {
            if ((b.draw.vertex_type & 0x600u) != 0u) at.first_body = at.first_body == 0u ? i + 1u : at.first_body;   // weights: a body
            else (at.first_body == 0u ? before : after) += b.indexed ? b.index_count : b.vertex_count;
            if (cards.empty()) at.last_solid = i + 1u;
        } else if (GroundCard card; cards.size() < 16u && ground_card(s, b, card)) {
            card.batch = i + 1u;
            cards.push_back(card);
        }
    }
    if (at.first_body == 0u || before == 0u || after * 8u > before || (!cards.empty() && cards.front().batch < at.first_body)) cards.clear();
    return cards.empty() ? GroundTimes{} : at;
}

// By `scene`, one of the scene's draws: all the numbers for the cards, and where they can be seen.
bool aim_ground_cards(Dx12GeState &s, Dx12FramebufferTarget &target, const Dx12Batch &scene, std::vector<GroundCard> &cards) noexcept {
    s.ground_seen = {};
    Dx12TransformConstants t;
    if (!s.ground_pipelines[1] || target.depth_srv_index == 0u || !seen_down_z(target, scene, t)) return false;
    const float width = static_cast<float>(s.target_width), height = static_cast<float>(s.target_height);
    D3D12_RECT every{LONG_MAX, LONG_MAX, 0, 0};
    for (GroundCard &card : cards) {
        Dx12CardConstants &c = card.numbers;
        c.back[0] = 1.0f / t.row0[0], c.back[1] = t.row0[2] / t.row0[0], c.back[2] = 1.0f / t.row1[1], c.back[3] = t.row1[2] / t.row1[1];
        c.depth_a = t.row2[3], c.depth_b = t.row2[2];
        c.full_size[0] = width, c.full_size[1] = height;
        const Dx12Batch &b = s.batches[card.batch - 1u];
        c.fog_end = b.transform.fog_end, c.fog_slope = b.draw.fog_enabled ? b.transform.fog_slope : 0.0f;
        // The part of the picture that its box can be seen in.
        float low[2]{1e9f, 1e9f}, high[2]{-1e9f, -1e9f};
        unsigned behind = 0u;
        for (unsigned k = 0u; k < 8u; ++k) {
            const float x = k & 1u ? c.half_size[0] : -c.half_size[0], y = k & 2u ? c.none_from : -c.none_from, z = k & 4u ? c.half_size[1] : -c.half_size[1];
            float p[3];
            for (std::size_t r = 0u; r < 3u; ++r) p[r] = b.transform.model_to_view[12u + r] + c.along[0][r] * x + c.along[1][r] * y + c.along[2][r] * z;
            const float w = -p[2];
            if (w < 1.0f) { ++behind; continue; }
            const float at[2]{((p[0] / w - c.back[1]) / c.back[0] * 0.5f + 0.5f) * width, (0.5f - (p[1] / w - c.back[3]) / c.back[2] * 0.5f) * height};
            for (std::size_t r = 0u; r < 2u; ++r) low[r] = std::min(low[r], at[r]), high[r] = std::max(high[r], at[r]);
        }
        card.where = {};
        if (behind == 8u) continue;
        if (behind != 0u) low[0] = low[1] = 0.0f, high[0] = width, high[1] = height;
        card.where = {static_cast<LONG>(std::clamp(low[0], 0.0f, width)), static_cast<LONG>(std::clamp(low[1], 0.0f, height)),
                      static_cast<LONG>(std::ceil(std::clamp(high[0], 0.0f, width))), static_cast<LONG>(std::ceil(std::clamp(high[1], 0.0f, height)))};
        if (card.where.right <= card.where.left || card.where.bottom <= card.where.top) { card.where = {}; continue; }
        every = {std::min(every.left, card.where.left), std::min(every.top, card.where.top), std::max(every.right, card.where.right), std::max(every.bottom, card.where.bottom)};
    }
    if (every.right <= every.left) return true;   // none in sight
    // One point more around it, for how the place runs.
    every = {std::max<LONG>(0, every.left - 1), std::max<LONG>(0, every.top - 1), std::min<LONG>(static_cast<LONG>(s.target_width), every.right + 1), std::min<LONG>(static_cast<LONG>(s.target_height), every.bottom + 1)};
    s.ground_seen = every;
    return true;
}

// How far away everything is now, where a card can be seen: `which` 0 before the bodies, 1 after them.
void record_ground_distances(Dx12GeState &s, Dx12FramebufferTarget &target, const std::vector<GroundCard> &cards, std::size_t which) noexcept {
    if (s.ground_seen.right <= s.ground_seen.left) return;
    auto &to = s.ground_places[which];
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_cpu(s, target.rtv_index), dsv = dsv_cpu(s, target.dsv_index), place = rtv_cpu(s, to.rtv);
    transition(s.list.Get(), target.depth.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    transition(s.list.Get(), to.image.Get(), to.state, D3D12_RESOURCE_STATE_RENDER_TARGET);
    s.list->SetGraphicsRootSignature(s.ground_root_signature.Get());
    s.list->SetPipelineState(s.ground_pipelines[0].Get());
    s.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    s.list->OMSetRenderTargets(1u, &place, FALSE, nullptr);
    s.list->RSSetScissorRects(1u, &s.ground_seen);
    s.list->SetGraphicsRoot32BitConstants(0u, sizeof(Dx12CardConstants) / 4u, &cards.front().numbers, 0u);
    s.list->SetGraphicsRootDescriptorTable(1u, srv_gpu(s, target.depth_srv_index));
    for (UINT k = 2u; k < 5u; ++k) s.list->SetGraphicsRootDescriptorTable(k, srv_gpu(s, cards.front().picture));   // (never the one being drawn to)
    s.list->DrawInstanced(3u, 1u, 0u, 0u);
    transition(s.list.Get(), to.image.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    to.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    transition(s.list.Get(), target.depth.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    s.list->OMSetRenderTargets(1u, &rtv, FALSE, &dsv);
}

// Where the game's first card would be drawn. How many were laid.
std::size_t record_ground_shadows(Dx12GeState &s, Dx12FramebufferTarget &target, const std::vector<GroundCard> &cards) noexcept {
    std::size_t laid = 0u;
    if (s.ground_seen.right <= s.ground_seen.left) return laid;
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_cpu(s, target.rtv_index), dsv = dsv_cpu(s, target.dsv_index);
    transition(s.list.Get(), target.depth.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    s.list->SetGraphicsRootSignature(s.ground_root_signature.Get());
    s.list->SetPipelineState(s.ground_pipelines[1].Get());
    s.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    s.list->OMSetRenderTargets(1u, &rtv, FALSE, nullptr);
    s.list->SetGraphicsRootDescriptorTable(1u, srv_gpu(s, target.depth_srv_index));
    for (UINT k = 0u; k < 2u; ++k) s.list->SetGraphicsRootDescriptorTable(3u + k, srv_gpu(s, s.ground_places[k].srv));
    for (const GroundCard &card : cards) {
        if (card.where.right == 0) continue;
        s.list->RSSetScissorRects(1u, &card.where);
        s.list->SetGraphicsRoot32BitConstants(0u, sizeof(card.numbers) / 4u, &card.numbers, 0u);
        s.list->SetGraphicsRootDescriptorTable(2u, srv_gpu(s, card.picture));
        s.list->DrawInstanced(3u, 1u, 0u, 0u);
        ++laid;
    }
    transition(s.list.Get(), target.depth.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    s.list->OMSetRenderTargets(1u, &rtv, FALSE, &dsv);
    return laid;
}
