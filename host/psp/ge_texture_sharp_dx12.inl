// Sharper textures (part of ge_gpu_backend_dx12.cpp): a texture drawn in the 3D scene gets a copy
// four times as wide and high, made once on the GPU, with smaller levels for the distance. The
// original stays as it is: menus, shadows and everything else go on reading it.
//
// The picture supplies its own detail. "Super-resolution from a single image" (Glasner, Bagon and
// Irani, 2009) and "Image and video upscaling from local self-examples" (Freedman and Fattal, 2011)
// give the idea; the code is ours. A PSP texture is mostly grain, though, and copying patches turns
// grain into shards. So it is parted first:
//   structure (edges, lines, stitches: what is found again near by) is enlarged by twos; each patch
//     looks for one like it in a blurred copy of the smaller picture and takes the sharpness that
//     one lost by the blur, then slanted lines are smoothed along themselves;
//   grain is enlarged softly, and the picture's own grain, one source texel to a pixel, laid over it
//     as strong as it is there.
// Shrunk again it must give the source, so what differs goes back in, and no colour may leave the
// range of the nine source texels round it. Cut-out edges are a height whose level line moves until
// every texel keeps its own coverage; soft see-through pictures (smoke, light) are only enlarged.
// How it was chosen, and what else was tried: profiles/mhfu/LEARNINGS.md, "Sharper textures".
//
// Included inside the backend's anonymous namespace.

constexpr std::uint32_t kSharpPlane = 512u * 512u;           // texels of the largest result, and of one plane
constexpr int kSharpClear = 8;                                // alpha under this cannot be seen
constexpr std::uint32_t kSharpPlanes = 14u;                  // float4 pictures to work in
constexpr UINT64 kSharpOutBytes = 4ull * 1024ull * 1024ull;  // one result with its levels, rows of 256 bytes at least
constexpr UINT64 kSharpBudget = 512ull * 1024ull * 1024ull;  // video memory for the copies; the least used go first
constexpr UINT64 kSharpKeep = 128ull * 1024ull * 1024ull;    // below this nothing is dropped for being out of sight
constexpr std::uint32_t kSharpWorkAPicture = 262144u;        // result texels made in one picture (at least one texture)
constexpr double kSharpSlowUs = 12000.0;                     // a card that needs longer for that goes without

const char *const kSharpShader = R"HLSL(
RWStructuredBuffer<float4> B : register(u0);
RWStructuredBuffer<uint> Out : register(u1);
StructuredBuffer<uint> Source : register(t0);
cbuffer Job : register(b0) {
    int2 Size;      // of what is written
    uint P, Q, R, S;  // planes read
    uint D;         // the plane written
    uint Clamp;     // 1: u does not repeat, 2: v does not
    float4 F;
    uint Row, OutAt, Mode, Factor;
};
#define PLANE 262144u
#define CLEAR 8u    // alpha under this cannot be seen (kSharpClear)
int along_axis(int i, int n, bool stop) { return stop ? clamp(i, 0, n - 1) : i & (n - 1); }
uint at(int2 p, int2 size) {
    return uint(along_axis(p.y, size.y, (Clamp & 2u) != 0u) * size.x + along_axis(p.x, size.x, (Clamp & 1u) != 0u));
}
float4 rd(uint plane, int2 p, int2 size) { return B[plane * PLANE + at(p, size)]; }
void wr(int2 p, float4 v) { B[D * PLANE + uint(p.y * Size.x + p.x)] = v; }
float luma(float3 c) { return dot(c, float3(.3, .55, .15)); }
float smooth01(float t) { t = saturate(t); return t * t * (3.0 - 2.0 * t); }

[numthreads(8, 8, 1)] void Load(int3 id : SV_DispatchThreadID) {   // Mode 1: the alpha alone
    if (any(id.xy >= Size)) return;
    const uint c = Source[id.y * Size.x + id.x];
    const float4 v = float4(c & 255u, (c >> 8u) & 255u, (c >> 16u) & 255u, (c >> 24u) / 255.0);
    wr(id.xy, Mode == 1u ? float4(v.www * 255.0, v.w) : float4(v.rgb, (c >> 24u) < CLEAR ? 0.0 : max(v.w, 0.5)));
}
// Colour for what is clear, from its neighbours: no foreign colour comes into an edge. What can be
// seen at all keeps its own (a flame's rim is red, its middle yellow).
[numthreads(8, 8, 1)] void Fill(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    float4 v = rd(P, id.xy, Size);
    if (v.w < 0.5) {
        float4 sum = 0;
        for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) {
            const float4 n = rd(P, id.xy + int2(i, j), Size);
            const float w = n.w * (i != 0 && j != 0 ? .7 : 1.0);
            sum += float4(n.rgb * w, w);
        }
        if (sum.w > 0.0) v = float4(sum.rgb / sum.w, 0.5);
    }
    wr(id.xy, v);
}
// One direction of a Gauss filter: F.x its width; Mode 0 along x, 1 along y.
[numthreads(8, 8, 1)] void Blur(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    const int r = int(ceil(2.5 * F.x));
    float4 sum = 0; float all = 0;
    for (int i = -r; i <= r; ++i) {
        const float w = exp(-float(i * i) / (2.0 * F.x * F.x));
        sum += w * rd(P, id.xy + (Mode == 0u ? int2(i, 0) : int2(0, i)), Size); all += w;
    }
    wr(id.xy, sum / all);
}
// How well the 5x5 texels round one are found again within three: near 1 for edges, lines and
// stitches, 0.45 for grain.
[numthreads(8, 8, 1)] void Recur(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    float y[121];
    [loop] for (int k = 0; k < 121; ++k) y[k] = luma(rd(P, id.xy + int2(k % 11 - 5, k / 11 - 5), Size).rgb);
    float a = 0, q = 0;
    int i, j;
    for (j = 3; j < 8; ++j) for (i = 3; i < 8; ++i) { const float v = y[j * 11 + i]; a += v; q += v * v; }
    const float var = q / 25.0 - (a / 25.0) * (a / 25.0);
    float best = 1e9;
    [loop] for (int o = 0; o < 49; ++o) {
        if (o == 24) continue;
        const int shift = (o / 7 - 3) * 11 + o % 7 - 3;
        float s = 0;
        [loop] for (int n = 0; n < 25; ++n) {
            const int h = (n / 5 + 3) * 11 + n % 5 + 3;
            const float d = y[h] - y[h + shift];
            s += d * d;
        }
        best = min(best, s);
    }
    wr(id.xy, 1.0 - best / 25.0 / (2.0 * var + 8.0));
}
// P the source, Q how it recurs, R the source blurred. Structure goes to D, grain to the next
// plane, with its strength in w.
[numthreads(8, 8, 1)] void Split(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    const float3 s = rd(P, id.xy, Size).rgb, lo = rd(R, id.xy, Size).rgb;
    const float keep = .15 + .85 * smooth01((rd(Q, id.xy, Size).x - .46) / .26);
    const float3 t = lo + keep * (s - lo), n = s - t;
    const float ln = luma(n), base = .1 * (luma(s) - luma(lo));
    wr(id.xy, float4(t, 0));
    B[(D + 1u) * PLANE + uint(id.y * Size.x + id.x)] = float4(n, ln * ln + base * base);
}
float spline(float t) { t = abs(t); return t < 1.0 ? 2.0 / 3.0 - t * t + t * t * t / 2.0 : t < 2.0 ? (2.0 - t) * (2.0 - t) * (2.0 - t) / 6.0 : 0.0; }
float mitchell(float t) {
    t = abs(t);
    return t < 1.0 ? (7.0 * t * t * t - 12.0 * t * t + 16.0 / 3.0) / 6.0
         : t < 2.0 ? (-7.0 / 3.0 * t * t * t + 12.0 * t * t - 20.0 * t + 32.0 / 3.0) / 6.0 : 0.0;
}
// Twice as large in one direction (Mode bit 0: y); bit 1: Mitchell's cubic, else a B-spline; bit 2: added to D.
[numthreads(8, 8, 1)] void Up(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    const bool y = (Mode & 1u) != 0u;
    const int2 from = y ? int2(Size.x, Size.y / 2) : int2(Size.x / 2, Size.y);
    const int2 p = y ? int2(id.x, id.y >> 1) : int2(id.x >> 1, id.y);
    const float off = ((y ? id.y : id.x) & 1) != 0 ? .25 : -.25;
    float4 sum = 0;
    for (int i = -2; i <= 2; ++i)
        sum += ((Mode & 2u) != 0u ? mitchell(i - off) : spline(i - off)) * rd(P, p + (y ? int2(0, i) : int2(i, 0)), from);
    if ((Mode & 4u) != 0u) sum += rd(D, id.xy, Size);
    wr(id.xy, sum);
}
// D = F.x * P + Q - (R shrunk by Factor); w from S where Mode is 1.
[numthreads(8, 8, 1)] void Differ(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    float4 sum = 0;
    const int n = int(Factor);
    for (int k = 0; k < n * n; ++k) sum += rd(R, id.xy * n + int2(k % n, k / n), Size * n);
    float4 v = rd(Q, id.xy, Size) - sum / float(n * n);
    if (F.x != 0.0) v += F.x * rd(P, id.xy, Size);
    if (Mode == 1u) v.w = rd(S, id.xy, Size).w;
    wr(id.xy, v);
}
// Brightness, and its mean and variance in the 5x5 round it.
[numthreads(8, 8, 1)] void Stats(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    float a = 0, b = 0, all = 0;
    for (int k = 0; k < 25; ++k) {
        const int2 o = int2(k % 5 - 2, k / 5 - 2);
        const float w = exp(-float(o.x * o.x + o.y * o.y) / 5.12), v = luma(rd(P, id.xy + o, Size).rgb);
        a += w * v; b += w * v * v; all += w;
    }
    a /= all;
    wr(id.xy, float4(luma(rd(P, id.xy, Size).rgb), a, max(0.0, b / all - a * a), 0));
}
// P: the enlarged picture's numbers, Q: the blurred small one's. Where the patch most like this one
// lies (relative to here) and how much of its sharpness fits. The 8x8 places of a group look at
// the same 12x12 small ones, read once for all of them.
groupshared float3 near_by[144];
[numthreads(8, 8, 1)] void Match(int3 id : SV_DispatchThreadID, uint slot : SV_GroupIndex, int3 group : SV_GroupID) {
    const int2 small = Size / 2, c = id.xy >> 1, first = group.xy * 4 - 4;
    int k;
    for (k = int(slot); k < 144; k += 64) near_by[k] = rd(Q, first + int2(k % 12, k / 12), small).xyz;
    GroupMemoryBarrierWithGroupSync();
    if (any(id.xy >= Size)) return;
    float u[25];
    float all = 0;
    for (k = 0; k < 25; ++k) {
        const int2 o = int2(k % 5 - 2, k / 5 - 2);
        const float w = exp(-float(o.x * o.x + o.y * o.y) / 5.12);
        u[k] = w * rd(P, id.xy + o, Size).x; all += w;
    }
    const float4 mine = rd(P, id.xy, Size);
    const float mu = mine.y, vu = mine.z;
    float best = 1e30; float3 found = 0;
    [loop] for (int o = 0; o < 25; ++o) {
        const int2 d = int2(o % 5 - 2, o / 5 - 2);
        const int middle = (c.y + d.y - first.y) * 12 + c.x + d.x - first.x;
        const float3 theirs = near_by[middle];
        float cov = 0;
        [unroll] for (k = 0; k < 25; ++k) cov += u[k] * near_by[middle + (k / 5 - 2) * 12 + k % 5 - 2].x;
        cov = cov / all - mu * theirs.y;
        const float g = clamp(cov / (theirs.z + 4.0), 0.0, 1.0);
        const float left = vu - 2.0 * g * cov + g * g * theirs.z;
        const float cost = left + .03 * (mu - theirs.y) * (mu - theirs.y) + .002 * float(d.x * d.x + d.y * d.y) * (vu + 20.0);
        if (cost < best) {
            best = cost;
            found = float3(float2(c + d - id.xy), g * saturate((.45 - left / (vu + 20.0)) / .35));
        }
    }
    wr(id.xy, float4(found, 0));
}
// P the enlarged picture, Q the patches found, R the small picture, S that one blurred.
[numthreads(8, 8, 1)] void Vote(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    const int2 small = Size / 2;
    float3 sum = 0; float all = 0;
    for (int k = 0; k < 9; ++k) {
        const int2 o = int2(k % 3 - 1, k / 3 - 1);
        const float w = exp(-float(o.x * o.x + o.y * o.y));
        const float4 m = rd(Q, id.xy + o, Size);
        const int2 q = id.xy + int2(round(m.xy));
        sum += w * m.z * (rd(R, q, small).rgb - rd(S, q, small).rgb); all += w;
    }
    wr(id.xy, float4(rd(P, id.xy, Size).rgb + sum / all, 0));
}
// D held inside the range of the 3x3 texels of P round it, wider by F.x of it; P is smaller by Factor.
[numthreads(8, 8, 1)] void Hold(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    float3 lo = 1e9, hi = -1e9;
    for (int k = 0; k < 9; ++k) {
        const float3 v = rd(P, id.xy / int(Factor) + int2(k % 3 - 1, k / 3 - 1), Size / int(Factor)).rgb;
        lo = min(lo, v); hi = max(hi, v);
    }
    const float3 more = F.x * (hi - lo);
    wr(id.xy, float4(clamp(rd(D, id.xy, Size).rgb, lo - more, hi + more), 0));
}
[numthreads(8, 8, 1)] void Tensor(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
#define Y(i, j) luma(rd(P, id.xy + int2(i, j), Size).rgb)
    const float nw = Y(-1, -1), n = Y(0, -1), ne = Y(1, -1), w = Y(-1, 0), e = Y(1, 0), sw = Y(-1, 1), s = Y(0, 1), se = Y(1, 1);
    const float a = (ne + 2.0 * e + se - nw - 2.0 * w - sw) / 8.0, b = (sw + 2.0 * s + se - nw - 2.0 * n - ne) / 8.0;
    wr(id.xy, float4(a * a, b * b, a * b, 0));
}
// P smoothed a little along the line that runs through each place (Q), where one does. F: taps each way, from, to.
[numthreads(8, 8, 1)] void Along(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    const float4 here = rd(P, id.xy, Size), j = rd(Q, id.xy, Size);
    const float q = sqrt((j.x - j.y) * (j.x - j.y) + 4.0 * j.z * j.z);
    const float f = saturate((q / (j.x + j.y + 2.0) - F.y) / (F.z - F.y));
    if (f <= 0.0) { wr(id.xy, here); return; }
    const float angle = .5 * atan2(2.0 * j.z, j.x - j.y) + 1.57079632679;
    const float2 way = float2(cos(angle), sin(angle));
    const int taps = int(F.x);
    float4 sum = 0; float all = 0;
    for (int i = -taps; i <= taps; ++i) {
        const float w = exp(-float(i * i) / (2.0 * (F.x * .6) * (F.x * .6)));
        const float2 p = float2(id.xy) + float(i) * way, b = floor(p), t = p - b;
        const int2 c = int2(b);
        sum += w * lerp(lerp(rd(P, c, Size), rd(P, c + int2(1, 0), Size), t.x),
                        lerp(rd(P, c + int2(0, 1), Size), rd(P, c + int2(1, 1), Size), t.x), t.y);
        all += w;
    }
    wr(id.xy, lerp(here, sum / all, f));
}
float hash(int a, int b, int s) {
    uint n = uint(a) * 374761393u + uint(b) * 668265263u + uint(s) * 1274126177u;
    n = (n ^ (n >> 13u)) * 1274126177u;
    return float(n ^ (n >> 16u)) / 4294967296.0;
}
// The grain (Q, with its strength in R) at one source texel to a pixel: each 16x16 block reads a
// piece from near its own place. The same at every load.
float grain(int2 p, int scale, int2 small) {
    const int2 block = p >> 4;
    const float2 off = float2(hash(block.x, block.y, 1 + scale), hash(block.x, block.y, 5 + scale)) * 24.0 - 12.0;
    const int2 q = (int2(floor(float2(block * 16) / float(scale) + off)) + (p & 15)) & (small - 1);
    return luma(rd(Q, q, small).rgb) / sqrt(rd(R, q, small).w + 1.0);
}
[numthreads(8, 8, 1)] void Grain(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    wr(id.xy, grain(id.xy, 2, Size / 2));
}
// D (the structure) + P (the grain enlarged, strength in w) + fine grain, and with Mode 1 a middle one from S.
[numthreads(8, 8, 1)] void Join(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    const float4 n = rd(P, id.xy, Size);
    // The textures' colours go in steps of 8: that alone varies by 2 to 3 where nothing is, and is no grain. A sky
    // drawn from one row of such a cloud showed it as lines from top to bottom.
    const float v = max(0.0, n.w - 4.0), a = sqrt(v / (1.0 + v / 576.0));
    float g = .6 * grain(id.xy, int(Factor), Size / int(Factor));
    if (Mode == 1u) g += .8 * rd(S, id.xy, Size).x;
    wr(id.xy, float4(rd(D, id.xy, Size).rgb + 1.25 * n.rgb + a * g, 0));
}
// A height (0 to 255) as coverage.
float edge(float v) { return smooth01((v / 255.0 - .5) * 2.8 + .5); }
// P the height, Q the coverage wanted (0 to 255), R the height enlarged.
[numthreads(8, 8, 1)] void Cover(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    float sum = 0;
    const int n = int(Factor);
    for (int k = 0; k < n * n; ++k) sum += edge(rd(R, id.xy * n + int2(k % n, k / n), Size * n).x);
    const float z = rd(P, id.xy, Size).x + .7 * (rd(Q, id.xy, Size).x - 255.0 * sum / float(n * n));
    wr(id.xy, clamp(z, -153.0, 408.0));
}
// P the colours, Q the alpha: Mode 0 none (solid), 1 a height, 2 as it is.
[numthreads(8, 8, 1)] void Finish(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    const float a = Mode == 0u ? 1.0 : Mode == 1u ? edge(rd(Q, id.xy, Size).x) : saturate(rd(Q, id.xy, Size).x / 255.0);
    wr(id.xy, float4(clamp(rd(P, id.xy, Size).rgb, 0.0, 255.0), a));
}
// Half as large, the colours by how much of them is seen.
[numthreads(8, 8, 1)] void Half(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    float4 sum = 0; float3 plain = 0;
    for (int k = 0; k < 4; ++k) {
        const float4 v = rd(P, id.xy * 2 + int2(k & 1, k >> 1), Size * 2);
        sum += float4(v.rgb * v.w, v.w); plain += v.rgb;
    }
    wr(id.xy, float4(sum.w > 0.0 ? sum.rgb / sum.w : plain / 4.0, sum.w / 4.0));
}
// To bytes; F.x makes up for the alpha a cut-out picture loses when it is shrunk.
[numthreads(8, 8, 1)] void Pack(int3 id : SV_DispatchThreadID) {
    if (any(id.xy >= Size)) return;
    const float4 v = rd(P, id.xy, Size);
    const uint4 c = uint4(clamp(float4(v.rgb, saturate(v.w * F.x) * 255.0) + .5, 0.0, 255.0));
    Out[OutAt + uint(id.y) * Row + uint(id.x)] = c.r | (c.g << 8u) | (c.b << 16u) | (c.a << 24u);
}
)HLSL";

// (the order of kSharpEntries)
enum class SharpPass : std::uint32_t { Load, Fill, Blur, Recur, Split, Up, Differ, Stats, Match, Vote, Hold, Tensor, Along, Grain, Join, Cover, Finish, Half, Pack, Count };
constexpr const char *kSharpEntries[]{"Load", "Fill", "Blur", "Recur", "Split", "Up", "Differ", "Stats", "Match", "Vote", "Hold",
                                      "Tensor", "Along", "Grain", "Join", "Cover", "Finish", "Half", "Pack"};
static_assert(std::size(kSharpEntries) == static_cast<std::size_t>(SharpPass::Count));
static_assert(static_cast<std::size_t>(SharpPass::Count) == kSharpPasses);

struct SharpJob {   // cbuffer Job
    std::int32_t width, height;
    std::uint32_t p, q, r, s, d, clamp;
    float f[4];
    std::uint32_t row, out_at, mode, factor;
};

// What the copies may take now: a quarter of the video memory that is still free, and what they have.
UINT64 sharp_memory_limit(Dx12GeState &s) noexcept {
    ComPtr<IDXGIAdapter3> adapter;
    DXGI_QUERY_VIDEO_MEMORY_INFO memory{};
    if (!s.adapter || FAILED(s.adapter.As(&adapter)) ||
        FAILED(adapter->QueryVideoMemoryInfo(0u, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memory))) return kSharpKeep;
    const UINT64 free = memory.Budget > memory.CurrentUsage ? memory.Budget - memory.CurrentUsage : 0u;
    return std::min(kSharpBudget, s.sharp.bytes + (free < kTextureHeapBytes ? 0u : free / 4u));   // (they may need another heap)
}

bool ensure_sharp_textures(Dx12GeState &s) noexcept {
    Dx12Sharp &t = s.sharp;
    if (t.out) return true;
    if (t.failed || !s.device) return false;
    t.failed = true;
    if (const char *why = !vcs_configuration().rendering.hardware_transform ? "HardwareTransform is off"
                          : !s.texture_upload_ring_enabled ? "the texture upload ring is off"
                          : sharp_memory_limit(s) < kSharpKeep ? "too little video memory is free" : nullptr) {
        std::fprintf(stderr, "[sharp] not used: %s\n", why);
        return false;
    }
    const auto began = std::chrono::steady_clock::now();
    D3D12_ROOT_PARAMETER parameters[4]{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[0].Constants.Num32BitValues = sizeof(SharpJob) / 4u;
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    parameters[2].Descriptor.ShaderRegister = 1u;
    parameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = 4u;
    desc.pParameters = parameters;
    ComPtr<ID3DBlob> blob, errors;
    if (FAILED(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors)) ||
        FAILED(s.device->CreateRootSignature(0u, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&t.root)))) return false;
    for (std::size_t i = 0u; i < std::size(kSharpEntries); ++i) {
        ComPtr<ID3DBlob> code;
        errors.Reset();
        if (FAILED(vcs::cached_d3d_compile(kSharpShader, std::strlen(kSharpShader), "SharpTextures", nullptr, nullptr, kSharpEntries[i],
                                           "cs_5_1", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0u, &code, &errors))) {
            std::fprintf(stderr, "[sharp] %s: %s\n", kSharpEntries[i], errors ? static_cast<const char *>(errors->GetBufferPointer()) : "?");
            return false;
        }
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature = t.root.Get();
        pipeline.CS = {code->GetBufferPointer(), code->GetBufferSize()};
        if (FAILED(s.device->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(&t.pipelines[i])))) return false;
    }
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC buffer{};
    buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buffer.Width = UINT64{kSharpPlane} * kSharpPlanes * 16u;
    buffer.Height = 1u;
    buffer.DepthOrArraySize = 1u;
    buffer.MipLevels = 1u;
    buffer.SampleDesc.Count = 1u;
    buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    buffer.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    if (FAILED(s.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                                                 IID_PPV_ARGS(&t.scratch)))) return false;
    buffer.Width = kSharpOutBytes;
    if (FAILED(s.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                                                 IID_PPV_ARGS(&t.out)))) return false;
    D3D12_QUERY_HEAP_DESC clock{};
    clock.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    clock.Count = kFrameCount * 2u;
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    buffer.Width = clock.Count * sizeof(std::uint64_t);
    buffer.Flags = D3D12_RESOURCE_FLAG_NONE;
    void *times = nullptr;
    if (FAILED(s.queue->GetTimestampFrequency(&t.ticks_per_second)) || t.ticks_per_second == 0u ||
        FAILED(s.device->CreateQueryHeap(&clock, IID_PPV_ARGS(&t.clock))) ||
        FAILED(s.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                 IID_PPV_ARGS(&t.clock_result))) ||
        FAILED(t.clock_result->Map(0u, nullptr, &times))) {
        t.out.Reset();
        return false;
    }
    t.times = static_cast<const std::uint64_t *>(times);
    t.failed = false;
    std::fprintf(stderr, "[sharp] ready in %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
    return true;
}

// The copy goes, its original stays. Called while a picture is recorded, for one it does not draw.
void drop_sharp_texture(Dx12GeState &s, Dx12Texture &texture) noexcept {
    if (texture.sharp.image) {
        for (Dx12FrameResources &retire : s.frames) retire.transient_resources.push_back(texture.sharp.image);
        retire_texture_srv(s, texture.sharp_srv);
        retire_texture_block(s, texture.sharp);
        s.sharp.bytes -= std::min(s.sharp.bytes, texture.sharp_bytes);
        --s.sharp.alive;
    }
    texture.sharp = {};
    texture.sharp_srv = 0u;
    texture.sharp_bytes = 0u;
    texture.sharp_state = SharpState::None;
    texture.sharp_seen = 0u;
    texture.sharp_filled = false;
}

// Does the picture's own alpha decide what of it is seen? Without that, clear texels show their colour.
bool texture_alpha_is_seen(const GeGpuDrawDescriptor &draw) noexcept {
    if (!draw.texture_use_alpha) return false;
    if (draw.blend_enabled) return (draw.blend_equation & 7u) <= 2u && (draw.blend_source_factor & 0xFu) == 2u;   // (times its alpha)
    const std::uint32_t test = draw.alpha_function & 7u;
    return draw.alpha_test_enabled && (test == 6u || (test == 7u && (draw.alpha_reference & 0xFFu) != 0u));   // greater, or at least
}

bool sharp_textures_wanted() noexcept {
    static const bool on = [] {   // PSPRECOMP_DX12_SHARP_TEXTURES: 0 or 1 over the setting
        const char *v = std::getenv("PSPRECOMP_DX12_SHARP_TEXTURES");
        return v != nullptr && *v != '\0' ? *v != '0' : vcs_configuration().rendering.sharper_textures;
    }();
    return on;
}

bool power_of_two(std::uint32_t v) noexcept { return v != 0u && (v & (v - 1u)) == 0u; }

// A picture of the scene that is worth it: one level, smoothly filtered, 16 to 256 a side.
bool can_be_sharper(const Dx12Texture &t) noexcept {
    return t.mip_levels == 1u && t.descriptor.texture_mag_linear && power_of_two(t.width) && power_of_two(t.height) &&
           t.width >= 16u && t.height >= 16u && t.width <= 256u && t.height <= 256u &&
           !ge_texture_may_be_target(t.descriptor.texture_address);
}

// Asked for each draw of the scene. A texture must have been drawn in three pictures: one that is
// rewritten all the time (it is then a new entry each time) never is. True: draw the copy.
bool sharp_texture_ready(Dx12GeState &s, std::uint64_t key, Dx12Texture &t) noexcept {
    if (t.sharp_state == SharpState::Ready) return true;
    if (t.sharp_state != SharpState::None || s.replaying || t.sharp_epoch == s.frame_epoch) return false;
    t.sharp_epoch = s.frame_epoch;
    if (++t.sharp_seen < 3u) return false;
    t.sharp_state = SharpState::Refused;
    if (!can_be_sharper(t)) return false;
    try {
        s.sharp.queue.push_back(key);
        t.sharp_state = SharpState::Waiting;
    } catch (...) {
    }
    return false;
}

// Clamp or repeat as the texture does, all levels, and sharp at a slant.
std::uint32_t sharp_sampler(Dx12GeState &s, const GeGpuDrawDescriptor &draw) noexcept {
    std::uint32_t &index = s.sharp.samplers[(draw.texture_clamp_u ? 1u : 0u) + (draw.texture_clamp_v ? 2u : 0u)];
    if (index != 0u || s.next_sampler >= kSamplerCapacity) return index;
    static const float bias = [] {
        const char *v = std::getenv("PSPRECOMP_DX12_SHARP_BIAS");   // levels; below 0 is sharper far away, and shimmers more
        return v != nullptr && *v != '\0' ? std::clamp(static_cast<float>(std::atof(v)), -3.0f, 3.0f) : 0.0f;
    }();
    index = s.next_sampler++;
    D3D12_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_ANISOTROPIC;
    sampler.AddressU = draw.texture_clamp_u ? D3D12_TEXTURE_ADDRESS_MODE_CLAMP : D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressV = draw.texture_clamp_v ? D3D12_TEXTURE_ADDRESS_MODE_CLAMP : D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MipLODBias = bias;
    sampler.MaxAnisotropy = std::clamp(vcs_configuration().rendering.anisotropic_filtering, 1u, 16u);
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    s.device->CreateSampler(&sampler, sampler_cpu(s, index));
    return index;
}

// How much more alpha each level under the source's own size needs, for as many of its texels to
// pass a test at one half as pass in the source: averaged leaves would vanish in the distance.
std::array<float, 10> coverage_gains(const Dx12Texture &t, std::uint32_t steps, std::uint32_t levels) {
    std::array<float, 10> gains;
    gains.fill(1.0f);
    std::uint32_t w = t.width, h = t.height;
    std::vector<float> a(static_cast<std::size_t>(w) * h), sorted;
    std::size_t in = 0u;
    for (std::size_t i = 0u; i < a.size(); ++i) {
        a[i] = static_cast<float>(std::to_integer<int>(t.rgba8[i * 4u + 3u])) / 255.0f;
        in += a[i] >= 0.5f;
    }
    const double share = static_cast<double>(in) / static_cast<double>(a.size());
    for (std::uint32_t level = steps + 1u; level < levels; ++level) {
        const std::uint32_t nw = w / 2u, nh = h / 2u;
        for (std::uint32_t y = 0u; y < nh; ++y)
            for (std::uint32_t x = 0u; x < nw; ++x) {
                const std::size_t k = static_cast<std::size_t>(y) * 2u * w + x * 2u;
                a[static_cast<std::size_t>(y) * nw + x] = (a[k] + a[k + 1u] + a[k + w] + a[k + w + 1u]) / 4.0f;
            }
        w = nw;
        h = nh;
        sorted.assign(a.begin(), a.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(w) * h));
        const auto keep = static_cast<std::size_t>(share * static_cast<double>(sorted.size()) + 0.5);
        if (keep == 0u) continue;
        const auto edge = sorted.begin() + static_cast<std::ptrdiff_t>(keep - 1u);
        std::nth_element(sorted.begin(), edge, sorted.end(), std::greater<float>{});
        gains[level] = std::clamp(0.502f / std::max(*edge, 0.05f), 1.0f, 4.0f);
    }
    return gains;
}

enum class SharpResult { Made, Later, NoRoom, Refused };

// The passes for one texture. Later: this picture's upload memory is full. NoRoom: the card's is.
SharpResult record_sharp_texture(Dx12GeState &s, Dx12FrameResources &frame, Dx12Texture &t) {
    Dx12Sharp &g = s.sharp;
    const std::uint32_t w = t.width, h = t.height;
    const std::uint32_t steps = w * h <= kSharpPlane / 16u ? 2u : 1u, factor = 1u << steps, W = w * factor, H = h * factor;
    std::uint32_t levels = 1u;
    while (levels < 10u && (std::min(W, H) >> levels) >= 4u) ++levels;

    const std::size_t bytes = static_cast<std::size_t>(w) * h * 4u, from = (frame.texture_upload_cursor + 255u) & ~std::size_t{255u};
    if (t.rgba8.size() < bytes) return SharpResult::Refused;
    if (!frame.texture_upload_buffer || frame.mapped_texture_upload == nullptr || from + bytes > kTextureUploadCapacity) return SharpResult::Later;

    const D3D12_RESOURCE_DESC desc = texture_image_desc(W, H, levels);
    std::array<D3D12_PLACED_SUBRESOURCE_FOOTPRINT, 10> places{};
    UINT64 total = 0u;
    s.device->GetCopyableFootprints(&desc, 0u, levels, 0u, places.data(), nullptr, nullptr, &total);
    if (total > kSharpOutBytes) return SharpResult::Refused;
    Dx12TextureImage image;
    if (!create_placed_texture(s, desc, image, false, true)) return SharpResult::NoRoom;
    const std::uint32_t srv_index = allocate_texture_srv(s);
    if (srv_index == 0u) {
        image.image.Reset();
        free_texture_block(s, image.block_heap, image.block_offset, image.block_size);
        return SharpResult::NoRoom;
    }
    std::memcpy(frame.mapped_texture_upload + from, t.rgba8.data(), bytes);
    frame.texture_upload_cursor = from + bytes;

    // Solid, cut out, or soft: of 224 textures seen, cut-outs had at most 8 of 100 texels that show half clear, soft ones 14 and more.
    std::size_t clear = 0u, partly = 0u;
    for (std::size_t i = 3u; i < bytes; i += 4u) {
        const int a = std::to_integer<int>(t.rgba8[i]);
        clear += a < kSharpClear;
        partly += a >= kSharpClear && a < 224;
    }
    const std::uint32_t alpha = clear + partly == 0u ? 0u : partly * 100u <= (bytes / 4u - clear) * 11u ? 1u : 2u;

    ID3D12GraphicsCommandList *list = s.list.Get();
    if (g.out_state != D3D12_RESOURCE_STATE_UNORDERED_ACCESS) transition(list, g.out.Get(), g.out_state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    g.out_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    list->SetComputeRootSignature(g.root.Get());
    list->SetComputeRootUnorderedAccessView(1u, g.scratch->GetGPUVirtualAddress());
    list->SetComputeRootUnorderedAccessView(2u, g.out->GetGPUVirtualAddress());
    list->SetComputeRootShaderResourceView(3u, frame.texture_upload_buffer->GetGPUVirtualAddress() + from);
    const std::uint32_t stop = (t.descriptor.texture_clamp_u ? 1u : 0u) | (t.descriptor.texture_clamp_v ? 2u : 0u);
    const auto run = [&](SharpPass pass, std::uint32_t width, std::uint32_t height, SharpJob job) {
        job.width = static_cast<std::int32_t>(width);
        job.height = static_cast<std::int32_t>(height);
        job.clamp = stop;
        list->SetPipelineState(g.pipelines[static_cast<std::size_t>(pass)].Get());
        list->SetComputeRoot32BitConstants(0u, sizeof job / 4u, &job, 0u);
        list->Dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1u);
        D3D12_RESOURCE_BARRIER done{};
        done.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        done.UAV.pResource = g.scratch.Get();
        list->ResourceBarrier(1u, &done);
    };
    // Planes. The last three are for the helpers below.
    enum : std::uint32_t { Src, Lo, Structure, Grain, Strength, Two, Four, Extra, Enlarged, Numbers, SmallNumbers, T0, T1, T2, Planes };
    static_assert(Planes == kSharpPlanes && Grain == Structure + 1u);
    constexpr std::uint32_t kSpline = 0u, kMitchell = 2u, kAdd = 4u;
    const auto blur = [&](std::uint32_t p, std::uint32_t d, std::uint32_t width, std::uint32_t height, float sigma) {
        run(SharpPass::Blur, width, height, {.p = p, .d = T2, .f = {sigma}, .mode = 0u});
        run(SharpPass::Blur, width, height, {.p = T2, .d = d, .f = {sigma}, .mode = 1u});
    };
    const auto twice = [&](std::uint32_t p, std::uint32_t d, std::uint32_t width, std::uint32_t height, std::uint32_t kind) {
        run(SharpPass::Up, width * 2u, height, {.p = p, .d = T2, .mode = kind & kMitchell});
        run(SharpPass::Up, width * 2u, height * 2u, {.p = T2, .d = d, .mode = kind | 1u});
    };
    const auto to_full = [&](std::uint32_t p, std::uint32_t d, std::uint32_t kind) {   // (from the source's size; uses T1)
        if (steps == 2u) twice(p, T1, w, h, kind & kMitchell);
        twice(steps == 2u ? T1 : p, d, W / 2u, H / 2u, kind);
    };
    const auto smooth_lines = [&](std::uint32_t p, std::uint32_t d, std::uint32_t width, std::uint32_t height, float sigma, float taps, float low, float high) {
        run(SharpPass::Tensor, width, height, {.p = p, .d = T0});
        blur(T0, T0, width, height, sigma);
        run(SharpPass::Along, width, height, {.p = p, .q = T0, .d = d, .f = {taps, low, high}});
    };
    const auto enlarge = [&](std::uint32_t p, std::uint32_t d, std::uint32_t width, std::uint32_t height) {
        const std::uint32_t width2 = width * 2u, height2 = height * 2u;
        twice(p, Enlarged, width, height, kMitchell);
        blur(p, T0, width, height, 0.95f);
        run(SharpPass::Stats, width2, height2, {.p = Enlarged, .d = Numbers});
        run(SharpPass::Stats, width, height, {.p = T0, .d = SmallNumbers});
        run(SharpPass::Match, width2, height2, {.p = Numbers, .q = SmallNumbers, .d = T1});
        run(SharpPass::Vote, width2, height2, {.p = Enlarged, .q = T1, .r = p, .s = T0, .d = d});
        for (int i = 0; i < 3; ++i) {
            run(SharpPass::Differ, width, height, {.q = p, .r = d, .d = T1, .factor = 2u});
            twice(T1, d, width, height, kMitchell | kAdd);
        }
        run(SharpPass::Hold, width2, height2, {.p = p, .d = d, .factor = 2u});
    };

    run(SharpPass::Load, w, h, {.d = Src});
    if (alpha != 0u)
        for (int i = 0; i < 3; ++i) {
            run(SharpPass::Fill, w, h, {.p = Src, .d = T0});
            run(SharpPass::Fill, w, h, {.p = T0, .d = Src});
        }
    run(SharpPass::Recur, w, h, {.p = Src, .d = T0});
    blur(T0, T0, w, h, 1.0f);
    blur(Src, Lo, w, h, 0.8f);
    run(SharpPass::Split, w, h, {.p = Src, .q = T0, .r = Lo, .d = Structure});
    if (steps == 2u) {
        enlarge(Structure, Extra, w, h);
        smooth_lines(Extra, Two, w * 2u, h * 2u, 1.6f, 2.0f, 0.25f, 0.6f);
        enlarge(Two, Four, w * 2u, h * 2u);
    } else {
        enlarge(Structure, Four, w, h);
    }
    // The grain: enlarged so that shrunk again it is itself, and its own finer copies.
    blur(Grain, Strength, w, h, 1.5f);
    to_full(Grain, Extra, kSpline);
    run(SharpPass::Differ, w, h, {.p = Grain, .q = Grain, .r = Extra, .s = Strength, .d = T0, .f = {1.0f}, .mode = 1u, .factor = factor});
    to_full(T0, Extra, kSpline);
    if (steps == 2u) {
        run(SharpPass::Grain, w * 2u, h * 2u, {.q = Grain, .r = Strength, .d = T0});
        twice(T0, Two, w * 2u, h * 2u, kMitchell);
    }
    run(SharpPass::Join, W, H, {.p = Extra, .q = Grain, .r = Strength, .s = Two, .d = Four, .mode = steps == 2u ? 1u : 0u, .factor = factor});
    run(SharpPass::Differ, w, h, {.q = Src, .r = Four, .d = T0, .factor = factor});
    to_full(T0, Four, kSpline | kAdd);
    run(SharpPass::Hold, W, H, {.p = Src, .d = Four, .f = {0.1f}, .factor = factor});
    if (alpha == 1u) {
        run(SharpPass::Load, w, h, {.d = Lo, .mode = 1u});
        run(SharpPass::Load, w, h, {.d = Structure, .mode = 1u});
        for (int i = 0; i < 3; ++i) {
            to_full(Structure, Two, kSpline);
            run(SharpPass::Cover, w, h, {.p = Structure, .q = Lo, .r = Two, .d = Structure, .factor = factor});
        }
        if (steps == 2u) {
            twice(Structure, Extra, w, h, kSpline);
            smooth_lines(Extra, Enlarged, w * 2u, h * 2u, 2.0f, 3.0f, 0.2f, 0.5f);
            twice(Enlarged, Two, w * 2u, h * 2u, kSpline);
        } else {
            to_full(Structure, Two, kSpline);
        }
    } else if (alpha == 2u) {
        run(SharpPass::Load, w, h, {.d = Structure, .mode = 1u});
        to_full(Structure, Two, kMitchell);
    }
    run(SharpPass::Finish, W, H, {.p = Four, .q = Two, .d = Extra, .mode = alpha});
    const std::array<float, 10> gains = alpha == 1u ? coverage_gains(t, steps, levels) : [] { std::array<float, 10> one; one.fill(1.0f); return one; }();
    std::uint32_t plane = Extra, other = Enlarged;
    for (std::uint32_t level = 0u; level < levels; ++level) {
        if (level != 0u) {
            run(SharpPass::Half, W >> level, H >> level, {.p = plane, .d = other});
            std::swap(plane, other);
        }
        const D3D12_PLACED_SUBRESOURCE_FOOTPRINT &place = places[level];
        run(SharpPass::Pack, W >> level, H >> level, {.p = plane, .f = {gains[level]}, .row = place.Footprint.RowPitch / 4u,
                                                      .out_at = static_cast<std::uint32_t>(place.Offset / 4u)});
    }

    transition(list, g.out.Get(), g.out_state, D3D12_RESOURCE_STATE_COPY_SOURCE);
    g.out_state = D3D12_RESOURCE_STATE_COPY_SOURCE;
    D3D12_RESOURCE_BARRIER alias{};
    alias.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
    alias.Aliasing.pResourceAfter = image.image.Get();
    list->ResourceBarrier(1u, &alias);
    for (std::uint32_t level = 0u; level < levels; ++level) {
        D3D12_TEXTURE_COPY_LOCATION to{}, made{};
        to.pResource = image.image.Get();
        to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.SubresourceIndex = level;
        made.pResource = g.out.Get();
        made.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        made.PlacedFootprint = places[level];
        list->CopyTextureRegion(&to, 0u, 0u, 0u, &made, nullptr);
    }
    transition(list, image.image.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Format = kColorFormat;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Texture2D.MipLevels = levels;
    s.device->CreateShaderResourceView(image.image.Get(), &srv, srv_cpu(s, srv_index));
    t.sharp_bytes = image.block_size;
    t.sharp = std::move(image);
    t.sharp_srv = srv_index;
    t.sharp_state = SharpState::Ready;
    t.sharp_filled = clear != 0u;
    g.bytes += t.sharp_bytes;
    ++g.alive;
    ++g.made;
    return SharpResult::Made;
}

// The time the last work of this frame slot took (its fence has passed). A slower card gets pauses
// between the pictures with such work; one that is much too slow keeps the game's own textures.
void read_sharp_time(Dx12Sharp &g, std::size_t slot) noexcept {
    const std::uint32_t work = std::exchange(g.timed_work[slot], 0u);
    const std::uint64_t from = g.times[slot * 2u], to = g.times[slot * 2u + 1u];
    if (work < kSharpWorkAPicture || to <= from) return;
    const double us = static_cast<double>(to - from) * 1e6 / static_cast<double>(g.ticks_per_second) * kSharpWorkAPicture / work;
    g.least_us = g.timed == 0u ? us : std::min(g.least_us, us);
    g.pause = static_cast<std::uint32_t>(std::min(g.least_us / 5000.0, 10.0));
    if (++g.timed != 4u && g.timed != 8u) return;
    const bool slow = g.least_us > kSharpSlowUs;
    if (g.timed == 8u && !slow) return;
    std::fprintf(stderr, "[sharp] %.1f ms for a picture's work%s\n", g.least_us / 1000.0,
                 !slow ? "" : g.timed == 4u ? ": slow, measured again later" : ": too slow, no more copies");
    if (slow && g.timed == 4u) g.rest = 600u;   // (another program, or a card still asleep)
    if (slow && g.timed == 8u) g.failed = true;
}

// Before the draws of a picture: some of the textures that wait, after their originals' own upload.
void record_sharp_textures(Dx12GeState &s, Dx12FrameResources &frame) noexcept {
    Dx12Sharp &g = s.sharp;
    if (g.queue.empty() || s.replaying) return;
    if (!ensure_sharp_textures(s)) { g.queue.clear(); return; }
    const auto slot = static_cast<std::uint32_t>(&frame - s.frames.data());
    read_sharp_time(g, slot);
    if (g.failed) { g.queue.clear(); return; }
    if (g.rest != 0u) { --g.rest; return; }
    const UINT64 limit = sharp_memory_limit(s);
    if (g.bytes > kSharpKeep)   // gone from sight for some 30 seconds
        for (auto &[key, texture] : s.textures)
            if (texture.sharp.image && texture.last_used_epoch + 900u < s.frame_epoch) drop_sharp_texture(s, texture);
    const std::uint32_t made = g.made;
    s.list->EndQuery(g.clock.Get(), D3D12_QUERY_TYPE_TIMESTAMP, slot * 2u);
    std::size_t taken = 0u;
    std::uint32_t work = 0u;
    try {
        for (; taken < g.queue.size() && work < kSharpWorkAPicture; ++taken) {
            const auto found = s.textures.find(g.queue[taken]);
            if (found == s.textures.end() || found->second.sharp_state != SharpState::Waiting) continue;   // rewritten or gone since
            Dx12Texture &t = found->second;
            const UINT64 next = UINT64{std::min(kSharpPlane, t.width * t.height * 16u)} * 16u / 3u;   // with its levels, about
            while (g.bytes + next > limit) {   // the copy not drawn for longest; it comes back when it is drawn again
                Dx12Texture *oldest = nullptr;
                for (auto &[key, texture] : s.textures)
                    if (texture.sharp.image && texture.last_used_epoch + 2u < s.frame_epoch &&
                        (oldest == nullptr || texture.last_used_epoch < oldest->last_used_epoch)) oldest = &texture;
                if (oldest == nullptr) break;
                drop_sharp_texture(s, *oldest);
            }
            if (g.bytes + next > limit) break;   // (all of it is on the screen: these wait)
            const SharpResult result = record_sharp_texture(s, frame, t);
            if (result == SharpResult::Later) break;
            if (result == SharpResult::Refused) { t.sharp_state = SharpState::Refused; continue; }
            if (result == SharpResult::NoRoom) {
                g.failed = true;
                std::fprintf(stderr, "[sharp] no more room on the card after %u copies\n", g.made);
                break;
            }
            work += std::clamp(t.width * t.height * 16u, kSharpWorkAPicture / 8u, kSharpPlane);   // (a small one has as many passes)
        }
    } catch (...) {
    }
    s.list->EndQuery(g.clock.Get(), D3D12_QUERY_TYPE_TIMESTAMP, slot * 2u + 1u);
    if (g.made != made) {
        s.list->ResolveQueryData(g.clock.Get(), D3D12_QUERY_TYPE_TIMESTAMP, slot * 2u, 2u, g.clock_result.Get(), slot * 2u * sizeof(std::uint64_t));
        g.timed_work[slot] = work;
        g.rest = g.pause;
    }
    g.queue.erase(g.queue.begin(), g.queue.begin() + static_cast<std::ptrdiff_t>(std::min(taken, g.queue.size())));
}
