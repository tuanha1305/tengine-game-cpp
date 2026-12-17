#pragma once
// SceneRenderer (Phase 1): nap scene da cook -> GPU (async: ResourceSystem giai nen tren worker, ASTC decode
// tren worker, tao GPU theo ngan sach byte/frame; renderable hien dan khi mesh + material san sang), nhieu scene
// cung luc dung chung cache GPU co refcount (mesh/material/texture), tai nguyen 0 ref vao LRU va bi xoa khi vuot
// gpuBudgetBytes hoac trim(); cull frustum CPU, chon LOD, sort key, gop instance, ve 1 pass forward
// (opaque -> alpha test -> unlit -> blend/additive). Chua: RenderGraph, shadow, HLOD.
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
    // Ngan sach GPU (vb + ib + texture) cua cache. Vuot -> xoa tai nguyen 0 ref cu nhat (LRU) sau moi update();
    // tai nguyen dang dung khong bao gio bi xoa (co the vuot ngan sach, canh bao 1 lan). 0 = khong gioi han: 0 ref
    // giu lai den khi trim().
    u64 gpuBudgetBytes = 0;
    // Cell/HLOD (scene cook co bang cell): cell xa hon hlodDistance * hlodDistanceScale chi ve proxy HLOD va khong
    // nap chi tiet; vao gan -> nap chi tiet (hien khi du), ra xa * hysteresis -> tha (ve LRU). hlod=false: luon chi tiet.
    bool hlod = true;
    f32 hlodDistanceScale = 1.0f;
    f32 hlodHysteresis = 1.15f;
    // HLOD nhieu muc: cell nhom (level >= 1) xa hon hlodDistance cua no -> ve proxy nhom, moi cell con bi che (khong
    // ve, khong nap). Proxy cua cell khong bi che luon duoc giu (re) de chuyen muc khong hong.
    // PVS (scene cook co bang PVS): camera trong o luoi cua cell i -> cell j khong thay tu i: khong ve; khong thay tu
    // i lan 8 o lan can: khong nap chi tiet. false = bo qua PVS.
    bool pvs = true;
    // Uu tien nap theo khoang cach: moi asset dang cho = khoang cach camera -> hop gan nhat cua record can no
    // (+ loadPriorityOutsideBias m neu hop ngoai frustum); hang requestLoad va hang tao GPU deu lay gan truoc;
    // texture thua ke tu material. false: FIFO.
    bool loadPriorityByDistance = true;
    f32 loadPriorityOutsideBias = 64.0f;
    // stats().loadNearReady: moi record trong ban kinh loadNearDistance quanh camera da hien (do "vao la thay").
    f32 loadNearDistance = 40.0f;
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
    bool loadNearReady = false; // record trong loadNearDistance da hien het (reset khi them scene)
    f64 loadNearMs = 0;
    // Cache GPU: byte dang cu tru (= gpuVertex+Index+TextureBytes), byte 0 ref (LRU, xoa duoc), so lan xoa, so scene.
    u64 gpuUnusedBytes = 0;
    u32 evictions = 0, scenes = 0;
    // Cell: tong (level 0, khong tinh Global), dang chi tiet, dang nap chi tiet, thay (frustum + PVS, chua bi che);
    // renderable proxy HLOD da ve (moi muc); cell nhom (level >= 1); cell bi cell nhom che; cell level 0 bi PVS loai.
    u32 cells = 0, cellsDetail = 0, cellsLoading = 0, cellsVisible = 0, hlodVisible = 0;
    u32 cellGroups = 0, cellsCovered = 0, cellsPvsCulled = 0;
    // Hot-reload: so asset doi da xu ly, so scene nap lai, so muc cache cu bi bo.
    u32 hotAssets = 0, hotScenes = 0, hotEvictions = 0;
};

// Scene da nap vao SceneRenderer (0 = khong hop le). Nhieu scene cung luc (zone hien tai + zone ke).
struct SceneHandle {
    u32 value = 0;
    bool isValid() const noexcept { return value != 0; }
    bool operator==(const SceneHandle&) const noexcept = default;
};

class SceneRenderer {
public:
    SceneRenderer() = default;
    ~SceneRenderer();
    TE_NONCOPYABLE(SceneRenderer);

    TE_API bool init(rhi::Device* dev, resource::ResourceSystem* res, const SceneRendererConfig& cfg);
    TE_API void shutdown();

    // --- Scene ---
    // Them 1 scene (giu cac scene dang co; mesh/material/texture trung id dung chung, chi tang ref). Async: header
    // scene doc ngay (bounds san sang), mesh/material/texture giai nen tren worker cua ResourceSystem::jobs() (khong
    // co thi ngay tren thread goi) va len GPU dan trong update()/render(). Tra handle khong hop le neu scene hong.
    TE_API SceneHandle addScene(resource::AssetId sceneId);
    // Go 1 scene: renderable bien mat ngay, tai nguyen no giu giam ref; ve 0 -> LRU (xoa khi vuot ngan sach/trim()).
    TE_API void removeScene(SceneHandle h);
    // Tuong thich 1 scene: requestScene = go het + addScene; loadScene = requestScene + waitScene (dong bo);
    // unloadScene() = go het scene.
    TE_API bool requestScene(resource::AssetId sceneId);
    // Id asset scene cua handle (kInvalidAssetId neu handle chet).
    TE_API resource::AssetId sceneId(SceneHandle h) const noexcept;
    TE_API bool loadScene(resource::AssetId sceneId);
    TE_API void unloadScene();
    // Bom loader: nhan blob da giai nen, tao GPU theo ngan sach, kich hoat renderable, LRU. render() tu goi.
    // Dau update(): doc nhat ky asset doi cua ResourceSystem (hot-reload) -> bo muc cache cu, nap lai scene dung no.
    TE_API void update();
    // Cho den khi moi scene xong (thread goi tham gia chay job).
    TE_API void waitScene();
    // Xoa tai nguyen 0 ref (LRU, cu nhat truoc) cho den khi byte cu tru <= keepBytes (0 = xoa het 0 ref).
    TE_API void trim(u64 keepBytes = 0);

    bool hasScene() const noexcept { return m_stats.scenes != 0; }
    TE_API bool isSceneReady() const noexcept;              // moi scene da xong
    TE_API bool isSceneReady(SceneHandle h) const noexcept; // scene nay xong (false neu handle sai)
    const AABB& sceneBounds() const noexcept { return m_sceneBounds; } // hop cua moi scene
    TE_API AABB sceneBounds(SceneHandle h) const noexcept;
    TE_API u32 sceneCount() const noexcept { return m_stats.scenes; }

    // Ghi lenh cho 1 frame: update() + upload cho (ngoai pass) + render pass chinh. Goi giua beginFrame/endFrame;
    // tu submit.
    TE_API void render(const SceneRenderTarget& rt, const SceneCamera& cam, const SceneLighting& light, f32 timeSec);

    const SceneRenderStats& stats() const noexcept { return m_stats; }
    const SceneLighting& defaultLighting() const noexcept { return m_defaultLight; }

private:
    enum class Kind : u8 { Mesh = 0, Texture, Material };
    struct CacheEntry { // phan chung cua moi muc cache
        resource::AssetId id = resource::kInvalidAssetId;
        u64 bytes = 0;
        u32 refs = 0;
        u32 unusedSerial = 0; // khop voi muc trong m_unused (lazy xoa khi revive)
        bool alive = false;
    };
    struct GpuMesh : CacheEntry {
        rhi::BufferHandle vb, ib;
        rhi::IndexFormat indexFormat = rhi::IndexFormat::U16;
        u32 vertexStride = 16;
        u32 lodCount = 1;
        resource::MeshLod lods[resource::kMeshMaxLods];
        float3 posOffset, posScale;
        f32 boundsRadius = 1.0f;
        u64 vertexBytes = 0; // bytes = vertexBytes + indexBytes
    };
    struct GpuTexture : CacheEntry {
        rhi::TextureHandle tex;
        u32 width = 0, height = 0, mips = 1;
    };
    struct GpuMaterial : CacheEntry {
        rhi::BindGroupHandle group;
        rhi::BufferHandle ubo;
        u32 textures[1 + resource::kMaterialMaxLayers] = {~0u, ~0u, ~0u, ~0u, ~0u}; // index texture giu ref
        resource::MaterialTemplate tmpl = resource::MaterialTemplate::Opaque;
        bool doubleSided = false;
        bool depthWrite = true;
        u8 sortClass = 0; // 0 opaque, 1 alpha test, 2 unlit, 3 blend
    };
    struct Unused { // LRU: thu tu thoi diem ve 0 ref
        Kind kind;
        u32 index;
        u32 serial;
    };
    struct PipelineKey {
        u32 value = 0;
        bool operator==(const PipelineKey&) const noexcept = default;
    };
    struct Renderable {
        u32 mesh = 0, material = 0;
        u32 scene = 0;    // slot scene
        u32 cell = ~0u;   // index cell trong scene (~0u = khong cell)
        bool hlod = false; // proxy HLOD: chi ve khi cell khong hien chi tiet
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
        u32 seq = 0; // thu tu yeu cau (pha hoa khi cung uu tien)
    };
    struct TextureDecode; // giai nen ASTC tren worker (cap phat rieng, dia chi on dinh)
    struct ReadyAsset {   // blob da co, cho tao GPU theo ngan sach
        resource::AssetId id;
        resource::AssetType type;
        Vector<u8> blob;
        TextureDecode* decode = nullptr;
        u32 seq = 0;
    };
    struct PendingMaterial { // cho texture no tham chieu
        resource::AssetId id;
        resource::MaterialHeader header;
    };
    struct PendingRenderable { // ban ghi renderable cua scene (giu suot doi scene de cell vao/ra chi tiet)
        u32 node = 0, flags = 0;
        resource::AssetId mesh, material;
        AABB bounds;
        u32 cell = ~0u;
        bool hlod = false;
    };
    struct Cell {
        AABB bounds;
        u32 first = 0, count = 0, hlodFirst = 0, hlodCount = 0;
        f32 hlodDistance = 0.0f;
        u32 level = 0, parent = ~0u;
        i32 cx = 0, cz = 0;
        bool global = false;
        bool alwaysDetail = true; // Global / khong proxy / cfg.hlod = false: khong bao gio proxy, khong che con
        bool detail = false;      // level 0: dang muon chi tiet (theo camera)
        bool proxyMode = false;   // camera xa hon hlodDistance: ve proxy thay chi tiet (level >= 1: che con)
        bool proxyWanted = false; // proxy dang nap/giu
        bool proxyReady = false;  // proxy da nap het
        bool covered = false;     // to tien dang proxyMode va proxy da san sang
        bool contentReady = true; // noi dung dang hien du (chi tiet xong / proxy xong / con du) -> cha khong can ve
        bool pvsVisible = true;   // PVS tu cell camera
        bool pvsLoad = true;      // PVS tu cell camera + lan can (duoc nap chi tiet)
        bool visible = true;      // frustum && pvsVisible && !covered frame nay
        bool showDetail = true;   // detail && da nap xong -> ve chi tiet, an proxy
        Vector<u32> pending;      // record chi tiet cho mesh + material
        Vector<u32> hlodPending;  // record proxy cho mesh + material
        Vector<resource::AssetId> wantMeshes, wantMaterials, hlodWantMeshes, hlodWantMaterials;
    };
    struct Requested { // asset dang nap hoac da that bai (dung chung moi scene)
        u8 state = 1;    // 1 dang nap, 2 that bai
        u16 waiters = 0; // so scene dang cho -> refs ban dau khi tao
        bool stale = false; // hot-reload: ket qua dang bay la ban cu -> bo va yeu cau lai khi ve
        f32 priority = kFarPriority; // khoang cach (m) gan nhat toi record can no; cap nhat moi update()
    };
    static constexpr f32 kFarPriority = 3.0e38f;
    struct Scene {
        resource::AssetId id = resource::kInvalidAssetId;
        u32 gen = 1;
        bool alive = false;
        bool ready = false;
        u32 missing = 0; // renderable bo (thieu mesh / node sai)
        u32 renderables = 0;
        AABB bounds;
        Stopwatch sw;
        Vector<float3x4> nodeWorld;
        Vector<PendingRenderable> records;
        Vector<u32> pending; // record muc scene (global + HLOD + cell luon chi tiet) cho mesh + material
        Vector<Cell> cells;
        Vector<resource::AssetId> wantMeshes, wantMaterials; // asset scene giu ref (1 lan/id)
        f32 cellSize = 0.0f;
        Vector<u8> pvs; // bang PVS (cellCount hang x pvsStride byte), rong = khong
        u32 pvsStride = 0;
        i32 camCell = -1; // cell level 0 chua camera (-1: ngoai luoi / khong PVS)
    };

    bool parseScene(Scene& sc);
    // Scene/cell can asset: da co -> ref, dang nap -> cho (ref khi tao), chua -> yeu cau nap. Ghi id vao list.
    void want(Vector<resource::AssetId>& list, resource::AssetId id, resource::AssetType type);
    void wantRecords(Scene& sc, const Vector<u32>& recs, Vector<resource::AssetId>& meshes,
                     Vector<resource::AssetId>& mats);
    void releaseRefs(Vector<resource::AssetId>& meshes, Vector<resource::AssetId>& mats);
    bool wantsResolved(const Vector<resource::AssetId>& meshes, const Vector<resource::AssetId>& mats) const noexcept;
    void setCellDetail(Scene& sc, u32 slot, u32 cell, bool on);
    void setCellProxy(Scene& sc, u32 slot, u32 cell, bool on);
    void selectCells(Scene& sc, u32 slot, const float3& camPos);
    void updateCellPvs(Scene& sc, const float3& camPos);
    void updateCellReady(Scene& sc);
    // Uu tien nap theo khoang cach (xem SceneRendererConfig::loadPriorityByDistance).
    f32 recordPriority(const PendingRenderable& p) const noexcept;
    void updateLoadPriorities();
    void pumpDecodes(bool all);
    f32 priorityOf(resource::AssetId id) const noexcept;
    void updateNearReady();
    void activateAll();
    void enqueueLoad(resource::AssetId id, resource::AssetType type);
    void pumpRequests();
    void pollLoads();
    void onBlobLoaded(ReadyAsset&& asset);
    void onLoadFailed(resource::AssetId id, resource::AssetType type);
    void createReadyAssets(bool unlimited);
    void resolveMaterials();
    void activateRenderables(Scene& sc, u32 slot, Vector<u32>& pending);
    bool textureResolved(resource::AssetId id) const noexcept;
    u32 textureOrWhite(resource::AssetId id) const noexcept; // index texture hoac ~0u (trang)
    bool assetResolved(resource::AssetId id, resource::AssetType type) const noexcept;
    void finishScenes();
    void releaseSceneRefs(Scene& sc);
    void cancelLoadsIfIdle();
    // Hot-reload: asset doi trong ResourceSystem -> bo muc cache cu (index), danh dau load dang bay, nap lai scene.
    void applyAssetChanges();
    void detachCacheEntry(Kind k, resource::AssetId id);
    void reloadScene(u32 slot);
    bool takeStale(resource::AssetId id, resource::AssetType type); // true: ket qua cu, da yeu cau lai
    void dropPendingMaterialRefs(const PendingMaterial& pm);
    void recomputeBounds();
    Scene* sceneOf(SceneHandle h) noexcept;
    const Scene* sceneOf(SceneHandle h) const noexcept;

    u32 createMesh(resource::AssetId id, const resource::MeshView& mv);
    u32 createTexture(resource::AssetId id, const resource::TextureView& tv, TextureDecode* decode);
    u32 createMaterial(resource::AssetId id, const resource::MaterialHeader& mh);
    u32 initialRefs(resource::AssetId id);
    void onCreated(Kind k, u32 index);
    void addRef(Kind k, u32 index);
    void release(Kind k, u32 index);
    CacheEntry& entry(Kind k, u32 index) noexcept;
    void evictEntry(Kind k, u32 index);
    void evictToBudget(u64 budget);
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

    // cache GPU (index on dinh, slot tai dung)
    Vector<GpuMesh> m_meshes;
    Vector<GpuTexture> m_textures;
    Vector<GpuMaterial> m_materials;
    Vector<u32> m_freeMeshes, m_freeTextures, m_freeMaterials;
    HashMap<resource::AssetId, u32> m_meshIndex, m_textureIndex, m_materialIndex;
    Vector<Unused> m_unused; // LRU (FIFO theo thoi diem ve 0 ref)
    u32 m_unusedSerial = 0;
    bool m_budgetWarned = false;
    Vector<rhi::PipelineHandle> m_pipelines;
    Vector<PipelineKey> m_pipelineKeys;
    Vector<PendingUpload> m_uploads;

    Vector<Scene> m_scenes;
    Vector<Renderable> m_renderables;
    Vector<DrawItem> m_items; // visible, da sort
    Vector<u8> m_instanceScratch;
    AABB m_sceneBounds;

    // trang thai nap (dung chung moi scene)
    Vector<PendingMaterial> m_pendingMaterials;
    Vector<QueuedLoad> m_loadQueue;
    Vector<PendingLoad> m_loads;
    Vector<ReadyAsset> m_ready;
    Vector<TextureDecode*> m_decodes;
    HashMap<resource::AssetId, Requested> m_requested;
    JobCounter m_decodeCounter;
    u32 m_loadSeq = 0;
    u64 m_changeSerial = 0; // da xem nhat ky doi cua ResourceSystem den day
    float3 m_camPos;
    float4 m_frustum[6]; // mat phang frustum frame truoc (n.xyz, d) cho uu tien nap
    bool m_hasCam = false;
    bool m_nearReady = false;
    bool m_initialized = false;
};

} // namespace te::renderer
