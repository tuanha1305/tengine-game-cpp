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
using resource::VfxBlend;
using resource::VfxEmitterData;
using resource::VfxRenderMode;
using resource::VfxShape;

namespace {

constexpr f32 kMaxInstanceSpeed = 50.0f; // m/s: van toc instance toi da cho inherit
constexpr u32 kTrailMax = 8;             // diem duoi moi hat
constexpr u32 kMaxEmittersPerEffect = 16; // runtime (asset cho phep 64, cooker gioi han 16)
constexpr u32 kMaxEffects = 256;
constexpr u32 kBatchQuad = 0, kBatchMesh = 1;
constexpr f32 kPrewarmStep = 1.0f / 30.0f;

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

// xorshift32: moi emitter 1 trang thai -> ket qua khong phu thuoc so thread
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
inline float4 lutSample(const u32* lut, f32 t) noexcept {
    const f32 f = saturate(t) * 7.0f;
    const u32 i = static_cast<u32>(f);
    const u32 j = i < 7 ? i + 1 : 7;
    const f32 k = f - static_cast<f32>(i);
    const float4 a = unpackColor(lut[i]), b = unpackColor(lut[j]);
    return float4(lerp(a.x, b.x, k), lerp(a.y, b.y, k), lerp(a.z, b.z, k), lerp(a.w, b.w, k));
}
inline float3 rotateY(float3 v, f32 s, f32 c) noexcept { return float3(v.x * c + v.z * s, v.y, -v.x * s + v.z * c); }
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

} // namespace

struct VfxSystem::Impl {
    VfxSystem* owner = nullptr;
    Device* dev = nullptr;
    resource::ResourceSystem* res = nullptr;
    VfxConfig cfg;

    struct Effect {
        AssetId id = kInvalidAssetId;
        Vector<u8> blob{systemAllocator(), MemTag::Vfx};
        char name[48] = {};
        u32 emitterCount = 0;
        f32 boundsRadius = 1.0f;
        f32 duration = 0.0f;
        u16 gen = 1;
        bool alive = false;
        resource::VfxEffectView view() const noexcept { return resource::VfxEffectView::parse(blob.span()); }
    };
    Vector<Effect> effects{systemAllocator(), MemTag::Vfx};

    // Trang thai 1 emitter cua 1 instance: SoA, rng rieng -> sim doc lap (job)
    struct EmitterState {
        u32 emitterIndex = 0;
        Rng rng;
        f32 time = 0.0f, spawnAcc = 0.0f;
        u32 burstCycle = ~0u;
        bool emitting = true, throttled = false, soft = false;
        u32 texIdx = 0, meshIdx = ~0u;
        u32 count = 0;
        f32 fill = 0.0f;
        Vector<f32> px{systemAllocator(), MemTag::Vfx}, py{systemAllocator(), MemTag::Vfx}, pz{systemAllocator(), MemTag::Vfx};
        Vector<f32> vx{systemAllocator(), MemTag::Vfx}, vy{systemAllocator(), MemTag::Vfx}, vz{systemAllocator(), MemTag::Vfx};
        Vector<f32> age{systemAllocator(), MemTag::Vfx}, life{systemAllocator(), MemTag::Vfx}, size0{systemAllocator(), MemTag::Vfx};
        Vector<f32> rot{systemAllocator(), MemTag::Vfx}, rotVel{systemAllocator(), MemTag::Vfx};
        Vector<u32> seed{systemAllocator(), MemTag::Vfx};
        // trail: ring kTrailMax diem / hat
        Vector<float3> trailPts{systemAllocator(), MemTag::Vfx};
        Vector<f32> trailTime{systemAllocator(), MemTag::Vfx};
        Vector<float3> trailLast{systemAllocator(), MemTag::Vfx};
        Vector<u8> trailCount{systemAllocator(), MemTag::Vfx}, trailHead{systemAllocator(), MemTag::Vfx};
        Vector<u32> order{systemAllocator(), MemTag::Vfx}; // sap xep khi ve
        void reset() {
            time = spawnAcc = 0.0f;
            burstCycle = ~0u;
            emitting = true;
            throttled = false;
            count = 0;
            fill = 0.0f;
            px.clear(); py.clear(); pz.clear(); vx.clear(); vy.clear(); vz.clear();
            age.clear(); life.clear(); size0.clear(); rot.clear(); rotVel.clear(); seed.clear();
            trailPts.clear(); trailTime.clear(); trailLast.clear(); trailCount.clear(); trailHead.clear();
        }
        void add(float3 p, float3 v, f32 lf, f32 sz, f32 r0, f32 rv, u32 sd, bool trail) {
            px.pushBack(p.x); py.pushBack(p.y); pz.pushBack(p.z);
            vx.pushBack(v.x); vy.pushBack(v.y); vz.pushBack(v.z);
            age.pushBack(0.0f); life.pushBack(lf); size0.pushBack(sz); rot.pushBack(r0); rotVel.pushBack(rv); seed.pushBack(sd);
            if (trail) {
                for (u32 k = 0; k < kTrailMax; ++k) {
                    trailPts.pushBack(p);
                    trailTime.pushBack(0.0f);
                }
                trailLast.pushBack(p);
                trailCount.pushBack(0);
                trailHead.pushBack(0);
            }
            ++count;
        }
        void kill(u32 i, bool trail) {
            const u32 last = count - 1;
            if (i != last) {
                px[i] = px[last]; py[i] = py[last]; pz[i] = pz[last];
                vx[i] = vx[last]; vy[i] = vy[last]; vz[i] = vz[last];
                age[i] = age[last]; life[i] = life[last]; size0[i] = size0[last]; rot[i] = rot[last]; rotVel[i] = rotVel[last];
                seed[i] = seed[last];
                if (trail) {
                    for (u32 k = 0; k < kTrailMax; ++k) {
                        trailPts[i * kTrailMax + k] = trailPts[last * kTrailMax + k];
                        trailTime[i * kTrailMax + k] = trailTime[last * kTrailMax + k];
                    }
                    trailLast[i] = trailLast[last];
                    trailCount[i] = trailCount[last];
                    trailHead[i] = trailHead[last];
                }
            }
            px.popBack(); py.popBack(); pz.popBack(); vx.popBack(); vy.popBack(); vz.popBack();
            age.popBack(); life.popBack(); size0.popBack(); rot.popBack(); rotVel.popBack(); seed.popBack();
            if (trail) {
                for (u32 k = 0; k < kTrailMax; ++k) {
                    trailPts.popBack();
                    trailTime.popBack();
                }
                trailLast.popBack();
                trailCount.popBack();
                trailHead.popBack();
            }
            --count;
        }
    };
    Vector<EmitterState*> emitterPool{systemAllocator(), MemTag::Vfx}; // tat ca da cap phat
    Vector<EmitterState*> freeEmitters{systemAllocator(), MemTag::Vfx};

    struct Instance {
        u32 effect = 0; // index effects
        float3 pos, prevPos, vel;
        f32 yaw = 0.0f, scale = 1.0f, sinYaw = 0.0f, cosYaw = 1.0f;
        f32 distance = 0.0f;
        u16 gen = 1;
        bool alive = false, stopping = false, culled = false, hasPrev = false;
        u32 emitterCount = 0;
        EmitterState* emitters[kMaxEmittersPerEffect] = {};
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
    PipelineHandle psoQuad[2], psoComposite; // [0] swapchain + depth, [1] RT half-res
    u32 overlaySamples = 1;                  // MSAA cua pass chinh (pipeline target 0 phai khop SceneRenderTarget::sampleCount)
    struct MeshPso {
        u32 stride = 0;
        PipelineHandle pso[2];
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

    EmitterState* acquireEmitter() {
        if (!freeEmitters.empty()) {
            EmitterState* e = freeEmitters[freeEmitters.size() - 1];
            freeEmitters.popBack();
            e->reset();
            return e;
        }
        EmitterState* e = systemAllocator().create<EmitterState>(MemTag::Vfx);
        if (e) emitterPool.pushBack(e);
        return e;
    }
    void releaseInstance(Instance& in) {
        for (u32 k = 0; k < in.emitterCount; ++k) {
            if (in.emitters[k]) freeEmitters.pushBack(in.emitters[k]);
            in.emitters[k] = nullptr;
        }
        in.emitterCount = 0;
        in.alive = false;
        in.gen = static_cast<u16>(in.gen + 1u);
        if (in.gen == 0) in.gen = 1;
    }

    // ----- sim -----
    void spawnParticles(Instance& in, EmitterState& es, const VfxEmitterData& ed, u32 n) {
        const bool local = (ed.flags & resource::VfxFlag_Local) != 0;
        const bool trail = ed.renderMode == static_cast<u8>(VfxRenderMode::Trail);
        const float3 axis = normalize(lengthSq(ed.direction) > 1e-8f ? ed.direction : float3::unitY());
        const f32 spreadRad = radians(ed.spread);
        for (u32 k = 0; k < n; ++k) {
            if (es.count >= ed.maxParticles) break;
            float3 p;
            float3 dir = axis;
            switch (static_cast<VfxShape>(ed.shape)) {
            case VfxShape::Sphere: {
                const float3 d = sphereDir(es.rng);
                const f32 r = (ed.flags & resource::VfxFlag_Shell) ? ed.shapeRadius : ed.shapeRadius * std::cbrt(es.rng.unit());
                p = d * r;
                dir = coneDir(es.rng, d, spreadRad);
                break;
            }
            case VfxShape::Circle: {
                const f32 phi = es.rng.unit() * 2.0f * kPi;
                const f32 r = (ed.flags & resource::VfxFlag_Shell) ? ed.shapeRadius : ed.shapeRadius * sqrt(es.rng.unit());
                p = float3(cos(phi) * r, 0.0f, sin(phi) * r);
                dir = coneDir(es.rng, axis, spreadRad);
                break;
            }
            case VfxShape::Cone: {
                const f32 phi = es.rng.unit() * 2.0f * kPi;
                const f32 r = ed.shapeRadius * sqrt(es.rng.unit());
                const float3 t = anyPerp(axis), b = cross(axis, t);
                p = t * (cos(phi) * r) + b * (sin(phi) * r);
                dir = coneDir(es.rng, axis, spreadRad);
                break;
            }
            case VfxShape::Box:
                p = float3(es.rng.symmetric() * ed.shapeExtents.x, es.rng.symmetric() * ed.shapeExtents.y,
                           es.rng.symmetric() * ed.shapeExtents.z);
                dir = coneDir(es.rng, axis, spreadRad);
                break;
            case VfxShape::Point:
            default:
                dir = coneDir(es.rng, axis, spreadRad);
                break;
            }
            const f32 speed = es.rng.range(ed.speedMin, ed.speedMax);
            float3 v = dir * speed;
            p = p * in.scale;
            v = v * in.scale;
            if (!local) {
                p = rotateY(p, in.sinYaw, in.cosYaw) + in.pos;
                v = rotateY(v, in.sinYaw, in.cosYaw);
                if (ed.flags & resource::VfxFlag_InheritVelocity) v = v + in.vel * ed.inheritVelocity;
            }
            const f32 lf = max(0.01f, es.rng.range(ed.lifeMin, ed.lifeMax));
            const f32 sz = es.rng.range(ed.sizeMin, ed.sizeMax) * in.scale;
            const f32 r0 = (ed.flags & resource::VfxFlag_RandomRotation) ? es.rng.unit() * 2.0f * kPi : 0.0f;
            const f32 rv = radians(es.rng.range(ed.rotMin, ed.rotMax));
            es.add(p, v, lf, sz, r0, rv, es.rng.next(), trail);
        }
    }

    void simEmitter(Instance& in, EmitterState& es, const VfxEmitterData& ed, f32 dt) {
        const bool trail = ed.renderMode == static_cast<u8>(VfxRenderMode::Trail);
        const bool loop = (ed.flags & resource::VfxFlag_Loop) != 0;
        es.time += dt;
        // tich phan + giet truoc, sinh sau: hat het tuoi nhuong cho cho burst cung frame
        // (emitter max=1, life = duration lap lien tuc khong bi hut mot chu ky).
        const f32 dragK = max(0.0f, 1.0f - ed.drag * dt);
        const float3 g = ed.gravity * dt;
        for (u32 i = 0; i < es.count;) {
            es.age[i] += dt;
            if (es.age[i] >= es.life[i]) {
                es.kill(i, trail);
                continue;
            }
            f32 vxx = (es.vx[i] + g.x) * dragK, vyy = (es.vy[i] + g.y) * dragK, vzz = (es.vz[i] + g.z) * dragK;
            es.vx[i] = vxx; es.vy[i] = vyy; es.vz[i] = vzz;
            es.px[i] += vxx * dt; es.py[i] += vyy * dt; es.pz[i] += vzz * dt;
            es.rot[i] += es.rotVel[i] * dt;
            if (trail) {
                const float3 p(es.px[i], es.py[i], es.pz[i]);
                if (lengthSq(p - es.trailLast[i]) >= ed.trailMinDist * ed.trailMinDist) {
                    const u32 h = es.trailHead[i];
                    es.trailPts[i * kTrailMax + h] = p;
                    es.trailTime[i * kTrailMax + h] = es.time;
                    es.trailHead[i] = static_cast<u8>((h + 1u) % kTrailMax);
                    if (es.trailCount[i] < kTrailMax) es.trailCount[i] = static_cast<u8>(es.trailCount[i] + 1u);
                    es.trailLast[i] = p;
                }
            }
            ++i;
        }
        // sinh
        const f32 t = es.time - ed.delay;
        const f32 dur = max(ed.duration, 0.001f);
        bool active = !in.stopping && t >= 0.0f && (loop || t < dur);
        if (active) {
            const u32 cycle = loop ? static_cast<u32>(t / dur) : 0u;
            const f32 cycleT = t - static_cast<f32>(cycle) * dur;
            u32 n = 0;
            if (!es.throttled) {
                es.spawnAcc += ed.rate * dt * throttle;
                n = static_cast<u32>(es.spawnAcc);
                es.spawnAcc -= static_cast<f32>(n);
            }
            if (ed.burstCount && cycle != es.burstCycle && cycleT >= ed.burstTime) {
                n += ed.burstCount;
                es.burstCycle = cycle;
            }
            if (n) spawnParticles(in, es, ed, n);
        }
        es.emitting = active;
    }

    void simInstance(Instance& in, f32 dt) {
        const Effect& ef = effects[in.effect];
        const Span<const VfxEmitterData> eds = ef.view().emitters();
        for (u32 k = 0; k < in.emitterCount; ++k) {
            if (in.emitters[k] && k < eds.size()) simEmitter(in, *in.emitters[k], eds[k], dt);
        }
    }

    bool instanceDone(const Instance& in) const noexcept {
        u32 particles = 0;
        bool emitting = false;
        for (u32 k = 0; k < in.emitterCount; ++k) {
            if (!in.emitters[k]) continue;
            particles += in.emitters[k]->count;
            emitting = emitting || in.emitters[k]->emitting;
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
    void buildEmitter(Instance& in, EmitterState& es, const VfxEmitterData& ed, const Effect& ef, Batch& cur, f32& fillPx) {
        TE_UNUSED(ef);
        if (!es.count) return;
        const bool local = (ed.flags & resource::VfxFlag_Local) != 0;
        const bool trail = ed.renderMode == static_cast<u8>(VfxRenderMode::Trail);
        const bool additive = ed.blend == static_cast<u8>(VfxBlend::Additive);
        const bool soft = (ed.flags & resource::VfxFlag_Soft) != 0;
        const f32 softV = additive ? -(soft ? max(ed.softDistance, 1e-3f) : 1e-5f) : (soft ? ed.softDistance : 0.0f);
        const u32 kind = ed.renderMode == static_cast<u8>(VfxRenderMode::Mesh) ? kBatchMesh : kBatchQuad;
        if (kind == kBatchMesh && (es.meshIdx == ~0u || meshes[es.meshIdx].failed)) return;
        if (cur.count && (cur.kind != kind || cur.tex != es.texIdx || (kind == kBatchMesh && cur.mesh != es.meshIdx))) closeBatch(cur);
        if (!cur.count) {
            cur.kind = kind;
            cur.tex = es.texIdx;
            cur.mesh = es.meshIdx;
            cur.first = kind == kBatchMesh ? static_cast<u32>(meshInst.size()) : static_cast<u32>(quadVerts.size()) / 4u;
        }
        // thu tu: alpha blend sap xa -> gan theo z view
        es.order.resize(es.count);
        for (u32 i = 0; i < es.count; ++i) es.order[i] = i;
        auto worldPos = [&](u32 i) {
            float3 p(es.px[i], es.py[i], es.pz[i]);
            if (local) p = rotateY(p, in.sinYaw, in.cosYaw) + in.pos;
            return p;
        };
        if (!additive && es.count > 1) {
            std::sort(es.order.begin(), es.order.end(), [&](u32 a, u32 b) {
                return dot(worldPos(a) - camPos, camFwd) > dot(worldPos(b) - camPos, camFwd);
            });
        }
        const u32 frames = static_cast<u32>(max<u32>(1u, ed.flipCols)) * static_cast<u32>(max<u32>(1u, ed.flipRows));
        const f32 fu = 1.0f / static_cast<f32>(max<u32>(1u, ed.flipCols)), fv = 1.0f / static_cast<f32>(max<u32>(1u, ed.flipRows));
        const f32 screenPx = static_cast<f32>(viewW) * static_cast<f32>(viewH);
        const u32 maxQuads = cfg.maxQuads;
        for (u32 oi = 0; oi < es.count; ++oi) {
            const u32 i = es.order[oi];
            const float3 p = worldPos(i);
            const f32 t = es.age[i] / es.life[i];
            const f32 z = dot(p - camPos, camFwd);
            const f32 size = es.size0[i] * lerp(1.0f, ed.sizeEndScale, t);
            float4 col = lutSample(ed.colorLut, t);
            const u32 color = packColor(col);
            // flipbook + uv scroll
            u32 frame = 0;
            if (frames > 1) frame = (ed.flipFps > 0.0f ? static_cast<u32>(es.age[i] * ed.flipFps) : static_cast<u32>(t * static_cast<f32>(frames))) % frames;
            const f32 u0 = static_cast<f32>(frame % max<u32>(1u, ed.flipCols)) * fu + ed.uvScroll.x * es.age[i];
            const f32 v0 = static_cast<f32>(frame / max<u32>(1u, ed.flipCols)) * fv + ed.uvScroll.y * es.age[i];
            if (kind == kBatchMesh) {
                if (meshInst.size() >= cfg.maxMeshInstances) {
                    ++owner->m_stats.quadsDropped;
                    continue;
                }
                const Mesh& mh = meshes[es.meshIdx];
                // M = T(p) * Ry(yaw instance + rot hat) * S(size) * T(posOffset) * S(posScale)
                const f32 s = sin(es.rot[i] + in.yaw), c = cos(es.rot[i] + in.yaw);
                const float3 sc = mh.posScale * size;
                // hang cua ma tran 3x4: row_r = [R*S cols..., t]
                const float3 off = rotateY(mh.posOffset * size, s, c) + p;
                MeshInstanceData md;
                md.row0 = float4(c * sc.x, 0.0f, s * sc.z, off.x);
                md.row1 = float4(0.0f, sc.y, 0.0f, off.y);
                md.row2 = float4(-s * sc.x, 0.0f, c * sc.z, off.z);
                md.color = color;
                md.u = u0;
                md.v = v0;
                md.soft = softV;
                meshInst.pushBack(md);
                ++cur.count;
                if (z > nearZ) fillPx += min(screenPx, (size * mh.radius * 2.0f * focalPx / z) * (size * mh.radius * 2.0f * focalPx / z));
                continue;
            }
            if (z <= nearZ * 0.5f && !trail) continue; // sau camera
            if (quadVerts.size() / 4u >= maxQuads) {
                ++owner->m_stats.quadsDropped;
                continue;
            }
            auto pushQuad = [&](float3 a, float3 b, float3 c2, float3 d, f32 ua, f32 va, f32 ub, f32 vb) {
                // a = (ua,vb) duoi trai, b = (ub,vb) duoi phai, c2 = (ub,va) tren phai, d = (ua,va) tren trai
                quadVerts.pushBack({a.x, a.y, a.z, ua, vb, color, softV});
                quadVerts.pushBack({b.x, b.y, b.z, ub, vb, color, softV});
                quadVerts.pushBack({c2.x, c2.y, c2.z, ub, va, color, softV});
                quadVerts.pushBack({d.x, d.y, d.z, ua, va, color, softV});
                ++cur.count;
            };
            if (trail) {
                // diem: hien tai + ring (moi -> cu), bo diem qua trailLife
                float3 pts[kTrailMax + 1];
                u32 n = 0;
                pts[n++] = p;
                const u32 cnt = es.trailCount[i];
                for (u32 k = 0; k < cnt; ++k) {
                    const u32 idx = (es.trailHead[i] + kTrailMax - 1u - k) % kTrailMax;
                    if (es.time - es.trailTime[i * kTrailMax + idx] > ed.trailLife) break;
                    pts[n++] = es.trailPts[i * kTrailMax + idx];
                }
                if (n < 2) {
                    pts[n++] = p - float3(es.vx[i], es.vy[i], es.vz[i]) * 0.02f;
                }
                const f32 half = size * 0.5f;
                float3 prevSide = camRight;
                for (u32 k = 0; k + 1 < n; ++k) {
                    if (quadVerts.size() / 4u >= maxQuads) break;
                    const float3 a = pts[k], b = pts[k + 1];
                    const float3 dir = b - a;
                    const float3 toCam = camPos - a;
                    float3 side = cross(dir, toCam);
                    side = lengthSq(side) > 1e-10f ? normalize(side) : camRight;
                    const f32 wa = half * (1.0f - static_cast<f32>(k) / static_cast<f32>(n - 1));
                    const f32 wb = half * (1.0f - static_cast<f32>(k + 1) / static_cast<f32>(n - 1));
                    const float3 sa = k == 0 ? side * wa : prevSide * wa;
                    const float3 sb = side * wb;
                    prevSide = side;
                    const f32 ua = static_cast<f32>(k) / static_cast<f32>(n - 1), ub = static_cast<f32>(k + 1) / static_cast<f32>(n - 1);
                    pushQuad(a - sa, b - sb, b + sb, a + sa, ua + u0, v0, ub + u0, v0 + fv);
                    const f32 segLen = length(dir);
                    if (z > nearZ) fillPx += min(screenPx, (segLen * focalPx / z) * ((wa + wb) * focalPx / z));
                }
                continue;
            }
            float3 r, u;
            if (ed.renderMode == static_cast<u8>(VfxRenderMode::Stretched)) {
                float3 vel(es.vx[i], es.vy[i], es.vz[i]);
                if (local) vel = rotateY(vel, in.sinYaw, in.cosYaw);
                const f32 sp = length(vel);
                const float3 axis = sp > 1e-4f ? vel * (1.0f / sp) : camUp;
                const f32 len = size * 0.5f + sp * ed.stretch * 0.5f;
                float3 side = cross(axis, camFwd);
                side = lengthSq(side) > 1e-8f ? normalize(side) : camRight;
                u = axis * len;
                r = side * (size * 0.5f);
                if (z > nearZ) fillPx += min(screenPx, (len * 2.0f * focalPx / z) * (size * focalPx / z));
            } else {
                const f32 s = sin(es.rot[i]), c = cos(es.rot[i]);
                float3 br = camRight, bu = camUp;
                if (ed.flags & resource::VfxFlag_Upright) {
                    bu = float3::unitY();
                    br = cross(bu, -camFwd);
                    br = lengthSq(br) > 1e-8f ? normalize(br) : camRight;
                }
                r = (br * c + bu * s) * (size * 0.5f);
                u = (bu * c - br * s) * (size * 0.5f);
                if (z > nearZ) fillPx += min(screenPx, (size * focalPx / z) * (size * focalPx / z));
            }
            pushQuad(p - r - u, p + r - u, p + r + u, p - r + u, u0, v0, u0 + fu, v0 + fv);
        }
    }

    void build();

    // ----- GPU -----
    bool initGpu();
    void shutdownGpu();
    PipelineHandle makePso(bool mesh, u32 stride, u32 target);
    PipelineHandle meshPsoFor(u32 stride, u32 target);
    BindGroupHandle makeTexGroup(TextureHandle t, SamplerHandle s, const char* name);
    void ensureHalfRt(u32 w, u32 h);
    void uploadFrame(const renderer::SceneRenderTarget& rt);
    void recordDraws(CommandList* cmd, u32 target, const Slot& sl, BindGroupHandle depthGrp);
    void recordOverlay(CommandList* cmd);
    static void overlayThunk(CommandList* cmd, void* user) { static_cast<Impl*>(user)->recordOverlay(cmd); }
};

// ---------------------------------------------------------------------------
// cache texture / mesh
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
                if (!m.vb.isValid() || !m.ib.isValid() || !meshPsoFor(m.stride, 0).isValid()) m.failed = true;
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

// ---------------------------------------------------------------------------
// build: cull instance, sap xa -> gan, dung quad/mesh instance, uoc luong fill
// ---------------------------------------------------------------------------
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
        const Span<const VfxEmitterData> eds = ef.view().emitters();
        for (u32 k = 0; k < in.emitterCount; ++k) {
            EmitterState* es = in.emitters[k];
            if (!es || k >= eds.size()) continue;
            const f32 before = fillPx;
            buildEmitter(in, *es, eds[k], ef, cur, fillPx);
            es->fill = fillPx - before;
            st.particlesDrawn += es->count;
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
// GPU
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

PipelineHandle VfxSystem::Impl::makePso(bool mesh, u32 stride, u32 target) {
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
        pd.depthStencil.depthTest = true;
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
    pd.debugName = mesh ? "vfx_mesh" : "vfx_quad";
    return dev->createRenderPipeline(pd);
}

PipelineHandle VfxSystem::Impl::meshPsoFor(u32 stride, u32 target) {
    for (MeshPso& mp : meshPsos) {
        if (mp.stride == stride) {
            if (!mp.pso[target].isValid()) mp.pso[target] = makePso(true, stride, target);
            return mp.pso[target];
        }
    }
    MeshPso mp;
    mp.stride = stride;
    mp.pso[target] = makePso(true, stride, target);
    meshPsos.pushBack(mp);
    return mp.pso[target];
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
    psoQuad[0] = makePso(false, 0, 0);
    psoQuad[1] = makePso(false, 0, 1);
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
    if (!psoQuad[0].isValid() || !psoQuad[1].isValid() || !psoComposite.isValid()) return false;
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
            if (mp.pso[k].isValid()) dev->destroyPipeline(mp.pso[k]);
    }
    meshPsos.clear();
    for (u32 k = 0; k < 2; ++k)
        if (psoQuad[k].isValid()) dev->destroyPipeline(psoQuad[k]);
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
        if (b.kind == kBatchQuad) {
            if (curKind != kBatchQuad) {
                cmd->setPipeline(psoQuad[target]);
                curPso = psoQuad[target];
                cmd->setBindGroup(0, target == 0 ? sl.groupFull : sl.groupHalf);
                cmd->setBindGroup(2, depthGrp);
                cmd->setVertexBuffer(0, sl.vb);
                cmd->setIndexBuffer(quadIb, IndexFormat::U32);
                curKind = kBatchQuad;
                curTex = ~0u;
            }
            if (curTex != b.tex) {
                cmd->setBindGroup(1, textures[b.tex].group);
                curTex = b.tex;
            }
            cmd->drawIndexed(b.count * 6u, 1, b.first * 6u, 0, 0);
        } else {
            const Mesh& mh = meshes[b.mesh];
            const PipelineHandle pso = meshPsoFor(mh.stride, target);
            if (!pso.isValid()) continue;
            if (!(pso == curPso) || curKind != kBatchMesh) {
                cmd->setPipeline(pso);
                curPso = pso;
                cmd->setBindGroup(0, target == 0 ? sl.groupFull : sl.groupHalf);
                cmd->setBindGroup(2, depthGrp);
                curKind = kBatchMesh;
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
    im->seedRng.s = cfg.seed ? cfg.seed * 2654435761u : 2463534242u;
    im->instances.resize(max<u32>(1u, cfg.maxInstances));
    for (Impl::Instance& in : im->instances) in = Impl::Instance{};
    if (dev && !im->initGpu()) {
        TE_LOG_ERROR("vfx", "init GPU that bai");
        shutdown();
        return false;
    }
    TE_LOG_INFO("vfx", "init: %s, toi da %u instance, %u quad/frame, ngan sach fill %.1fx man hinh, half-res %s", dev ? "co GPU" : "headless",
                cfg.maxInstances, cfg.maxQuads, static_cast<f64>(cfg.fillBudgetScreens),
                cfg.halfRes == 0 ? "tat" : cfg.halfRes == 1 ? "bat" : "tu dong");
    return true;
}

void VfxSystem::shutdown() {
    Impl* im = m_impl;
    if (!im) return;
    im->shutdownGpu();
    for (Impl::EmitterState* e : im->emitterPool) systemAllocator().destroy(e, MemTag::Vfx);
    im->emitterPool.clear();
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
    ef.emitterCount = min<u32>(v.header->emitterCount, kMaxEmittersPerEffect);
    ef.boundsRadius = v.header->boundsRadius;
    ef.duration = v.header->duration;
    ef.alive = true;
    ef.gen = static_cast<u16>(ef.gen + 1u);
    if (ef.gen == 0) ef.gen = 1;
    m_stats.effects = 0;
    for (const Impl::Effect& e : im->effects) m_stats.effects += e.alive ? 1u : 0u;
    TE_LOG_INFO("vfx", "hieu ung '%s': %u emitter, ban kinh %.1f m, %s", ef.name, ef.emitterCount, static_cast<f64>(ef.boundsRadius),
                ef.duration > 0.0f ? "mot lan" : "lap");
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

VfxInstance VfxSystem::spawn(EffectHandle effect, float3 position, f32 yawRad, f32 scale) {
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
    in.yaw = yawRad;
    in.sinYaw = sin(yawRad);
    in.cosYaw = cos(yawRad);
    in.scale = scale > 0.0f ? scale : 1.0f;
    in.alive = true;
    const Impl::Effect& ef = im->effects[ei];
    const Span<const VfxEmitterData> eds = ef.view().emitters();
    in.emitterCount = ef.emitterCount;
    bool prewarm = false;
    f32 prewarmSec = 0.0f;
    for (u32 k = 0; k < in.emitterCount; ++k) {
        Impl::EmitterState* es = im->acquireEmitter();
        in.emitters[k] = es;
        if (!es) continue;
        es->emitterIndex = k;
        es->rng.s = im->seedRng.next() | 1u;
        es->texIdx = im->textureFor(eds[k].texture);
        es->meshIdx = eds[k].renderMode == static_cast<u8>(VfxRenderMode::Mesh) ? im->meshFor(eds[k].mesh) : ~0u;
        es->soft = (eds[k].flags & resource::VfxFlag_Soft) != 0;
        if (eds[k].flags & resource::VfxFlag_Prewarm) {
            prewarm = true;
            prewarmSec = max(prewarmSec, min(eds[k].duration + eds[k].delay, 3.0f));
        }
    }
    if (prewarm) {
        for (f32 t = 0.0f; t < prewarmSec; t += kPrewarmStep) im->simInstance(in, kPrewarmStep);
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
    in.sinYaw = sin(yawRad);
    in.cosYaw = cos(yawRad);
    return true;
}
bool VfxSystem::setScale(VfxInstance h, f32 scale) {
    const u32 i = m_impl ? m_impl->instanceIndex(h) : ~0u;
    if (i == ~0u) return false;
    m_impl->instances[i].scale = scale > 0.0f ? scale : 1.0f;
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
    for (u32 k = 0; k < in.emitterCount; ++k) n += in.emitters[k] ? in.emitters[k]->count : 0u;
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
    // sim: job theo instance (moi emitter rng rieng -> ket qua khong doi theo thread)
    JobSystem* jobs = im->res ? im->res->jobs() : nullptr;
    u32 totalParticles = 0;
    for (u32 i : live) {
        for (u32 k = 0; k < im->instances[i].emitterCount; ++k)
            totalParticles += im->instances[i].emitters[k] ? im->instances[i].emitters[k]->count : 0u;
    }
    if (jobs && jobs->isRunning() && live.size() >= 2 && totalParticles >= 512) {
        jobs->parallelFor(static_cast<u32>(live.size()), 1, [&](u32 b, u32 e) {
            for (u32 j = b; j < e; ++j) im->simInstance(im->instances[live[j]], dt);
        });
    } else {
        for (u32 i : live) im->simInstance(im->instances[i], dt);
    }
    // giai phong instance xong
    for (u32 i : live) {
        Impl::Instance& in = im->instances[i];
        if (im->instanceDone(in)) im->releaseInstance(in);
    }
    m_stats.simMs = static_cast<f32>(sw.elapsedMs());
    // dung dinh + fill
    Stopwatch sb;
    im->build();
    // throttle: vuot ngan sach -> giam rate (muot), > 1.5x -> tat emitter uu tien thap (< 128)
    const f32 budget = max(im->cfg.fillBudgetScreens, 0.05f);
    const f32 target = im->lastFill > budget ? budget / im->lastFill : 1.0f;
    im->throttle = clamp(lerp(im->throttle, target, 0.25f), 0.05f, 1.0f);
    m_stats.throttle = im->throttle;
    const bool cutLow = im->lastFill > budget * 1.5f, restore = im->lastFill < budget * 0.8f;
    u32 particles = 0, emitters = 0, instances = 0, throttled = 0;
    for (Impl::Instance& in : im->instances) {
        if (!in.alive) continue;
        ++instances;
        const Span<const VfxEmitterData> eds = im->effects[in.effect].view().emitters();
        for (u32 k = 0; k < in.emitterCount; ++k) {
            Impl::EmitterState* es = in.emitters[k];
            if (!es || k >= eds.size()) continue;
            ++emitters;
            particles += es->count;
            if (cutLow && eds[k].priority < 128) es->throttled = true;
            else if (restore) es->throttled = false;
            throttled += es->throttled ? 1u : 0u;
        }
    }
    m_stats.particles = particles;
    m_stats.emitters = emitters;
    m_stats.instances = instances;
    m_stats.throttledEmitters = throttled;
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
        if (im->psoQuad[0].isValid()) dev->destroyPipeline(im->psoQuad[0]);
        for (Impl::MeshPso& mp : im->meshPsos) {
            if (mp.pso[0].isValid()) dev->destroyPipeline(mp.pso[0]);
            mp.pso[0] = PipelineHandle{};
        }
        im->overlaySamples = samples;
        im->psoQuad[0] = im->makePso(false, 0, 0);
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
