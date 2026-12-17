#pragma once
// SceneRenderer (Phase 1): nap scene da cook -> GPU (async: ResourceSystem giai nen tren worker, ASTC decode
// tren worker, tao GPU theo ngan sach byte/frame; renderable hien dan khi mesh + material san sang), cull frustum
// CPU, chon LOD, sort key, gop instance, ve 1 pass forward (opaque -> alpha test -> unlit -> blend/additive).
// Chua: RenderGraph, shadow, HLOD, refcount/LRU.
#include <te/core/core.h>
#include <te/resource/asset_format.h>
#include <te/resource/asset_views.h>
#include <te/resource/resource.h>
#include <te/rhi/rhi.h>

namespace te::renderer {

struct SceneRendererConfig {
    u32 framesInFlight = 3;
    u32 maxInstancesPerFrame = 16384;
    bool anisotropic = false;
    // Nap async: byte GPU (vb + ib + texture) tao toi da moi update(); 0 = khong gioi han. Luon tao >= 1 muc/frame.
    u32 uploadBudgetBytesPerFrame = 8u << 20;
    // So yeu cau giai nen dang bay toi da (gioi han RAM blob tam). <= ResourceConfig::maxAsyncLoads.
    u32 maxLoadsInFlight = 32;
};

struct SceneCamera {
    float4x4 view;
    float4x4 proj;     // reverse-Z (perspectiveReverseZInfinite)
    float3 position;
    f32 tanHalfFovY = 0.5f; // de tinh kich thuoc man hinh cho LOD
};

struct SceneLighting {
    float3 lightDir{0.4f, 1.0f, 0.3f}; // huong toi nguon sang
    f32 lightIntensity = 1.1f;
    float3 skyColor{0.55f, 0.65f, 0.85f};
    float3 groundColor{0.25f, 0.22f, 0.18f};
    f32 ambientScale = 0.55f;
    f32 clearColor[4] = {0.45f, 0.62f, 0.85f, 1.0f};
};

struct SceneRenderTarget {
    rhi::TextureHandle color; // swapchain
    rhi::TextureHandle depth; // D32_FLOAT, kich thuoc swapchainSize()
    u32 width = 0, height = 0;
    float4x4 preRotation; // surfaceRotationMatrix(dev->surfaceTransform())
};

struct SceneRenderStats {
    u32 renderables = 0, visible = 0, drawCalls = 0, instances = 0, skyDraws = 0;
    u64 triangles = 0;
    f64 cullMs = 0, recordMs = 0;
    u32 lodHistogram[resource::kMeshMaxLods] = {};
    u32 meshes = 0, textures = 0, materials = 0, pipelines = 0;
    u32 texturesDecoded = 0; // ASTC giai nen phan mem (GPU desktop khong ASTC)
    u64 gpuVertexBytes = 0, gpuIndexBytes = 0, gpuTextureBytes = 0;
    // Nap async: tong asset (mesh/material/texture) da yeu cau, da xong (ke ca that bai), dang cho; thoi gian den khi
    // scene san sang; frame co tao GPU (de xem pop-in); byte GPU tao o update() gan nhat.
    u32 loadTotal = 0, loadDone = 0, loadFailed = 0, loadFrames = 0;
    f64 loadMs = 0;
    u64 loadBytesLastUpdate = 0;
};

class SceneRenderer {
public:
    SceneRenderer() = default;
    ~SceneRenderer();
    TE_NONCOPYABLE(SceneRenderer);

    TE_API bool init(rhi::Device* dev, resource::ResourceSystem* res, const SceneRendererConfig& cfg);
    TE_API void shutdown();

    // Nap scene + moi mesh/material/texture no tham chieu, dong bo (= requestScene + waitScene). Thay scene cu.
    TE_API bool loadScene(resource::AssetId sceneId);
    // Nap async: doc scene header ngay (bounds san sang), mesh/material/texture giai nen tren worker cua
    // ResourceSystem::jobs() (khong co thi ngay tren thread goi) va len GPU dan trong update()/render().
    TE_API bool requestScene(resource::AssetId sceneId);
    // Bom loader: nhan blob da giai nen, tao GPU theo ngan sach, kich hoat renderable. render() tu goi.
    TE_API void update();
    // Cho den khi moi asset cua scene xong (thread goi tham gia chay job).
    TE_API void waitScene();
    TE_API void unloadScene();
    bool hasScene() const noexcept { return m_sceneRequested; }   // da requestScene/loadScene (co the con nap)
    bool isSceneReady() const noexcept { return m_sceneLoaded; } // moi asset da xong
    const AABB& sceneBounds() const noexcept { return m_sceneBounds; }

    // Ghi lenh cho 1 frame: update() + upload cho (ngoai pass) + render pass chinh. Goi giua beginFrame/endFrame;
    // tu submit.
    TE_API void render(const SceneRenderTarget& rt, const SceneCamera& cam, const SceneLighting& light, f32 timeSec);

    const SceneRenderStats& stats() const noexcept { return m_stats; }
    const SceneLighting& defaultLighting() const noexcept { return m_defaultLight; }

private:
    struct GpuMesh {
        rhi::BufferHandle vb, ib;
        rhi::IndexFormat indexFormat = rhi::IndexFormat::U16;
        u32 vertexStride = 16;
        u32 lodCount = 1;
        resource::MeshLod lods[resource::kMeshMaxLods];
        float3 posOffset, posScale;
        f32 boundsRadius = 1.0f;
    };
    struct GpuTexture {
        rhi::TextureHandle tex;
        u32 width = 0, height = 0, mips = 1;
    };
    struct GpuMaterial {
        rhi::BindGroupHandle group;
        rhi::BufferHandle ubo;
        resource::MaterialTemplate tmpl = resource::MaterialTemplate::Opaque;
        bool doubleSided = false;
        bool depthWrite = true;
        u8 sortClass = 0; // 0 opaque, 1 alpha test, 2 unlit, 3 blend
    };
    struct PipelineKey {
        u32 value = 0;
        bool operator==(const PipelineKey&) const noexcept = default;
    };
    struct Renderable {
        u32 mesh = 0, material = 0;
        float3x4 world;
        float3x4 normal;
        AABB bounds;
        bool sky = false; // SceneRenderableFlag_Sky: ve theo camera, depth xa vo cuc, khong ghi depth
    };
    struct DrawItem {
        u64 key;
        u32 renderable;
        u32 lod;
    };
    struct PendingUpload {
        rhi::BufferHandle staging;
        rhi::TextureHandle texture;
        u32 mipCount;
        u32 mipOffset[resource::kTextureMaxMips];
    };
    struct FrameSlot {
        rhi::BufferHandle frameUbo;
        rhi::BufferHandle instanceBuffer;
        rhi::BindGroupHandle frameGroup;
    };
    // --- nap async ---
    struct PendingLoad { // dang giai nen trong ResourceSystem
        resource::LoadHandle handle;
        resource::AssetId id;
        resource::AssetType type;
    };
    struct QueuedLoad { // cho requestLoad (gioi han in-flight / Busy)
        resource::AssetId id;
        resource::AssetType type;
    };
    struct TextureDecode; // giai nen ASTC tren worker (cap phat rieng, dia chi on dinh)
    struct ReadyAsset {   // blob da co, cho tao GPU theo ngan sach
        resource::AssetId id;
        resource::AssetType type;
        Vector<u8> blob;
        TextureDecode* decode = nullptr;
    };
    struct PendingMaterial { // cho texture no tham chieu
        resource::AssetId id;
        resource::MaterialHeader header;
    };
    struct PendingRenderable { // cho mesh + material
        u32 node = 0, flags = 0;
        resource::AssetId mesh, material;
        AABB bounds;
    };

    bool parseScene(resource::AssetId sceneId);
    void enqueueLoad(resource::AssetId id, resource::AssetType type);
    void pumpRequests();
    void pollLoads();
    void onBlobLoaded(ReadyAsset&& asset);
    void onLoadFailed(resource::AssetId id, resource::AssetType type);
    void createReadyAssets(bool unlimited);
    void resolveMaterials();
    void activateRenderables();
    bool textureResolved(resource::AssetId id) const noexcept;
    u32 textureOrWhite(resource::AssetId id) const noexcept; // index texture hoac ~0u (trang)
    void finishLoadIfDone();
    void cancelLoads();

    u32 createMesh(resource::AssetId id, const resource::MeshView& mv);
    u32 createTexture(resource::AssetId id, const resource::TextureView& tv, TextureDecode* decode);
    u32 createMaterial(resource::AssetId id, const resource::MaterialHeader& mh);
    rhi::PipelineHandle getPipeline(const GpuMaterial& mat, u32 vertexStride, bool sky);
    void cullAndSort(const SceneCamera& cam, const float4x4& viewProj);
    void destroyGpuResources();

    rhi::Device* m_dev = nullptr;
    resource::ResourceSystem* m_res = nullptr;
    SceneRendererConfig m_cfg;
    SceneLighting m_defaultLight;
    SceneRenderStats m_stats;

    rhi::ShaderHandle m_vs, m_fs;
    rhi::BindGroupLayoutHandle m_frameLayout, m_materialLayout, m_emptyLayout;
    rhi::SamplerHandle m_sampler;
    rhi::TextureHandle m_whiteTexture;
    Vector<FrameSlot> m_slots;
    u32 m_slot = 0;
    u32 m_materialUboStride = 0;

    Vector<GpuMesh> m_meshes;
    Vector<GpuTexture> m_textures;
    Vector<GpuMaterial> m_materials;
    HashMap<resource::AssetId, u32> m_meshIndex, m_textureIndex, m_materialIndex;
    Vector<rhi::PipelineHandle> m_pipelines;
    Vector<PipelineKey> m_pipelineKeys;
    Vector<PendingUpload> m_uploads;

    Vector<Renderable> m_renderables;
    Vector<DrawItem> m_items; // visible, da sort
    Vector<u8> m_instanceScratch;
    AABB m_sceneBounds;

    // trang thai nap
    Vector<float3x4> m_nodeWorld;
    Vector<PendingRenderable> m_pendingRenderables;
    Vector<PendingMaterial> m_pendingMaterials;
    Vector<QueuedLoad> m_loadQueue;
    Vector<PendingLoad> m_loads;
    Vector<ReadyAsset> m_ready;
    Vector<TextureDecode*> m_decodes;
    HashMap<resource::AssetId, u8> m_requested; // 1 = dang nap, 2 = that bai
    JobCounter m_decodeCounter;
    Stopwatch m_loadSw;
    u32 m_missingRenderables = 0;
    bool m_sceneRequested = false;
    bool m_sceneLoaded = false;
    bool m_initialized = false;
};

} // namespace te::renderer
