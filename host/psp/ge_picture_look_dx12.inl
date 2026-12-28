// The look of a picture (ge_gpu_backend_set_picture_look): one full-screen pass
// in the scene's own surface, after the last 3D draw and before the first flat
// one, so the HUD and the menus stay as they are. Included by
// ge_gpu_backend_dx12.cpp inside its unnamed namespace. A game that sets no
// look gets none of this: no shader, no pass, no resolve.

constexpr const char *kPictureLookShader = R"(
cbuffer Look : register(b0) {
    float2 size; float light; float shadow;
    float contrast; float pivot; float colour; float corners;
    float dither; float glow; float glow_from; float along; float taps; float glow_warm;
};
Texture2D<float4> world : register(t0);
Texture2D<float4> halo : register(t1);
SamplerState smooth : register(s0);
static const float kSteps[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
float brightness(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
// The glow, always kGlowHeight lines high, so that it is as wide at every resolution:
// what is bright, then blurred across and down.
float4 GlowTakePS(float4 position : SV_Position) : SV_Target {
    float3 c = 0.0;   // every read is of up to four pixels: none left out, nothing sparkles
    [loop] for (float y = 0.5; y < taps; y += 1.0)
        [loop] for (float x = 0.5; x < taps; x += 1.0) c += world.SampleLevel(smooth, (floor(position.xy) + float2(x, y) / taps) / size, 0).rgb;
    c /= taps * taps;
    const float bright = max(c.r, max(c.g, c.b)) + glow_warm * max(0.0, c.r - c.b);   // lava is only half as bright as snow
    return float4(c * saturate((bright - glow_from) / max(1e-3, 1.0 - glow_from)), 1.0);
}
float4 GlowBlurPS(float4 position : SV_Position) : SV_Target {
    float3 c = 0.0;
    float all = 0.0;
    [unroll] for (int k = -14; k <= 14; ++k) {
        const float part = exp(-k * k / 85.0);
        c += halo.SampleLevel(smooth, (position.xy + (along > 0.5 ? float2(k, 0) : float2(0, k))) / size, 0).rgb * part;
        all += part;
    }
    return float4(c / all, 1.0);
}
float4 LookPS(float4 position : SV_Position) : SV_Target {
    const int2 at = int2(position.xy);
    float3 c = saturate(world.Load(int3(at, 0)).rgb);
    // Warm or cool, bright and dark parts apart, as bright as before. White stays white: snow.
    const float l = brightness(c);
    const float t = lerp(shadow, light, smoothstep(0.15, 0.85, l)) * (1.0 - 0.8 * smoothstep(0.80, 1.0, l));
    c *= float3(1.0 + t, 1.0, 1.0 - t);
    c = saturate(c * (l / max(1e-5, brightness(c))));
    // Black, white and the pivot stay where they are.
    c = saturate(c + 4.0 * contrast * c * (1.0 - c) * (c - pivot));
    c = saturate(lerp(brightness(c).xxx, c, 1.0 + colour));
    c += glow * halo.SampleLevel(smooth, position.xy / size, 0).rgb * (1.0 - c);   // never over white
    const float2 from_middle = position.xy / size * 2.0 - 1.0;
    c *= 1.0 - corners * smoothstep(0.55, 1.0, sqrt(dot(from_middle, from_middle) * 0.5));
    // By place, never by time: a still scene stays still.
    c += dither * ((kSteps[(at.y & 3) * 4 + (at.x & 3)] + 0.5) / 16.0 - 0.5) / 255.0;
    return float4(c, 1.0);
}
)";
struct Dx12LookConstants { float size[2], light, shadow, contrast, pivot, colour, corners, dither, glow, glow_from, along, taps, glow_warm; };
constexpr UINT kGlowHeight = 204u;   // a quarter of 816, which the looks were tuned at
constexpr DXGI_FORMAT kGlowFormat = DXGI_FORMAT_R11G11B10_FLOAT;


UINT glow_width(const Dx12GeState &s) noexcept {
    return std::max(1u, static_cast<UINT>((static_cast<std::uint64_t>(s.target_width) * kGlowHeight + s.target_height / 2u) / std::max(1u, s.target_height)));
}

bool make_glow_textures(Dx12GeState &s) noexcept {
    if (s.next_rtv + 2u > kFramebufferTargetCapacity || s.next_srv + 2u > kSrvCapacity) return false;
    for (Dx12GeState::GlowTexture &t : s.glow) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = glow_width(s);
        desc.Height = kGlowHeight;
        desc.DepthOrArraySize = desc.MipLevels = 1u;
        desc.Format = kGlowFormat;
        desc.SampleDesc.Count = 1u;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        t.state = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        const HRESULT hr = s.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, t.state, nullptr, IID_PPV_ARGS(&t.image));
        if (FAILED(hr)) {
            runtime_log_error("dx12 picture look", hr_text(hr, "CreateCommittedResource(glow)"));
            return false;
        }
        t.rtv = s.next_rtv++;
        t.srv = s.next_srv++;
        s.device->CreateRenderTargetView(t.image.Get(), nullptr, rtv_cpu(s, t.rtv));
        s.device->CreateShaderResourceView(t.image.Get(), nullptr, srv_cpu(s, t.srv));
    }
    return true;
}

bool ensure_picture_look(Dx12GeState &s) noexcept {
    if (s.look_pipeline) return true;
    if (s.look_failed) return false;
    s.look_failed = true;   // unless all of it works; the game's own look then, and no other harm
    ComPtr<ID3DBlob> blob, errors;
    std::array<D3D12_DESCRIPTOR_RANGE, 2> ranges{};
    std::array<D3D12_ROOT_PARAMETER, 3> parameters{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[0].Constants.Num32BitValues = sizeof(Dx12LookConstants) / 4u;
    parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    for (UINT k = 0u; k < 2u; ++k) {   // the picture, the glow
        ranges[k].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        ranges[k].NumDescriptors = 1u;
        ranges[k].BaseShaderRegister = k;
        parameters[k + 1u].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[k + 1u].DescriptorTable.NumDescriptorRanges = 1u;
        parameters[k + 1u].DescriptorTable.pDescriptorRanges = &ranges[k];
        parameters[k + 1u].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    }
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = static_cast<UINT>(parameters.size());
    desc.pParameters = parameters.data();
    desc.NumStaticSamplers = 1u;
    desc.pStaticSamplers = &sampler;
    HRESULT hr = D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors);
    if (SUCCEEDED(hr))
        hr = s.device->CreateRootSignature(0u, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&s.look_root_signature));
    if (FAILED(hr)) {
        runtime_log_error("dx12 picture look", hr_text(hr, "the root signature"));
        return false;
    }
    const auto make = [&](const char *entry, bool on_scene, ComPtr<ID3D12PipelineState> &out) {
        ComPtr<ID3DBlob> pixel;
        errors.Reset();
        HRESULT made = vcs::cached_d3d_compile(kPictureLookShader, std::strlen(kPictureLookShader), "PictureLook", nullptr, nullptr, entry, "ps_5_1",
                                               D3DCOMPILE_OPTIMIZATION_LEVEL3, 0u, &pixel, &errors);
        if (FAILED(made)) {
            runtime_log_error("dx12 picture look", errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize())
                                                          : hr_text(made, entry));
            return false;
        }
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = s.look_root_signature.Get();
        pso.VS = {s.present_vertex_shader->GetBufferPointer(), s.present_vertex_shader->GetBufferSize()};
        pso.PS = {pixel->GetBufferPointer(), pixel->GetBufferSize()};
        pso.SampleMask = UINT_MAX;
        pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pso.RasterizerState.DepthClipEnable = TRUE;
        // The scene's alpha is the PSP's stencil.
        pso.BlendState.RenderTarget[0].RenderTargetWriteMask =
            D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE;
        pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pso.NumRenderTargets = 1u;
        pso.RTVFormats[0] = on_scene ? kColorFormat : kGlowFormat;
        pso.SampleDesc.Count = on_scene ? s.sample_count : 1u;
        pso.SampleDesc.Quality = on_scene ? s.sample_quality : 0u;
        made = s.device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&out));
        if (FAILED(made)) runtime_log_error("dx12 picture look", hr_text(made, entry));
        return SUCCEEDED(made);
    };
    if (!make("GlowTakePS", false, s.glow_take_pipeline) || !make("GlowBlurPS", false, s.glow_blur_pipeline) || !make_glow_textures(s)) return false;
    if (!make("LookPS", true, s.look_pipeline)) return false;
    s.look_failed = false;
    return true;
}

// `target` is the one being drawn to. Afterwards it is again, with its depth;
// all else that was set (root signature, pipeline, viewport...) is not.
bool record_picture_look(Dx12GeState &s, Dx12FramebufferTarget &target) noexcept {
    if (!s.look_pipeline) return false;
    std::uint32_t source = target.srv_index;
    if (target.msaa_color) {
        resolve_target_for_sampling(s, target, true);
    } else {
        std::string error;
        if (!ensure_feedback_copy(s, target, error)) return false;
        const auto to = [&](ID3D12Resource *what, D3D12_RESOURCE_STATES &now, D3D12_RESOURCE_STATES then) {
            transition(s.list.Get(), what, now, then);
            now = then;
        };
        to(target.color.Get(), target.color_state, D3D12_RESOURCE_STATE_COPY_SOURCE);
        to(target.feedback_copy.Get(), target.feedback_state, D3D12_RESOURCE_STATE_COPY_DEST);
        s.list->CopyResource(target.feedback_copy.Get(), target.color.Get());
        to(target.feedback_copy.Get(), target.feedback_state, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        prepare_target_for_render(s, target);
        source = target.feedback_srv_index;
    }
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_cpu(s, target.rtv_index), dsv = dsv_cpu(s, target.dsv_index);
    const GePictureLook &k = s.look;
    const float width = static_cast<float>(s.target_width), height = static_cast<float>(s.target_height);
    Dx12LookConstants constants{{width, height}, k.light, k.shadow, k.contrast, k.pivot, k.colour, k.corners, k.neutral ? 0.0f : 0.5f, k.glow, k.glow_from, 0.0f, std::max(1.0f, std::ceil(height / kGlowHeight / 2.0f)), k.glow_warm};
    s.list->SetGraphicsRootSignature(s.look_root_signature.Get());
    s.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    // To `where`, from the picture and `halo`.
    const auto draw = [&](ID3D12PipelineState *pipeline, const D3D12_CPU_DESCRIPTOR_HANDLE &where, float w, float h, UINT halo) {
        s.list->OMSetRenderTargets(1u, &where, FALSE, nullptr);
        const D3D12_VIEWPORT viewport{0.0f, 0.0f, w, h, 0.0f, 1.0f};
        const D3D12_RECT all{0, 0, static_cast<LONG>(w), static_cast<LONG>(h)};
        s.list->RSSetViewports(1u, &viewport);
        s.list->RSSetScissorRects(1u, &all);
        s.list->SetPipelineState(pipeline);
        s.list->SetGraphicsRoot32BitConstants(0u, sizeof(constants) / 4u, &constants, 0u);
        s.list->SetGraphicsRootDescriptorTable(1u, srv_gpu(s, source));
        s.list->SetGraphicsRootDescriptorTable(2u, srv_gpu(s, halo));
        s.list->DrawInstanced(3u, 1u, 0u, 0u);
    };
    if (k.glow > 0.0f || k.neutral) {
        const float w = static_cast<float>(glow_width(s)), h = static_cast<float>(kGlowHeight);
        constants.size[0] = w, constants.size[1] = h;
        const auto to = [&](Dx12GeState::GlowTexture &t, D3D12_RESOURCE_STATES then) {
            transition(s.list.Get(), t.image.Get(), t.state, then);
            t.state = then;
        };
        // What is bright into 0, across into 1, down into 0 again.
        for (int step = 0; step < 3; ++step) {
            Dx12GeState::GlowTexture &out = s.glow[step & 1], &in = s.glow[(step & 1) ^ 1];
            to(in, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            to(out, D3D12_RESOURCE_STATE_RENDER_TARGET);
            constants.along = step == 1 ? 1.0f : 0.0f;
            // The first reads the picture alone; a texture being drawn to is never bound.
            draw(step == 0 ? s.glow_take_pipeline.Get() : s.glow_blur_pipeline.Get(), rtv_cpu(s, out.rtv), w, h, in.srv);
        }
        to(s.glow[0], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        constants.size[0] = width, constants.size[1] = height;
    }
    draw(s.look_pipeline.Get(), rtv, width, height, s.glow[0].srv);
    s.list->OMSetRenderTargets(1u, &rtv, FALSE, &dsv);
    return true;
}
