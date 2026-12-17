#pragma once
// SceneRenderer (Phase 1 lat 1): nap scene da cook -> GPU, cull frustum CPU, chon LOD, sort key, gop instance,
// ve 1 pass forward (opaque -> alpha test -> unlit -> blend/additive). Chua: RenderGraph, job, shadow, HLOD.
#include <te/core/core.h>
#include <te/resource/asset_format.h>
#include <te/resource/resource.h>
#include <te/rhi/rhi.h>

namespace te::renderer {

struct SceneRendererConfig {
    u32 framesInFlight = 3;
    u32 maxInstancesPerFrame = 16384;
    bool anisotropic = false;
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
};

class SceneRenderer {
public:
    SceneRenderer() = default;
    ~SceneRenderer();
    TE_NONCOPYABLE(SceneRenderer);

    TE_API bool init(rhi::Device* dev, resource::ResourceSystem* res, const SceneRendererConfig& cfg);
    TE_API void shutdown();

    // Nap scene + moi mesh/material/texture no tham chieu (dong bo). Thay scene cu.
    TE_API bool loadScene(resource::AssetId sceneId);
    TE_API void unloadScene();
    bool hasScene() const noexcept { return m_sceneLoaded; }
    const AABB& sceneBounds() const noexcept { return m_sceneBounds; }

    // Ghi lenh cho 1 frame: upload cho (ngoai pass) + render pass chinh. Goi giua beginFrame/endFrame; tu submit.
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

    u32 getOrLoadMesh(resource::AssetId id);
    u32 getOrLoadTexture(resource::AssetId id);
    u32 getOrLoadMaterial(resource::AssetId id);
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
    bool m_sceneLoaded = false;
    bool m_initialized = false;
};

} // namespace te::renderer
