#pragma once
// SceneRenderer (Phase 1): nap scene da cook -> GPU (async: ResourceSystem giai nen tren worker, ASTC decode
// tren worker, tao GPU theo ngan sach byte/frame; renderable hien dan khi mesh + material san sang), nhieu scene
// cung luc dung chung cache GPU co refcount (mesh/material/texture), tai nguyen 0 ref vao LRU va bi xoa khi vuot
// gpuBudgetBytes hoac trim(); cull frustum CPU, chon LOD, sort key, gop instance, ve 1 pass forward
// (opaque -> alpha test -> unlit -> blend/additive). Skinned: renderable co skeleton -> 1 skin instance moi (scene, node),
// pose CPU (bind / clip qua playAnimation, blend khi doi clip), palette len UBO dynamic offset, shader scene_skinned.
// Chua: RenderGraph, shadow.
#include <te/animation/controller.h>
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
    // Skinning: so skin instance toi da ve moi frame (palette kSkeletonMaxJoints x 48 B moi instance trong UBO).
    u32 maxSkinnedInstancesPerFrame = 256;
    // Anim LOD (NPC dong): skin xa camera hon animLodDistance chi lay mau moi animLodInterval frame (dt gop lai, pose
    // giu nguyen giua 2 lan); xa hon animFreezeDistance (0 = tat) khong lay mau (dung yen o pose cuoi / bind).
    f32 animLodDistance = 40.0f;
    u32 animLodInterval = 3;
    f32 animFreezeDistance = 150.0f;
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
    // Suong theo khoang cach: fog = 1 - exp(-(d - fogStart) * fogDensity), chi vat co anh sang (CVar r.fog tat/bat)
    float3 fogColor{0.56f, 0.66f, 0.82f}; // linear
    f32 fogDensity = 0.004f;
    f32 fogStart = 30.0f;
    // Tonemap ACES fitted truoc khi ra sRGB (CVar r.tonemap tat/bat); exposure nhan truoc tonemap
    f32 exposure = 1.0f;
    // Che do env (zone co asset ZoneEnv; evalZoneEnv dien): cong thuc anh sang/suong cua game goc (lacduong-threejs):
    // lit = albedo * (0.60 + lightmap*0.86 + 0.115*mask) * (envAmbient + envSun*(0.28 + 0.72*n.l)); suong Unity theo
    // haze; khong tonemap (exposure = 0). lightDir van la huong toi mat troi (quay theo gio).
    bool envMode = false;
    float3 envSun{0.46f, 0.40f, 0.34f};     // linear, da nhan cuong do (*0.57 nhu demo)
    float3 envAmbient{0.74f, 0.82f, 0.96f}; // linear
    float3 envHaze{0.13f, 0.26f, 1.0f};     // linear: nen troi + mau suong
    f32 night = 0.0f;                       // 0..1 (glow den, sky)
    u32 envFogMode = 3;                     // Unity: 1 linear, 2 exp, 3 exp2
    f32 envFogStart = 30.0f, envFogEnd = 50.0f, envFogRate = 0.0282f;
    f32 envFogScale = 1.0f;                 // he so aerial (camera tren cao): map-backdrop.js fogScale
    bool envAerial = true;                  // nen d sau 0.55 (troi quang)
    float4 envTint{1, 1, 1, 1};             // tint lop nui nen (gia tri Unity)
    f32 envSnow = 0.0f;                     // lop tuyet tren be mat nam ngang
    u32 bakeGroupA = 0, bakeGroupB = 0;     // o lightmap event
    f32 bakeBlend = 0.0f;
};

struct SceneRenderTarget {
    rhi::TextureHandle color; // swapchain (MSAA: dich resolve; pass sau (debug/ui) ve len day voi Load)
    rhi::TextureHandle depth; // D32_FLOAT, kich thuoc swapchainSize(); sampleCount phai = sampleCount duoi
    // MSAA (sampleCount > 1): msaaColor = texture format swapchain, sampleCount mau, RenderTarget|Transient; pass chinh ve
    // vao msaaColor roi resolve ra color (store DontCare -> TBDR khong ghi MSAA ra bo nho). depth cung sampleCount.
    // Xem SceneRenderer::msaaSampleCount() (CVar r.msaa, kep theo caps.maxSampleCount).
    rhi::TextureHandle msaaColor;
    u32 sampleCount = 1;
    u32 width = 0, height = 0;
    float4x4 preRotation; // surfaceRotationMatrix(dev->surfaceTransform())
    // Giu depth sau pass (StoreOp::Store) de pass sau doc (vfx half-res, soft particle); depth phai co TextureUsage::Sampled.
    // Mac dinh DontCare (TBDR khong ghi ra bo nho).
    bool storeDepth = false;
    // Ve them trong pass chinh (sau moi batch, truoc endRenderPass): particle/overlay can depth test voi scene (depth
    // Transient khong doc duoc ngoai pass). Pipeline cua overlay phai khop format swapchain + D32.
    void (*overlay)(rhi::CommandList* cmd, void* user) = nullptr;
    void* overlayUser = nullptr;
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
    u32 cellsBudgetCut = 0; // cell level 0 trong tam nhung bi ep ve proxy vi vuot r.cellBudget
    u32 viewCulled = 0;     // renderable trong frustum nhung xa hon r.viewDistance
    u32 maskCulled = 0;     // bi r.drawMask bo (debug hieu nang)
    u32 prepassDraws = 0;   // draw depth prepass alpha test (r.alphaPrepass)
    u32 pipelinesWarm = 0;  // pipeline tao san luc material len GPU (r.pipelineWarmup)
    u32 cellGroups = 0, cellsCovered = 0, cellsPvsCulled = 0;
    // Hot-reload: so asset doi da xu ly, so scene nap lai, so muc cache cu bi bo.
    u32 hotAssets = 0, hotScenes = 0, hotEvictions = 0;
    // Skinning: skin instance dang song, skin dang phat clip, draw skinned frame nay, skeleton/clip trong cache,
    // thoi gian pose + palette CPU.
    u32 skins = 0, skinsAnimated = 0, skinnedDraws = 0, skeletons = 0, animations = 0;
    u32 skinsLod = 0, skinsFrozen = 0; // anim LOD: bo qua frame nay (xa) / dung han (rat xa)
    // Count actor roots (equipment is folded into its owner), main pass only.
    u32 actors = 0, actorsDrawn = 0, actorsCulled = 0, actorsHidden = 0, actorsDropped = 0;
    u32 sharedPoses = 0, palettes = 0, paletteBytes = 0, boneLod = 0;
    u32 skinsHidden = 0;               // r.maxSkins: nhan vat skin xa hon N gan nhat -> khong animate/ve/do bong
    f64 animMs = 0;
    // Bong (roadmap 54): che do (0 blob, 1..2 CSM), so cascade ve, caster (instance) + draw trong pass bong, blob ve,
    // scene dang cap bong tinh (bake) / probe, instance co probe, thoi gian ghi pass bong.
    u32 shadowMode = 0, cascades = 0, shadowCasters = 0, shadowDraws = 0, blobs = 0;
    u32 shadowRes = 0;
    u32 msaa = 1;      // so mau MSAA cua pass chinh frame vua ve
    u32 anisotropy = 1; // muc loc di huong cua sampler material
    bool staticShadow = false;
    u32 probeScenes = 0, probedInstances = 0;
    f64 shadowMs = 0;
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
    TE_API SceneHandle addLoadedScene(resource::AssetId id, const float3x4& root, Span<const u8> blob);
    TE_API void hideDriverMesh(SceneHandle h, bool hidden);
    // Them scene dat theo transform goc (prefab/NPC: root = translate * rotY * scale): moi node (va skin) nhan root
    // truoc, bounds/cell doi theo. addScene(id) = root identity.
    TE_API SceneHandle addScene(resource::AssetId sceneId, const float3x4& root);
    // Doi transform goc cua scene da them (entity di chuyen): node, renderable, bounds cell/scene, skin doi theo; PVS bo
    // khi root != identity. Bounds tinh lai tu bounds goc (khong troi khi goi moi frame). false = handle sai.
    TE_API bool setSceneRoot(SceneHandle h, const float3x4& root);
    TE_API float3x4 sceneRoot(SceneHandle h) const noexcept; // identity neu handle sai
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
    const AABB& sceneBounds() const noexcept { if (m_boundsDirty) recomputeBounds(); return m_sceneBounds; } // hop cua moi scene
    TE_API AABB sceneBounds(SceneHandle h) const noexcept;
    // Asset ZoneEnv cua scene (SceneHeader::environment; kInvalidAssetId = khong co / scene chua nap)
    TE_API resource::AssetId sceneEnvironment(SceneHandle h) const noexcept;
    TE_API u32 sceneCount() const noexcept { return m_stats.scenes; }

    // Ghi lenh cho 1 frame: update() + upload cho (ngoai pass) + render pass chinh. Goi giua beginFrame/endFrame;
    // tu submit. timeSec tang dan: dt animation = hieu voi frame truoc (cat <= 0.1 s).
    // So mau MSAA mong muon cho pass chinh: CVar r.msaa (1/2/4/8) kep theo caps.maxSampleCount. App tao msaaColor + depth
    // voi so mau nay va dien SceneRenderTarget::sampleCount; 1 = khong MSAA.
    TE_API static u32 msaaSampleCount(const rhi::DeviceCaps& caps) noexcept;

    TE_API void render(const SceneRenderTarget& rt, const SceneCamera& cam, const SceneLighting& light, f32 timeSec);

    // Editor (roadmap 64): doc/sua tham so material dang tren GPU (moi instance dung material do doi theo). Khong luu vao
    // asset; cooker/XML van la nguon su that. alphaCutoff chi co tac dung voi material alpha test.
    struct MaterialParams {
        float4 baseColor{1, 1, 1, 1};
        f32 alphaCutoff = 0.5f;
        float4 layerTiling{1, 1, 1, 1};
        bool alphaTest = false, unlit = false, splat = false, water = false; // chi doc
    };
    TE_API bool materialParams(resource::AssetId id, MaterialParams& out) const noexcept; // false = chua len GPU
    TE_API bool setMaterialParams(resource::AssetId id, const MaterialParams& p);         // ghi lai UBO (buffer moi)
    using MaterialVisitFn = void (*)(resource::AssetId id, const MaterialParams& p, void* user);
    TE_API u32 forEachMaterial(MaterialVisitFn fn, void* user) const; // material dang song, tra ve so luong

    // --- Animation ---
    // Phat clip cho moi skin instance cua scene (asset Animation; kInvalidAssetId = ve bind pose). Clip nap async
    // (scene giu ref); doi clip -> blend tu pose hien tai trong blendSec. speed nhan dt; loop = lap.
    // Normalized clip phases are driven by simulation. The renderer owns all async clip references.
    TE_API bool setPosePlan(SceneHandle h, const animation::PosePlan& plan);
    TE_API bool jointWorld(SceneHandle h, u64 nameHash, float3x4& out) const;
    TE_API float3 rootDelta(SceneHandle h, resource::AssetId clip, f32 fromPhase, f32 toPhase, bool loop) const;
    // socket == 0 follows the driver's skeleton by joint name. Otherwise attach a rigid scene.
    TE_API bool attachPart(SceneHandle part, SceneHandle driver, u64 socket, const float3x4& offset);
    TE_API bool partReady(SceneHandle part) const;
    TE_API bool partWaitingForDriver(SceneHandle part) const;
    TE_API void setSceneVisible(SceneHandle h, bool visible);
    TE_API void playAnimation(SceneHandle h, resource::AssetId clip, bool loop = true, f32 speed = 1.0f,
                              f32 blendSec = 0.25f);

    const SceneRenderStats& stats() const noexcept { return m_stats; }
    const SceneLighting& defaultLighting() const noexcept { return m_defaultLight; }

private:
    enum class Kind : u8 { Mesh = 0, Texture, Material, Skeleton, Animation };
    static constexpr u32 kMaterialTextureSlots = 1 + resource::kMaterialMaxLayers + 5; // base, splat x4 (hoac waveA/waveB/bed cua nuoc sau), lightmap, mask, glow, lightmap dem, mask dem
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
        u32 meshFlags = 0; // MeshFlags (uv1/color -> layout attribute)
        u32 lodCount = 1;
        resource::MeshLod lods[resource::kMeshMaxLods];
        float3 posOffset, posScale;
        f32 boundsRadius = 1.0f;
        f32 skinRadius = 0.0f; // MeshHeader::skinRadius
        bool skinned = false;  // MeshFlag_HasSkin (joints/weights trong vertex)
        u64 vertexBytes = 0; // bytes = vertexBytes + indexBytes
    };
    struct GpuTexture : CacheEntry {
        rhi::TextureHandle tex;
        u32 width = 0, height = 0, mips = 1;
    };
    struct CpuAsset : CacheEntry { // skeleton / animation: blob giu tren CPU (khong tinh ngan sach GPU)
        Vector<u8> blob{systemAllocator(), MemTag::Renderer};
    };
    struct GpuMaterial : CacheEntry {
        rhi::BindGroupHandle group;
        rhi::BufferHandle ubo;
        float4 uboBaseColor{1, 1, 1, 1}, uboParams{0, 0, 0, 0}, uboTiling{1, 1, 1, 1}; // ban sao MaterialUbo (editor sua)
        float4 uboParams2{0, 0, 0, 0}, uboParams3{0, 0, 0, 0}, uboParams4{0, 0, 0, 0};
        float4 uboParams5{0, 0, 0, 0}, uboParams6{0, 0, 0, 0}, uboParams7{0, 0, 0, 0}, uboParams8{0, 0, 0, 0}, uboParams9{0, 0, 0, 0};
        // index texture giu ref: 0 base, 1..4 lop splat (nuoc sau: waveA, waveB, bed), 5 lightmap, 6 mask, 7 glow, 8 lightmap dem, 9 mask dem
        u32 textures[kMaterialTextureSlots] = {~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u};
        resource::MaterialTemplate tmpl = resource::MaterialTemplate::Opaque;
        bool doubleSided = false;
        bool depthWrite = true;
        u8 sortClass = 0; // 0 opaque, 1 alpha test, 2 unlit, 3 blend
        bool splat = false; // terrain splat (r.drawMask bit 64)
        bool alphaTest = false; // cutoff > 0 -> scene.frag (discard); nguoc lai scene_opaque.frag
        bool lightmap = false;  // MaterialFlag_Lightmap (textures[5], uv1)
        bool backdrop = false;  // MaterialFlag_Backdrop (lop nen troi: xa vo cuc, co dinh)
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
        u32 skin = ~0u;   // index m_skins (skinned): world = dequant, bounds theo joint moi frame
        u32 record = ~0u; // index Scene::records (de tinh lai world/bounds khi setSceneRoot)
        bool hlod = false; // proxy HLOD: chi ve khi cell khong hien chi tiet
        float3x4 world;
        float3x4 normal;
        AABB bounds;
        bool sky = false; // SceneRenderableFlag_Sky: ve theo camera, depth xa vo cuc, khong ghi depth
        bool backdrop = false; // SceneRenderableFlag_Backdrop: nhu sky nhung co dinh trong the gioi
        float4 probe0{0, 0, 0, 0}, probe1{0, 0, 0, 0}; // ambient probe (len rgb + skyVis, xuong rgb + co probe)
        float4 lightmapST{1, 1, 0, 0};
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
        rhi::BufferHandle skinBuffer;    // palette moi skin instance (m_skinStride x maxSkinnedInstancesPerFrame)
        rhi::BindGroupHandle skinGroup;  // set 2, dynamic offset
        rhi::BufferHandle shadowUbo;     // ShadowUbo x kMaxCascades (dynamic offset moi cascade)
        rhi::BindGroupHandle shadowGroup;
        rhi::BufferHandle blobBuffer;    // float4 (tam, ban kinh) x maxSkinnedInstancesPerFrame
        bool frameGroupDirty = true;     // texture bong (tinh/atlas) doi -> tao lai frameGroup khi slot toi luot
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
        u32 liveIndex = ~0u;
        u32 node = 0, flags = 0;
        resource::AssetId mesh, material;
        resource::AssetId skeleton = resource::kInvalidAssetId; // SceneRenderableFlag_Skinned
        AABB bounds;      // world (da nhan root)
        AABB localBounds; // khong gian glTF cua scene
        float4 lightmapST{1, 1, 0, 0};
        u32 cell = ~0u;
        bool hlod = false;
    };
    struct Cell {
        AABB bounds;      // world
        AABB localBounds; // khong gian glTF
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
    struct Attachment {
        SceneHandle driver;
        u64 socket = 0;
        float3x4 offset = float3x4::identity();
        bool linked = false, waiting = true;
    };
    struct Scene {
        Attachment link;
        bool visible = true;
        bool controlled = false, hideMesh = false;
        bool actorDrawn = false, actorDropped = false, actorCounted = false;
        animation::PosePlan plan;
        bool drawable() const { return visible && !hideMesh && (!link.driver.isValid() || link.linked); }
        resource::AssetId id = resource::kInvalidAssetId;
        u32 gen = 1;
        bool alive = false;
        bool ready = false;
        u32 missing = 0; // renderable bo (thieu mesh / node sai)
        u32 renderables = 0;
        AABB bounds;
        float3x4 root; // transform goc (addScene(id, root)); identity = khong gian glTF
        AABB localBounds; // bounds scene khong gian glTF
        Stopwatch sw;
        Vector<float3x4> nodeWorld;
        Vector<PendingRenderable> records;
        Vector<u32> skinIndices;
        Vector<u32> pending; // record muc scene (global + HLOD + cell luon chi tiet) cho mesh + material
        Vector<Cell> cells;
        Vector<resource::AssetId> wantMeshes, wantMaterials; // asset scene giu ref (1 lan/id)
        f32 cellSize = 0.0f;
        Vector<u8> pvs; // bang PVS (cellCount hang x pvsStride byte), rong = khong
        u32 pvsStride = 0;
        i32 camCell = -1; // cell level 0 chua camera (-1: ngoai luoi / khong PVS)
        // skinning: skeleton cua record skinned + clip dang phat (scene giu ref)
        Vector<resource::AssetId> wantSkeletons, wantAnimations;
        resource::AssetId clip = resource::kInvalidAssetId;
        bool clipLoop = true;
        f32 clipSpeed = 1.0f, clipBlendSec = 0.25f;
        u32 animSerial = 0; // tang moi playAnimation -> skin instance doi clip
        // Bake anh sang (SceneHeader::lightBake, chi scene root identity): blob LightBake + texture bong tinh RG8.
        Vector<u8> bake{systemAllocator(), MemTag::Renderer};
        rhi::TextureHandle shadowTex;
        bool hasBake = false;
        resource::AssetId environment = resource::kInvalidAssetId; // SceneHeader::environment (ZoneEnv)
        bool dynamic = false; // root != identity hoac co skin: caster bong dong (CSM) moi tier
    };
    struct SkinInstance { // 1 bo xuong dang ve: (scene, node) -> pose + palette
        bool alive = false;
        u32 scene = 0, node = 0;
        u32 skeleton = ~0u; // index m_skeletons
        float3x4 world;     // transform instance (identity = khong gian goc scene, theo glTF)
        Vector<animation::JointPose> pose{systemAllocator(), MemTag::Renderer}, prevPose{systemAllocator(), MemTag::Renderer};
        Vector<float3x4> model{systemAllocator(), MemTag::Renderer}, palette{systemAllocator(), MemTag::Renderer};
        struct ClipMap {
            resource::AssetId id = 0;
            Vector<u16> tracks{systemAllocator(), MemTag::Renderer};
        };
        ClipMap maps[3];
        Vector<u16> jointMap{systemAllocator(), MemTag::Renderer};
        u32 mappedRevision = 0;
        Vector<u16> trackMap{systemAllocator(), MemTag::Renderer};
        resource::AssetId clipId = resource::kInvalidAssetId;
        u32 clipIndex = ~0u; // index m_animations (~0u = chua nap / bind pose)
        u32 animSerial = 0;
        f32 time = 0.0f, blendT = 1.0f; // blendT < 1: dang blend tu prevPose
        f32 speed = 1.0f, blendSec = 0.25f;
        bool loop = true;
        f32 radius = 0.0f;      // max skinRadius cua mesh dung skin nay
        f32 pendingDt = 0.0f;   // dt don lai khi bi anim LOD bo qua frame
        AABB bounds;            // hop joint + radius (frame nay)
        u32 sharedWith = ~0u, jointBase = 0;
        f32 sampledTime = 0;
        bool reduced = false, probeReady = false;
        Vector<u16> reducedMap{systemAllocator(), MemTag::Renderer};
        u32 paletteOffset = ~0u; // byte offset trong skinBuffer frame nay (~0u = chua ghi)
        bool hidden = false;     // r.maxSkins: ngoai N skin gan camera nhat frame nay
        float4 probe0{0, 0, 0, 0}, probe1{0, 0, 0, 0}; // probe tai vi tri instance (cap nhat moi frame)
    };
    struct CasterItem { // renderable trong pass bong (1 cascade)
        u32 renderable;
        u32 lod;
    };
    static constexpr u32 kMaxCascades = 2;

    u32 m_skeletonRevision = 1;
    void updateAttachments();
    const SkinInstance* driverSkin(SceneHandle driver) const;
    void samplePlan(SkinInstance& skin, const resource::SkeletonView& skel, const animation::PosePlan& plan, u32& animated);
    bool parseScene(Scene& sc, Span<const u8> loaded = {});
    // Scene/cell can asset: da co -> ref, dang nap -> cho (ref khi tao), chua -> yeu cau nap. Ghi id vao list.
    void want(Vector<resource::AssetId>& list, resource::AssetId id, resource::AssetType type);
    void wantRecords(Scene& sc, const Vector<u32>& recs, Vector<resource::AssetId>& meshes,
                     Vector<resource::AssetId>& mats);
    void releaseRefs(Vector<resource::AssetId>& meshes, Vector<resource::AssetId>& mats);
    void releaseList(Vector<resource::AssetId>& ids, resource::AssetType type);
    bool wantsResolved(const Vector<resource::AssetId>& meshes, const Vector<resource::AssetId>& mats) const noexcept;
    bool listResolved(const Vector<resource::AssetId>& ids, resource::AssetType type) const noexcept;
    static Kind kindOf(resource::AssetType type) noexcept;
    HashMap<resource::AssetId, u32>& indexOf(Kind k) noexcept;
    const HashMap<resource::AssetId, u32>& indexOf(Kind k) const noexcept;
    // Skinning
    u32 findOrCreateSkin(u32 slot, u32 node, u32 skeletonIdx);
    void releaseSkins(u32 slot);
    void updateSkins();
    u32 createCpuAsset(resource::AssetId id, resource::AssetType type, Vector<u8>&& blob);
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
    void eraseRenderable(usize index);
    TE_API void recomputeBounds() const noexcept;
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
    // meshFlags: MeshFlags cua mesh (uv1/color doi offset attribute; stride da gom)
    rhi::PipelineHandle getPipeline(const GpuMaterial& mat, u32 vertexStride, u32 meshFlags, bool sky, bool skinned,
                                    bool prepassEqual = false);
    rhi::PipelineHandle getPrepassPipeline(const GpuMaterial& mat, u32 vertexStride, u32 meshFlags, bool skinned); // depth-only alpha test
    rhi::PipelineHandle getShadowPipeline(const GpuMaterial& mat, u32 vertexStride, bool skinned);
    void cullAndSort(const SceneCamera& cam, const float4x4& viewProj);
    void destroyGpuResources();
    // Bong / probe
    bool renderableActive(const Renderable& r) const noexcept; // theo cell (chi tiet/proxy) + skin an (r.maxSkins), khong frustum
    void selectVisibleSkins();                                  // r.maxSkins: danh dau hidden cho skin ngoai N gan nhat
    void loadLightBake(Scene& sc, resource::AssetId id);
    void releaseLightBake(Scene& sc);
    bool sampleProbe(const float3& p, float4& probe0, float4& probe1) const noexcept;
    void assignProbe(Renderable& r) noexcept;
    void ensureShadowAtlas(u32 res, u32 cascades);
    void refreshFrameGroup(FrameSlot& slot);
    void markFrameGroupsDirty();
    // Dung ma tran cascade quanh camera (ortho theo huong mat troi, snap texel) + gom caster.
    void buildCascades(const SceneCamera& cam, const SceneLighting& light, u32 count, u32 res, float4x4* viewProj,
                       f32* texelWorld);
    void collectCasters(const SceneCamera& cam, const float4x4& viewProj, bool statics, Vector<CasterItem>& out);

    rhi::Device* m_dev = nullptr;
    resource::ResourceSystem* m_res = nullptr;
    SceneRendererConfig m_cfg;
    SceneLighting m_defaultLight;
    SceneRenderStats m_stats;

    rhi::ShaderHandle m_vs, m_vsSkinned, m_fs, m_fsOpaque; // m_fsOpaque: scene_opaque.frag (khong discard) cho material khong cutoff
    rhi::ShaderHandle m_vsShadow, m_vsShadowSkinned, m_fsShadow, m_vsBlob, m_fsBlob, m_fsPrepass;
    rhi::BindGroupLayoutHandle m_frameLayout, m_materialLayout, m_skinLayout, m_emptyLayout, m_shadowLayout;
    rhi::SamplerHandle m_staticSampler, m_shadowSampler; // nearest clamp (bong tinh RG8) / compare linear (atlas D32)
    rhi::TextureHandle m_noShadowTexture;                // RG8 1x1 (255,255) = troi
    rhi::TextureHandle m_shadowAtlas;                    // D32 res*cascades x res
    u32 m_shadowAtlasRes = 0, m_shadowAtlasCount = 0;
    u32 m_shadowUboStride = 0;
    rhi::PipelineHandle m_blobPipeline;
    Vector<u32> m_cellOrder;      // scratch selectCells (ngan sach cell)
    Vector<f32> m_cellOrderDist;
    u32 m_cellsBudgetCut = 0;
    u32 m_blobSamples = 1;
    u32 m_sampleCount = 1; // MSAA cua pass chinh dang ve (khoa pipeline)
    Vector<CasterItem> m_casters[kMaxCascades];
    u32 m_staticScene = ~0u; // slot scene cap bong tinh frame nay (~0u = khong)
    u32 m_skinStride = 0; // byte palette 1 skin instance trong UBO (align uniformBufferAlignment)
    f32 m_time = 0.0f, m_dt = 0.0f;
    HashMap<u64, u32> m_poseCache;
    u32 m_skinFrame = 0; // dem frame cho anim LOD
    bool m_hasTime = false;
    rhi::SamplerHandle m_sampler, m_backdropSampler;
    rhi::TextureHandle m_whiteTexture;
    Vector<FrameSlot> m_slots;
    u32 m_slot = 0;
    u32 m_materialUboStride = 0;

    // cache GPU (index on dinh, slot tai dung)
    Vector<GpuMesh> m_meshes;
    Vector<GpuTexture> m_textures;
    Vector<GpuMaterial> m_materials;
    Vector<CpuAsset> m_skeletons, m_animations;
    Vector<u32> m_freeMeshes, m_freeTextures, m_freeMaterials, m_freeSkeletons, m_freeAnimations;
    HashMap<resource::AssetId, u32> m_meshIndex, m_textureIndex, m_materialIndex, m_skeletonIndex, m_animationIndex;
    Vector<SkinInstance> m_skins;
    Vector<f32> m_skinDist{systemAllocator(), MemTag::Renderer};  // r.maxSkins: khoang cach camera moi skin
    Vector<u32> m_skinOrder{systemAllocator(), MemTag::Renderer}; // r.maxSkins: index skin sap theo khoang cach
    Vector<u32> m_freeSkins;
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
    mutable AABB m_sceneBounds;
    mutable bool m_boundsDirty = false;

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
