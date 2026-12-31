// Soft shadows where things touch (GePictureLook::shade): what stands close
// around a point, from the scene's own depth, takes some of its light. Once a
// picture, after the last solid thing of the scene and before its smoke, fire,
// water and signs, which are not darkened. Included by ge_gpu_backend_dx12.cpp
// inside its unnamed namespace. A game that sets no look gets none of this, and
// its depth stays a plain depth buffer.
//
// Four small steps: the distances, at about 400 to 540 lines; how open each
// point is (horizons to both sides of two lines through it, after Jimenez and
// others, "Practical Realtime Strategies for Accurate Indirect Occlusion", 2016);
// smooth, not across edges; over the picture, the samples that lie on one surface
// together, the others after them. The third also lights each point from the fires
// and lamps near it (GePictureLook::fires, ge_picture_lights_dx12.inl), so that
// the last one can darken and lighten at once.

constexpr const char *kPictureShadeShader = R"(
cbuffer Shade : register(b0) {
    float2 small_size; float2 full_size;
    float4 back;                       // x = w * (ndc.x * back.x + back.y), y the same with zw
    float depth_a; float depth_b;      // w = depth_a / (depth + depth_b)
    float reach; float strength;
    float fog_end; float fog_slope; float warm; int every;
    // Where, and how far it reaches (0: none); then the colours, ten bits each, 1023 for twice
    // as bright. Each by its name: root constants must not be an array read by a counter.
    float4 light0, light1, light2, light3, light4, light5, light6, light7;
    uint4 colours0123, colours4567;
};
#if SAMPLES > 1
Texture2DMS<float> depth : register(t0);
#else
Texture2D<float> depth : register(t0);
#endif
Texture2D<float> distances : register(t1);
Texture2D<float4> open : register(t2);   // x: how open; or, smooth, that in w and the light in xyz
Texture2D<float> facing : register(t3);  // how much a point is turned to the sun: 0 at a cosine of -0.05, 1 from 0.55 on
Texture2D<float> far_sun : register(t4);
Texture2D<float> near_sun : register(t5);
SamplerComparisonState seen_from : register(s0);
cbuffer Sun : register(b1) {             // ge_picture_sun_dx12.inl
    float4 far_map[3], near_map[3];
    float4 to_sun;                       // w: 0 for none
    float4 sun_light, sun_dark;
    float4 sky_x, sky_y, sky_z;          // GePictureLook::sky_wall; all 0 for none
};
static const float kFar = 1.0e6;
static const float kPi = 3.14159265;
static const float kSteps[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
float away(float d) {   // the sky keeps the clear's depth
    const float t = (d + depth_b) / depth_a;
    return t > 1.0 / kFar ? 1.0 / t : kFar;
}
float depth_at(int2 at, int k) {
#if SAMPLES > 1
    return depth.Load(at, k);
#else
    return depth.Load(int3(at, 0));
#endif
}
// The farthest of the samples: what is drawn see-through before the hunter leaves some out,
// and is not there.
float DistancePS(float4 position : SV_Position) : SV_Target {
    const int2 at = min(int2(position.xy) * every + every / 2, int2(full_size) - 1);
    float w = away(depth_at(at, 0));
    [loop] for (int k = 1; k < SAMPLES; ++k) {
        w = max(w, away(depth_at(at, k)));
    }
    return w;
}
bool inside(int2 at) { return all(at >= int2(0, 0)) && all(at < int2(small_size)); }
float near(int2 at) { return distances.Load(int3(clamp(at, int2(0, 0), int2(small_size) - 1), 0)); }
float3 place(float2 at, float w) {
    const float2 ndc = float2(at.x / small_size.x * 2.0 - 1.0, 1.0 - at.y / small_size.y * 2.0);
    return float3((ndc.x * back.x + back.y) * w, (ndc.y * back.z + back.w) * w, -w);
}
// How the surface at `at` runs along `one` (a step of one point): from the side where it goes
// on straight (1/w is even on a plane). If it does on neither, it is a thing one or two points
// thin (a twig, a chain, a shell on the sand): that lies as the ground round it, or it would
// count as a little wall, all dark.
float3 along(int2 at, float2 middle, int2 one, float w) {
    const float t = 1.0 / w;
    const float2 before = float2(near(at - one), near(at - 2 * one)), after = float2(near(at + one), near(at + 2 * one));
    // Never the side outside the picture: near() repeats its border there, a wall facing the eye.
    const bool to_before = inside(at - 2 * one), to_after = inside(at + 2 * one);
    const float off_before = to_before ? abs(2.0 / before.x - 1.0 / before.y - t) * w : 1.0e3, off_after = to_after ? abs(2.0 / after.x - 1.0 / after.y - t) * w : 1.0e3;
    if (min(off_before, off_after) > 0.004 && to_before && to_after) return place(middle + 2 * one, after.y) - place(middle - 2 * one, before.y);
    const float3 p = place(middle, w);
    return off_after < off_before ? place(middle + one, after.x) - p : p - place(middle - one, before.x);
}
float OpenPS(float4 position : SV_Position) : SV_Target {
    const int2 at = int2(position.xy);
    const float w = near(at);
    if (w >= kFar * 0.5 || strength <= 0.0) return 1.0;
    const float3 p = place(position.xy, w);
    const float3 across = along(at, position.xy, int2(1, 0), w), down = along(at, position.xy, int2(0, 1), w);
    float3 n = normalize(cross(down, across));
    const float3 v = normalize(-p);
    if (dot(n, v) < 0.0) n = -n;
    const float pixels = reach * small_size.y * 0.5 / (abs(back.z) * w);
    const float wide = min(pixels, small_size.y * 0.25);
    if (wide < 1.0) return 1.0;
    const float within = reach * wide / pixels;   // near the camera less far, not coarser
    const int spot = (at.y & 3) * 4 + (at.x & 3);
    const float turn = (kSteps[spot] + 0.5) / 16.0, shift = (kSteps[(spot * 7 + 5) & 15] + 0.5) / 16.0;
    float seen = 0.0;
    [unroll] for (int slice = 0; slice < 2; ++slice) {
        const float angle = kPi * (slice + turn) / 2.0;
        const float2 dir = float2(cos(angle), sin(angle));
        const float3 line_ = float3(dir.x, -dir.y, 0.0);
        const float3 side = line_ - dot(line_, v) * v;
        const float3 axis = normalize(cross(side, v));
        const float3 flat_n = n - axis * dot(n, axis);
        const float size = max(1e-4, length(flat_n));
        const float lean_cos = saturate(dot(flat_n, v) / size);
        const float lean = (dot(side, flat_n) < 0.0 ? -1.0 : 1.0) * acos(lean_cos);
        const float low0 = cos(lean + kPi * 0.5), low1 = cos(lean - kPi * 0.5);
        float high0 = low0, high1 = low1;
        [unroll] for (int k = 0; k < 6; ++k) {
            const float t = (k + shift) / 6.0;
            const float2 off = round(dir * (2.0 + t * sqrt(t) * wide));
            const float3 a = place(position.xy + off, near(at + int2(off))) - p, b = place(position.xy - off, near(at - int2(off))) - p;
            const float la = max(1e-3, length(a)), lb = max(1e-3, length(b));
            // Whole up to four tenths of the reach, then less and less: no edge to the shadow.
            // Outside the picture there is nothing.
            const float up0 = inside(at + int2(off)) ? lerp(low0, dot(a, v) / la, saturate((1.0 - la / within) / 0.6)) : low0;
            const float up1 = inside(at - int2(off)) ? lerp(low1, dot(b, v) / lb, saturate((1.0 - lb / within) / 0.6)) : low1;
            // Up by half: one point alone, a shell on the sand, is no wall. And past a leg or a
            // post there is light again.
            high0 = lerp(high0, up0, up0 > high0 ? 0.5 : 0.06);
            high1 = lerp(high1, up1, up1 > high1 ? 0.5 : 0.06);
        }
        const float h0 = -acos(clamp(high1, -1.0, 1.0)), h1 = acos(clamp(high0, -1.0, 1.0));
        seen += size * ((lean_cos + 2.0 * h0 * sin(lean) - cos(2.0 * h0 - lean)) + (lean_cos + 2.0 * h1 * sin(lean) - cos(2.0 * h1 - lean))) * 0.25;
    }
    return lerp(1.0, saturate(seen * 0.5), saturate(wide - 1.0));
}
// The light of the fires and lamps at a point. A little of it goes round to what is turned
// away: their light comes back from the ground and walls as well.
float3 from_one(float4 light, uint c, float3 p, float3 n) {
    const float3 to = light.xyz - p;
    const float far = length(to), near_ = saturate(1.0 - far * far / max(1.0, light.w * light.w));
    return float3(c & 1023, (c >> 10) & 1023, (c >> 20) & 1023) / 511.5 * near_ * near_ * saturate((dot(n, to) / max(far, 1.0) + 0.45) / 1.45);
}
float3 lit(float3 p, float3 n) {
    float3 sum = from_one(light0, colours0123.x, p, n);
    [branch] if (light1.w > 0.0) sum += from_one(light1, colours0123.y, p, n) + from_one(light2, colours0123.z, p, n) + from_one(light3, colours0123.w, p, n);
    [branch] if (light4.w > 0.0) sum += from_one(light4, colours4567.x, p, n) + from_one(light5, colours4567.y, p, n) + from_one(light6, colours4567.z, p, n) + from_one(light7, colours4567.w, p, n);
    return sum / (1.0 + 0.4 * max(sum.r, max(sum.g, sum.b)));   // several together do not burn it white
}
// The 4 by 4 of the pattern above, along the surface only (1/w is even on a plane).
struct Smooth { float4 lit : SV_Target0; float facing : SV_Target1; };
Smooth of(float4 lit, float facing_) { Smooth s; s.lit = lit; s.facing = facing_; return s; }
Smooth SmoothPS(float4 position : SV_Position) {
    const int2 at = int2(position.xy);
    const float w = near(at), t = 1.0 / w;
    if (w >= kFar * 0.5) return of(float4(0.0, 0.0, 0.0, 1.0), 1.0);
    const float tl = 1.0 / near(at + int2(-1, 0)), tr = 1.0 / near(at + int2(1, 0)), tu = 1.0 / near(at + int2(0, -1)), td = 1.0 / near(at + int2(0, 1));
    const bool right = !inside(at + int2(-1, 0)) || (inside(at + int2(1, 0)) && abs(tr - t) < abs(tl - t));
    const bool down = !inside(at + int2(0, -1)) || (inside(at + int2(0, 1)) && abs(td - t) < abs(tu - t));
    const float2 slope = float2(right ? tr - t : t - tl, down ? td - t : t - tu);
    float sum = 0.0, all = 0.0;
    [unroll] for (int y = -2; y < 2; ++y)
        [unroll] for (int x = -2; x < 2; ++x) {
            const int2 q = clamp(at + int2(x, y), int2(0, 0), int2(small_size) - 1);
            const float off = abs(1.0 / near(q) - (t + dot(slope, float2(x, y)))) * w;
            const float part = saturate(1.0 - off / 0.03) + 1e-4;
            sum += open.Load(int3(q, 0)).x * part;
            all += part;
        }
    if (light0.w <= 0.0 && to_sun.w <= 0.0) return of(float4(0.0, 0.0, 0.0, sum / all), 1.0);
    const float3 p = place(position.xy, w);
    float3 n = normalize(cross(along(at, position.xy, int2(0, 1), w), along(at, position.xy, int2(1, 0), w)));
    if (dot(n, p) > 0.0) n = -n;
    return of(float4(light0.w > 0.0 ? lit(p, n) : 0.0, sum / all), saturate((dot(n, to_sun.xyz) + 0.05) / 0.6));
}
// How much of the sun comes to a point: what stands between, softly over the points round it.
float through_map(Texture2D<float> map, float3 at, float size) {
    float sum = 0.0;
    [unroll] for (int k = 0; k < 4; ++k) sum += map.SampleCmpLevelZero(seen_from, at.xy + float2(k & 1 ? 0.75 : -0.75, k & 2 ? 0.75 : -0.75) / size, at.z);
    const float2 edge = saturate((0.5 - abs(at.xy - 0.5)) * 16.0);
    return lerp(1.0, sum * 0.25, edge.x * edge.y * (at.z < 1.0 ? 1.0 : 0.0));
}
float3 sun_at(float2 position, float w, float facing_) {
    const float2 ndc = float2(position.x / full_size.x * 2.0 - 1.0, 1.0 - position.y / full_size.y * 2.0);
    const float4 p = float4((ndc.x * back.x + back.y) * w, (ndc.y * back.z + back.w) * w, -w, 1.0);
    const float3 a = float3(dot(far_map[0], p), dot(far_map[1], p), dot(far_map[2], p)), b = float3(dot(near_map[0], p), dot(near_map[1], p), dot(near_map[2], p));
    // What faces away from the sun gets less of the shade: the game's own colours have some there.
    // All of it only what is well turned to the sun: a roof in the shade of its own ridge has faces
    // a little to both sides of the edge, and those turned to it stood out as dark triangles.
    const float turned = smoothstep(0.0, 0.42, facing_), deep = lerp(0.6, 1.0, smoothstep(0.33, 1.0, facing_));
    // And nothing far off: the mountains, waterfalls and the painted sky have their light in them.
    const float shut_out = (1.0 - turned * min(through_map(far_sun, a, 4096.0), through_map(near_sun, b, 4096.0))) * deep;
    return lerp(lerp(sun_light.rgb, sun_dark.rgb, shut_out), 1.0, saturate(w / 1500.0 - 2.0));
}
// 0 at a wall the sky is painted on and beyond it. Where two of its panels met, the corner
// was shaded as one of a room: a grey line down the clouds.
float before_the_sky(float2 position, float w) {
    const float2 ndc = float2(position.x / full_size.x * 2.0 - 1.0, 1.0 - position.y / full_size.y * 2.0);
    const float4 p = float4((ndc.x * back.x + back.y) * w, (ndc.y * back.z + back.w) * w, -w, 1.0);
    return saturate((1.0 + dot(sky_y, p) - length(float2(dot(sky_x, p), dot(sky_z, p)))) * 200.0);
}
// Half of what the picture is multiplied by: the blend doubles it, for up to twice as bright.
float4 shade_at(float4 position, float w) {
    if (w >= kFar * 0.5) return 0.5;
    // The four around it that are as far away.
    const float2 from = (floor(position.xy) - every / 2) / every;
    const int2 at = int2(floor(from));
    const float2 f = from - at;
    float4 sum = 0.0;
    float all = 0.0, turned = 0.0;
    [unroll] for (int j = 0; j < 4; ++j) {
        const int2 o = int2(j & 1, j >> 1), q = clamp(at + o, int2(0, 0), int2(small_size) - 1);
        const float part = (o.x ? f.x : 1.0 - f.x) * (o.y ? f.y : 1.0 - f.y) + 1e-3;
        const float weight = part / (0.004 + abs(w / near(q) - 1.0));
        sum += open.Load(int3(q, 0)) * weight;
        turned += facing.Load(int3(q, 0)) * weight;
        all += weight;
    }
    const float clear_air = (fog_slope > 0.0 ? saturate((fog_end - w) * fog_slope) : 1.0) * before_the_sky(position.xy, w);
    // Flat ground seen at a low angle comes out a little under 1: not shade. Nor, far off, is a
    // corner as good as flat: the panels of a painted sky met in one, a thin line across the clouds.
    // Only the faintest of it goes; what is deeper stays as it was.
    const float hidden = 1.0 - saturate(sum.w / all * 1.04);
    const float kept = 1.0 - hidden * lerp(1.0, smoothstep(0.0, 0.08, hidden), saturate(w / 3000.0 - 1.0));
    const float shut = (1.0 - pow(max(1e-4, kept), 3.0 * strength)) * clear_air;
    float3 sun = 1.0;
    [branch] if (to_sun.w > 0.0) sun = lerp(1.0, sun_at(position.xy, w, turned / all), clear_air);
    return float4((1.0 - shut * float3(1.0 - warm, 1.0, 1.0 + warm)) * (1.0 + sum.xyz / all * clear_air) * sun * 0.5, 1.0);
}
#if SAMPLES > 1
struct Part { float4 colour : SV_Target; uint which : SV_Coverage; };
// The first sample and those as far away as it, or with `rest` the others: once a pixel,
// where once a sample cost twice as much.
Part part_of(float4 position, bool rest) {
    const int2 at = int2(position.xy);
    const float first = away(depth_at(at, 0));
    uint others = 0;
    float nearest = kFar;
    [loop] for (int k = 1; k < SAMPLES; ++k) {
        const float w = away(depth_at(at, k));
        if (abs(w - first) > 0.02 * first) { others |= 1u << k; nearest = min(nearest, w); }
    }
    if (rest && others == 0) discard;
    Part p;
    p.which = rest ? others : ~others;
    p.colour = shade_at(position, rest ? nearest : first);
    return p;
}
Part ShadePS(float4 position : SV_Position) { return part_of(position, false); }
Part RestPS(float4 position : SV_Position) { return part_of(position, true); }
#else
float4 ShadePS(float4 position : SV_Position) : SV_Target { return shade_at(position, away(depth_at(int2(position.xy), 0))); }
#endif
)";
struct Dx12ShadeConstants { float small_size[2], full_size[2], back[4], depth_a, depth_b, reach, strength, fog_end, fog_slope, warm; std::int32_t every; float lights[8][4]; std::uint32_t light_colours[8]; };
static_assert(sizeof(Dx12ShadeConstants) / 4u + 5u + 2u <= 64u);   // what a root signature holds

constexpr std::uint32_t kShadeSlots = 16u;   // pictures under way at once: at most the frames, each with one between
UINT shade_every(const Dx12GeState &s) noexcept { return std::max(1u, (s.target_height + 543u) / 544u); }

bool ensure_picture_shade(Dx12GeState &s) noexcept {
    if (s.shade_pipelines[3]) return true;
    if (s.shade_failed) return false;
    s.shade_failed = true;   // unless all of it works
    if (s.next_rtv + 4u > kFramebufferTargetCapacity || s.next_srv + 4u > kSrvCapacity) return false;
    ComPtr<ID3DBlob> blob, errors;
    std::array<D3D12_DESCRIPTOR_RANGE, 5> ranges{};
    std::array<D3D12_ROOT_PARAMETER, 7> parameters{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[0].Constants.Num32BitValues = sizeof(Dx12ShadeConstants) / 4u;
    parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    for (UINT k = 0u; k < 5u; ++k) {   // the last: the sun's two
        ranges[k].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        ranges[k].NumDescriptors = k == 4u ? 2u : 1u;
        ranges[k].BaseShaderRegister = k;
        parameters[k + 1u].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[k + 1u].DescriptorTable.NumDescriptorRanges = 1u;
        parameters[k + 1u].DescriptorTable.pDescriptorRanges = &ranges[k];
        parameters[k + 1u].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    }
    parameters[6].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    parameters[6].Descriptor.ShaderRegister = 1u;
    parameters[6].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumStaticSamplers = 1u;
    desc.pStaticSamplers = &sampler;
    desc.NumParameters = static_cast<UINT>(parameters.size());
    desc.pParameters = parameters.data();
    HRESULT hr = D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors);
    if (SUCCEEDED(hr)) hr = s.device->CreateRootSignature(0u, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&s.shade_root_signature));
    if (FAILED(hr)) {
        runtime_log_error("dx12 picture shade", hr_text(hr, "the root signature"));
        return false;
    }
    const std::string source = "#define SAMPLES " + std::to_string(s.sample_count) + "\n" + kPictureShadeShader;
    constexpr std::array<const char *, 5> entries{"DistancePS", "OpenPS", "SmoothPS", "ShadePS", "RestPS"};
    constexpr std::array<DXGI_FORMAT, 4> formats{DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R8_UNORM};   // the last two at once
    std::array<ComPtr<ID3D12PipelineState>, 5> made;
    for (std::size_t k = 0u; k < (s.sample_count > 1u ? 5u : 4u); ++k) {
        const bool on_scene = k >= 3u;
        ComPtr<ID3DBlob> pixel;
        errors.Reset();
        hr = vcs::cached_d3d_compile(source.data(), source.size(), "PictureShade", nullptr, nullptr, entries[k], "ps_5_1", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0u, &pixel, &errors);
        if (FAILED(hr)) {
            runtime_log_error("dx12 picture shade", errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize()) : hr_text(hr, entries[k]));
            return false;
        }
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = s.shade_root_signature.Get();
        pso.VS = {s.present_vertex_shader->GetBufferPointer(), s.present_vertex_shader->GetBufferSize()};
        pso.PS = {pixel->GetBufferPointer(), pixel->GetBufferSize()};
        pso.SampleMask = UINT_MAX;
        pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pso.RasterizerState.DepthClipEnable = TRUE;
        D3D12_RENDER_TARGET_BLEND_DESC &blend = pso.BlendState.RenderTarget[0];
        // The scene's alpha is the PSP's stencil.
        blend.RenderTargetWriteMask = on_scene ? D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE : D3D12_COLOR_WRITE_ENABLE_ALL;
        if (on_scene) {   // the scene, times this, twice
            blend.BlendEnable = TRUE;
            blend.SrcBlend = D3D12_BLEND_DEST_COLOR;
            blend.DestBlend = D3D12_BLEND_SRC_COLOR;
            blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            blend.SrcBlendAlpha = D3D12_BLEND_ZERO;
            blend.DestBlendAlpha = D3D12_BLEND_ONE;
        }
        pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pso.NumRenderTargets = 1u;
        pso.RTVFormats[0] = on_scene ? kColorFormat : formats[k];
        if (k == 2u) pso.NumRenderTargets = 2u, pso.RTVFormats[1] = formats[3];
        pso.SampleDesc.Count = on_scene ? s.sample_count : 1u;
        pso.SampleDesc.Quality = on_scene ? s.sample_quality : 0u;
        hr = s.device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&made[k]));
        if (FAILED(hr)) {
            runtime_log_error("dx12 picture shade", hr_text(hr, entries[k]));
            return false;
        }
    }
    const UINT every = shade_every(s);
    for (std::size_t k = 0u; k < s.shade.size(); ++k) {
        Dx12GeState::GlowTexture &t = s.shade[k];
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC image{};
        image.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        image.Width = std::max(1u, s.target_width / every);
        image.Height = std::max(1u, s.target_height / every);
        image.DepthOrArraySize = image.MipLevels = 1u;
        image.Format = formats[k];
        image.SampleDesc.Count = 1u;
        image.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        t.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        hr = s.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &image, t.state, nullptr, IID_PPV_ARGS(&t.image));
        if (FAILED(hr)) {
            runtime_log_error("dx12 picture shade", hr_text(hr, "CreateCommittedResource"));
            return false;
        }
        t.rtv = s.next_rtv++;
        t.srv = s.next_srv++;
        s.device->CreateRenderTargetView(t.image.Get(), nullptr, rtv_cpu(s, t.rtv));
        s.device->CreateShaderResourceView(t.image.Get(), nullptr, srv_cpu(s, t.srv));
    }
    // The sun's numbers, a new place for each picture.
    D3D12_HEAP_PROPERTIES up{};
    up.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC buffer{};
    buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buffer.Width = kShadeSlots * 256u;
    buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1u;
    buffer.SampleDesc.Count = 1u;
    buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    hr = s.device->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&s.shade_numbers));
    const D3D12_RANGE none{0u, 0u};
    void *mapped = nullptr;
    if (SUCCEEDED(hr)) hr = s.shade_numbers->Map(0u, &none, &mapped);
    if (FAILED(hr)) {
        runtime_log_error("dx12 picture shade", hr_text(hr, "the sun's numbers"));
        return false;
    }
    s.shade_numbers_at = static_cast<std::byte *>(mapped);
    s.shade_pipelines = made;
    s.shade_failed = false;
    return true;
}

// The shadows, the light of the fires, the sun's, or all.
bool shade_wanted(const GePictureLook &look) noexcept { return look.shade > 0.0f || look.fires > 0.0f || look.sun > 0.0f; }

// A solid thing of the scene: it hides what is behind it. MHFU's water, glass and
// smoke write no depth or let every alpha pass; its leaves and fences do not.
bool solid_in_the_scene(const Dx12Batch &b) noexcept {
    return turned_with_the_view(b) && b.draw.depth_test_enabled && b.draw.depth_function != 1u && b.draw.depth_write_enabled &&
           (!b.draw.blend_enabled || (b.draw.alpha_test_enabled && b.draw.alpha_reference >= 0x40u));
}

// The numbers of the scene's projection, by one of its draws. False: not one down -z only, as in fade_constants.
bool seen_down_z(const Dx12FramebufferTarget &target, const Dx12Batch &scene, Dx12TransformConstants &t) noexcept {
    Dx12Batch flat = scene;
    flat.transform.model_to_clip = scene.transform.view_to_clip;
    t = make_transform_constants(flat, target.logical_width != 0u ? target.logical_width : kReferenceWidth, target.logical_height != 0u ? target.logical_height : kReferenceHeight);
    return std::fabs(t.row3[2] + 1.0f) <= 1e-3f && std::fabs(t.row3[3]) <= 1e-3f && std::fabs(t.row0[0]) >= 1e-6f && std::fabs(t.row1[1]) >= 1e-6f && std::fabs(t.row2[3]) >= 1e-6f;
}

// `scene` is one of the scene's draws, for the projection and the fog. Afterwards
// `target` is drawn to again, with its depth; all else that was set is not.
bool record_picture_shade(Dx12GeState &s, Dx12FramebufferTarget &target, const Dx12Batch &scene) noexcept {
    Dx12TransformConstants t;
    if (!s.shade_pipelines[3] || target.depth_srv_index == 0u || !seen_down_z(target, scene, t)) return false;
    const UINT every = shade_every(s);
    const float w = static_cast<float>(std::max(1u, s.target_width / every)), h = static_cast<float>(std::max(1u, s.target_height / every));
    const float width = static_cast<float>(s.target_width), height = static_cast<float>(s.target_height);
    Dx12ShadeConstants constants{{w, h}, {width, height}, {1.0f / t.row0[0], t.row0[2] / t.row0[0], 1.0f / t.row1[1], t.row1[2] / t.row1[1]},
                                       t.row2[3], t.row2[2], s.look.shade_reach, s.look.shade,
                                       t.fog[0], scene.draw.fog_enabled ? t.fog[1] : 0.0f, s.look.shade_warm, static_cast<std::int32_t>(every), {}, {}};
    put_lights(s, constants.lights, constants.light_colours);
    static_assert(sizeof(Dx12SunConstants) <= 256u && kShadeSlots >= 2u * kFrameCount);
    const Dx12SunConstants sun = sun_constants(s);
    const std::uint32_t slot = s.shade_slot++ % kShadeSlots;
    std::memcpy(s.shade_numbers_at + slot * 256u, &sun, sizeof sun);
    const auto to = [&](Dx12GeState::GlowTexture &what, D3D12_RESOURCE_STATES then) {
        transition(s.list.Get(), what.image.Get(), what.state, then);
        what.state = then;
    };
    s.list->SetGraphicsRootSignature(s.shade_root_signature.Get());
    s.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    transition(s.list.Get(), target.depth.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    // 0: the distances; 1: how open; 2: the same, smooth; then the scene.
    for (std::size_t step = 0u; step < 4u; ++step) {
        const bool on_scene = step == 3u;
        if (!on_scene) to(s.shade[step], D3D12_RESOURCE_STATE_RENDER_TARGET);
        if (step == 2u) to(s.shade[3], D3D12_RESOURCE_STATE_RENDER_TARGET);
        const std::array<D3D12_CPU_DESCRIPTOR_HANDLE, 2> where{rtv_cpu(s, on_scene ? target.rtv_index : s.shade[step].rtv), rtv_cpu(s, s.shade[3].rtv)};
        const D3D12_VIEWPORT viewport{0.0f, 0.0f, on_scene ? width : w, on_scene ? height : h, 0.0f, 1.0f};
        const D3D12_RECT all{0, 0, static_cast<LONG>(viewport.Width), static_cast<LONG>(viewport.Height)};
        s.list->OMSetRenderTargets(step == 2u ? 2u : 1u, where.data(), FALSE, nullptr);
        s.list->RSSetViewports(1u, &viewport);
        s.list->RSSetScissorRects(1u, &all);
        s.list->SetPipelineState(s.shade_pipelines[step].Get());
        s.list->SetGraphicsRoot32BitConstants(0u, sizeof(constants) / 4u, &constants, 0u);
        // A texture being drawn to is never bound: one the step does not read stands in for it.
        s.list->SetGraphicsRootDescriptorTable(1u, srv_gpu(s, target.depth_srv_index));
        s.list->SetGraphicsRootDescriptorTable(2u, srv_gpu(s, s.shade[step == 0u ? 1u : 0u].srv));
        s.list->SetGraphicsRootDescriptorTable(3u, srv_gpu(s, s.shade[on_scene || step == 1u ? 2u : 1u].srv));
        s.list->SetGraphicsRootDescriptorTable(4u, srv_gpu(s, s.shade[on_scene ? 3u : step == 0u ? 1u : 0u].srv));
        s.list->SetGraphicsRootDescriptorTable(5u, srv_gpu(s, s.sun.on ? s.sun.srv : s.shade[step == 0u ? 1u : 0u].srv));
        s.list->SetGraphicsRootConstantBufferView(6u, s.shade_numbers->GetGPUVirtualAddress() + slot * 256u);
        s.list->DrawInstanced(3u, 1u, 0u, 0u);
        if (on_scene && s.shade_pipelines[4]) {
            s.list->SetPipelineState(s.shade_pipelines[4].Get());
            s.list->DrawInstanced(3u, 1u, 0u, 0u);
        }
        if (!on_scene) to(s.shade[step], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        if (step == 2u) to(s.shade[3], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    transition(s.list.Get(), target.depth.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_cpu(s, target.rtv_index), dsv = dsv_cpu(s, target.dsv_index);
    s.list->OMSetRenderTargets(1u, &rtv, FALSE, &dsv);
    return true;
}
