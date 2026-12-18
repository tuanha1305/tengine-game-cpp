#pragma once
// Module vfx (docs/02 §4.9, docs/03 §8): particle CPU sim SoA (job theo emitter), asset VfxEffect cook tu XML
// (tools/cooker --vfx), ubershader 1 pipeline quad + 1 pipeline mesh (flag qua vertex: additive/soft), billboard /
// stretched / mesh instanced / trail, mau LUT theo doi song, flipbook, uv scroll. Ngan sach fill: uoc luong tong dien
// tich chieu len man (so lan man hinh) -> vuot thi giam rate (throttle), tat emitter uu tien thap. Half-res: ve hat vao
// RT 1/2 canh (doc depth scene, soft particle) roi ghep len swapchain; full-res: ve trong pass chinh cua SceneRenderer
// (SceneRenderTarget::overlay) de depth test voi depth Transient.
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
    u32 reserved = 0;
};

struct VfxStats {
    u64 updates = 0;
    u32 effects = 0, instances = 0, emitters = 0, particles = 0, particlesDrawn = 0;
    u32 quads = 0, meshInstances = 0, draws = 0, textures = 0, meshes = 0;
    u32 culled = 0;            // instance ngoai frustum (van sim, khong ve)
    u32 throttledEmitters = 0; // emitter bi tat vi vuot ngan sach fill (uu tien thap)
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

    // --- Instance ---
    TE_API VfxInstance spawn(EffectHandle effect, float3 position, f32 yawRad = 0.0f, f32 scale = 1.0f);
    TE_API VfxInstance spawnAsset(const char* logicalPath, float3 position, f32 yawRad = 0.0f, f32 scale = 1.0f);
    TE_API bool setTransform(VfxInstance h, float3 position, f32 yawRad);
    TE_API bool setScale(VfxInstance h, f32 scale);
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
