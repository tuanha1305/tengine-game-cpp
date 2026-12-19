#include <te/vfx/vfx.h>

#include "compiled/vfx_composite_frag.glsl.h"
#include "compiled/vfx_composite_frag.msl.h"
#include "compiled/vfx_composite_frag.spv.h"
#include "compiled/vfx_composite_vert.glsl.h"
#include "compiled/vfx_composite_vert.msl.h"
#include "compiled/vfx_composite_vert.spv.h"
#include "compiled/vfx_frag.glsl.h"
#include "compiled/vfx_frag.msl.h"
#include "compiled/vfx_frag.spv.h"
#include "compiled/vfx_mesh_vert.glsl.h"
#include "compiled/vfx_mesh_vert.msl.h"
#include "compiled/vfx_mesh_vert.spv.h"
#include "compiled/vfx_vert.glsl.h"
#include "compiled/vfx_vert.msl.h"
#include "compiled/vfx_vert.spv.h"

#include <te/core/jobs/job_system.h>
#include <te/core/log.h>
#include <te/core/math/math.h>
#include <te/core/time.h>
#include <te/resource/asset_views.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace te::vfx {

using namespace rhi;
using resource::AssetId;
using resource::kInvalidAssetId;
using resource::kVfxCurveSamples;
using resource::kVfxDynParams;
using resource::kVfxNoCurve;
using resource::kVfxNoParent;
using resource::VfxBillboard;
using resource::VfxBind;
using resource::VfxBlend;
using resource::VfxDynTarget;
using resource::VfxEase;
using resource::VfxEmitterData;
using resource::VfxForce;
using resource::VfxForceType;
using resource::VfxKillType;
using resource::VfxNodeData;
using resource::VfxParamType;
using resource::VfxRenderMode;
using resource::VfxShape;
using resource::VfxTrigger;

namespace {

constexpr f32 kMaxInstanceSpeed = 50.0f; // m/s: van toc instance toi da cho inherit
constexpr u32 kTrailMax = 8;             // diem duoi moi hat
constexpr u32 kMaxNodes = 16;            // node (emitter) moi hieu ung o runtime (asset cho phep 64, cooker gioi han 16)
constexpr u32 kMaxChildren = 8;          // node con truc tiep cua 1 node
constexpr u32 kMaxEffects = 256;
constexpr u32 kBatchQuad = 0, kBatchMesh = 1, kBatchNoDepth = 2; // kind = loai | NoDepth
constexpr f32 kPrewarmStep = 1.0f / 30.0f;
constexpr f32 kInfiniteLife = 1.0e9f;
constexpr f32 kNoDepthSoft = 1.0e6f; // |soft| >= 1e5: shader half-res bo depth test (xem vfx.frag)
constexpr u32 kRingMaxSegments = 64;

Span<const u8> pickBlob(Backend b, Span<const u8> spv, Span<const u8> msl, Span<const u8> glsl) {
    return b == Backend::Metal ? msl : b == Backend::Gles3 ? glsl : spv;
}

struct FrameUbo {
    float4x4 viewProj;
    float4 params; // x = near, y = co depth, z/w = 1/w, 1/h cua RT dang ve
};
struct QuadVertex {
    f32 x, y, z, u, v;
    u32 color;
    f32 soft;
};
static_assert(sizeof(QuadVertex) == 28);
struct MeshInstanceData {
    float4 row0, row1, row2;
    u32 color;
    f32 u, v, soft;
};
static_assert(sizeof(MeshInstanceData) == 64);

// xorshift32: moi node 1 trang thai -> ket qua khong phu thuoc so thread
struct Rng {
    u32 s = 2463534242u;
    u32 next() noexcept {
        u32 x = s;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        s = x ? x : 2463534242u;
        return s;
    }
    f32 unit() noexcept { return static_cast<f32>(next() >> 8) * (1.0f / 16777216.0f); } // [0, 1)
    f32 range(f32 a, f32 b) noexcept { return a + (b - a) * unit(); }
    f32 symmetric() noexcept { return unit() * 2.0f - 1.0f; }
    float3 range3(float3 a, float3 b) noexcept { return float3(range(a.x, b.x), range(a.y, b.y), range(a.z, b.z)); }
    float3 range3Uniform(float3 a, float3 b) noexcept { // 1 so ngau nhien cho ca 3 truc
        const f32 u = unit();
        return float3(a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * u, a.z + (b.z - a.z) * u);
    }
};

inline float4 unpackColor(u32 c) noexcept {
    return float4(static_cast<f32>(c & 0xFFu), static_cast<f32>((c >> 8) & 0xFFu), static_cast<f32>((c >> 16) & 0xFFu),
                  static_cast<f32>(c >> 24)) *
           (1.0f / 255.0f);
}
inline u32 packColor(float4 c) noexcept {
    const u32 r = static_cast<u32>(saturate(c.x) * 255.0f + 0.5f), g = static_cast<u32>(saturate(c.y) * 255.0f + 0.5f);
    const u32 b = static_cast<u32>(saturate(c.z) * 255.0f + 0.5f), a = static_cast<u32>(saturate(c.w) * 255.0f + 0.5f);
    return r | (g << 8) | (b << 16) | (a << 24);
}
inline float4 mulColor(float4 a, float4 b) noexcept { return float4(a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w); }
inline float4 lutSample(const u32* lut, f32 t) noexcept {
    const f32 f = saturate(t) * 7.0f;
    const u32 i = static_cast<u32>(f);
    const u32 j = i < 7 ? i + 1 : 7;
    const f32 k = f - static_cast<f32>(i);
    const float4 a = unpackColor(lut[i]), b = unpackColor(lut[j]);
    return float4(lerp(a.x, b.x, k), lerp(a.y, b.y, k), lerp(a.z, b.z, k), lerp(a.w, b.w, k));
}
inline float3 anyPerp(float3 n) noexcept {
    const float3 a = abs(n.x) < 0.9f ? float3::unitX() : float3::unitY();
    return normalize(cross(n, a));
}
// Huong ngau nhien trong non goc spread (rad) quanh axis (chuan hoa)
inline float3 coneDir(Rng& rng, float3 axis, f32 spreadRad) noexcept {
    if (spreadRad <= 0.0f) return axis;
    const f32 cosMax = cos(spreadRad);
    const f32 z = lerp(cosMax, 1.0f, rng.unit());
    const f32 r = sqrt(max(0.0f, 1.0f - z * z));
    const f32 phi = rng.unit() * 2.0f * kPi;
    const float3 t = anyPerp(axis), b = cross(axis, t);
    return normalize(axis * z + t * (r * cos(phi)) + b * (r * sin(phi)));
}
inline float3 sphereDir(Rng& rng) noexcept {
    const f32 z = rng.symmetric();
    const f32 r = sqrt(max(0.0f, 1.0f - z * z));
    const f32 phi = rng.unit() * 2.0f * kPi;
    return float3(r * cos(phi), z, r * sin(phi));
}
// Quaternion xoay a -> b (ca hai chuan hoa)
inline quat rotationBetween(float3 a, float3 b) noexcept {
    const f32 d = dot(a, b);
    if (d > 0.999999f) return quat::identity();
    if (d < -0.999999f) return quat::fromAxisAngle(anyPerp(a), kPi);
    const float3 c = cross(a, b);
    return normalize(quat(c.x, c.y, c.z, 1.0f + d));
}
inline float3 mul3(float3 a, float3 b) noexcept { return float3(a.x * b.x, a.y * b.y, a.z * b.z); }
inline float3 div3(float3 a, float3 b) noexcept {
    return float3(a.x / (abs(b.x) > 1e-6f ? b.x : 1e-6f), a.y / (abs(b.y) > 1e-6f ? b.y : 1e-6f), a.z / (abs(b.z) > 1e-6f ? b.z : 1e-6f));
}
inline float3 lerp3(float3 a, float3 b, f32 t) noexcept { return a + (b - a) * t; }

// Ham ease (Effekseer Easing3Type)
f32 easeT(VfxEase e, f32 t) noexcept {
    t = saturate(t);
    switch (e) {
    case VfxEase::InQuad: return t * t;
    case VfxEase::OutQuad: return 1.0f - (1.0f - t) * (1.0f - t);
    case VfxEase::InOutQuad: return t < 0.5f ? 2.0f * t * t : 1.0f - 2.0f * (1.0f - t) * (1.0f - t);
    case VfxEase::InCubic: return t * t * t;
    case VfxEase::OutCubic: {
        const f32 u = 1.0f - t;
        return 1.0f - u * u * u;
    }
    case VfxEase::InOutCubic: {
        if (t < 0.5f) return 4.0f * t * t * t;
        const f32 u = 2.0f - 2.0f * t;
        return 1.0f - u * u * u * 0.5f;
    }
    case VfxEase::InQuart: return t * t * t * t;
    case VfxEase::OutQuart: {
        const f32 u = 1.0f - t;
        return 1.0f - u * u * u * u;
    }
    case VfxEase::InOutQuart: {
        if (t < 0.5f) return 8.0f * t * t * t * t;
        const f32 u = 2.0f - 2.0f * t;
        return 1.0f - u * u * u * u * 0.5f;
    }
    case VfxEase::InBack: {
        const f32 c = 1.70158f;
        return t * t * ((c + 1.0f) * t - c);
    }
    case VfxEase::OutBack: {
        const f32 c = 1.70158f, u = t - 1.0f;
        return 1.0f + u * u * ((c + 1.0f) * u + c);
    }
    case VfxEase::InOutBack: {
        const f32 c = 1.70158f * 1.525f;
        if (t < 0.5f) {
            const f32 u = 2.0f * t;
            return 0.5f * (u * u * ((c + 1.0f) * u - c));
        }
        const f32 u = 2.0f * t - 2.0f;
        return 0.5f * (u * u * ((c + 1.0f) * u + c) + 2.0f);
    }
    case VfxEase::OutBounce: {
        const f32 n = 7.5625f, d = 2.75f;
        if (t < 1.0f / d) return n * t * t;
        if (t < 2.0f / d) {
            t -= 1.5f / d;
            return n * t * t + 0.75f;
        }
        if (t < 2.5f / d) {
            t -= 2.25f / d;
            return n * t * t + 0.9375f;
        }
        t -= 2.625f / d;
        return n * t * t + 0.984375f;
    }
    case VfxEase::InOutSine: return 0.5f - 0.5f * cos(t * kPi);
    case VfxEase::Linear:
    default: return t;
    }
}
inline f32 curveSample(const f32* c, f32 t) noexcept { // 16 mau, noi suy tuyen tinh
    if (!c) return 0.0f;
    const f32 f = saturate(t) * static_cast<f32>(kVfxCurveSamples - 1);
    const u32 i = static_cast<u32>(f);
    const u32 j = i + 1 < kVfxCurveSamples ? i + 1 : kVfxCurveSamples - 1;
    return lerp(c[i], c[j], f - static_cast<f32>(i));
}
inline float3 curveSample3(const f32* c, f32 t) noexcept {
    return float3(curveSample(c, t), curveSample(c + kVfxCurveSamples, t), curveSample(c + 2 * kVfxCurveSamples, t));
}
// Nhieu gia tri 3D re (hash luoi + noi suy tuyen tinh) cho Turbulence: tra vector trong [-1, 1]^3
inline f32 hash01(i32 x, i32 y, i32 z, u32 salt) noexcept {
    u32 h = static_cast<u32>(x) * 73856093u ^ static_cast<u32>(y) * 19349663u ^ static_cast<u32>(z) * 83492791u ^ salt * 2654435761u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return static_cast<f32>(h >> 8) * (1.0f / 16777216.0f);
}
float3 valueNoise3(float3 p) noexcept {
    const f32 fx = std::floor(p.x), fy = std::floor(p.y), fz = std::floor(p.z);
    const i32 x = static_cast<i32>(fx), y = static_cast<i32>(fy), z = static_cast<i32>(fz);
    const f32 tx = p.x - fx, ty = p.y - fy, tz = p.z - fz;
    f32 out[3];
    for (u32 c = 0; c < 3; ++c) {
        f32 v[8];
        for (u32 k = 0; k < 8; ++k)
            v[k] = hash01(x + static_cast<i32>(k & 1u), y + static_cast<i32>((k >> 1) & 1u), z + static_cast<i32>(k >> 2), c + 1u) * 2.0f - 1.0f;
        const f32 a = lerp(lerp(v[0], v[1], tx), lerp(v[2], v[3], tx), ty);
        const f32 b = lerp(lerp(v[4], v[5], tx), lerp(v[6], v[7], tx), ty);
        out[c] = lerp(a, b, tz);
    }
    return float3(out[0], out[1], out[2]);
}

// Khung toa do (vi tri + xoay + scale)
struct Frame {
    float3 pos;
    quat q;
    float3 scale{1.0f, 1.0f, 1.0f};
};
inline float3 frameToWorld(const Frame& f, float3 local) noexcept { return f.pos + rotate(f.q, mul3(local, f.scale)); }
inline float3 worldToFrame(const Frame& f, float3 world) noexcept { return div3(rotate(conjugate(f.q), world - f.pos), f.scale); }
inline float3 worldDirToFrame(const Frame& f, float3 dirWorld) noexcept { return div3(rotate(conjugate(f.q), dirWorld), f.scale); }
inline quat eulerDeg(float3 rDeg) noexcept { return quat::fromEulerYXZ(radians(rDeg.x), radians(rDeg.y), radians(rDeg.z)); }

// Mot hat (AoS 1 struct/hat; node co cay cha-con nen can khung cha + bo dem sinh con)
struct Particle {
    float3 p, v, a;     // vi tri tham so: PVA gia tri/van toc/gia toc; Easing: p = dau, v = cuoi; Curve: p = goc cong them
    float3 r, rv, ra;   // xoay (do)
    float3 s, sv, sa;   // scale (he so)
    f32 age = 0.0f, life = 1.0f;
    f32 size0 = 1.0f;   // size legacy (nhan vao scale)
    u32 seed = 0, uid = 0;
    u32 parentUid = 0, parentIdx = ~0u; // hat cha (node cha); ~0u = khong (goc hoac cha da chet)
    Frame snap;         // khung cha luc sinh (WhenCreating) / khung cuoi cua cha khi cha chet
    Frame world;        // khung world sau khi tinh (cache moi frame)
    f32 cNext[kMaxChildren] = {};  // thoi diem sinh con ke tiep (theo tuoi) cho tung node con
    f32 cAcc[kMaxChildren] = {};   // bo dem rate (LegacyRate) cho node con
    u16 cCount[kMaxChildren] = {}; // so lan da sinh cho node con
    u16 childAlive = 0;            // so hat con con song
    u8 cBurst = 0;                 // bit: node con slot j da burst (LegacyRate)
};
struct Trail {
    float3 pts[kTrailMax];
    f32 time[kTrailMax];
    float3 last;
    u8 count = 0, head = 0;
};

} // namespace

struct VfxSystem::Impl {
    VfxSystem* owner = nullptr;
    Device* dev = nullptr;
    resource::ResourceSystem* res = nullptr;
    VfxConfig cfg;
    VfxSoundFn soundFn = nullptr;
    void* soundUser = nullptr;

    struct Effect {
        AssetId id = kInvalidAssetId;
        Vector<u8> blob{systemAllocator(), MemTag::Vfx};
        char name[48] = {};
        u32 emitterCount = 0;
        f32 boundsRadius = 1.0f;
        f32 duration = 0.0f;
        u16 gen = 1;
        bool alive = false;
        Vector<VfxNodeData> nodes{systemAllocator(), MemTag::Vfx}; // asset khong co -> mac dinh (XML cu)
        const VfxEmitterData* emitters = nullptr;                   // tro vao blob
        const f32* curves = nullptr;
        u32 curveCount = 0;
        u8 childCount[kMaxNodes] = {};
        u8 children[kMaxNodes][kMaxChildren] = {};
        u8 childSlot[kMaxNodes] = {}; // chi so cua node trong danh sach con cua cha
        const f32* curve(u16 i) const noexcept { return i == kVfxNoCurve || static_cast<u32>(i) + 3u > curveCount ? nullptr : curves + static_cast<usize>(i) * kVfxCurveSamples; }
    };
    Vector<Effect> effects{systemAllocator(), MemTag::Vfx};

    // Trang thai 1 node cua 1 instance: rng rieng -> sim doc lap (job theo instance)
    struct NodeState {
        u32 nodeIndex = 0;
        Rng rng;
        f32 time = 0.0f, spawnAcc = 0.0f, nextGen = 0.0f;
        u32 burstCycle = ~0u, generated = 0, nextUid = 1;
        bool emitting = true, throttled = false, started = false, stopped = false, soundDone = false, killAll = false, burstDone = false;
        u32 texIdx = 0, meshIdx = ~0u;
        f32 fill = 0.0f;
        Vector<Particle> parts{systemAllocator(), MemTag::Vfx};
        Vector<Trail> trails{systemAllocator(), MemTag::Vfx}; // chi node Trail (song song parts)
        Vector<u32> order{systemAllocator(), MemTag::Vfx};    // sap xep khi ve
        Vector<VfxSoundEvent> sounds{systemAllocator(), MemTag::Vfx};
        u32 count() const noexcept { return static_cast<u32>(parts.size()); }
        void reset() {
            time = spawnAcc = nextGen = 0.0f;
            burstCycle = ~0u;
            generated = 0;
            nextUid = 1;
            emitting = true;
            throttled = started = stopped = soundDone = killAll = burstDone = false;
            fill = 0.0f;
            parts.clear();
            trails.clear();
            sounds.clear();
        }
        void kill(u32 i, bool trail) {
            const u32 last = count() - 1;
            if (i != last) {
                parts[i] = parts[last];
                if (trail) trails[i] = trails[last];
            }
            parts.popBack();
            if (trail) trails.popBack();
        }
    };
    Vector<NodeState*> nodePool{systemAllocator(), MemTag::Vfx}; // tat ca da cap phat
    Vector<NodeState*> freeNodes{systemAllocator(), MemTag::Vfx};

    struct Instance {
        u32 effect = 0; // index effects
        float3 pos, prevPos, vel;
        quat q;
        f32 yaw = 0.0f, scale = 1.0f;
        f32 distance = 0.0f;
        f32 time = 0.0f;
        f32 params[kVfxDynParams] = {1.0f, 1.0f, 1.0f, 1.0f};
        float3 target;
        u32 triggers = 0; // bit k-1 = External k
        u16 gen = 1;
        bool alive = false, stopping = false, culled = false, hasPrev = false, hasTarget = false;
        u32 nodeCount = 0;
        NodeState* nodes[kMaxNodes] = {};
        Frame frame() const noexcept { return Frame{pos, q, float3(scale, scale, scale)}; }
    };
    Vector<Instance> instances{systemAllocator(), MemTag::Vfx};
    Vector<u32> drawOrder{systemAllocator(), MemTag::Vfx};
    Vector<u32> live{systemAllocator(), MemTag::Vfx};

    // camera
    renderer::SceneCamera cam;
    bool hasCam = false;
    u32 viewW = 1280, viewH = 720;
    float4x4 viewProj;
    float3 camRight{1, 0, 0}, camUp{0, 1, 0}, camFwd{0, 0, -1}, camPos;
    f32 focalPx = 720.0f, nearZ = 0.1f;
    float4 planes[5];
    u32 planeCount = 0;

    // du lieu ve CPU
    Vector<QuadVertex> quadVerts{systemAllocator(), MemTag::Vfx};
    Vector<MeshInstanceData> meshInst{systemAllocator(), MemTag::Vfx};
    struct Batch {
        u32 kind = 0, tex = 0, mesh = 0, first = 0, count = 0;
    };
    Vector<Batch> batches{systemAllocator(), MemTag::Vfx};
    f32 throttle = 1.0f;
    f32 lastFill = 0.0f;
    bool halfActive = false;
    Rng seedRng;

    // GPU
    struct Upload {
        BufferHandle staging;
        TextureHandle tex;
        u32 mip = 0;
    };
    struct Texture {
        AssetId id = kInvalidAssetId;
        TextureHandle tex;
        BindGroupHandle group;
        bool failed = false;
    };
    struct Mesh {
        AssetId id = kInvalidAssetId;
        BufferHandle vb, ib;
        IndexFormat indexFormat = IndexFormat::U16;
        u32 indexCount = 0, stride = 16;
        float3 posOffset, posScale{1, 1, 1};
        f32 radius = 1.0f;
        bool failed = false;
    };
    Vector<Texture> textures{systemAllocator(), MemTag::Vfx};
    Vector<Mesh> meshes{systemAllocator(), MemTag::Vfx};
    Vector<Upload> uploads{systemAllocator(), MemTag::Vfx};
    ShaderHandle vsQuad, vsMesh, fs, vsComp, fsComp;
    BindGroupLayoutHandle layoutUbo, layoutTex;
    SamplerHandle sampler, samplerNearest;
    PipelineHandle psoQuad[2][2], psoComposite; // [target: 0 swapchain + depth, 1 RT half-res][0 depth test, 1 khong]
    u32 overlaySamples = 1;                     // MSAA cua pass chinh (pipeline target 0 phai khop SceneRenderTarget::sampleCount)
    struct MeshPso {
        u32 stride = 0;
        PipelineHandle pso[2][2];
    };
    Vector<MeshPso> meshPsos{systemAllocator(), MemTag::Vfx};
    struct Slot {
        BufferHandle vb, inst, ubo;
        BindGroupHandle groupFull, groupHalf;
    };
    Vector<Slot> slots{systemAllocator(), MemTag::Vfx};
    u32 slot = 0;
    BufferHandle quadIb;
    u64 uboStride = 256;
    TextureHandle halfRt;
    u32 halfW = 0, halfH = 0;
    BindGroupHandle halfGroup;
    TextureHandle dummyDepth;
    BindGroupHandle dummyDepthGroup;
    TextureHandle depthBound;
    BindGroupHandle depthGroup;
    bool gpu = false;
    bool prepared = false;
    Format targetFormat = Format::BGRA8_UNORM;

    // ----- handle -----
    static u32 idxOf(u32 v) noexcept { return (v & 0xFFFFu) - 1u; }
    static u16 genOf(u32 v) noexcept { return static_cast<u16>(v >> 16); }
    static u32 makeHandle(u32 idx, u16 gen) noexcept { return (static_cast<u32>(gen) << 16) | (idx + 1u); }
    u32 effectIndex(EffectHandle h) const noexcept {
        if (!h.isValid()) return ~0u;
        const u32 i = idxOf(h.value);
        return i < effects.size() && effects[i].alive && effects[i].gen == genOf(h.value) ? i : ~0u;
    }
    u32 instanceIndex(VfxInstance h) const noexcept {
        if (!h.isValid()) return ~0u;
        const u32 i = idxOf(h.value);
        return i < instances.size() && instances[i].alive && instances[i].gen == genOf(h.value) ? i : ~0u;
    }
    NodeState* acquireNode() {
        if (!freeNodes.empty()) {
            NodeState* e = freeNodes[freeNodes.size() - 1];
            freeNodes.popBack();
            e->reset();
            return e;
        }
        NodeState* e = systemAllocator().create<NodeState>(MemTag::Vfx);
        if (e) nodePool.pushBack(e);
        return e;
    }
    void releaseInstance(Instance& in) {
        for (u32 k = 0; k < in.nodeCount; ++k) {
            if (in.nodes[k]) freeNodes.pushBack(in.nodes[k]);
            in.nodes[k] = nullptr;
        }
        in.nodeCount = 0;
        in.alive = false;
        in.gen = static_cast<u16>(in.gen + 1u);
        if (in.gen == 0) in.gen = 1;
    }

    // ----- tham so dong / trigger -----
    static f32 dynMul(const Instance& in, const VfxNodeData& nd, VfxDynTarget target) noexcept {
        f32 m = 1.0f;
        for (u32 i = 0; i < kVfxDynParams; ++i) {
            const u8 b = nd.dynBind[i];
            if (!b || static_cast<VfxDynTarget>(b >> 4) != target) continue;
            const u32 idx = static_cast<u32>(b & 0xFu);
            if (idx == 0 || idx > kVfxDynParams) continue;
            m *= in.params[idx - 1];
        }
        return m;
    }
    static bool triggerMet(const Instance& in, u8 trig) noexcept {
        if (trig >= static_cast<u8>(VfxTrigger::External1) && trig <= static_cast<u8>(VfxTrigger::External4)) return ((in.triggers >> (trig - 1u)) & 1u) != 0;
        return false; // None; ParentRemoved xu ly rieng khi cha chet
    }

    // Khung "cha" cua hat theo kieu bam: NotBind = instance; WhenCreating = snap; Always = khung world cua hat cha (hoac snap
    // neu cha da chet; node goc = instance)
    Frame parentFrame(const Instance& in, const Particle& pt, const VfxNodeData& nd) const noexcept {
        const Frame inst = in.frame();
        const bool root = nd.parent == kVfxNoParent;
        const Particle* par = nullptr;
        if (!root && pt.parentIdx != ~0u) {
            const NodeState* pn = in.nodes[nd.parent];
            if (pn && pt.parentIdx < pn->count() && pn->parts[pt.parentIdx].uid == pt.parentUid) par = &pn->parts[pt.parentIdx];
        }
        auto pick = [&](u8 bind) -> const Frame& {
            if (bind == static_cast<u8>(VfxBind::NotBind)) return inst;
            if (bind == static_cast<u8>(VfxBind::Always)) {
                if (root) return inst;
                return par ? par->world : pt.snap;
            }
            return pt.snap; // WhenCreating
        };
        Frame f;
        f.pos = pick(nd.bindPos).pos;
        f.q = pick(nd.bindRot).q;
        f.scale = pick(nd.bindScale).scale;
        return f;
    }

    // Vi tri/xoay/scale cuc bo cua hat tai thoi diem hien tai
    static float3 localPos(const Effect& ef, const VfxNodeData& nd, const Particle& pt, f32 t) noexcept {
        switch (static_cast<VfxParamType>(nd.pos.type)) {
        case VfxParamType::Easing: return lerp3(pt.p, pt.v, easeT(static_cast<VfxEase>(nd.pos.ease), t));
        case VfxParamType::Curve: {
            const f32* c = ef.curve(nd.pos.curve);
            return c ? pt.p + curveSample3(c, t) : pt.p;
        }
        default: return pt.p;
        }
    }
    static float3 localRotDeg(const Effect& ef, const VfxNodeData& nd, const Particle& pt, f32 t) noexcept {
        switch (static_cast<VfxParamType>(nd.rot.type)) {
        case VfxParamType::Easing: return lerp3(pt.r, pt.rv, easeT(static_cast<VfxEase>(nd.rot.ease), t));
        case VfxParamType::Curve: {
            const f32* c = ef.curve(nd.rot.curve);
            return c ? pt.r + curveSample3(c, t) : pt.r;
        }
        default: return pt.r;
        }
    }
    static float3 localScale(const Effect& ef, const VfxNodeData& nd, const Particle& pt, f32 t) noexcept {
        switch (static_cast<VfxParamType>(nd.scale.type)) {
        case VfxParamType::Curve: {
            const f32* c = ef.curve(nd.scale.curve);
            return c ? mul3(pt.s, curveSample3(c, t)) : pt.s;
        }
        case VfxParamType::PVA: return pt.s;
        default: return lerp3(pt.s, pt.sv, easeT(static_cast<VfxEase>(nd.scale.ease), t)); // Easing (None -> Easing tuyen tinh luc sinh)
        }
    }
    void updateWorld(const Instance& in, const Effect& ef, const VfxNodeData& nd, Particle& pt) const noexcept {
        const Frame f = parentFrame(in, pt, nd);
        const f32 t = pt.age / pt.life;
        pt.world.pos = frameToWorld(f, localPos(ef, nd, pt, t));
        pt.world.q = normalize(f.q * eulerDeg(localRotDeg(ef, nd, pt, t)));
        pt.world.scale = mul3(f.scale, localScale(ef, nd, pt, t));
    }
    void computeWorld(const Instance& in, NodeState& ns, const VfxNodeData& nd, const Effect& ef) const noexcept {
        for (Particle& pt : ns.parts) updateWorld(in, ef, nd, pt);
    }

    // ----- sinh hat -----
    // Sinh n hat cua node k; parentIdx/parentUid = hat cha (hoac ~0u = instance); parentWorld = khung cha hien tai
    void spawnParticles(Instance& in, u32 k, u32 n, u32 parentIdx, u32 parentUid, const Frame& parentWorld) {
        const Effect& ef = effects[in.effect];
        NodeState& ns = *in.nodes[k];
        const VfxEmitterData& ed = ef.emitters[k];
        const VfxNodeData& nd = ef.nodes[k];
        const bool trail = ed.renderMode == static_cast<u8>(VfxRenderMode::Trail);
        if (!((nd.lodMask >> cfg.qualityTier) & 1u)) return;
        const f32 spreadRad = radians(ed.spread);
        const f32 speedMul = dynMul(in, nd, VfxDynTarget::Speed);
        const f32 lifeMul = dynMul(in, nd, VfxDynTarget::Life);
        const f32 scaleMul = dynMul(in, nd, VfxDynTarget::Scale);
        const f32 lengthMul = dynMul(in, nd, VfxDynTarget::Length);
        const float3 emitAxis = normalize(lengthSq(ed.direction) > 1e-8f ? ed.direction : float3::unitY());
        // khung sinh = khung cha hien tai; Aim: xoay them de truc phat (emitAxis) huong ve muc tieu
        Frame snap = parentWorld;
        if ((nd.flags & resource::VfxNode_Aim) && in.hasTarget) {
            const float3 toT = worldDirToFrame(parentWorld, in.target - parentWorld.pos);
            if (lengthSq(toT) > 1e-6f) snap.q = normalize(snap.q * rotationBetween(emitAxis, normalize(toT)));
        }
        NodeState* pn = nd.parent == kVfxNoParent ? nullptr : in.nodes[nd.parent];
        for (u32 c = 0; c < n; ++c) {
            if (ns.count() >= ed.maxParticles) break;
            Particle pt;
            float3 p;
            float3 dir = emitAxis;
            switch (static_cast<VfxShape>(ed.shape)) {
            case VfxShape::Sphere: {
                const float3 d = sphereDir(ns.rng);
                const f32 r = (ed.flags & resource::VfxFlag_Shell) ? ed.shapeRadius : ed.shapeRadius * std::cbrt(ns.rng.unit());
                p = d * r;
                dir = coneDir(ns.rng, d, spreadRad);
                break;
            }
            case VfxShape::Circle: {
                const f32 phi = ns.rng.unit() * 2.0f * kPi;
                const f32 r = (ed.flags & resource::VfxFlag_Shell) ? ed.shapeRadius : ed.shapeRadius * sqrt(ns.rng.unit());
                p = float3(cos(phi) * r, 0.0f, sin(phi) * r);
                dir = coneDir(ns.rng, emitAxis, spreadRad);
                break;
            }
            case VfxShape::Cone: {
                const f32 phi = ns.rng.unit() * 2.0f * kPi;
                const f32 r = ed.shapeRadius * sqrt(ns.rng.unit());
                const float3 tt = anyPerp(emitAxis), b = cross(emitAxis, tt);
                p = tt * (cos(phi) * r) + b * (sin(phi) * r);
                dir = coneDir(ns.rng, emitAxis, spreadRad);
                break;
            }
            case VfxShape::Box:
                p = float3(ns.rng.symmetric() * ed.shapeExtents.x, ns.rng.symmetric() * ed.shapeExtents.y, ns.rng.symmetric() * ed.shapeExtents.z);
                dir = coneDir(ns.rng, emitAxis, spreadRad);
                break;
            case VfxShape::Point:
            default: dir = coneDir(ns.rng, emitAxis, spreadRad); break;
            }
            const f32 speed = ns.rng.range(ed.speedMin, ed.speedMax) * speedMul;
            float3 v = dir * speed;
            if ((ed.flags & resource::VfxFlag_InheritVelocity) && nd.parent == kVfxNoParent)
                v = v + worldDirToFrame(snap, in.vel * ed.inheritVelocity); // van toc instance (world) -> khung
            // --- vi tri ---
            switch (static_cast<VfxParamType>(nd.pos.type)) {
            case VfxParamType::PVA:
                pt.p = p + ns.rng.range3(nd.pos.aMin, nd.pos.aMax);
                pt.v = v + ns.rng.range3(nd.pos.bMin, nd.pos.bMax);
                pt.a = ns.rng.range3(nd.pos.cMin, nd.pos.cMax);
                break;
            case VfxParamType::Easing:
                pt.p = p + ns.rng.range3(nd.pos.aMin, nd.pos.aMax);
                pt.v = p + ns.rng.range3(nd.pos.bMin, nd.pos.bMax);
                break;
            case VfxParamType::Curve: pt.p = p + ns.rng.range3(nd.pos.aMin, nd.pos.aMax); break;
            default:
                pt.p = p;
                pt.v = v;
                break;
            }
            // --- xoay (do) ---
            const f32 r0 = (ed.flags & resource::VfxFlag_RandomRotation) ? ns.rng.unit() * 360.0f : 0.0f;
            const f32 rvz = ns.rng.range(ed.rotMin, ed.rotMax);
            switch (static_cast<VfxParamType>(nd.rot.type)) {
            case VfxParamType::PVA:
                pt.r = ns.rng.range3(nd.rot.aMin, nd.rot.aMax) + float3(0.0f, 0.0f, r0);
                pt.rv = ns.rng.range3(nd.rot.bMin, nd.rot.bMax) + float3(0.0f, 0.0f, rvz);
                pt.ra = ns.rng.range3(nd.rot.cMin, nd.rot.cMax);
                break;
            case VfxParamType::Easing:
                pt.r = ns.rng.range3(nd.rot.aMin, nd.rot.aMax) + float3(0.0f, 0.0f, r0);
                pt.rv = ns.rng.range3(nd.rot.bMin, nd.rot.bMax) + float3(0.0f, 0.0f, r0);
                break;
            case VfxParamType::Curve: pt.r = ns.rng.range3(nd.rot.aMin, nd.rot.aMax) + float3(0.0f, 0.0f, r0); break;
            default:
                pt.r = float3(0.0f, 0.0f, r0);
                pt.rv = float3(0.0f, 0.0f, rvz);
                break;
            }
            // --- scale ---
            const f32 size0 = ns.rng.range(ed.sizeMin, ed.sizeMax) * scaleMul;
            pt.size0 = size0;
            const bool uni = (nd.flags & resource::VfxNode_UniformScale) != 0;
            auto r3 = [&](float3 a, float3 b) { return uni ? ns.rng.range3Uniform(a, b) : ns.rng.range3(a, b); };
            switch (static_cast<VfxParamType>(nd.scale.type)) {
            case VfxParamType::PVA:
                pt.s = r3(nd.scale.aMin, nd.scale.aMax) * size0;
                pt.sv = r3(nd.scale.bMin, nd.scale.bMax) * size0;
                pt.sa = r3(nd.scale.cMin, nd.scale.cMax) * size0;
                break;
            case VfxParamType::Easing:
                pt.s = r3(nd.scale.aMin, nd.scale.aMax) * size0;
                pt.sv = r3(nd.scale.bMin, nd.scale.bMax) * size0;
                break;
            case VfxParamType::Curve: pt.s = r3(nd.scale.aMin, nd.scale.aMax) * size0; break;
            default: // size -> size * sizeEndScale tuyen tinh
                pt.s = float3(size0, size0, size0);
                pt.sv = pt.s * ed.sizeEndScale;
                break;
            }
            pt.s.y *= lengthMul;
            pt.sv.y *= lengthMul;
            pt.life = (nd.flags & resource::VfxNode_RemoveOnLife) ? max(0.01f, ns.rng.range(ed.lifeMin, ed.lifeMax) * lifeMul) : kInfiniteLife;
            pt.seed = ns.rng.next();
            pt.uid = ns.nextUid++;
            pt.parentIdx = parentIdx;
            pt.parentUid = parentUid;
            pt.snap = snap;
            for (u32 j = 0; j < ef.childCount[k] && j < kMaxChildren; ++j) {
                const VfxNodeData& cd = ef.nodes[ef.children[k][j]];
                pt.cNext[j] = ns.rng.range(cd.genOffsetMin, cd.genOffsetMax);
            }
            updateWorld(in, ef, nd, pt); // khung world ban dau (con sinh cung frame co khung dung)
            if (pn && parentIdx != ~0u && parentIdx < pn->count()) ++pn->parts[parentIdx].childAlive;
            ns.parts.pushBack(pt);
            if (trail) {
                Trail tr;
                for (u32 m = 0; m < kTrailMax; ++m) {
                    tr.pts[m] = pt.world.pos;
                    tr.time[m] = 0.0f;
                }
                tr.last = pt.world.pos;
                ns.trails.pushBack(tr);
            }
            if (nd.sound != kInvalidAssetId && !(nd.flags & resource::VfxNode_SoundOnce)) {
                VfxSoundEvent se;
                se.clip = nd.sound;
                se.position = pt.world.pos;
                se.volume = ns.rng.range(nd.soundVolumeMin, nd.soundVolumeMax);
                se.pitch = ns.rng.range(nd.soundPitchMin, nd.soundPitchMax);
                ns.sounds.pushBack(se);
            }
        }
        if (nd.sound != kInvalidAssetId && (nd.flags & resource::VfxNode_SoundOnce) && !ns.soundDone && n) {
            VfxSoundEvent se;
            se.clip = nd.sound;
            se.position = parentWorld.pos;
            se.volume = ns.rng.range(nd.soundVolumeMin, nd.soundVolumeMax);
            se.pitch = ns.rng.range(nd.soundPitchMin, nd.soundPitchMax);
            ns.sounds.pushBack(se);
            ns.soundDone = true;
        }
    }

    // Cha (hat cua node cha, hoac instance khi parentIdx = ~0u) sinh con theo tham so node k. Tra ve so hat da sinh.
    // time: tuoi cua cha; next/acc/count/burstDone: bo dem cua cha cho node con nay.
    u32 generate(Instance& in, u32 k, f32 time, f32 dt, f32& next, f32& acc, u32& count, bool& burstDone, u32 parentIdx, u32 parentUid,
                 const Frame& parentWorld) {
        const Effect& ef = effects[in.effect];
        NodeState& ns = *in.nodes[k];
        const VfxEmitterData& ed = ef.emitters[k];
        const VfxNodeData& nd = ef.nodes[k];
        if (in.stopping || ns.stopped || ns.throttled || !ns.started) return 0;
        const f32 rateMul = dynMul(in, nd, VfxDynTarget::Rate) * throttle;
        u32 n = 0;
        if (nd.flags & resource::VfxNode_LegacyRate) {
            const f32 t = time - ed.delay;
            const f32 dur = max(ed.duration, 0.001f);
            const bool loop = (ed.flags & resource::VfxFlag_Loop) != 0 && parentIdx == ~0u; // con: cua so duration theo tuoi cha
            if (t < 0.0f || (!loop && t >= dur)) return 0;
            const u32 cycle = loop ? static_cast<u32>(t / dur) : 0u;
            const f32 cycleT = t - static_cast<f32>(cycle) * dur;
            acc += ed.rate * dt * rateMul;
            n = static_cast<u32>(acc);
            acc -= static_cast<f32>(n);
            if (ed.burstCount && cycleT >= ed.burstTime) {
                if (loop) {
                    if (cycle != ns.burstCycle) {
                        n += ed.burstCount;
                        ns.burstCycle = cycle;
                    }
                } else if (!burstDone) {
                    n += ed.burstCount;
                    burstDone = true;
                }
            }
        } else {
            // Effekseer: lan dau tai offset, sau do moi interval, toi da maxGeneration lan (0 = vo han); interval <= 0 -> 1 lan
            u32 guard = 0;
            while (time >= next && (nd.maxGeneration == 0 || count < nd.maxGeneration) && guard++ < 64) {
                const u32 burst = static_cast<u32>(ns.rng.range(static_cast<f32>(nd.genBurstMin), static_cast<f32>(nd.genBurstMax) + 0.999f));
                n += max<u32>(1u, static_cast<u32>(static_cast<f32>(burst) * rateMul + 0.5f));
                ++count;
                const f32 iv = ns.rng.range(nd.genIntervalMin, nd.genIntervalMax);
                if (iv <= 0.0f) {
                    next = kInfiniteLife;
                    break;
                }
                next += iv;
            }
        }
        if (n) spawnParticles(in, k, n, parentIdx, parentUid, parentWorld);
        return n;
    }

    // Node k: cha con sinh them duoc khong (de biet emitting / RemoveOnChildren). time = tuoi cha (LegacyRate: theo duration)
    bool canGenerateMore(const Instance& in, u32 k, u32 count, f32 next, f32 time) const noexcept {
        const Effect& ef = effects[in.effect];
        const NodeState& ns = *in.nodes[k];
        const VfxNodeData& nd = ef.nodes[k];
        const VfxEmitterData& ed = ef.emitters[k];
        if (in.stopping || ns.stopped) return false;
        if (nd.startTrigger == static_cast<u8>(VfxTrigger::ParentRemoved)) return false;
        if (nd.flags & resource::VfxNode_LegacyRate) {
            if ((ed.flags & resource::VfxFlag_Loop) && nd.parent == kVfxNoParent) return true;
            return time - ed.delay < max(ed.duration, 0.001f);
        }
        if (nd.maxGeneration && count >= nd.maxGeneration) return false;
        return next < kInfiniteLife * 0.5f;
    }

    // Hat cha chet: con bam Always/WhenCreating giu khung cuoi; RemoveOnParent -> giet; startTrigger ParentRemoved -> sinh
    void onParentDied(Instance& in, u32 k, const Particle& par) {
        const Effect& ef = effects[in.effect];
        for (u32 j = 0; j < ef.childCount[k]; ++j) {
            const u32 c = ef.children[k][j];
            NodeState* cs = in.nodes[c];
            if (!cs) continue;
            const VfxNodeData& cd = ef.nodes[c];
            const bool trail = ef.emitters[c].renderMode == static_cast<u8>(VfxRenderMode::Trail);
            for (u32 i = 0; i < cs->count();) {
                Particle& ch = cs->parts[i];
                if (ch.parentUid != par.uid || ch.parentIdx == ~0u) {
                    ++i;
                    continue;
                }
                if (cd.flags & resource::VfxNode_RemoveOnParent) {
                    killParticle(in, c, i, trail);
                    continue;
                }
                ch.snap = par.world; // bam Always: dung lai o khung cuoi cua cha
                ch.parentIdx = ~0u;
                ++i;
            }
            if (cd.startTrigger == static_cast<u8>(VfxTrigger::ParentRemoved) && !in.stopping && !cs->stopped) {
                cs->started = true;
                const u32 burst = static_cast<u32>(cs->rng.range(static_cast<f32>(cd.genBurstMin), static_cast<f32>(cd.genBurstMax) + 0.999f));
                spawnParticles(in, c, max<u32>(1u, burst), ~0u, 0, par.world);
            }
        }
    }
    void killParticle(Instance& in, u32 k, u32 i, bool trail) {
        const Effect& ef = effects[in.effect];
        NodeState& ns = *in.nodes[k];
        const VfxNodeData& nd = ef.nodes[k];
        {
            const Particle& pt = ns.parts[i];
            if (nd.parent != kVfxNoParent && pt.parentIdx != ~0u) {
                NodeState* pn = in.nodes[nd.parent];
                if (pn && pt.parentIdx < pn->count() && pn->parts[pt.parentIdx].uid == pt.parentUid && pn->parts[pt.parentIdx].childAlive)
                    --pn->parts[pt.parentIdx].childAlive;
            }
        }
        if (ef.childCount[k]) {
            const Particle copy = ns.parts[i]; // onParentDied co the sinh/giet o node khac, khong dong vao ns.parts
            onParentDied(in, k, copy);
        }
        ns.kill(i, trail);
    }

    // Luc truong: gia toc world tai vi tri world; velOut = van toc (khung) sau Drag/Attract steer
    float3 forceAccel(const Instance& in, const VfxForce& ff, float3 worldPos, float3 velFrame, const Frame& f, f32 time, f32 dt,
                      float3& velOut) const noexcept {
        velOut = velFrame;
        const VfxForceType type = static_cast<VfxForceType>(ff.type);
        if (type == VfxForceType::None) return float3();
        const Frame inst = in.frame();
        const float3 center = (type == VfxForceType::Attract && in.hasTarget) ? in.target : frameToWorld(inst, ff.center);
        const float3 rel = worldPos - center;
        const f32 d = length(rel);
        f32 w = 1.0f;
        if (ff.falloff && ff.maxDist > ff.minDist) {
            if (d >= ff.maxDist) w = 0.0f;
            else if (d > ff.minDist) w = 1.0f - (d - ff.minDist) / (ff.maxDist - ff.minDist);
        }
        if (w <= 0.0f) return float3();
        switch (type) {
        case VfxForceType::Gravity: return rotate(inst.q, ff.axis) * (ff.power * w);
        case VfxForceType::Wind: return rotate(inst.q, normalize(lengthSq(ff.axis) > 1e-8f ? ff.axis : float3::unitX())) * (ff.power * w);
        case VfxForceType::Drag: velOut = velFrame * max(0.0f, 1.0f - ff.power * w * dt); return float3();
        case VfxForceType::Vortex: {
            const float3 axis = normalize(rotate(inst.q, lengthSq(ff.axis) > 1e-8f ? ff.axis : float3::unitY()));
            const float3 radial = rel - axis * dot(rel, axis);
            if (lengthSq(radial) < 1e-8f) return float3();
            return normalize(cross(axis, radial)) * (ff.power * w);
        }
        case VfxForceType::Turbulence: {
            const f32 freq = ff.extra > 0.0f ? ff.extra : 1.0f;
            return valueNoise3(worldPos * freq + float3(time * 0.7f, time * 0.5f, time * 0.3f)) * (ff.power * w);
        }
        case VfxForceType::Attract: {
            if (d < 1e-4f) return float3();
            const float3 dir = rel * (-1.0f / d);
            if (ff.extra > 0.0f) { // control: lai huong van toc ve tam
                const float3 vw = rotate(f.q, mul3(velFrame, f.scale));
                const f32 sp = length(vw);
                if (sp > 1e-4f) velOut = worldDirToFrame(f, lerp3(vw, dir * sp, saturate(ff.extra * dt * 10.0f)));
            }
            return dir * (ff.power * w);
        }
        default: return float3();
        }
    }

    bool killRule(const Instance& in, const VfxNodeData& nd, float3 worldPos) const noexcept {
        const VfxKillType kt = static_cast<VfxKillType>(nd.killType);
        if (kt == VfxKillType::None) return false;
        const float3 l = worldToFrame(in.frame(), worldPos);
        const bool inside = (nd.flags & resource::VfxNode_KillInside) != 0;
        bool isIn = false;
        switch (kt) {
        case VfxKillType::Plane: isIn = l.y >= nd.killMin.y; break; // "trong" = phia tren mat phang
        case VfxKillType::Box:
            isIn = l.x >= nd.killMin.x && l.x <= nd.killMax.x && l.y >= nd.killMin.y && l.y <= nd.killMax.y && l.z >= nd.killMin.z && l.z <= nd.killMax.z;
            break;
        case VfxKillType::Sphere: isIn = lengthSq(l - nd.killMin) <= nd.killMax.x * nd.killMax.x; break;
        default: break;
        }
        return inside ? isIn : !isIn;
    }

    // ----- sim 1 node -----
    void simNode(Instance& in, u32 k, f32 dt) {
        const Effect& ef = effects[in.effect];
        NodeState& ns = *in.nodes[k];
        const VfxEmitterData& ed = ef.emitters[k];
        const VfxNodeData& nd = ef.nodes[k];
        const bool trail = ed.renderMode == static_cast<u8>(VfxRenderMode::Trail);
        const bool root = nd.parent == kVfxNoParent;
        const bool waitParent = nd.startTrigger == static_cast<u8>(VfxTrigger::ParentRemoved);
        ns.time += dt;
        // trigger
        if (!ns.started) {
            if (nd.startTrigger == static_cast<u8>(VfxTrigger::None)) ns.started = true;
            else if (triggerMet(in, nd.startTrigger)) {
                ns.started = true;
                ns.time = 0.0f; // dem tu luc trigger (delay/duration/offset)
            }
        }
        if (!ns.stopped && triggerMet(in, nd.stopTrigger)) ns.stopped = true;
        if (triggerMet(in, nd.killTrigger)) ns.killAll = true;
        // 1. tich phan + giet (truoc khi sinh: hat het tuoi nhuong cho)
        const f32 dragK = max(0.0f, 1.0f - ed.drag * dt);
        for (u32 i = 0; i < ns.count();) {
            Particle& pt = ns.parts[i];
            pt.age += dt;
            const Frame f = parentFrame(in, pt, nd);
            bool die = pt.age >= pt.life || ns.killAll || (in.stopping && pt.life >= kInfiniteLife * 0.5f); // stop(): hat vo han bi go
            if (!die && (nd.flags & resource::VfxNode_RemoveOnChildren) && ef.childCount[k]) {
                bool more = false;
                for (u32 j = 0; j < ef.childCount[k] && !more; ++j) more = canGenerateMore(in, ef.children[k][j], pt.cCount[j], pt.cNext[j], pt.age);
                if (!more && pt.childAlive == 0) die = true;
            }
            if (!die) {
                // vi tri: PVA tich phan (gia toc cuc bo + gravity world + luc truong); Easing/Curve tinh theo t
                if (nd.pos.type == static_cast<u8>(VfxParamType::None) || nd.pos.type == static_cast<u8>(VfxParamType::PVA)) {
                    float3 aw = ed.gravity;
                    float3 v = pt.v;
                    for (u32 fi = 0; fi < 2; ++fi) {
                        if (nd.force[fi].type == 0) continue;
                        float3 v2;
                        aw = aw + forceAccel(in, nd.force[fi], pt.world.pos, v, f, ns.time, dt, v2);
                        v = v2;
                    }
                    v = (v + (pt.a + worldDirToFrame(f, aw)) * dt) * dragK;
                    pt.v = v;
                    pt.p = pt.p + v * dt;
                }
                if (nd.rot.type == static_cast<u8>(VfxParamType::None) || nd.rot.type == static_cast<u8>(VfxParamType::PVA)) {
                    pt.rv = pt.rv + pt.ra * dt;
                    pt.r = pt.r + pt.rv * dt;
                }
                if (nd.scale.type == static_cast<u8>(VfxParamType::PVA)) {
                    pt.sv = pt.sv + pt.sa * dt;
                    pt.s = pt.s + pt.sv * dt;
                }
                updateWorld(in, ef, nd, pt);
                if (killRule(in, nd, pt.world.pos)) {
                    die = true;
                    ++owner->m_stats.killed;
                }
            }
            if (die) {
                killParticle(in, k, i, trail);
                continue;
            }
            if (trail) {
                Trail& tr = ns.trails[i];
                const float3 p = pt.world.pos;
                if (lengthSq(p - tr.last) >= ed.trailMinDist * ed.trailMinDist) {
                    tr.pts[tr.head] = p;
                    tr.time[tr.head] = ns.time;
                    tr.head = static_cast<u8>((tr.head + 1u) % kTrailMax);
                    if (tr.count < kTrailMax) tr.count = static_cast<u8>(tr.count + 1u);
                    tr.last = p;
                }
            }
            ++i;
        }
        if (ns.killAll) {
            ++owner->m_stats.killed;
            ns.killAll = false;
        }
        // 2. sinh
        if (waitParent) {
            ns.emitting = false; // chi sinh khi cha chet (onParentDied)
            return;
        }
        if (root) {
            const f32 tGen = ns.started ? ns.time : 0.0f;
            generate(in, k, tGen, dt, ns.nextGen, ns.spawnAcc, ns.generated, ns.burstDone, ~0u, 0, in.frame());
            // emitting: con sinh duoc nua khong (dang cho trigger = con)
            bool active = !in.stopping && !ns.stopped;
            if (active && ns.started) active = canGenerateMore(in, k, ns.generated, ns.nextGen, ns.time);
            ns.emitting = active;
        } else {
            NodeState* pn = in.nodes[nd.parent];
            const u32 cslot = ef.childSlot[k];
            ns.emitting = false;
            if (pn && cslot < kMaxChildren) {
                for (u32 pi = 0; pi < pn->count(); ++pi) {
                    Particle& par = pn->parts[pi];
                    u32 cnt = par.cCount[cslot];
                    bool burstDone = ((par.cBurst >> cslot) & 1u) != 0;
                    const u32 uid = par.uid;
                    const Frame pw = par.world;
                    generate(in, k, par.age, dt, par.cNext[cslot], par.cAcc[cslot], cnt, burstDone, pi, uid, pw);
                    Particle& par2 = pn->parts[pi]; // spawnParticles khong dong vao pn->parts (node khac) nhung lay lai cho chac
                    par2.cCount[cslot] = static_cast<u16>(min<u32>(cnt, 65535u));
                    if (burstDone) par2.cBurst = static_cast<u8>(par2.cBurst | (1u << cslot));
                }
            }
        }
    }

    void simInstance(Instance& in, f32 dt) {
        in.time += dt;
        if (in.hasTarget) {
            // Aim: param 3 = khoang cach toi muc tieu (m, chia scale instance) cho node gan Length vao param 3
            const Effect& ef = effects[in.effect];
            bool aim = false;
            for (u32 k = 0; k < in.nodeCount && !aim; ++k) aim = (ef.nodes[k].flags & resource::VfxNode_Aim) != 0;
            if (aim) in.params[3] = length(in.target - in.pos) / max(in.scale, 1e-3f);
        }
        for (u32 k = 0; k < in.nodeCount; ++k) {
            if (in.nodes[k]) simNode(in, k, dt);
        }
    }

    bool instanceDone(const Instance& in) const noexcept {
        u32 particles = 0;
        bool emitting = false;
        for (u32 k = 0; k < in.nodeCount; ++k) {
            if (!in.nodes[k]) continue;
            particles += in.nodes[k]->count();
            emitting = emitting || in.nodes[k]->emitting;
        }
        return particles == 0 && !emitting;
    }

    // ----- camera / cull -----
    void setCamera(const renderer::SceneCamera& c, const float4x4& preRot, u32 w, u32 h) {
        cam = c;
        hasCam = true;
        viewW = w ? w : 1u;
        viewH = h ? h : 1u;
        viewProj = preRot * cam.proj * cam.view;
        camRight = cam.view.row(0).xyz();
        camUp = cam.view.row(1).xyz();
        camFwd = -cam.view.row(2).xyz();
        camPos = cam.position;
        focalPx = static_cast<f32>(viewH) / (2.0f * max(cam.tanHalfFovY, 0.01f));
        nearZ = cam.proj.c[3].z > 0.0f ? cam.proj.c[3].z : 0.1f;
        const float4x4 m = cam.proj * cam.view; // frustum (khong can preRot: hop clip doi xung)
        const float4 r0 = m.row(0), r1 = m.row(1), r2 = m.row(2), r3 = m.row(3);
        const float4 raw[5] = {r3 + r0, r3 - r0, r3 + r1, r3 - r1, r2};
        planeCount = 5;
        for (u32 i = 0; i < 5; ++i) {
            const f32 l = length(raw[i].xyz());
            planes[i] = l > 1e-6f ? raw[i] * (1.0f / l) : float4(0, 0, 0, 1);
        }
    }
    bool sphereVisible(float3 p, f32 r) const noexcept {
        if (!hasCam) return true;
        for (u32 i = 0; i < planeCount; ++i) {
            if (dot(planes[i].xyz(), p) + planes[i].w < -r) return false;
        }
        return true;
    }

    // ----- build vertex -----
    u32 textureFor(AssetId id);
    u32 meshFor(AssetId id);

    void closeBatch(Batch& b) {
        if (b.count) batches.pushBack(b);
        b.count = 0;
    }
    void buildNode(Instance& in, NodeState& ns, const VfxEmitterData& ed, const VfxNodeData& nd, const Effect& ef, Batch& cur, f32& fillPx) {
        if (!ns.count()) return;
        const bool trail = ed.renderMode == static_cast<u8>(VfxRenderMode::Trail);
        const bool ring = ed.renderMode == static_cast<u8>(VfxRenderMode::Ring);
        const bool additive = ed.blend == static_cast<u8>(VfxBlend::Additive);
        const bool soft = (ed.flags & resource::VfxFlag_Soft) != 0;
        const bool noDepth = (nd.flags & resource::VfxNode_NoDepth) != 0;
        const f32 softMag = noDepth ? kNoDepthSoft : (soft ? max(ed.softDistance, 1e-3f) : (additive ? 1e-5f : 0.0f));
        const f32 softV = additive ? -softMag : softMag;
        const u32 kind = (ed.renderMode == static_cast<u8>(VfxRenderMode::Mesh) ? kBatchMesh : kBatchQuad) | (noDepth ? kBatchNoDepth : 0u);
        if ((kind & 1u) == kBatchMesh && (ns.meshIdx == ~0u || meshes[ns.meshIdx].failed)) return;
        if (cur.count && (cur.kind != kind || cur.tex != ns.texIdx || ((kind & 1u) == kBatchMesh && cur.mesh != ns.meshIdx))) closeBatch(cur);
        if (!cur.count) {
            cur.kind = kind;
            cur.tex = ns.texIdx;
            cur.mesh = ns.meshIdx;
            cur.first = (kind & 1u) == kBatchMesh ? static_cast<u32>(meshInst.size()) : static_cast<u32>(quadVerts.size()) / 4u;
        }
        // khung world moi nhat (instance co the da doi transform sau update)
        computeWorld(in, ns, nd, ef);
        // thu tu: alpha blend sap xa -> gan theo z view
        const u32 n = ns.count();
        ns.order.resize(n);
        for (u32 i = 0; i < n; ++i) ns.order[i] = i;
        if (!additive && n > 1) {
            std::sort(ns.order.begin(), ns.order.end(), [&](u32 a, u32 b) {
                return dot(ns.parts[a].world.pos - camPos, camFwd) > dot(ns.parts[b].world.pos - camPos, camFwd);
            });
        }
        const u32 cols = max<u32>(1u, ed.flipCols), rows = max<u32>(1u, ed.flipRows);
        const u32 frames = cols * rows;
        const f32 fu = nd.uvRect.z / static_cast<f32>(cols), fv = nd.uvRect.w / static_cast<f32>(rows);
        const f32 screenPx = static_cast<f32>(viewW) * static_cast<f32>(viewH);
        const u32 maxQuads = cfg.maxQuads;
        const f32 alphaMul = dynMul(in, nd, VfxDynTarget::Alpha);
        const float4 ringIn = unpackColor(nd.ringColorInner), ringMid = unpackColor(nd.ringColorCenter), ringOut = unpackColor(nd.ringColorOuter);
        for (u32 oi = 0; oi < n; ++oi) {
            const u32 i = ns.order[oi];
            const Particle& pt = ns.parts[i];
            const f32 t = pt.age / pt.life;
            float3 p = pt.world.pos;
            if (nd.depthOffset != 0.0f) {
                const float3 toCam = camPos - p;
                const f32 l = length(toCam);
                if (l > 1e-4f) p = p + toCam * (nd.depthOffset / l);
            }
            const f32 z = dot(p - camPos, camFwd);
            const float3 sc = pt.world.scale;
            float4 col = lutSample(ed.colorLut, t);
            f32 fade = alphaMul;
            if (nd.fadeIn > 0.0f) fade *= saturate(pt.age / nd.fadeIn);
            if (nd.fadeOut > 0.0f && pt.life < kInfiniteLife * 0.5f) fade *= saturate((pt.life - pt.age) / nd.fadeOut);
            col.w *= fade;
            const u32 color = packColor(col);
            // flipbook + uv scroll trong uvRect
            u32 frame = 0;
            if (frames > 1) {
                if (ed.flipFps > 0.0f) {
                    const u32 fi = static_cast<u32>(pt.age * ed.flipFps);
                    if (nd.flipLoop == 0) frame = min<u32>(fi, frames - 1);
                    else if (nd.flipLoop == 2) {
                        const u32 period = frames * 2u - 2u;
                        const u32 m = period ? fi % period : 0u;
                        frame = m < frames ? m : period - m;
                    } else frame = fi % frames;
                } else frame = min<u32>(static_cast<u32>(t * static_cast<f32>(frames)), frames - 1);
            }
            const f32 u0 = nd.uvRect.x + static_cast<f32>(frame % cols) * fu + ed.uvScroll.x * pt.age;
            const f32 v0 = nd.uvRect.y + static_cast<f32>(frame / cols) * fv + ed.uvScroll.y * pt.age;
            if ((kind & 1u) == kBatchMesh) {
                if (meshInst.size() >= cfg.maxMeshInstances) {
                    ++owner->m_stats.quadsDropped;
                    continue;
                }
                const Mesh& mh = meshes[ns.meshIdx];
                // M = T(p) * R(q) * S(scale) * T(posOffset) * S(posScale)  (hang 3x4)
                const float3 ax = rotate(pt.world.q, float3::unitX()) * sc.x, ay = rotate(pt.world.q, float3::unitY()) * sc.y,
                             az = rotate(pt.world.q, float3::unitZ()) * sc.z;
                const float3 off = p + ax * mh.posOffset.x + ay * mh.posOffset.y + az * mh.posOffset.z;
                const float3 cx = ax * mh.posScale.x, cy = ay * mh.posScale.y, cz = az * mh.posScale.z;
                MeshInstanceData md;
                md.row0 = float4(cx.x, cy.x, cz.x, off.x);
                md.row1 = float4(cx.y, cy.y, cz.y, off.y);
                md.row2 = float4(cx.z, cy.z, cz.z, off.z);
                md.color = color;
                md.u = u0;
                md.v = v0;
                md.soft = softV;
                meshInst.pushBack(md);
                ++cur.count;
                const f32 sm = max(sc.x, max(sc.y, sc.z));
                if (z > nearZ) fillPx += min(screenPx, (sm * mh.radius * 2.0f * focalPx / z) * (sm * mh.radius * 2.0f * focalPx / z));
                continue;
            }
            if (z <= nearZ * 0.5f && !trail) continue; // sau camera
            if (quadVerts.size() / 4u >= maxQuads) {
                ++owner->m_stats.quadsDropped;
                continue;
            }
            auto pushQuadC = [&](float3 a, float3 b, float3 c2, float3 d, f32 ua, f32 va, f32 ub, f32 vb, u32 ca, u32 cb, u32 cc, u32 cd) {
                // a = (ua,vb) duoi trai, b = (ub,vb) duoi phai, c2 = (ub,va) tren phai, d = (ua,va) tren trai
                quadVerts.pushBack({a.x, a.y, a.z, ua, vb, ca, softV});
                quadVerts.pushBack({b.x, b.y, b.z, ub, vb, cb, softV});
                quadVerts.pushBack({c2.x, c2.y, c2.z, ub, va, cc, softV});
                quadVerts.pushBack({d.x, d.y, d.z, ua, va, cd, softV});
                ++cur.count;
            };
            auto pushQuad = [&](float3 a, float3 b, float3 c2, float3 d, f32 ua, f32 va, f32 ub, f32 vb) {
                pushQuadC(a, b, c2, d, ua, va, ub, vb, color, color, color, color);
            };
            if (trail) {
                // diem: hien tai + ring (moi -> cu), bo diem qua trailLife; rong theo front/mid/back
                const Trail& tr = ns.trails[i];
                float3 pts[kTrailMax + 1];
                u32 cnt = 0;
                pts[cnt++] = p;
                for (u32 m = 0; m < tr.count; ++m) {
                    const u32 idx = (tr.head + kTrailMax - 1u - m) % kTrailMax;
                    if (ns.time - tr.time[idx] > ed.trailLife) break;
                    pts[cnt++] = tr.pts[idx];
                }
                if (cnt < 2) pts[cnt++] = p - rotate(pt.world.q, pt.v) * 0.02f;
                const f32 half = sc.x * 0.5f;
                auto widthAt = [&](f32 s) { // s = 0 dau (moi) .. 1 cuoi
                    return half * (s < 0.5f ? lerp(nd.trailWidthFront, nd.trailWidthMid, s * 2.0f) : lerp(nd.trailWidthMid, nd.trailWidthBack, (s - 0.5f) * 2.0f));
                };
                float3 prevSide = camRight;
                for (u32 m = 0; m + 1 < cnt; ++m) {
                    if (quadVerts.size() / 4u >= maxQuads) break;
                    const float3 a = pts[m], b = pts[m + 1];
                    const float3 dir = b - a;
                    const float3 toCam = camPos - a;
                    float3 side = cross(dir, toCam);
                    side = lengthSq(side) > 1e-10f ? normalize(side) : camRight;
                    const f32 sa0 = static_cast<f32>(m) / static_cast<f32>(cnt - 1), sb0 = static_cast<f32>(m + 1) / static_cast<f32>(cnt - 1);
                    const f32 wa = widthAt(sa0), wb = widthAt(sb0);
                    const float3 sa = m == 0 ? side * wa : prevSide * wa;
                    const float3 sb = side * wb;
                    prevSide = side;
                    pushQuad(a - sa, b - sb, b + sb, a + sa, sa0 * nd.uvRect.z + u0, v0, sb0 * nd.uvRect.z + u0, v0 + fv);
                    const f32 segLen = length(dir);
                    if (z > nearZ) fillPx += min(screenPx, (segLen * focalPx / z) * ((wa + wb) * focalPx / z));
                }
                continue;
            }
            if (ring) {
                // quat/vanh khuyen trong mat phang XY cuc bo: vong trong -> giua -> ngoai, mau nhan LUT
                const u32 segs = clamp<u32>(nd.ringSegments, 3u, kRingMaxSegments);
                const float3 ex = rotate(pt.world.q, float3::unitX()), ey = rotate(pt.world.q, float3::unitY());
                const f32 ro = sc.x * 0.5f, ri = ro * saturate(nd.ringInner), rc = lerp(ri, ro, saturate(nd.ringCenter));
                const f32 a0 = radians(nd.ringAngleStart), a1 = radians(nd.ringAngleEnd);
                const u32 cIn = packColor(mulColor(col, ringIn)), cMid = packColor(mulColor(col, ringMid)), cOut = packColor(mulColor(col, ringOut));
                const bool radialV = (nd.flags & resource::VfxNode_RingUvRadial) != 0;
                const f32 vO = v0, vC = v0 + fv * (radialV ? (1.0f - saturate(nd.ringCenter)) : 0.5f), vI = v0 + fv;
                for (u32 sgi = 0; sgi < segs; ++sgi) {
                    if (quadVerts.size() / 4u + 2u > maxQuads) break;
                    const f32 ta = static_cast<f32>(sgi) / static_cast<f32>(segs), tb = static_cast<f32>(sgi + 1) / static_cast<f32>(segs);
                    const f32 ang0 = lerp(a0, a1, ta), ang1 = lerp(a0, a1, tb);
                    const float3 d0 = ex * cos(ang0) + ey * sin(ang0), d1 = ex * cos(ang1) + ey * sin(ang1);
                    const f32 ua = u0 + ta * nd.uvRect.z, ub = u0 + tb * nd.uvRect.z;
                    pushQuadC(p + d0 * ri, p + d1 * ri, p + d1 * rc, p + d0 * rc, ua, vC, ub, vI, cIn, cIn, cMid, cMid); // trong -> giua
                    pushQuadC(p + d0 * rc, p + d1 * rc, p + d1 * ro, p + d0 * ro, ua, vO, ub, vC, cMid, cMid, cOut, cOut); // giua -> ngoai
                }
                if (z > nearZ) fillPx += min(screenPx, kPi * (ro * ro - ri * ri) * abs(a1 - a0) / (2.0f * kPi) * (focalPx / z) * (focalPx / z));
                continue;
            }
            float3 r, u;
            const f32 hw = sc.x * 0.5f, hh = sc.y * 0.5f;
            if (ed.renderMode == static_cast<u8>(VfxRenderMode::Stretched)) {
                const Frame f = parentFrame(in, pt, nd);
                const float3 vel = rotate(f.q, mul3(pt.v, f.scale));
                const f32 sp = length(vel);
                const float3 axis = sp > 1e-4f ? vel * (1.0f / sp) : camUp;
                const f32 len = hh + sp * ed.stretch * 0.5f;
                float3 side = cross(axis, camFwd);
                side = lengthSq(side) > 1e-8f ? normalize(side) : camRight;
                u = axis * len;
                r = side * hw;
                if (z > nearZ) fillPx += min(screenPx, (len * 2.0f * focalPx / z) * (sc.x * focalPx / z));
            } else {
                float3 br, bu;
                const VfxBillboard bb = static_cast<VfxBillboard>(nd.billboard);
                if (bb == VfxBillboard::Fixed) {
                    br = rotate(pt.world.q, float3::unitX());
                    bu = rotate(pt.world.q, float3::unitY());
                } else {
                    const f32 roll = radians(localRotDeg(ef, nd, pt, t).z);
                    const f32 s = sin(roll), c = cos(roll);
                    float3 cr = camRight, cu = camUp;
                    if (bb == VfxBillboard::YAxis || (ed.flags & resource::VfxFlag_Upright)) {
                        cu = float3::unitY();
                        cr = cross(cu, -camFwd);
                        cr = lengthSq(cr) > 1e-8f ? normalize(cr) : camRight;
                    }
                    br = cr * c + cu * s;
                    bu = cu * c - cr * s;
                }
                r = br * hw;
                u = bu * hh;
                if (z > nearZ) fillPx += min(screenPx, (sc.x * focalPx / z) * (sc.y * focalPx / z));
            }
            const float3 c = p - r * (nd.pivot.x * 2.0f) - u * (nd.pivot.y * 2.0f); // pivot (0,-0.5): day quad tai hat
            pushQuad(c - r - u, c + r - u, c + r + u, c - r + u, u0, v0, u0 + fu, v0 + fv);
        }
    }

    void build();

    // ----- GPU -----
    bool initGpu();
    void shutdownGpu();
    PipelineHandle makePso(bool mesh, u32 stride, u32 target, u32 noDepth);
    PipelineHandle meshPsoFor(u32 stride, u32 target, u32 noDepth);
    BindGroupHandle makeTexGroup(TextureHandle t, SamplerHandle s, const char* name);
    void ensureHalfRt(u32 w, u32 h);
    void uploadFrame(const renderer::SceneRenderTarget& rt);
    void recordDraws(CommandList* cmd, u32 target, const Slot& sl, BindGroupHandle depthGrp);
    void recordOverlay(CommandList* cmd);
    static void overlayThunk(CommandList* cmd, void* user) { static_cast<Impl*>(user)->recordOverlay(cmd); }
};

// ---------------------------------------------------------------------------
BindGroupHandle VfxSystem::Impl::makeTexGroup(TextureHandle t, SamplerHandle s, const char* name) {
    BindGroupEntry e[2];
    e[0].binding = 0;
    e[0].texture = t;
    e[1].binding = 1;
    e[1].sampler = s;
    BindGroupDesc gd;
    gd.layout = layoutTex;
    gd.entries = Span<const BindGroupEntry>(e, 2);
    gd.debugName = name;
    return dev->createBindGroup(gd);
}

PipelineHandle VfxSystem::Impl::makePso(bool mesh, u32 stride, u32 target, u32 noDepth) {
    const VertexBinding quadBinding{static_cast<u32>(sizeof(QuadVertex)), false};
    const VertexAttribute quadAttrs[] = {{0, 0, Format::RGB32_FLOAT, 0}, {1, 0, Format::RG32_FLOAT, 12}, {2, 0, Format::RGBA8_UNORM, 20},
                                         {3, 0, Format::R32_FLOAT, 24}};
    const VertexBinding meshBindings[2] = {{stride, false}, {static_cast<u32>(sizeof(MeshInstanceData)), true}};
    // instance: row0 @0, row1 @16, row2 @32, color @48, (u, v, soft) @52 (RGB32, 12 B)
    const VertexAttribute meshAttrsFixed[] = {{0, 0, Format::RGBA16_SNORM, 0},  {1, 0, Format::RG16_FLOAT_VERTEX, 12}, {2, 1, Format::RGBA32_FLOAT, 0},
                                              {3, 1, Format::RGBA32_FLOAT, 16}, {4, 1, Format::RGBA32_FLOAT, 32},      {5, 1, Format::RGBA8_UNORM, 48},
                                              {6, 1, Format::RGB32_FLOAT, 52}};
    ColorTargetState ct;
    ct.format = target == 0 ? targetFormat : Format::RGBA8_UNORM;
    ct.blendEnable = true;
    ct.srcColor = BlendFactor::One; // mau premultiplied trong shader
    ct.dstColor = BlendFactor::OneMinusSrcAlpha;
    ct.srcAlpha = BlendFactor::One;
    ct.dstAlpha = BlendFactor::OneMinusSrcAlpha;
    const BindGroupLayoutHandle layouts[3] = {layoutUbo, layoutTex, layoutTex};
    RenderPipelineDesc pd;
    pd.vertex = mesh ? vsMesh : vsQuad;
    pd.fragment = fs;
    pd.vertexBindings = mesh ? Span<const VertexBinding>(meshBindings, 2) : Span<const VertexBinding>(&quadBinding, 1);
    pd.vertexAttributes = mesh ? Span<const VertexAttribute>(meshAttrsFixed, 7) : Span<const VertexAttribute>(quadAttrs, 4);
    pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(layouts, 3);
    pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
    if (target == 0) {
        pd.depthStencil.format = Format::D32_FLOAT;
        pd.depthStencil.depthTest = noDepth == 0; // NoDepth: ve de len tat ca (UI, hieu ung toan man)
        pd.depthStencil.depthWrite = false;
        pd.depthStencil.depthCompare = CompareOp::GreaterEqual;
    } else {
        pd.depthStencil.format = Format::Undefined;
        pd.depthStencil.depthTest = false;
        pd.depthStencil.depthWrite = false;
    }
    pd.cullMode = CullMode::None;
    pd.topology = PrimitiveTopology::TriangleList;
    pd.sampleCount = target == 0 ? overlaySamples : 1u;
    pd.debugName = mesh ? (noDepth ? "vfx_mesh_nodepth" : "vfx_mesh") : (noDepth ? "vfx_quad_nodepth" : "vfx_quad");
    return dev->createRenderPipeline(pd);
}

PipelineHandle VfxSystem::Impl::meshPsoFor(u32 stride, u32 target, u32 noDepth) {
    for (MeshPso& mp : meshPsos) {
        if (mp.stride == stride) {
            if (!mp.pso[target][noDepth].isValid()) mp.pso[target][noDepth] = makePso(true, stride, target, noDepth);
            return mp.pso[target][noDepth];
        }
    }
    MeshPso mp;
    mp.stride = stride;
    mp.pso[target][noDepth] = makePso(true, stride, target, noDepth);
    meshPsos.pushBack(mp);
    return mp.pso[target][noDepth];
}

bool VfxSystem::Impl::initGpu() {
    const DeviceCaps& caps = dev->caps();
    targetFormat = caps.swapchainFormat != Format::Undefined ? caps.swapchainFormat : Format::BGRA8_UNORM;
    auto mk = [&](ShaderStage st, Span<const u8> spv, Span<const u8> msl, Span<const u8> glsl, const char* name) {
        ShaderDesc sd;
        sd.stage = st;
        sd.bytecode = pickBlob(caps.backend, spv, msl, glsl);
        sd.debugName = name;
        return dev->createShader(sd);
    };
    vsQuad = mk(ShaderStage::Vertex, Span<const u8>(k_vfx_vert_spv, k_vfx_vert_spv_size), Span<const u8>(k_vfx_vert_msl, k_vfx_vert_msl_size),
                Span<const u8>(k_vfx_vert_glsl, k_vfx_vert_glsl_size), "vfx.vert");
    vsMesh = mk(ShaderStage::Vertex, Span<const u8>(k_vfx_mesh_vert_spv, k_vfx_mesh_vert_spv_size),
                Span<const u8>(k_vfx_mesh_vert_msl, k_vfx_mesh_vert_msl_size), Span<const u8>(k_vfx_mesh_vert_glsl, k_vfx_mesh_vert_glsl_size),
                "vfx_mesh.vert");
    fs = mk(ShaderStage::Fragment, Span<const u8>(k_vfx_frag_spv, k_vfx_frag_spv_size), Span<const u8>(k_vfx_frag_msl, k_vfx_frag_msl_size),
            Span<const u8>(k_vfx_frag_glsl, k_vfx_frag_glsl_size), "vfx.frag");
    vsComp = mk(ShaderStage::Vertex, Span<const u8>(k_vfx_composite_vert_spv, k_vfx_composite_vert_spv_size),
                Span<const u8>(k_vfx_composite_vert_msl, k_vfx_composite_vert_msl_size),
                Span<const u8>(k_vfx_composite_vert_glsl, k_vfx_composite_vert_glsl_size), "vfx_composite.vert");
    fsComp = mk(ShaderStage::Fragment, Span<const u8>(k_vfx_composite_frag_spv, k_vfx_composite_frag_spv_size),
                Span<const u8>(k_vfx_composite_frag_msl, k_vfx_composite_frag_msl_size),
                Span<const u8>(k_vfx_composite_frag_glsl, k_vfx_composite_frag_glsl_size), "vfx_composite.frag");
    const u8 vsfs = static_cast<u8>((1u << static_cast<u8>(ShaderStage::Vertex)) | (1u << static_cast<u8>(ShaderStage::Fragment)));
    const u8 fsOnly = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Fragment));
    const BindGroupLayoutEntry le0{0, BindingType::UniformBuffer, 1, vsfs};
    BindGroupLayoutDesc ld;
    ld.entries = Span<const BindGroupLayoutEntry>(&le0, 1);
    ld.debugName = "vfx_ubo_layout";
    layoutUbo = dev->createBindGroupLayout(ld);
    const BindGroupLayoutEntry le1[2] = {{0, BindingType::SampledTexture, 1, fsOnly}, {1, BindingType::Sampler, 1, fsOnly}};
    ld.entries = Span<const BindGroupLayoutEntry>(le1, 2);
    ld.debugName = "vfx_tex_layout";
    layoutTex = dev->createBindGroupLayout(ld);
    SamplerDesc sd;
    sd.minFilter = sd.magFilter = sd.mipFilter = Filter::Linear;
    sd.addressU = sd.addressV = sd.addressW = AddressMode::Repeat;
    sampler = dev->createSampler(sd);
    sd.minFilter = sd.magFilter = sd.mipFilter = Filter::Nearest;
    sd.addressU = sd.addressV = sd.addressW = AddressMode::ClampToEdge;
    samplerNearest = dev->createSampler(sd);
    if (!vsQuad.isValid() || !vsMesh.isValid() || !fs.isValid() || !vsComp.isValid() || !fsComp.isValid() || !layoutUbo.isValid() ||
        !layoutTex.isValid() || !sampler.isValid() || !samplerNearest.isValid())
        return false;
    uboStride = alignUp(static_cast<u64>(sizeof(FrameUbo)), static_cast<u64>(caps.uniformBufferAlignment));
    slots.resize(cfg.framesInFlight ? cfg.framesInFlight : 1u);
    for (Slot& sl : slots) {
        BufferDesc bd;
        bd.size = static_cast<u64>(cfg.maxQuads) * 4u * sizeof(QuadVertex);
        bd.usage = BufferUsage::Vertex;
        bd.memory = MemoryUsage::CpuToGpu;
        bd.debugName = "vfx_vb";
        sl.vb = dev->createBuffer(bd);
        bd.size = static_cast<u64>(max<u32>(1u, cfg.maxMeshInstances)) * sizeof(MeshInstanceData);
        bd.debugName = "vfx_inst";
        sl.inst = dev->createBuffer(bd);
        bd.size = uboStride * 2;
        bd.usage = BufferUsage::Uniform;
        bd.debugName = "vfx_ubo";
        sl.ubo = dev->createBuffer(bd);
        for (u32 k = 0; k < 2; ++k) {
            BindGroupEntry e;
            e.binding = 0;
            e.buffer = sl.ubo;
            e.bufferOffset = uboStride * k;
            e.bufferRange = sizeof(FrameUbo);
            BindGroupDesc gd;
            gd.layout = layoutUbo;
            gd.entries = Span<const BindGroupEntry>(&e, 1);
            gd.debugName = k == 0 ? "vfx_frame_full" : "vfx_frame_half";
            (k == 0 ? sl.groupFull : sl.groupHalf) = dev->createBindGroup(gd);
        }
        if (!sl.vb.isValid() || !sl.inst.isValid() || !sl.ubo.isValid() || !sl.groupFull.isValid() || !sl.groupHalf.isValid()) return false;
    }
    {
        // index buffer quad co dinh (u32)
        Vector<u32> idx{systemAllocator(), MemTag::Vfx};
        idx.resize(static_cast<usize>(cfg.maxQuads) * 6u);
        for (u32 q = 0; q < cfg.maxQuads; ++q) {
            const u32 b = q * 4u;
            u32* o = &idx[static_cast<usize>(q) * 6u];
            o[0] = b; o[1] = b + 1; o[2] = b + 2; o[3] = b; o[4] = b + 2; o[5] = b + 3;
        }
        BufferDesc bd;
        bd.size = idx.size() * sizeof(u32);
        bd.usage = BufferUsage::Index;
        bd.memory = MemoryUsage::GpuOnly;
        bd.debugName = "vfx_quad_ib";
        quadIb = dev->createBuffer(bd, Span<const u8>(reinterpret_cast<const u8*>(idx.data()), idx.size() * sizeof(u32)));
        if (!quadIb.isValid()) return false;
    }
    for (u32 t = 0; t < 2; ++t)
        for (u32 nd = 0; nd < 2; ++nd) psoQuad[t][nd] = makePso(false, 0, t, nd);
    {
        ColorTargetState ct;
        ct.format = targetFormat;
        ct.blendEnable = true;
        ct.srcColor = BlendFactor::One;
        ct.dstColor = BlendFactor::OneMinusSrcAlpha;
        ct.srcAlpha = BlendFactor::One;
        ct.dstAlpha = BlendFactor::OneMinusSrcAlpha;
        const BindGroupLayoutHandle layouts[1] = {layoutTex};
        RenderPipelineDesc pd;
        pd.vertex = vsComp;
        pd.fragment = fsComp;
        pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(layouts, 1);
        pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
        pd.depthStencil.format = Format::Undefined;
        pd.depthStencil.depthTest = false;
        pd.depthStencil.depthWrite = false;
        pd.cullMode = CullMode::None;
        pd.topology = PrimitiveTopology::TriangleList;
        pd.debugName = "vfx_composite";
        psoComposite = dev->createRenderPipeline(pd);
    }
    if (!psoQuad[0][0].isValid() || !psoQuad[0][1].isValid() || !psoQuad[1][0].isValid() || !psoQuad[1][1].isValid() || !psoComposite.isValid())
        return false;
    // texture trang (index 0) + depth gia (R32F = 0: khong co be mat)
    {
        TextureDesc td;
        td.width = td.height = 1;
        td.format = Format::RGBA8_UNORM;
        td.usage = TextureUsage::Sampled | TextureUsage::TransferDst;
        td.debugName = "vfx_white";
        Texture white;
        white.tex = dev->createTexture(td);
        const u8 px[4] = {255, 255, 255, 255};
        BufferDesc bd;
        bd.size = 4;
        bd.usage = BufferUsage::TransferSrc;
        bd.memory = MemoryUsage::CpuToGpu;
        Upload up;
        up.staging = dev->createBuffer(bd, Span<const u8>(px, 4));
        up.tex = white.tex;
        uploads.pushBack(up);
        white.group = makeTexGroup(white.tex, sampler, "vfx_white");
        textures.pushBack(white);
        td.format = Format::R32_FLOAT;
        td.debugName = "vfx_depth_dummy";
        dummyDepth = dev->createTexture(td);
        const f32 zero = 0.0f;
        Upload up2;
        up2.staging = dev->createBuffer(bd, Span<const u8>(reinterpret_cast<const u8*>(&zero), 4));
        up2.tex = dummyDepth;
        uploads.pushBack(up2);
        dummyDepthGroup = makeTexGroup(dummyDepth, samplerNearest, "vfx_depth_dummy");
        if (!white.tex.isValid() || !white.group.isValid() || !dummyDepth.isValid() || !dummyDepthGroup.isValid()) return false;
    }
    gpu = true;
    return true;
}

void VfxSystem::Impl::shutdownGpu() {
    if (!dev) return;
    dev->waitIdle();
    for (Upload& up : uploads) dev->destroyBuffer(up.staging);
    uploads.clear();
    for (Texture& t : textures) {
        if (t.group.isValid()) dev->destroyBindGroup(t.group);
        if (t.tex.isValid()) dev->destroyTexture(t.tex);
    }
    textures.clear();
    for (Mesh& m : meshes) {
        if (m.vb.isValid()) dev->destroyBuffer(m.vb);
        if (m.ib.isValid()) dev->destroyBuffer(m.ib);
    }
    meshes.clear();
    for (Slot& sl : slots) {
        if (sl.groupFull.isValid()) dev->destroyBindGroup(sl.groupFull);
        if (sl.groupHalf.isValid()) dev->destroyBindGroup(sl.groupHalf);
        if (sl.vb.isValid()) dev->destroyBuffer(sl.vb);
        if (sl.inst.isValid()) dev->destroyBuffer(sl.inst);
        if (sl.ubo.isValid()) dev->destroyBuffer(sl.ubo);
    }
    slots.clear();
    if (quadIb.isValid()) dev->destroyBuffer(quadIb);
    if (halfGroup.isValid()) dev->destroyBindGroup(halfGroup);
    if (halfRt.isValid()) dev->destroyTexture(halfRt);
    if (depthGroup.isValid()) dev->destroyBindGroup(depthGroup);
    if (dummyDepthGroup.isValid()) dev->destroyBindGroup(dummyDepthGroup);
    if (dummyDepth.isValid()) dev->destroyTexture(dummyDepth);
    for (MeshPso& mp : meshPsos) {
        for (u32 k = 0; k < 2; ++k)
            for (u32 nd = 0; nd < 2; ++nd)
                if (mp.pso[k][nd].isValid()) dev->destroyPipeline(mp.pso[k][nd]);
    }
    meshPsos.clear();
    for (u32 k = 0; k < 2; ++k)
        for (u32 nd = 0; nd < 2; ++nd)
            if (psoQuad[k][nd].isValid()) dev->destroyPipeline(psoQuad[k][nd]);
    if (psoComposite.isValid()) dev->destroyPipeline(psoComposite);
    if (layoutUbo.isValid()) dev->destroyBindGroupLayout(layoutUbo);
    if (layoutTex.isValid()) dev->destroyBindGroupLayout(layoutTex);
    if (sampler.isValid()) dev->destroySampler(sampler);
    if (samplerNearest.isValid()) dev->destroySampler(samplerNearest);
    if (vsQuad.isValid()) dev->destroyShader(vsQuad);
    if (vsMesh.isValid()) dev->destroyShader(vsMesh);
    if (fs.isValid()) dev->destroyShader(fs);
    if (vsComp.isValid()) dev->destroyShader(vsComp);
    if (fsComp.isValid()) dev->destroyShader(fsComp);
    gpu = false;
}

void VfxSystem::Impl::ensureHalfRt(u32 w, u32 h) {
    const u32 hw = max<u32>(1u, w / 2u), hh = max<u32>(1u, h / 2u);
    if (halfRt.isValid() && halfW == hw && halfH == hh) return;
    if (halfGroup.isValid()) dev->destroyBindGroup(halfGroup);
    if (halfRt.isValid()) dev->destroyTexture(halfRt);
    TextureDesc td;
    td.width = hw;
    td.height = hh;
    td.format = Format::RGBA8_UNORM;
    td.usage = TextureUsage::RenderTarget | TextureUsage::Sampled;
    td.debugName = "vfx_half";
    halfRt = dev->createTexture(td);
    halfGroup = makeTexGroup(halfRt, sampler, "vfx_half");
    halfW = hw;
    halfH = hh;
    owner->m_stats.halfResW = hw;
    owner->m_stats.halfResH = hh;
}

void VfxSystem::Impl::uploadFrame(const renderer::SceneRenderTarget& rt) {
    Slot& sl = slots[slot];
    if (!quadVerts.empty()) {
        void* p = dev->mapBuffer(sl.vb);
        std::memcpy(p, quadVerts.data(), quadVerts.size() * sizeof(QuadVertex));
        dev->unmapBuffer(sl.vb);
    }
    if (!meshInst.empty()) {
        void* p = dev->mapBuffer(sl.inst);
        std::memcpy(p, meshInst.data(), meshInst.size() * sizeof(MeshInstanceData));
        dev->unmapBuffer(sl.inst);
    }
    FrameUbo full, half;
    full.viewProj = half.viewProj = rt.preRotation * cam.proj * cam.view;
    full.params = float4(nearZ, 0.0f, 1.0f / static_cast<f32>(max<u32>(1u, rt.width)), 1.0f / static_cast<f32>(max<u32>(1u, rt.height)));
    half.params = float4(nearZ, 1.0f, 1.0f / static_cast<f32>(max<u32>(1u, halfW)), 1.0f / static_cast<f32>(max<u32>(1u, halfH)));
    auto* p = static_cast<u8*>(dev->mapBuffer(sl.ubo));
    std::memcpy(p, &full, sizeof(full));
    std::memcpy(p + uboStride, &half, sizeof(half));
    dev->unmapBuffer(sl.ubo);
    if (!uploads.empty()) {
        CommandList* cmd = dev->beginCommandList();
        cmd->pushDebugGroup("vfx_upload");
        for (Upload& up : uploads) {
            cmd->copyBufferToTexture(up.staging, 0, up.tex, up.mip, 0);
            dev->destroyBuffer(up.staging);
        }
        uploads.clear();
        cmd->popDebugGroup();
        CommandList* lists[] = {cmd};
        dev->submit(Span<CommandList* const>(lists, 1));
    }
}

void VfxSystem::Impl::recordDraws(CommandList* cmd, u32 target, const Slot& sl, BindGroupHandle depthGrp) {
    u32 curKind = ~0u, curMesh = ~0u, curTex = ~0u;
    PipelineHandle curPso;
    for (const Batch& b : batches) {
        if (!b.count || b.tex >= textures.size() || !textures[b.tex].group.isValid()) continue;
        const u32 noDepth = (b.kind & kBatchNoDepth) ? 1u : 0u;
        if ((b.kind & 1u) == kBatchQuad) {
            if (curKind != b.kind) {
                cmd->setPipeline(psoQuad[target][noDepth]);
                curPso = psoQuad[target][noDepth];
                cmd->setBindGroup(0, target == 0 ? sl.groupFull : sl.groupHalf);
                cmd->setBindGroup(2, depthGrp);
                cmd->setVertexBuffer(0, sl.vb);
                cmd->setIndexBuffer(quadIb, IndexFormat::U32);
                curKind = b.kind;
                curTex = ~0u;
            }
            if (curTex != b.tex) {
                cmd->setBindGroup(1, textures[b.tex].group);
                curTex = b.tex;
            }
            cmd->drawIndexed(b.count * 6u, 1, b.first * 6u, 0, 0);
        } else {
            const Mesh& mh = meshes[b.mesh];
            const PipelineHandle pso = meshPsoFor(mh.stride, target, noDepth);
            if (!pso.isValid()) continue;
            if (!(pso == curPso) || curKind != b.kind) {
                cmd->setPipeline(pso);
                curPso = pso;
                cmd->setBindGroup(0, target == 0 ? sl.groupFull : sl.groupHalf);
                cmd->setBindGroup(2, depthGrp);
                curKind = b.kind;
                curTex = ~0u;
                curMesh = ~0u;
            }
            if (curTex != b.tex) {
                cmd->setBindGroup(1, textures[b.tex].group);
                curTex = b.tex;
            }
            if (curMesh != b.mesh) {
                cmd->setVertexBuffer(0, mh.vb);
                cmd->setIndexBuffer(mh.ib, mh.indexFormat);
                curMesh = b.mesh;
            }
            cmd->setVertexBuffer(1, sl.inst, static_cast<u64>(b.first) * sizeof(MeshInstanceData));
            cmd->drawIndexed(mh.indexCount, b.count, 0, 0, 0);
        }
        ++owner->m_stats.draws;
    }
}

void VfxSystem::Impl::recordOverlay(CommandList* cmd) {
    if (!gpu || !prepared || batches.empty()) return;
    recordDraws(cmd, 0, slots[slot], dummyDepthGroup);
}

// ---------------------------------------------------------------------------
// texture / mesh / build
// ---------------------------------------------------------------------------
u32 VfxSystem::Impl::textureFor(AssetId id) {
    if (id == kInvalidAssetId) return 0; // trang
    for (u32 i = 0; i < textures.size(); ++i) {
        if (textures[i].id == id) return textures[i].failed ? 0 : i;
    }
    Texture t;
    t.id = id;
    t.failed = true;
    Vector<u8> blob{systemAllocator(), MemTag::Vfx};
    if (res && res->loadBlob(id, blob, resource::AssetType::Texture)) {
        const resource::TextureView tv = resource::TextureView::parse(blob.span());
        if (tv.valid()) {
            const resource::TextureHeader& h = *tv.header;
            const Format fmt = static_cast<Format>(h.format);
            if (fmt != Format::RGBA8_UNORM && fmt != Format::RGBA8_SRGB) {
                TE_LOG_WARN("vfx", "texture %016llx: dinh dang %u khong phai RGBA8 (cook --vfx dung rgba8)",
                            static_cast<unsigned long long>(id), static_cast<unsigned>(h.format));
            } else {
                t.failed = false;
                if (dev) {
                    TextureDesc td;
                    td.width = h.width;
                    td.height = h.height;
                    td.mipLevels = max<u32>(1u, h.mipCount);
                    td.format = Format::RGBA8_UNORM;
                    td.usage = TextureUsage::Sampled | TextureUsage::TransferDst;
                    td.debugName = "vfx_tex";
                    t.tex = dev->createTexture(td);
                    for (u32 m = 0; m < td.mipLevels; ++m) {
                        BufferDesc bd;
                        bd.size = h.mipSize[m];
                        bd.usage = BufferUsage::TransferSrc;
                        bd.memory = MemoryUsage::CpuToGpu;
                        bd.debugName = "vfx_tex_staging";
                        Upload up;
                        up.staging = dev->createBuffer(bd, tv.blob.subspan(h.mipOffset[m], h.mipSize[m]));
                        up.tex = t.tex;
                        up.mip = m;
                        uploads.pushBack(up);
                    }
                    t.group = makeTexGroup(t.tex, sampler, "vfx_tex");
                    if (!t.tex.isValid() || !t.group.isValid()) t.failed = true;
                }
            }
        }
    } else if (res) {
        TE_LOG_WARN("vfx", "texture %016llx: khong co trong pak", static_cast<unsigned long long>(id));
    }
    textures.pushBack(t);
    owner->m_stats.textures = static_cast<u32>(textures.size());
    return t.failed ? 0 : static_cast<u32>(textures.size() - 1);
}

u32 VfxSystem::Impl::meshFor(AssetId id) {
    if (id == kInvalidAssetId) return ~0u;
    for (u32 i = 0; i < meshes.size(); ++i) {
        if (meshes[i].id == id) return i;
    }
    Mesh m;
    m.id = id;
    m.failed = true;
    Vector<u8> blob{systemAllocator(), MemTag::Vfx};
    if (res && res->loadBlob(id, blob, resource::AssetType::Mesh)) {
        const resource::MeshView mv = resource::MeshView::parse(blob.span());
        if (mv.valid() && !(mv.header->header.flags & resource::MeshFlag_HasSkin)) {
            const resource::MeshHeader& h = *mv.header;
            m.posOffset = h.posOffset;
            m.posScale = h.posScale;
            m.stride = h.vertexStride;
            m.indexFormat = (h.header.flags & resource::MeshFlag_Index32) ? IndexFormat::U32 : IndexFormat::U16;
            m.indexCount = h.lods[0].indexCount;
            m.radius = max(length(h.posScale), 0.01f);
            m.failed = false;
            if (dev) {
                BufferDesc bd;
                bd.size = mv.vertexData().size();
                bd.usage = BufferUsage::Vertex;
                bd.memory = MemoryUsage::GpuOnly;
                bd.debugName = "vfx_mesh_vb";
                m.vb = dev->createBuffer(bd, mv.vertexData());
                bd.size = mv.indexData().size();
                bd.usage = BufferUsage::Index;
                bd.debugName = "vfx_mesh_ib";
                m.ib = dev->createBuffer(bd, mv.indexData());
                if (!m.vb.isValid() || !m.ib.isValid() || !meshPsoFor(m.stride, 0, 0).isValid()) m.failed = true;
            }
        } else {
            TE_LOG_WARN("vfx", "mesh %016llx: khong hop le hoac co skin", static_cast<unsigned long long>(id));
        }
    } else if (res) {
        TE_LOG_WARN("vfx", "mesh %016llx: khong co trong pak", static_cast<unsigned long long>(id));
    }
    meshes.pushBack(m);
    owner->m_stats.meshes = static_cast<u32>(meshes.size());
    return static_cast<u32>(meshes.size() - 1);
}

void VfxSystem::Impl::build() {
    quadVerts.clear();
    meshInst.clear();
    batches.clear();
    drawOrder.clear();
    VfxStats& st = owner->m_stats;
    st.culled = 0;
    st.quadsDropped = 0;
    st.particlesDrawn = 0;
    for (u32 i = 0; i < instances.size(); ++i) {
        Instance& in = instances[i];
        if (!in.alive) continue;
        const Effect& ef = effects[in.effect];
        in.distance = hasCam ? length(in.pos - camPos) : 0.0f;
        // ban kinh: hieu ung * scale + hat bay xa (uoc luong 1 lan: boundsRadius da gom toc do * doi song)
        in.culled = hasCam && !sphereVisible(in.pos, ef.boundsRadius * in.scale);
        if (in.culled) {
            ++st.culled;
            continue;
        }
        drawOrder.pushBack(i);
    }
    std::sort(drawOrder.begin(), drawOrder.end(), [&](u32 a, u32 b) { return instances[a].distance > instances[b].distance; });
    f32 fillPx = 0.0f;
    Batch cur;
    for (u32 oi = 0; oi < drawOrder.size(); ++oi) {
        Instance& in = instances[drawOrder[oi]];
        const Effect& ef = effects[in.effect];
        for (u32 k = 0; k < in.nodeCount; ++k) {
            NodeState* ns = in.nodes[k];
            if (!ns || k >= ef.emitterCount) continue;
            const f32 before = fillPx;
            buildNode(in, *ns, ef.emitters[k], ef.nodes[k], ef, cur, fillPx);
            ns->fill = fillPx - before;
            st.particlesDrawn += ns->count();
        }
    }
    closeBatch(cur);
    const f32 screenPx = static_cast<f32>(viewW) * static_cast<f32>(viewH);
    lastFill = hasCam ? fillPx / max(screenPx, 1.0f) : 0.0f;
    st.fillScreens = lastFill;
    st.quads = static_cast<u32>(quadVerts.size() / 4u);
    st.meshInstances = static_cast<u32>(meshInst.size());
}

// ---------------------------------------------------------------------------
// VfxSystem
// ---------------------------------------------------------------------------
VfxSystem::~VfxSystem() {
    if (m_impl) shutdown();
}

bool VfxSystem::init(const VfxConfig& cfg) { return init(nullptr, nullptr, cfg); }

bool VfxSystem::init(Device* dev, resource::ResourceSystem* res, const VfxConfig& cfg) {
    TE_ASSERT(!m_impl);
    m_config = cfg;
    m_stats = VfxStats{};
    m_impl = systemAllocator().create<Impl>(MemTag::Vfx);
    if (!m_impl) return false;
    Impl* im = m_impl;
    im->owner = this;
    im->dev = dev;
    im->res = res;
    im->cfg = cfg;
    im->cfg.qualityTier = min<u8>(cfg.qualityTier, 2u);
    im->seedRng.s = cfg.seed ? cfg.seed * 2654435761u : 2463534242u;
    im->instances.resize(max<u32>(1u, cfg.maxInstances));
    for (Impl::Instance& in : im->instances) in = Impl::Instance{};
    if (dev && !im->initGpu()) {
        TE_LOG_ERROR("vfx", "init GPU that bai");
        shutdown();
        return false;
    }
    TE_LOG_INFO("vfx", "init: %s, toi da %u instance, %u quad/frame, ngan sach fill %.1fx man hinh, half-res %s, tier %u", dev ? "co GPU" : "headless",
                cfg.maxInstances, cfg.maxQuads, static_cast<f64>(cfg.fillBudgetScreens),
                cfg.halfRes == 0 ? "tat" : cfg.halfRes == 1 ? "bat" : "tu dong", static_cast<unsigned>(im->cfg.qualityTier));
    return true;
}

void VfxSystem::shutdown() {
    Impl* im = m_impl;
    if (!im) return;
    im->shutdownGpu();
    for (Impl::NodeState* e : im->nodePool) systemAllocator().destroy(e, MemTag::Vfx);
    im->nodePool.clear();
    im->freeNodes.clear();
    TE_LOG_DEBUG("vfx", "shutdown (%llu update, %u hieu ung)", static_cast<unsigned long long>(m_stats.updates), m_stats.effects);
    systemAllocator().destroy(im, MemTag::Vfx);
    m_impl = nullptr;
}

EffectHandle VfxSystem::loadEffect(Span<const u8> blob, AssetId id) {
    Impl* im = m_impl;
    if (!im) return {};
    if (id != kInvalidAssetId) {
        for (u32 i = 0; i < im->effects.size(); ++i) {
            if (im->effects[i].alive && im->effects[i].id == id) return EffectHandle{Impl::makeHandle(i, im->effects[i].gen)};
        }
    }
    const resource::VfxEffectView v = resource::VfxEffectView::parse(blob);
    if (!v.valid()) {
        TE_LOG_ERROR("vfx", "hieu ung %016llx: blob khong hop le", static_cast<unsigned long long>(id));
        return {};
    }
    u32 idx = ~0u;
    for (u32 i = 0; i < im->effects.size(); ++i) {
        if (!im->effects[i].alive) {
            idx = i;
            break;
        }
    }
    if (idx == ~0u) {
        if (im->effects.size() >= kMaxEffects) {
            TE_LOG_WARN("vfx", "qua %u hieu ung", kMaxEffects);
            return {};
        }
        im->effects.pushBack(Impl::Effect{});
        idx = static_cast<u32>(im->effects.size() - 1);
    }
    Impl::Effect& ef = im->effects[idx];
    ef.id = id;
    ef.blob.clear();
    ef.blob.append(blob);
    std::snprintf(ef.name, sizeof(ef.name), "%s", v.name());
    ef.emitterCount = min<u32>(v.header->emitterCount, kMaxNodes);
    ef.boundsRadius = v.header->boundsRadius;
    ef.duration = v.header->duration;
    // view lai tren blob da copy (con tro on dinh)
    const resource::VfxEffectView own = resource::VfxEffectView::parse(ef.blob.span());
    ef.emitters = own.emitters().data();
    ef.curves = own.curveCount() ? own.curve(0) : nullptr;
    ef.curveCount = own.curveCount();
    // node: asset cu (v12 XML) khong co -> mac dinh (goc, LegacyRate, bam theo flag Local)
    const Span<const VfxNodeData> nds = own.nodes();
    ef.nodes.clear();
    ef.nodes.resize(ef.emitterCount);
    u32 children = 0;
    for (u32 k = 0; k < ef.emitterCount; ++k) {
        VfxNodeData& nd = ef.nodes[k];
        if (k < nds.size()) {
            nd = nds[k];
            if (nd.parent != kVfxNoParent && (nd.parent >= k || nd.parent >= kMaxNodes)) nd.parent = kVfxNoParent; // view da kiem tra; phong thu
        } else {
            nd = VfxNodeData{};
            const bool local = (ef.emitters[k].flags & resource::VfxFlag_Local) != 0;
            nd.bindPos = nd.bindRot = nd.bindScale = static_cast<u8>(local ? VfxBind::Always : VfxBind::WhenCreating);
        }
        if (nd.parent != kVfxNoParent) ++children;
    }
    std::memset(ef.childCount, 0, sizeof(ef.childCount));
    std::memset(ef.childSlot, 0, sizeof(ef.childSlot));
    for (u32 k = 0; k < ef.emitterCount; ++k) {
        const u8 p = ef.nodes[k].parent;
        if (p == kVfxNoParent) continue;
        if (ef.childCount[p] >= kMaxChildren) {
            TE_LOG_WARN("vfx", "hieu ung '%s': node %u co qua %u con, node %u bi tach thanh goc", ef.name, p, kMaxChildren, k);
            ef.nodes[k].parent = kVfxNoParent;
            continue;
        }
        ef.childSlot[k] = ef.childCount[p];
        ef.children[p][ef.childCount[p]++] = static_cast<u8>(k);
    }
    ef.alive = true;
    ef.gen = static_cast<u16>(ef.gen + 1u);
    if (ef.gen == 0) ef.gen = 1;
    m_stats.effects = 0;
    for (const Impl::Effect& e : im->effects) m_stats.effects += e.alive ? 1u : 0u;
    TE_LOG_INFO("vfx", "hieu ung '%s': %u node (%u con, %u curve), ban kinh %.1f m, %s", ef.name, ef.emitterCount, children, ef.curveCount,
                static_cast<f64>(ef.boundsRadius), ef.duration > 0.0f ? "mot lan" : "lap");
    return EffectHandle{Impl::makeHandle(idx, ef.gen)};
}

EffectHandle VfxSystem::loadEffectAsset(const char* logicalPath) {
    Impl* im = m_impl;
    if (!im || !logicalPath) return {};
    const AssetId id = resource::makeAssetId(logicalPath);
    for (u32 i = 0; i < im->effects.size(); ++i) {
        if (im->effects[i].alive && im->effects[i].id == id) return EffectHandle{Impl::makeHandle(i, im->effects[i].gen)};
    }
    if (!im->res) return {};
    Vector<u8> blob{systemAllocator(), MemTag::Vfx};
    if (!im->res->loadBlob(id, blob, resource::AssetType::VfxEffect)) {
        TE_LOG_WARN("vfx", "hieu ung '%s': khong co trong pak", logicalPath);
        return {};
    }
    return loadEffect(blob.span(), id);
}

const char* VfxSystem::effectName(EffectHandle h) const noexcept {
    const u32 i = m_impl ? m_impl->effectIndex(h) : ~0u;
    return i == ~0u ? "" : m_impl->effects[i].name;
}
u32 VfxSystem::effectEmitterCount(EffectHandle h) const noexcept {
    const u32 i = m_impl ? m_impl->effectIndex(h) : ~0u;
    return i == ~0u ? 0u : m_impl->effects[i].emitterCount;
}
void VfxSystem::setSoundCallback(VfxSoundFn fn, void* user) {
    if (!m_impl) return;
    m_impl->soundFn = fn;
    m_impl->soundUser = user;
}
void VfxSystem::setQualityTier(u8 tier) {
    m_config.qualityTier = min<u8>(tier, 2u);
    if (m_impl) m_impl->cfg.qualityTier = m_config.qualityTier;
}

VfxInstance VfxSystem::spawn(EffectHandle effect, float3 position, f32 yawRad, f32 scale) {
    const VfxInstance h = spawn(effect, position, quat::fromAxisAngle(float3::unitY(), yawRad), scale);
    if (h.isValid()) m_impl->instances[Impl::idxOf(h.value)].yaw = yawRad;
    return h;
}

VfxInstance VfxSystem::spawn(EffectHandle effect, float3 position, quat rotation, f32 scale) {
    Impl* im = m_impl;
    const u32 ei = im ? im->effectIndex(effect) : ~0u;
    if (ei == ~0u) return {};
    u32 idx = ~0u;
    for (u32 i = 0; i < im->instances.size(); ++i) {
        if (!im->instances[i].alive) {
            idx = i;
            break;
        }
    }
    if (idx == ~0u) {
        TE_LOG_WARN("vfx", "het cho instance (%u)", im->cfg.maxInstances);
        return {};
    }
    Impl::Instance& in = im->instances[idx];
    const u16 gen = in.gen;
    in = Impl::Instance{};
    in.gen = gen;
    in.effect = ei;
    in.pos = in.prevPos = position;
    in.q = normalize(rotation);
    in.scale = scale > 0.0f ? scale : 1.0f;
    in.alive = true;
    const Impl::Effect& ef = im->effects[ei];
    in.nodeCount = ef.emitterCount;
    bool prewarm = false;
    f32 prewarmSec = 0.0f;
    for (u32 k = 0; k < in.nodeCount; ++k) {
        Impl::NodeState* ns = im->acquireNode();
        in.nodes[k] = ns;
        if (!ns) continue;
        const VfxEmitterData& ed = ef.emitters[k];
        const VfxNodeData& nd = ef.nodes[k];
        ns->nodeIndex = k;
        ns->rng.s = im->seedRng.next() | 1u;
        ns->texIdx = im->textureFor(ed.texture);
        ns->meshIdx = ed.renderMode == static_cast<u8>(VfxRenderMode::Mesh) ? im->meshFor(ed.mesh) : ~0u;
        ns->started = nd.startTrigger == static_cast<u8>(VfxTrigger::None);
        ns->nextGen = ns->rng.range(nd.genOffsetMin, nd.genOffsetMax);
        if (ed.flags & resource::VfxFlag_Prewarm) {
            prewarm = true;
            prewarmSec = max(prewarmSec, min(ed.duration + ed.delay, 3.0f));
        }
    }
    if (prewarm) {
        for (f32 t = 0.0f; t < prewarmSec; t += kPrewarmStep) im->simInstance(in, kPrewarmStep);
        for (u32 k = 0; k < in.nodeCount; ++k)
            if (in.nodes[k]) in.nodes[k]->sounds.clear(); // khong phat am thanh cua phan sim truoc
    }
    m_stats.instances = 0;
    for (const Impl::Instance& x : im->instances) m_stats.instances += x.alive ? 1u : 0u;
    return VfxInstance{Impl::makeHandle(idx, gen)};
}

VfxInstance VfxSystem::spawnAsset(const char* logicalPath, float3 position, f32 yawRad, f32 scale) {
    return spawn(loadEffectAsset(logicalPath), position, yawRad, scale);
}

bool VfxSystem::setTransform(VfxInstance h, float3 position, f32 yawRad) {
    const u32 i = m_impl ? m_impl->instanceIndex(h) : ~0u;
    if (i == ~0u) return false;
    Impl::Instance& in = m_impl->instances[i];
    in.pos = position;
    in.yaw = yawRad;
    in.q = quat::fromAxisAngle(float3::unitY(), yawRad);
    return true;
}
bool VfxSystem::setTransform(VfxInstance h, float3 position, quat rotation) {
    const u32 i = m_impl ? m_impl->instanceIndex(h) : ~0u;
    if (i == ~0u) return false;
    Impl::Instance& in = m_impl->instances[i];
    in.pos = position;
    in.q = normalize(rotation);
    return true;
}
bool VfxSystem::setScale(VfxInstance h, f32 scale) {
    const u32 i = m_impl ? m_impl->instanceIndex(h) : ~0u;
    if (i == ~0u) return false;
    m_impl->instances[i].scale = scale > 0.0f ? scale : 1.0f;
    return true;
}
bool VfxSystem::setParam(VfxInstance h, u32 index, f32 value) {
    const u32 i = m_impl ? m_impl->instanceIndex(h) : ~0u;
    if (i == ~0u || index >= kVfxDynParams) return false;
    m_impl->instances[i].params[index] = value;
    return true;
}
f32 VfxSystem::param(VfxInstance h, u32 index) const noexcept {
    const u32 i = m_impl ? m_impl->instanceIndex(h) : ~0u;
    return (i == ~0u || index >= kVfxDynParams) ? 0.0f : m_impl->instances[i].params[index];
}
bool VfxSystem::setTarget(VfxInstance h, float3 worldPos) {
    const u32 i = m_impl ? m_impl->instanceIndex(h) : ~0u;
    if (i == ~0u) return false;
    m_impl->instances[i].target = worldPos;
    m_impl->instances[i].hasTarget = true;
    return true;
}
bool VfxSystem::clearTarget(VfxInstance h) {
    const u32 i = m_impl ? m_impl->instanceIndex(h) : ~0u;
    if (i == ~0u) return false;
    m_impl->instances[i].hasTarget = false;
    return true;
}
bool VfxSystem::trigger(VfxInstance h, u32 index) {
    const u32 i = m_impl ? m_impl->instanceIndex(h) : ~0u;
    if (i == ~0u || index < 1 || index > 4) return false;
    m_impl->instances[i].triggers |= 1u << (index - 1u);
    return true;
}
bool VfxSystem::stop(VfxInstance h, bool immediate) {
    const u32 i = m_impl ? m_impl->instanceIndex(h) : ~0u;
    if (i == ~0u) return false;
    Impl::Instance& in = m_impl->instances[i];
    if (immediate) {
        m_impl->releaseInstance(in);
        if (m_stats.instances) --m_stats.instances;
    } else {
        in.stopping = true;
    }
    return true;
}
void VfxSystem::stopAll(bool immediate) {
    if (!m_impl) return;
    for (Impl::Instance& in : m_impl->instances) {
        if (!in.alive) continue;
        if (immediate) m_impl->releaseInstance(in);
        else in.stopping = true;
    }
    if (immediate) m_stats.instances = 0;
}
bool VfxSystem::alive(VfxInstance h) const noexcept { return m_impl && m_impl->instanceIndex(h) != ~0u; }
u32 VfxSystem::particleCount(VfxInstance h) const noexcept {
    const u32 i = m_impl ? m_impl->instanceIndex(h) : ~0u;
    if (i == ~0u) return 0;
    const Impl::Instance& in = m_impl->instances[i];
    u32 n = 0;
    for (u32 k = 0; k < in.nodeCount; ++k) n += in.nodes[k] ? in.nodes[k]->count() : 0u;
    return n;
}
float3 VfxSystem::position(VfxInstance h) const noexcept {
    const u32 i = m_impl ? m_impl->instanceIndex(h) : ~0u;
    return i == ~0u ? float3() : m_impl->instances[i].pos;
}

void VfxSystem::update(f32 dt) {
    if (!m_impl) return;
    if (m_impl->hasCam) update(dt, m_impl->cam, m_impl->viewW, m_impl->viewH);
    else {
        renderer::SceneCamera c;
        c.view = float4x4::identity();
        c.proj = float4x4::perspectiveReverseZInfinite(radians(60.0f), 16.0f / 9.0f, 0.1f);
        update(dt, c, 1280, 720);
        m_impl->hasCam = false;
    }
}

void VfxSystem::update(f32 dt, const renderer::SceneCamera& cam, u32 width, u32 height) {
    Impl* im = m_impl;
    if (!im) return;
    dt = clamp(dt, 0.0f, 0.1f);
    Stopwatch sw;
    im->setCamera(cam, float4x4::identity(), width, height);
    im->prepared = false;
    ++m_stats.updates;
    // van toc instance (inherit)
    Vector<u32>& live = im->live;
    live.clear();
    for (u32 i = 0; i < im->instances.size(); ++i) {
        Impl::Instance& in = im->instances[i];
        if (!in.alive) continue;
        if (in.hasPrev && dt >= 1e-3f) {
            in.vel = (in.pos - in.prevPos) * (1.0f / dt);
            const f32 sp = length(in.vel);
            if (sp > kMaxInstanceSpeed) in.vel = in.vel * (kMaxInstanceSpeed / sp); // teleport/frame ngan -> khong bay xa
            in.prevPos = in.pos;
        } else if (!in.hasPrev) {
            in.prevPos = in.pos;
        }
        in.hasPrev = true;
        live.pushBack(i);
    }
    // sim: job theo instance (moi node rng rieng -> ket qua khong doi theo thread). Thong ke killed cong tu nhieu thread
    // -> dem rieng tai day (sim chi doc owner->m_stats.killed khi 1 thread).
    JobSystem* jobs = im->res ? im->res->jobs() : nullptr;
    u32 totalParticles = 0;
    for (u32 i : live) {
        for (u32 k = 0; k < im->instances[i].nodeCount; ++k)
            totalParticles += im->instances[i].nodes[k] ? im->instances[i].nodes[k]->count() : 0u;
    }
    const u32 killedBefore = m_stats.killed;
    if (jobs && jobs->isRunning() && live.size() >= 2 && totalParticles >= 512) {
        jobs->parallelFor(static_cast<u32>(live.size()), 1, [&](u32 b, u32 e) {
            for (u32 j = b; j < e; ++j) im->simInstance(im->instances[live[j]], dt);
        });
        m_stats.killed = killedBefore; // dem song song khong chinh xac -> bo qua (thong ke debug)
    } else {
        for (u32 i : live) im->simInstance(im->instances[i], dt);
    }
    // xoa trigger ngoai (1 frame), am thanh -> callback, giai phong instance xong
    for (u32 i : live) {
        Impl::Instance& in = im->instances[i];
        in.triggers = 0;
        for (u32 k = 0; k < in.nodeCount; ++k) {
            Impl::NodeState* ns = in.nodes[k];
            if (!ns || ns->sounds.empty()) continue;
            m_stats.soundEvents += static_cast<u32>(ns->sounds.size());
            if (im->soundFn) {
                for (const VfxSoundEvent& se : ns->sounds) im->soundFn(se, im->soundUser);
            }
            ns->sounds.clear();
        }
        if (im->instanceDone(in)) im->releaseInstance(in);
    }
    m_stats.simMs = static_cast<f32>(sw.elapsedMs());
    // dung dinh + fill
    Stopwatch sb;
    im->build();
    // throttle: vuot ngan sach -> giam rate (muot), > 1.5x -> tat node uu tien thap (< 128)
    const f32 budget = max(im->cfg.fillBudgetScreens, 0.05f);
    const f32 target = im->lastFill > budget ? budget / im->lastFill : 1.0f;
    im->throttle = clamp(lerp(im->throttle, target, 0.25f), 0.05f, 1.0f);
    m_stats.throttle = im->throttle;
    const bool cutLow = im->lastFill > budget * 1.5f, restore = im->lastFill < budget * 0.8f;
    u32 particles = 0, emitters = 0, instances = 0, throttled = 0, children = 0;
    for (Impl::Instance& in : im->instances) {
        if (!in.alive) continue;
        ++instances;
        const Impl::Effect& ef = im->effects[in.effect];
        for (u32 k = 0; k < in.nodeCount; ++k) {
            Impl::NodeState* ns = in.nodes[k];
            if (!ns || k >= ef.emitterCount) continue;
            ++emitters;
            particles += ns->count();
            if (ef.nodes[k].parent != kVfxNoParent) children += ns->count();
            if (cutLow && ef.emitters[k].priority < 128) ns->throttled = true;
            else if (restore) ns->throttled = false;
            throttled += ns->throttled ? 1u : 0u;
        }
    }
    m_stats.particles = particles;
    m_stats.emitters = emitters;
    m_stats.instances = instances;
    m_stats.throttledEmitters = throttled;
    m_stats.children = children;
    // half-res tu dong
    if (im->cfg.halfRes == 1) im->halfActive = true;
    else if (im->cfg.halfRes == 0) im->halfActive = false;
    else {
        if (!im->halfActive && im->lastFill > im->cfg.halfResOn) im->halfActive = true;
        else if (im->halfActive && im->lastFill < im->cfg.halfResOff) im->halfActive = false;
    }
    m_stats.halfResActive = im->halfActive && im->gpu;
    m_stats.buildMs = static_cast<f32>(sb.elapsedMs());
}

void VfxSystem::prepare(renderer::SceneRenderTarget& rt) {
    Impl* im = m_impl;
    if (!im || !im->gpu) return;
    m_stats.draws = 0;
    im->slot = (im->slot + 1) % static_cast<u32>(im->slots.size());
    const u32 samples = rt.sampleCount > 1 && rt.msaaColor.isValid() ? rt.sampleCount : 1u;
    if (samples > 1) {
        im->halfActive = false; // depth MSAA khong sample duoc -> hat ve full-res trong pass chinh
        m_stats.halfResActive = false;
    }
    if (samples != im->overlaySamples) {
        Device* dev = im->dev;
        dev->waitIdle();
        for (u32 nd = 0; nd < 2; ++nd)
            if (im->psoQuad[0][nd].isValid()) dev->destroyPipeline(im->psoQuad[0][nd]);
        for (Impl::MeshPso& mp : im->meshPsos) {
            for (u32 nd = 0; nd < 2; ++nd) {
                if (mp.pso[0][nd].isValid()) dev->destroyPipeline(mp.pso[0][nd]);
                mp.pso[0][nd] = PipelineHandle{};
            }
        }
        im->overlaySamples = samples;
        for (u32 nd = 0; nd < 2; ++nd) im->psoQuad[0][nd] = im->makePso(false, 0, 0, nd);
    }
    if (im->halfActive) im->ensureHalfRt(rt.width, rt.height);
    im->uploadFrame(rt);
    im->prepared = true;
    if (im->halfActive) {
        rt.storeDepth = true;
    } else if (!im->batches.empty()) {
        rt.overlay = &Impl::overlayThunk;
        rt.overlayUser = im;
    }
}

void VfxSystem::render(const renderer::SceneRenderTarget& rt) {
    Impl* im = m_impl;
    if (!im || !im->gpu || !im->prepared || !im->halfActive) return;
    Device* dev = im->dev;
    if (!(im->depthBound == rt.depth) || !im->depthGroup.isValid()) {
        if (im->depthGroup.isValid()) dev->destroyBindGroup(im->depthGroup);
        im->depthGroup = rt.depth.isValid() ? im->makeTexGroup(rt.depth, im->samplerNearest, "vfx_depth") : BindGroupHandle{};
        im->depthBound = rt.depth;
    }
    const BindGroupHandle depthGrp = im->depthGroup.isValid() ? im->depthGroup : im->dummyDepthGroup;
    CommandList* cmd = dev->beginCommandList();
    cmd->pushDebugGroup("vfx_half");
    {
        ColorAttachment ca;
        ca.texture = im->halfRt;
        ca.load = LoadOp::Clear;
        ca.store = StoreOp::Store;
        ca.clear.color[0] = ca.clear.color[1] = ca.clear.color[2] = ca.clear.color[3] = 0.0f;
        RenderPassDesc rp;
        rp.colors = Span<const ColorAttachment>(&ca, 1);
        rp.width = im->halfW;
        rp.height = im->halfH;
        rp.debugName = "vfx_half";
        cmd->beginRenderPass(rp);
        if (!im->batches.empty()) im->recordDraws(cmd, 1, im->slots[im->slot], depthGrp);
        cmd->endRenderPass();
    }
    {
        ColorAttachment ca;
        ca.texture = rt.color;
        ca.load = LoadOp::Load;
        ca.store = StoreOp::Store;
        RenderPassDesc rp;
        rp.colors = Span<const ColorAttachment>(&ca, 1);
        rp.width = rt.width;
        rp.height = rt.height;
        rp.debugName = "vfx_composite";
        cmd->beginRenderPass(rp);
        cmd->setPipeline(im->psoComposite);
        cmd->setBindGroup(0, im->halfGroup);
        cmd->draw(3, 1, 0, 0);
        ++m_stats.draws;
        cmd->endRenderPass();
    }
    cmd->popDebugGroup();
    CommandList* lists[] = {cmd};
    dev->submit(Span<CommandList* const>(lists, 1));
}

bool VfxSystem::wantsSampledDepth() const noexcept { return m_impl && m_impl->gpu && m_impl->cfg.halfRes != 0; }
void VfxSystem::setHalfRes(u8 mode) {
    m_config.halfRes = mode;
    if (m_impl) m_impl->cfg.halfRes = mode;
}
void VfxSystem::setFillBudget(f32 screens) {
    m_config.fillBudgetScreens = screens;
    if (m_impl) m_impl->cfg.fillBudgetScreens = screens;
}

} // namespace te::vfx
