#pragma once
// Module vfx (docs/02 §4.9, docs/03 §8): particle CPU sim SoA (job theo instance), asset VfxEffect cook tu XML
// (tools/cooker --vfx), ubershader 1 pipeline quad + 1 pipeline mesh (flag qua vertex: additive/soft), billboard /
// stretched / mesh instanced / trail / ring, mau LUT theo doi song, flipbook, uv scroll. Ngan sach fill: uoc luong tong
// dien tich chieu len man (so lan man hinh) -> vuot thi giam rate (throttle), tat node uu tien thap. Half-res: ve hat vao
// RT 1/2 canh (doc depth scene, soft particle) roi ghep len swapchain; full-res: ve trong pass chinh cua SceneRenderer
// (SceneRenderTarget::overlay) de depth test voi depth Transient.
// Mo hinh du lieu theo Effekseer (v13, VfxNodeData): hieu ung = cay node; moi hat cua node cha la "cha" cua cac hat node
// con (sinh theo interval/offset/burst/maxGeneration, bam cha NotBind/WhenCreating/Always, xoa theo cha/con); vi tri /
// xoay / scale moi hat theo PVA (gia tri + van toc + gia toc ngau nhien), Easing (dau -> cuoi, ham ease) hoac Curve
// (16 mau); luc truong (vortex/turbulence/hut/gio), kill rule, trigger ngoai/cha chet, tham so dong (4 f32/instance,
// gan vao scale/speed/life/rate/alpha/length), muc tieu (Aim/Attract), fade in/out, depth offset, am thanh khi sinh.
#include <te/core/core.h>
#include <te/renderer/scene_renderer.h>
#include <te/resource/resource.h>
#include <te/rhi/rhi.h>

namespace te::vfx {

struct VfxConfig {
    u32 framesInFlight = 3;
    u32 maxQuads = 4096;         // quad/frame (billboard + stretched + doan trail); VB = 4 dinh x 28 B x maxQuads
    u32 maxMeshInstances = 512;  // hat mesh/frame
    u32 maxInstances = 256;      // instance hieu ung song cung luc
    f32 fillBudgetScreens = 2.0f; // tong dien tich alpha-blend / dien tich man hinh (docs/04: Low 2x, Mid 4x)
    u8 halfRes = 0;               // 0 tat; 1 luon; 2 tu dong (bat khi fill > halfResOn, tat khi < halfResOff)
    f32 halfResOn = 0.6f, halfResOff = 0.3f;
    u32 seed = 1;
    u8 qualityTier = 2;           // 0 Low 1 Mid 2 High: node chi sinh khi VfxNodeData::lodMask co bit tier
    u8 reserved[3] = {};
};

struct VfxStats {
    u64 updates = 0;
    u32 effects = 0, instances = 0, emitters = 0, particles = 0, particlesDrawn = 0;
    u32 quads = 0, meshInstances = 0, draws = 0, textures = 0, meshes = 0;
    u32 culled = 0;            // instance ngoai frustum (van sim, khong ve)
    u32 throttledEmitters = 0; // node bi tat vi vuot ngan sach fill (uu tien thap)
    u32 children = 0;          // hat cua node con (co cha la hat khac)
    u32 soundEvents = 0;       // su kien am thanh phat ra (tong)
    u32 killed = 0;            // hat bi kill rule / trigger giet (tong)
    u32 quadsDropped = 0;      // hat khong ve vi het maxQuads
    f32 fillScreens = 0.0f;    // uoc luong fill frame nay (so lan man hinh)
    f32 throttle = 1.0f;       // he so nhan rate (1 = khong giam)
    f32 simMs = 0.0f, buildMs = 0.0f;
    bool halfResActive = false;
    u32 halfResW = 0, halfResH = 0;
};

struct EffectHandle {
    u32 value = 0;
    bool isValid() const noexcept { return value != 0; }
};
struct VfxInstance {
    u32 value = 0;
    bool isValid() const noexcept { return value != 0; }
};
// Am thanh node (VfxNodeData::sound): module vfx khong phu thuoc audio -> app nhan callback va phat (viewer: AudioSystem).
struct VfxSoundEvent {
    resource::AssetId clip = resource::kInvalidAssetId;
    float3 position;
    f32 volume = 1.0f, pitch = 1.0f;
};
using VfxSoundFn = void (*)(const VfxSoundEvent& e, void* user);

class VfxSystem {
public:
    VfxSystem() = default;
    ~VfxSystem();
    TE_NONCOPYABLE(VfxSystem);

    // Headless: sim + thong ke, khong ve (test/server/tool). Tuong thich runtime engine cu.
    TE_API bool init(const VfxConfig& cfg);
    // dev != nullptr: ve; res: nap asset theo ten (texture/mesh/hieu ung).
    TE_API bool init(rhi::Device* dev, resource::ResourceSystem* res, const VfxConfig& cfg);
    TE_API void shutdown();
    bool isInitialized() const noexcept { return m_impl != nullptr; }
    const VfxStats& stats() const noexcept { return m_stats; }
    const VfxConfig& config() const noexcept { return m_config; }
    static const char* moduleName() noexcept { return "vfx"; }

    // --- Hieu ung (asset VfxEffect) ---
    TE_API EffectHandle loadEffect(Span<const u8> blob, resource::AssetId id = resource::kInvalidAssetId);
    TE_API EffectHandle loadEffectAsset(const char* logicalPath); // "vfx/<ten>"; nap 1 lan, lan sau tra handle cu
    TE_API const char* effectName(EffectHandle h) const noexcept;
    TE_API u32 effectEmitterCount(EffectHandle h) const noexcept;

    TE_API u32 effectNodeCount(EffectHandle h) const noexcept { return effectEmitterCount(h); }
    TE_API void setSoundCallback(VfxSoundFn fn, void* user); // goi trong update() (main thread) cho moi su kien
    TE_API void setQualityTier(u8 tier);                     // 0 Low 1 Mid 2 High (lodMask cua node)

    // --- Instance ---
    TE_API VfxInstance spawn(EffectHandle effect, float3 position, f32 yawRad = 0.0f, f32 scale = 1.0f);
    TE_API VfxInstance spawn(EffectHandle effect, float3 position, quat rotation, f32 scale = 1.0f);
    TE_API VfxInstance spawnAsset(const char* logicalPath, float3 position, f32 yawRad = 0.0f, f32 scale = 1.0f);
    TE_API bool setTransform(VfxInstance h, float3 position, f32 yawRad);
    TE_API bool setTransform(VfxInstance h, float3 position, quat rotation); // xoay day du (chum kiem khi nghieng)
    TE_API bool setScale(VfxInstance h, f32 scale);
    // Tham so dong 0..3 (Effekseer dynamic parameter): node gan vao scale/speed/life/rate/alpha/length (VfxNodeData::dynBind).
    TE_API bool setParam(VfxInstance h, u32 index, f32 value);
    TE_API f32 param(VfxInstance h, u32 index) const noexcept;
    // Muc tieu world: node co VfxNode_Aim phat ve phia muc tieu (param 3 = khoang cach), luc Attract hut ve muc tieu.
    TE_API bool setTarget(VfxInstance h, float3 worldPos);
    TE_API bool clearTarget(VfxInstance h);
    // Trigger ngoai 1..4 (dinh): node co startTrigger/stopTrigger/killTrigger = External k phan ung.
    TE_API bool trigger(VfxInstance h, u32 index);
    // stop: ngung sinh, hat con lai song het doi roi instance tu giai phong; immediate: xoa ngay.
    TE_API bool stop(VfxInstance h, bool immediate = false);
    TE_API void stopAll(bool immediate = false);
    TE_API bool alive(VfxInstance h) const noexcept;
    TE_API u32 particleCount(VfxInstance h) const noexcept;
    TE_API float3 position(VfxInstance h) const noexcept;

    // --- Moi frame ---
    // Sim (job theo emitter), cull, uoc luong fill + throttle, dung dinh. Camera de billboard/sort/fill; width/height = RT.
    TE_API void update(f32 dt, const renderer::SceneCamera& cam, u32 width, u32 height);
    TE_API void update(f32 dt); // headless/tuong thich: camera cu (hoac mac dinh)
    // Goi truoc SceneRenderer::render: upload VB/texture (ngoai pass) va cai rt.overlay (full-res) hoac rt.storeDepth
    // (half-res; rt.depth phai co TextureUsage::Sampled, xem wantsSampledDepth()).
    TE_API void prepare(renderer::SceneRenderTarget& rt);
    // Goi sau SceneRenderer::render: half-res -> pass ve hat vao RT 1/2 + pass ghep; full-res -> khong lam gi.
    TE_API void render(const renderer::SceneRenderTarget& rt);
    TE_API bool wantsSampledDepth() const noexcept; // halfRes != 0: app tao depth voi Sampled (khong Transient)
    bool halfResActive() const noexcept { return m_stats.halfResActive; }
    TE_API void setHalfRes(u8 mode);
    TE_API void setFillBudget(f32 screens);

    struct Impl;

private:
    Impl* m_impl = nullptr;
    VfxConfig m_config;
    VfxStats m_stats;
};

} // namespace te::vfx
