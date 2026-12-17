#include <te/renderer/scene_renderer.h>

#include <te/resource/asset_views.h>
#include <te/resource/texture_decode.h>

#include "compiled/scene_frag.glsl.h"
#include "compiled/scene_frag.msl.h"
#include "compiled/scene_frag.spv.h"
#include "compiled/scene_vert.glsl.h"
#include "compiled/scene_vert.msl.h"
#include "compiled/scene_vert.spv.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <utility>

namespace te::renderer {

using namespace te::rhi;
using namespace te::resource;

namespace {

struct FrameUbo {
    float4x4 viewProj;
    float4 cameraPos;
    float4 lightDir;
    float4 skyColor;
    float4 groundColor;
    float4 params;
};
struct MaterialUbo {
    float4 baseColor;
    float4 params; // x cutoff, y unlit, z noTexture, w splat
    float4 tiling; // splat: so lan lap moi lop
};
struct InstanceData {
    float4 world[3];
    float4 normal[3];
};
static_assert(sizeof(InstanceData) == 96);

constexpr u8 kVS = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Vertex));
constexpr u8 kFS = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Fragment));

Span<const u8> pickShader(Backend b, Span<const u8> spv, Span<const u8> msl, Span<const u8> glsl) {
    return b == Backend::Metal ? msl : b == Backend::Gles3 ? glsl : spv;
}

struct Plane {
    float3 n;
    f32 d;
};

void extractFrustum(const float4x4& m, Plane out[6]) {
    const float4 r0 = m.row(0), r1 = m.row(1), r2 = m.row(2), r3 = m.row(3);
    const float4 p[6] = {r3 + r0, r3 - r0, r3 + r1, r3 - r1, r2, r3 - r2}; // reverse-Z: 0 <= z <= w
    for (u32 i = 0; i < 6; ++i) {
        const f32 len = length(float3(p[i].x, p[i].y, p[i].z));
        const f32 inv = len > 1e-12f ? 1.0f / len : 1.0f;
        out[i].n = float3(p[i].x, p[i].y, p[i].z) * inv;
        out[i].d = p[i].w * inv;
    }
}

bool aabbInFrustum(const Plane* planes, const AABB& b) {
    const float3 c = b.center(), e = b.extents();
    for (u32 i = 0; i < 6; ++i) {
        const Plane& pl = planes[i];
        const f32 r = e.x * abs(pl.n.x) + e.y * abs(pl.n.y) + e.z * abs(pl.n.z);
        if (dot(pl.n, c) + pl.d + r < 0.0f) {
            return false;
        }
    }
    return true;
}

u8 sortClassOf(MaterialTemplate t) {
    switch (t) {
    case MaterialTemplate::Opaque: return 0;
    case MaterialTemplate::AlphaTest: return 1;
    case MaterialTemplate::Unlit: return 2;
    default: return 3; // blend/additive
    }
}

} // namespace

SceneRenderer::~SceneRenderer() {
    if (m_initialized) {
        shutdown();
    }
}

bool SceneRenderer::init(Device* dev, ResourceSystem* res, const SceneRendererConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_dev = dev;
    m_res = res;
    m_cfg = cfg;
    const DeviceCaps& caps = dev->caps();

    ShaderDesc sd;
    sd.stage = ShaderStage::Vertex;
    sd.bytecode = pickShader(caps.backend, Span<const u8>(k_scene_vert_spv, k_scene_vert_spv_size),
                             Span<const u8>(k_scene_vert_msl, k_scene_vert_msl_size),
                             Span<const u8>(k_scene_vert_glsl, k_scene_vert_glsl_size));
    sd.debugName = "scene.vert";
    m_vs = dev->createShader(sd);
    sd.stage = ShaderStage::Fragment;
    sd.bytecode = pickShader(caps.backend, Span<const u8>(k_scene_frag_spv, k_scene_frag_spv_size),
                             Span<const u8>(k_scene_frag_msl, k_scene_frag_msl_size),
                             Span<const u8>(k_scene_frag_glsl, k_scene_frag_glsl_size));
    sd.debugName = "scene.frag";
    m_fs = dev->createShader(sd);
    if (!m_vs.isValid() || !m_fs.isValid()) {
        TE_LOG_ERROR("renderer", "Khong tao duoc shader scene");
        return false;
    }

    const BindGroupLayoutEntry frameEntries[] = {{0, BindingType::UniformBuffer, 1, static_cast<u8>(kVS | kFS)}};
    const BindGroupLayoutEntry materialEntries[] = {
        {0, BindingType::SampledTexture, 1, kFS}, {1, BindingType::Sampler, 1, kFS},
        {2, BindingType::UniformBuffer, 1, kFS},  {3, BindingType::SampledTexture, 1, kFS},
        {4, BindingType::SampledTexture, 1, kFS}, {5, BindingType::SampledTexture, 1, kFS},
        {6, BindingType::SampledTexture, 1, kFS}}; // 3..6: lop splat (terrain), white neu khong dung
    BindGroupLayoutDesc ld;
    ld.entries = Span<const BindGroupLayoutEntry>(frameEntries, 1);
    ld.debugName = "scene_set0_frame";
    m_frameLayout = dev->createBindGroupLayout(ld);
    ld.entries = Span<const BindGroupLayoutEntry>(materialEntries, 7);
    ld.debugName = "scene_set1_material";
    m_materialLayout = dev->createBindGroupLayout(ld);
    m_emptyLayout = dev->createBindGroupLayout(BindGroupLayoutDesc{});

    SamplerDesc smd;
    smd.minFilter = smd.magFilter = smd.mipFilter = Filter::Linear;
    smd.addressU = smd.addressV = AddressMode::Repeat;
    smd.maxAnisotropy = cfg.anisotropic ? 4.0f : 1.0f;
    m_sampler = dev->createSampler(smd);

    { // texture trang 1x1 cho material khong co texture
        TextureDesc td;
        td.width = td.height = 1;
        td.format = Format::RGBA8_UNORM;
        td.usage = TextureUsage::Sampled | TextureUsage::TransferDst;
        td.debugName = "white";
        m_whiteTexture = dev->createTexture(td);
        const u8 white[4] = {255, 255, 255, 255};
        BufferDesc bd;
        bd.size = 4;
        bd.usage = BufferUsage::TransferSrc;
        bd.memory = MemoryUsage::CpuToGpu;
        PendingUpload up;
        up.staging = dev->createBuffer(bd, Span<const u8>(white, 4));
        up.texture = m_whiteTexture;
        up.mipCount = 1;
        up.mipOffset[0] = 0;
        m_uploads.pushBack(up);
    }

    m_materialUboStride = alignUp(static_cast<u32>(sizeof(MaterialUbo)), caps.uniformBufferAlignment);
    m_slots.resize(cfg.framesInFlight);
    for (u32 i = 0; i < cfg.framesInFlight; ++i) {
        FrameSlot& s = m_slots[i];
        BufferDesc bd;
        bd.size = alignUp(static_cast<u64>(sizeof(FrameUbo)), static_cast<u64>(caps.uniformBufferAlignment));
        bd.usage = BufferUsage::Uniform;
        bd.memory = MemoryUsage::CpuToGpu;
        bd.debugName = "scene_frame_ubo";
        s.frameUbo = dev->createBuffer(bd);
        bd.size = static_cast<u64>(cfg.maxInstancesPerFrame) * sizeof(InstanceData);
        bd.usage = BufferUsage::Vertex;
        bd.debugName = "scene_instances";
        s.instanceBuffer = dev->createBuffer(bd);
        BindGroupEntry fe;
        fe.binding = 0;
        fe.buffer = s.frameUbo;
        fe.bufferRange = sizeof(FrameUbo);
        BindGroupDesc gd;
        gd.layout = m_frameLayout;
        gd.entries = Span<const BindGroupEntry>(&fe, 1);
        gd.debugName = "scene_frame";
        s.frameGroup = dev->createBindGroup(gd);
    }
    m_instanceScratch.resize(static_cast<usize>(cfg.maxInstancesPerFrame) * sizeof(InstanceData));
    m_initialized = true;
    return true;
}

void SceneRenderer::shutdown() {
    if (!m_initialized) {
        return;
    }
    m_dev->waitIdle();
    unloadScene();
    for (usize i = 0; i < m_uploads.size(); ++i) {
        m_dev->destroyBuffer(m_uploads[i].staging);
    }
    m_uploads.clear();
    for (usize i = 0; i < m_slots.size(); ++i) {
        m_dev->destroyBindGroup(m_slots[i].frameGroup);
        m_dev->destroyBuffer(m_slots[i].frameUbo);
        m_dev->destroyBuffer(m_slots[i].instanceBuffer);
    }
    m_slots.clear();
    m_dev->destroyTexture(m_whiteTexture);
    m_dev->destroySampler(m_sampler);
    m_dev->destroyBindGroupLayout(m_frameLayout);
    m_dev->destroyBindGroupLayout(m_materialLayout);
    m_dev->destroyBindGroupLayout(m_emptyLayout);
    m_dev->destroyShader(m_vs);
    m_dev->destroyShader(m_fs);
    m_initialized = false;
    m_dev = nullptr;
}

// ---------------------------------------------------------------------------
// Nap tai nguyen: tao GPU tu blob (main thread)
// ---------------------------------------------------------------------------
struct SceneRenderer::TextureDecode {
    std::atomic<u32> state{0}; // 0 dang giai nen, 1 xong, 2 loi
    AssetId id = kInvalidAssetId;
    Vector<u8> blob{systemAllocator(), MemTag::Renderer}; // blob texture goc (mip ASTC)
    Vector<u8> rgba{systemAllocator(), MemTag::Renderer}; // RGBA8 moi mip tai mipOffset[m] (16 B align)
    u32 mipOffset[kTextureMaxMips] = {};
    u32 total = 0;
    u32 bw = 0, bh = 0;
    bool srgb = false;

    static void job(void* data, u32 index) {
        TE_UNUSED(index);
        TextureDecode* d = static_cast<TextureDecode*>(data);
        const TextureView tv = TextureView::parse(d->blob.span());
        bool ok = tv.valid();
        for (u32 m = 0; ok && m < tv.header->mipCount; ++m) {
            const u32 w = tv.header->width >> m ? tv.header->width >> m : 1u;
            const u32 h = tv.header->height >> m ? tv.header->height >> m : 1u;
            const Span<const u8> mip = tv.mip(m);
            ok = resource::decodeAstcMip(d->bw, d->bh, d->srgb, mip.data(), mip.size(), w, h,
                                         d->rgba.data() + d->mipOffset[m]);
        }
        d->state.store(ok ? 1u : 2u, std::memory_order_release);
    }
};

u32 SceneRenderer::createTexture(AssetId id, const TextureView& tv, TextureDecode* decode) {
    const TextureHeader& h = *tv.header;
    Format fmt = static_cast<Format>(h.format);
    // Nguon upload: blob goc (mip lien tiep tu mipOffset[0]) hoac RGBA8 da giai nen phan mem.
    const u8* srcData = tv.blob.data() + h.mipOffset[0];
    u32 srcMipOffset[kTextureMaxMips];
    u32 srcBytes = h.mipOffset[h.mipCount - 1] + h.mipSize[h.mipCount - 1] - h.mipOffset[0];
    for (u32 m = 0; m < h.mipCount; ++m) {
        srcMipOffset[m] = h.mipOffset[m] - h.mipOffset[0];
    }
    if (decode) {
        if (m_stats.texturesDecoded == 0) {
            TE_LOG_INFO("renderer", "GPU khong ho tro ASTC -> giai nen phan mem sang RGBA8 (desktop dev; VRAM x%u)",
                        decode->bw * decode->bh * 4 / 16);
        }
        ++m_stats.texturesDecoded;
        fmt = decode->srgb ? Format::RGBA8_SRGB : Format::RGBA8_UNORM;
        srcData = decode->rgba.data();
        srcBytes = decode->total;
        for (u32 m = 0; m < h.mipCount; ++m) {
            srcMipOffset[m] = decode->mipOffset[m];
        }
    }
    TextureDesc td;
    td.width = h.width;
    td.height = h.height;
    td.mipLevels = h.mipCount;
    td.format = fmt;
    td.usage = TextureUsage::Sampled | TextureUsage::TransferDst;
    td.debugName = "scene_tex";
    GpuTexture gt;
    gt.tex = m_dev->createTexture(td);
    gt.width = h.width;
    gt.height = h.height;
    gt.mips = h.mipCount;
    if (!gt.tex.isValid()) {
        return ~0u;
    }
    // staging: copy toan bo vung mip (lien tiep) de giu offset tuong doi; ghi lenh copy o render() ke tiep
    BufferDesc bd;
    bd.size = srcBytes;
    bd.usage = BufferUsage::TransferSrc;
    bd.memory = MemoryUsage::CpuToGpu;
    bd.debugName = "scene_tex_staging";
    PendingUpload up;
    up.staging = m_dev->createBuffer(bd, Span<const u8>(srcData, srcBytes));
    up.texture = gt.tex;
    up.mipCount = h.mipCount;
    for (u32 m = 0; m < h.mipCount; ++m) {
        up.mipOffset[m] = srcMipOffset[m];
    }
    m_uploads.pushBack(up);
    m_textures.pushBack(gt);
    const u32 idx = static_cast<u32>(m_textures.size() - 1);
    m_textureIndex.insert(id, idx);
    m_stats.gpuTextureBytes += srcBytes;
    m_stats.textures = static_cast<u32>(m_textures.size());
    return idx;
}

u32 SceneRenderer::createMesh(AssetId id, const MeshView& mv) {
    const MeshHeader& h = *mv.header;
    GpuMesh gm;
    BufferDesc bd;
    bd.size = mv.vertexData().size();
    bd.usage = BufferUsage::Vertex | BufferUsage::TransferDst;
    bd.debugName = "scene_vb";
    gm.vb = m_dev->createBuffer(bd, mv.vertexData());
    bd.size = mv.indexData().size();
    bd.usage = BufferUsage::Index | BufferUsage::TransferDst;
    bd.debugName = "scene_ib";
    gm.ib = m_dev->createBuffer(bd, mv.indexData());
    gm.indexFormat = (h.header.flags & MeshFlag_Index32) ? IndexFormat::U32 : IndexFormat::U16;
    gm.vertexStride = h.vertexStride;
    gm.lodCount = h.lodCount;
    for (u32 l = 0; l < h.lodCount; ++l) {
        gm.lods[l] = h.lods[l];
    }
    gm.posOffset = h.posOffset;
    gm.posScale = h.posScale;
    gm.boundsRadius = length(h.bounds.extents());
    m_meshes.pushBack(gm);
    const u32 idx = static_cast<u32>(m_meshes.size() - 1);
    m_meshIndex.insert(id, idx);
    m_stats.gpuVertexBytes += mv.vertexData().size();
    m_stats.gpuIndexBytes += mv.indexData().size();
    m_stats.meshes = static_cast<u32>(m_meshes.size());
    return idx;
}

u32 SceneRenderer::textureOrWhite(AssetId id) const noexcept {
    if (id == kInvalidAssetId) {
        return ~0u;
    }
    const u32* i = m_textureIndex.find(id);
    return i ? *i : ~0u;
}

bool SceneRenderer::textureResolved(AssetId id) const noexcept {
    if (id == kInvalidAssetId || m_textureIndex.contains(id)) {
        return true;
    }
    const u8* st = m_requested.find(id);
    return st && *st == 2;
}

u32 SceneRenderer::createMaterial(AssetId id, const MaterialHeader& mh) {
    GpuMaterial gm;
    gm.tmpl = static_cast<MaterialTemplate>(mh.templateId);
    gm.doubleSided = (mh.header.flags & MaterialFlag_DoubleSided) != 0;
    gm.depthWrite = (mh.header.flags & MaterialFlag_NoDepthWrite) == 0;
    gm.sortClass = sortClassOf(gm.tmpl);
    const u32 texIdx = textureOrWhite(mh.baseColorTexture);
    const bool splat = (mh.header.flags & MaterialFlag_Splat) != 0 && texIdx != ~0u;
    u32 layerIdx[kMaterialMaxLayers] = {~0u, ~0u, ~0u, ~0u};
    if (splat) {
        for (u32 k = 0; k < kMaterialMaxLayers; ++k) {
            layerIdx[k] = textureOrWhite(mh.layerTextures[k]);
        }
    }
    const bool alphaTest = gm.tmpl == MaterialTemplate::AlphaTest || (mh.header.flags & MaterialFlag_AlphaTest) != 0;
    MaterialUbo ubo;
    ubo.baseColor = mh.baseColor;
    ubo.params = float4(alphaTest ? (mh.alphaCutoff > 0.0f ? mh.alphaCutoff : 0.5f) : 0.0f,
                        gm.tmpl == MaterialTemplate::Unlit || gm.tmpl == MaterialTemplate::Additive ? 1.0f : 0.0f,
                        texIdx == ~0u ? 1.0f : 0.0f, splat ? 1.0f : 0.0f);
    ubo.tiling = mh.layerTiling;
    BufferDesc bd;
    bd.size = m_materialUboStride;
    bd.usage = BufferUsage::Uniform | BufferUsage::TransferDst;
    bd.debugName = "scene_material_ubo";
    gm.ubo = m_dev->createBuffer(bd, Span<const u8>(reinterpret_cast<const u8*>(&ubo), sizeof(ubo)));
    BindGroupEntry e[7];
    e[0].binding = 0;
    e[0].texture = texIdx == ~0u ? m_whiteTexture : m_textures[texIdx].tex;
    e[1].binding = 1;
    e[1].sampler = m_sampler;
    e[2].binding = 2;
    e[2].buffer = gm.ubo;
    e[2].bufferRange = sizeof(MaterialUbo);
    for (u32 k = 0; k < kMaterialMaxLayers; ++k) {
        e[3 + k].binding = 3 + k;
        e[3 + k].texture = layerIdx[k] == ~0u ? m_whiteTexture : m_textures[layerIdx[k]].tex;
    }
    BindGroupDesc gd;
    gd.layout = m_materialLayout;
    gd.entries = Span<const BindGroupEntry>(e, 7);
    gd.debugName = mh.name;
    gm.group = m_dev->createBindGroup(gd);
    m_materials.pushBack(gm);
    const u32 idx = static_cast<u32>(m_materials.size() - 1);
    m_materialIndex.insert(id, idx);
    m_stats.materials = static_cast<u32>(m_materials.size());
    return idx;
}

// ---------------------------------------------------------------------------
// Nap scene async
// ---------------------------------------------------------------------------
bool SceneRenderer::parseScene(AssetId sceneId) {
    Vector<u8> blob(systemAllocator(), MemTag::Renderer);
    if (!m_res->loadBlob(sceneId, blob, AssetType::Scene)) {
        return false;
    }
    const SceneView sv = SceneView::parse(blob.span());
    if (!sv.valid()) {
        TE_LOG_ERROR("renderer", "scene %016llx hong", static_cast<unsigned long long>(sceneId));
        return false;
    }
    const Span<const SceneNode> nodes = sv.nodes();
    m_nodeWorld.resize(nodes.size());
    for (usize i = 0; i < nodes.size(); ++i) {
        const SceneNode& n = nodes[i];
        m_nodeWorld[i] = (n.parent == kSceneNoParent || n.parent >= i) ? n.local : m_nodeWorld[n.parent] * n.local;
    }
    const Span<const SceneRenderable> rends = sv.renderables();
    m_pendingRenderables.reserve(rends.size());
    m_renderables.reserve(rends.size());
    for (usize i = 0; i < rends.size(); ++i) {
        const SceneRenderable& r = rends[i];
        if (r.node >= nodes.size()) {
            ++m_missingRenderables;
            continue;
        }
        PendingRenderable p;
        p.node = r.node;
        p.flags = r.flags;
        p.mesh = r.mesh;
        p.material = r.material;
        p.bounds = r.worldBounds;
        m_pendingRenderables.pushBack(p);
        enqueueLoad(r.mesh, AssetType::Mesh);
    }
    // material sau mesh: mesh len truoc de renderable hien som (material thieu texture van cho)
    for (usize i = 0; i < m_pendingRenderables.size(); ++i) {
        enqueueLoad(m_pendingRenderables[i].material, AssetType::Material);
    }
    m_sceneBounds = sv.header->bounds;
    if (!m_sceneBounds.isValid()) {
        m_sceneBounds = AABB(float3(-1, -1, -1), float3(1, 1, 1));
    }
    return true;
}

void SceneRenderer::enqueueLoad(AssetId id, AssetType type) {
    if (m_requested.contains(id)) {
        return;
    }
    m_requested.insert(id, u8{1});
    ++m_stats.loadTotal;
    m_loadQueue.pushBack(QueuedLoad{id, type});
}

void SceneRenderer::onLoadFailed(AssetId id, AssetType type) {
    if (u8* st = m_requested.find(id)) {
        *st = 2;
    }
    ++m_stats.loadFailed;
    if (type == AssetType::Material) {
        // material thieu/hong -> material mac dinh (van ve duoc); dem "done" khi tao
        TE_LOG_WARN("renderer", "material %016llx thieu -> mac dinh", static_cast<unsigned long long>(id));
        PendingMaterial pm;
        pm.id = id;
        pm.header.header.type = static_cast<u16>(AssetType::Material);
        m_pendingMaterials.pushBack(pm);
        return;
    }
    ++m_stats.loadDone;
}

void SceneRenderer::pumpRequests() {
    usize taken = 0;
    while (taken < m_loadQueue.size() && m_loads.size() < m_cfg.maxLoadsInFlight) {
        const QueuedLoad& q = m_loadQueue[taken];
        LoadHandle h;
        const LoadRequestResult r = m_res->requestLoad(q.id, h, q.type);
        if (r == LoadRequestResult::Busy) {
            break;
        }
        if (r == LoadRequestResult::Ok) {
            m_loads.pushBack(PendingLoad{h, q.id, q.type});
        } else {
            onLoadFailed(q.id, q.type);
        }
        ++taken;
    }
    if (taken) {
        for (usize i = taken; i < m_loadQueue.size(); ++i) {
            m_loadQueue[i - taken] = m_loadQueue[i];
        }
        m_loadQueue.resize(m_loadQueue.size() - taken);
    }
}

void SceneRenderer::pollLoads() {
    for (usize i = 0; i < m_loads.size();) {
        const PendingLoad& pl = m_loads[i];
        const LoadState st = m_res->loadState(pl.handle);
        if (st == LoadState::Loading) {
            ++i;
            continue;
        }
        ReadyAsset a;
        a.id = pl.id;
        a.type = pl.type;
        a.blob = Vector<u8>(systemAllocator(), MemTag::Renderer);
        const bool ok = m_res->takeBlob(pl.handle, a.blob);
        m_loads.eraseSwap(i);
        if (ok) {
            onBlobLoaded(std::move(a));
        } else {
            onLoadFailed(a.id, a.type);
        }
    }
    // giai nen ASTC xong -> hang cho tao GPU
    for (usize i = 0; i < m_decodes.size();) {
        TextureDecode* d = m_decodes[i];
        const u32 st = d->state.load(std::memory_order_acquire);
        if (st == 0) {
            ++i;
            continue;
        }
        m_decodes.eraseSwap(i);
        if (st == 1) {
            ReadyAsset a;
            a.id = d->id;
            a.type = AssetType::Texture;
            a.blob = Vector<u8>(systemAllocator(), MemTag::Renderer);
            a.decode = d;
            m_ready.pushBack(std::move(a));
        } else {
            const AssetId id = d->id;
            TE_LOG_WARN("renderer", "texture %016llx: giai nen ASTC loi", static_cast<unsigned long long>(id));
            systemAllocator().destroy(d, MemTag::Renderer);
            onLoadFailed(id, AssetType::Texture);
        }
    }
}

void SceneRenderer::onBlobLoaded(ReadyAsset&& a) {
    switch (a.type) {
    case AssetType::Material: {
        const MaterialView v = MaterialView::parse(a.blob.span());
        if (!v.valid()) {
            onLoadFailed(a.id, AssetType::Material);
            return;
        }
        PendingMaterial pm;
        pm.id = a.id;
        pm.header = *v.header;
        if (pm.header.baseColorTexture != kInvalidAssetId) {
            enqueueLoad(pm.header.baseColorTexture, AssetType::Texture);
            if (pm.header.header.flags & MaterialFlag_Splat) {
                for (u32 k = 0; k < kMaterialMaxLayers; ++k) {
                    if (pm.header.layerTextures[k] != kInvalidAssetId) {
                        enqueueLoad(pm.header.layerTextures[k], AssetType::Texture);
                    }
                }
            }
        }
        m_pendingMaterials.pushBack(pm);
        return;
    }
    case AssetType::Texture: {
        const TextureView tv = TextureView::parse(a.blob.span());
        if (!tv.valid()) {
            TE_LOG_WARN("renderer", "texture %016llx hong", static_cast<unsigned long long>(a.id));
            onLoadFailed(a.id, AssetType::Texture);
            return;
        }
        const Format fmt = static_cast<Format>(tv.header->format);
        if (isCompressedFormat(fmt) && !deviceSupportsFormat(m_dev->caps(), fmt)) {
            const bool astc = fmt >= Format::ASTC_4x4_UNORM && fmt <= Format::ASTC_8x8_SRGB;
            if (!astc || !resource::hasAstcDecoder()) {
                TE_LOG_WARN("renderer", "texture %016llx format %u: GPU khong ho tro, khong co decoder -> bo",
                            static_cast<unsigned long long>(a.id), static_cast<unsigned>(fmt));
                onLoadFailed(a.id, AssetType::Texture);
                return;
            }
            TextureDecode* d = systemAllocator().create<TextureDecode>(MemTag::Renderer);
            d->id = a.id;
            u32 blockBytes;
            formatBlockInfo(fmt, d->bw, d->bh, blockBytes);
            d->srgb = isSrgbFormat(fmt);
            const TextureHeader& h = *tv.header;
            u32 total = 0;
            for (u32 m = 0; m < h.mipCount; ++m) {
                const u32 w = h.width >> m ? h.width >> m : 1u, hh = h.height >> m ? h.height >> m : 1u;
                d->mipOffset[m] = total;
                total = alignUp(total + w * hh * 4u, 16u);
            }
            d->total = total;
            d->rgba.resize(total);
            d->blob = std::move(a.blob);
            m_decodes.pushBack(d);
            if (JobSystem* jobs = m_res->jobs()) {
                jobs->run(&TextureDecode::job, d, &m_decodeCounter);
            } else {
                TextureDecode::job(d, 0);
            }
            return;
        }
        m_ready.pushBack(std::move(a));
        return;
    }
    case AssetType::Mesh: m_ready.pushBack(std::move(a)); return;
    default: onLoadFailed(a.id, a.type); return;
    }
}

void SceneRenderer::createReadyAssets(bool unlimited) {
    const u64 budget = (unlimited || m_cfg.uploadBudgetBytesPerFrame == 0) ? ~0ull : m_cfg.uploadBudgetBytesPerFrame;
    u64 used = 0;
    usize done = 0;
    while (done < m_ready.size()) {
        ReadyAsset& a = m_ready[done];
        u64 cost = 0;
        if (a.type == AssetType::Mesh) {
            cost = a.blob.size();
        } else if (a.decode) {
            cost = a.decode->total;
        } else {
            const TextureView tv = TextureView::parse(a.blob.span());
            cost = tv.valid() ? tv.header->dataSize : a.blob.size();
        }
        if (used > 0 && used + cost > budget) {
            break; // het ngan sach frame nay (luon tao it nhat 1 muc)
        }
        used += cost;
        if (a.type == AssetType::Mesh) {
            const MeshView mv = MeshView::parse(a.blob.span());
            if (!mv.valid()) {
                TE_LOG_WARN("renderer", "mesh %016llx hong", static_cast<unsigned long long>(a.id));
                onLoadFailed(a.id, AssetType::Mesh);
            } else {
                createMesh(a.id, mv);
                ++m_stats.loadDone;
            }
        } else {
            const TextureView tv = TextureView::parse(a.decode ? a.decode->blob.span() : a.blob.span());
            if (!tv.valid() || createTexture(a.id, tv, a.decode) == ~0u) {
                onLoadFailed(a.id, AssetType::Texture);
            } else {
                ++m_stats.loadDone;
            }
            if (a.decode) {
                systemAllocator().destroy(a.decode, MemTag::Renderer);
                a.decode = nullptr;
            }
        }
        ++done;
    }
    if (done) {
        for (usize i = done; i < m_ready.size(); ++i) {
            m_ready[i - done] = std::move(m_ready[i]);
        }
        m_ready.resize(m_ready.size() - done);
        ++m_stats.loadFrames;
    }
    m_stats.loadBytesLastUpdate = used;
}

void SceneRenderer::resolveMaterials() {
    for (usize i = 0; i < m_pendingMaterials.size();) {
        const PendingMaterial& pm = m_pendingMaterials[i];
        const MaterialHeader& mh = pm.header;
        bool ready = textureResolved(mh.baseColorTexture);
        if (ready && (mh.header.flags & MaterialFlag_Splat) && mh.baseColorTexture != kInvalidAssetId) {
            for (u32 k = 0; ready && k < kMaterialMaxLayers; ++k) {
                ready = textureResolved(mh.layerTextures[k]);
            }
        }
        if (!ready) {
            ++i;
            continue;
        }
        createMaterial(pm.id, mh);
        ++m_stats.loadDone;
        m_pendingMaterials.eraseSwap(i);
    }
}

void SceneRenderer::activateRenderables() {
    for (usize i = 0; i < m_pendingRenderables.size();) {
        const PendingRenderable& p = m_pendingRenderables[i];
        const u32* mesh = m_meshIndex.find(p.mesh);
        if (!mesh) {
            const u8* st = m_requested.find(p.mesh);
            if (st && *st == 2) { // mesh hong/thieu -> bo renderable
                ++m_missingRenderables;
                m_pendingRenderables.eraseSwap(i);
                continue;
            }
            ++i;
            continue;
        }
        const u32* mat = m_materialIndex.find(p.material);
        if (!mat) {
            ++i;
            continue;
        }
        const GpuMesh& gm = m_meshes[*mesh];
        Renderable out;
        out.mesh = *mesh;
        out.material = *mat;
        // world * dequant: dequant = translate(posOffset) * scale(posScale)
        const float3x4 dequant{{gm.posScale.x, 0, 0, gm.posOffset.x},
                               {0, gm.posScale.y, 0, gm.posOffset.y},
                               {0, 0, gm.posScale.z, gm.posOffset.z}};
        out.world = m_nodeWorld[p.node] * dequant;
        out.normal = normalMatrix(m_nodeWorld[p.node]);
        out.bounds = p.bounds;
        out.sky = (p.flags & SceneRenderableFlag_Sky) != 0;
        m_renderables.pushBack(out);
        m_pendingRenderables.eraseSwap(i);
    }
    m_stats.renderables = static_cast<u32>(m_renderables.size());
}

void SceneRenderer::finishLoadIfDone() {
    if (m_sceneLoaded || !m_loadQueue.empty() || !m_loads.empty() || !m_decodes.empty() || !m_ready.empty() ||
        !m_pendingMaterials.empty() || !m_pendingRenderables.empty()) {
        return;
    }
    m_sceneLoaded = true;
    m_stats.loadMs = m_loadSw.elapsedMs();
    m_nodeWorld = Vector<float3x4>(systemAllocator(), MemTag::Renderer);
    m_requested.clear();
    TE_LOG_INFO("renderer",
                "scene san sang: %u renderable (%u thieu mesh), %u mesh, %u material, %u texture (%u that bai), vb %.1f "
                "MB ib %.1f MB tex %.1f MB, %.0f ms, %u frame tao GPU",
                m_stats.renderables, m_missingRenderables, m_stats.meshes, m_stats.materials, m_stats.textures,
                m_stats.loadFailed, static_cast<double>(m_stats.gpuVertexBytes) / 1e6,
                static_cast<double>(m_stats.gpuIndexBytes) / 1e6, static_cast<double>(m_stats.gpuTextureBytes) / 1e6,
                m_stats.loadMs, m_stats.loadFrames);
}

void SceneRenderer::cancelLoads() {
    for (usize i = 0; i < m_loads.size(); ++i) {
        m_res->releaseLoad(m_loads[i].handle);
    }
    m_loads.clear();
    if (JobSystem* jobs = m_res->jobs()) {
        jobs->wait(m_decodeCounter);
    }
    for (usize i = 0; i < m_decodes.size(); ++i) {
        systemAllocator().destroy(m_decodes[i], MemTag::Renderer);
    }
    m_decodes.clear();
    for (usize i = 0; i < m_ready.size(); ++i) {
        if (m_ready[i].decode) {
            systemAllocator().destroy(m_ready[i].decode, MemTag::Renderer);
        }
    }
    m_ready.clear();
    m_loadQueue.clear();
    m_pendingMaterials.clear();
    m_pendingRenderables.clear();
    m_nodeWorld.clear();
    m_requested.clear();
    m_missingRenderables = 0;
}

bool SceneRenderer::requestScene(AssetId sceneId) {
    TE_ASSERT(m_initialized);
    unloadScene();
    m_loadSw.reset();
    if (!parseScene(sceneId)) {
        cancelLoads();
        return false;
    }
    m_sceneRequested = true;
    TE_LOG_INFO("renderer", "scene %016llx: %u node, %u renderable, yeu cau %u asset (async, ngan sach %u KB/frame)",
                static_cast<unsigned long long>(sceneId), static_cast<u32>(m_nodeWorld.size()),
                static_cast<u32>(m_pendingRenderables.size()), m_stats.loadTotal, m_cfg.uploadBudgetBytesPerFrame >> 10);
    return true;
}

void SceneRenderer::update() {
    if (!m_sceneRequested || m_sceneLoaded) {
        return;
    }
    pollLoads();
    pumpRequests();
    createReadyAssets(false);
    resolveMaterials();
    activateRenderables();
    finishLoadIfDone();
}

void SceneRenderer::waitScene() {
    JobSystem* jobs = m_res->jobs();
    while (m_sceneRequested && !m_sceneLoaded) {
        pumpRequests();
        m_res->waitLoads();
        if (jobs) {
            jobs->wait(m_decodeCounter);
        }
        pollLoads();
        createReadyAssets(true);
        resolveMaterials();
        activateRenderables();
        finishLoadIfDone();
    }
}

bool SceneRenderer::loadScene(AssetId sceneId) {
    if (!requestScene(sceneId)) {
        return false;
    }
    waitScene();
    return true;
}

PipelineHandle SceneRenderer::getPipeline(const GpuMaterial& mat, u32 vertexStride, bool sky) {
    PipelineKey key;
    const bool depthWrite = mat.depthWrite && !sky;
    const bool doubleSided = mat.doubleSided || sky;
    key.value = static_cast<u32>(mat.tmpl) | (doubleSided ? 1u << 8 : 0u) | (depthWrite ? 1u << 9 : 0u) |
                (sky ? 1u << 10 : 0u) | (vertexStride << 16);
    for (usize i = 0; i < m_pipelineKeys.size(); ++i) {
        if (m_pipelineKeys[i] == key) {
            return m_pipelines[i];
        }
    }
    const DeviceCaps& caps = m_dev->caps();
    const VertexBinding bindings[] = {{vertexStride, false}, {static_cast<u32>(sizeof(InstanceData)), true}};
    const VertexAttribute attrs[] = {
        {0, 0, Format::RGBA16_SNORM, 0},      {1, 0, Format::RG16_SNORM, 8},        {2, 0, Format::RG16_FLOAT_VERTEX, 12},
        {3, 1, Format::RGBA32_FLOAT, 0},      {4, 1, Format::RGBA32_FLOAT, 16},     {5, 1, Format::RGBA32_FLOAT, 32},
        {6, 1, Format::RGBA32_FLOAT, 48},     {7, 1, Format::RGBA32_FLOAT, 64},     {8, 1, Format::RGBA32_FLOAT, 80},
    };
    const BindGroupLayoutHandle layouts[] = {m_frameLayout, m_materialLayout};
    ColorTargetState ct;
    ct.format = caps.swapchainFormat;
    switch (mat.tmpl) {
    case MaterialTemplate::AlphaBlend:
        ct.blendEnable = true;
        ct.srcColor = BlendFactor::SrcAlpha;
        ct.dstColor = BlendFactor::OneMinusSrcAlpha;
        ct.srcAlpha = BlendFactor::One;
        ct.dstAlpha = BlendFactor::OneMinusSrcAlpha;
        break;
    case MaterialTemplate::Additive:
        ct.blendEnable = true;
        ct.srcColor = BlendFactor::SrcAlpha;
        ct.dstColor = BlendFactor::One;
        ct.srcAlpha = BlendFactor::Zero;
        ct.dstAlpha = BlendFactor::One;
        break;
    default: break;
    }
    RenderPipelineDesc pd;
    pd.vertex = m_vs;
    pd.fragment = m_fs;
    pd.vertexBindings = Span<const VertexBinding>(bindings, 2);
    pd.vertexAttributes = Span<const VertexAttribute>(attrs, 9);
    pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(layouts, 2);
    pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
    pd.depthStencil.format = Format::D32_FLOAT;
    pd.depthStencil.depthTest = true;
    pd.depthStencil.depthWrite = depthWrite;
    pd.depthStencil.depthCompare = CompareOp::GreaterEqual;
    pd.cullMode = doubleSided ? CullMode::None : CullMode::Back;
    pd.frontFace = FrontFace::CCW;
    pd.debugName = materialTemplateName(mat.tmpl);
    const PipelineHandle pso = m_dev->createRenderPipeline(pd);
    if (!pso.isValid()) {
        TE_LOG_ERROR("renderer", "Khong tao duoc pipeline %s", pd.debugName);
    }
    m_pipelines.pushBack(pso);
    m_pipelineKeys.pushBack(key);
    m_stats.pipelines = static_cast<u32>(m_pipelines.size());
    return pso;
}

void SceneRenderer::destroyGpuResources() {
    for (usize i = 0; i < m_uploads.size(); ++i) {
        m_dev->destroyBuffer(m_uploads[i].staging);
    }
    m_uploads.clear();
    for (usize i = 0; i < m_materials.size(); ++i) {
        m_dev->destroyBindGroup(m_materials[i].group);
        m_dev->destroyBuffer(m_materials[i].ubo);
    }
    for (usize i = 0; i < m_meshes.size(); ++i) {
        m_dev->destroyBuffer(m_meshes[i].vb);
        m_dev->destroyBuffer(m_meshes[i].ib);
    }
    for (usize i = 0; i < m_textures.size(); ++i) {
        m_dev->destroyTexture(m_textures[i].tex);
    }
    for (usize i = 0; i < m_pipelines.size(); ++i) {
        m_dev->destroyPipeline(m_pipelines[i]);
    }
    m_materials.clear();
    m_meshes.clear();
    m_textures.clear();
    m_pipelines.clear();
    m_pipelineKeys.clear();
    m_materialIndex.clear();
    m_meshIndex.clear();
    m_textureIndex.clear();
}

void SceneRenderer::unloadScene() {
    if (!m_sceneRequested && m_renderables.empty()) {
        return;
    }
    cancelLoads();
    m_dev->waitIdle();
    destroyGpuResources();
    m_renderables.clear();
    m_items.clear();
    m_sceneBounds = AABB();
    m_sceneRequested = false;
    m_sceneLoaded = false;
    m_stats = SceneRenderStats{};
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------
void SceneRenderer::cullAndSort(const SceneCamera& cam, const float4x4& viewProj) {
    Plane planes[6];
    extractFrustum(viewProj, planes);
    m_items.clear();
    for (u32 l = 0; l < kMeshMaxLods; ++l) {
        m_stats.lodHistogram[l] = 0;
    }
    const f32 tanHalf = cam.tanHalfFovY > 1e-4f ? cam.tanHalfFovY : 0.5f;
    for (usize i = 0; i < m_renderables.size(); ++i) {
        const Renderable& r = m_renderables[i];
        const GpuMesh& gm = m_meshes[r.mesh];
        const GpuMaterial& mat = m_materials[r.material];
        if (r.sky) {
            // Bau troi: luon thay (bao quanh camera), lop 2 sau opaque/alpha test, dome truoc sao/billboard.
            const u64 order = mat.tmpl == MaterialTemplate::Unlit || mat.tmpl == MaterialTemplate::Opaque ? 0u
                              : mat.tmpl == MaterialTemplate::AlphaTest                                   ? 1u
                              : mat.tmpl == MaterialTemplate::AlphaBlend                                  ? 2u
                                                                                                          : 3u;
            const u64 key = (2ull << 62) | (order << 58) | (static_cast<u64>(r.material & 0xFFFFu) << 40) |
                            (static_cast<u64>(r.mesh & 0xFFFFu) << 24);
            m_items.pushBack(DrawItem{key, static_cast<u32>(i), 0});
            ++m_stats.lodHistogram[0];
            continue;
        }
        if (!aabbInFrustum(planes, r.bounds)) {
            continue;
        }
        const f32 dist = length(r.bounds.center() - cam.position);
        u32 lod = 0;
        if (gm.lodCount > 1) {
            const f32 radius = length(r.bounds.extents());
            const f32 screen = dist > 1e-3f ? radius / (dist * tanHalf) : 10.0f;
            while (lod + 1 < gm.lodCount && screen < gm.lods[lod].screenSize) {
                ++lod;
            }
        }
        ++m_stats.lodHistogram[lod];
        u64 key = static_cast<u64>(mat.sortClass) << 62;
        if (mat.sortClass == 3) {
            // blend: xa -> gan
            const u32 q = static_cast<u32>(min(dist * 16.0f, 16777215.0f));
            key |= static_cast<u64>(0xFFFFFFu - q) << 38;
            key |= (static_cast<u64>(r.material & 0xFFFFu) << 22) | (static_cast<u64>(r.mesh & 0xFFFFu) << 6) |
                   (static_cast<u64>(lod) << 4);
        } else {
            key |= (static_cast<u64>(r.material & 0xFFFFu) << 40) | (static_cast<u64>(r.mesh & 0xFFFFu) << 24) |
                   (static_cast<u64>(lod) << 22);
        }
        m_items.pushBack(DrawItem{key, static_cast<u32>(i), lod});
    }
    std::sort(m_items.data(), m_items.data() + m_items.size(),
              [](const DrawItem& a, const DrawItem& b) { return a.key < b.key; });
    m_stats.visible = static_cast<u32>(m_items.size());
}

void SceneRenderer::render(const SceneRenderTarget& rt, const SceneCamera& cam, const SceneLighting& light,
                           f32 timeSec) {
    TE_ASSERT(m_initialized);
    update(); // bom loader async: tao GPU theo ngan sach, renderable moi hien tu frame nay
    Device* dev = m_dev;
    FrameSlot& slot = m_slots[m_slot];
    const float4x4 viewProj = rt.preRotation * cam.proj * cam.view;

    Stopwatch sw;
    cullAndSort(cam, cam.proj * cam.view); // cull theo frustum chua xoay (xoay chi doi huong man hinh)
    m_stats.cullMs = sw.elapsedMs();
    sw.reset();

    // frame UBO
    {
        FrameUbo fu;
        fu.viewProj = viewProj;
        fu.cameraPos = float4(cam.position, 0.0f);
        fu.lightDir = float4(normalize(light.lightDir), light.lightIntensity);
        fu.skyColor = float4(light.skyColor, light.ambientScale);
        fu.groundColor = float4(light.groundColor, 0.0f);
        fu.params = float4(timeSec, 0, 0, 0);
        void* p = dev->mapBuffer(slot.frameUbo);
        std::memcpy(p, &fu, sizeof(fu));
        dev->unmapBuffer(slot.frameUbo);
    }

    // instance data theo thu tu da sort; gop draw
    struct Batch {
        u32 firstInstance, instanceCount, mesh, material, lod;
        bool sky;
    };
    Vector<Batch> batches(systemAllocator(), MemTag::Renderer);
    batches.reserve(m_items.size());
    u32 instanceCount = 0;
    const u32 maxInst = m_cfg.maxInstancesPerFrame;
    auto* inst = reinterpret_cast<InstanceData*>(m_instanceScratch.data());
    for (usize i = 0; i < m_items.size() && instanceCount < maxInst; ++i) {
        const DrawItem& it = m_items[i];
        const Renderable& r = m_renderables[it.renderable];
        if (!batches.empty()) {
            Batch& b = batches[batches.size() - 1];
            if (b.mesh == r.mesh && b.material == r.material && b.lod == it.lod && b.sky == r.sky) {
                ++b.instanceCount;
            } else {
                batches.pushBack(Batch{instanceCount, 1, r.mesh, r.material, it.lod, r.sky});
            }
        } else {
            batches.pushBack(Batch{instanceCount, 1, r.mesh, r.material, it.lod, r.sky});
        }
        InstanceData& d = inst[instanceCount++];
        d.world[0] = r.world.r[0];
        d.world[1] = r.world.r[1];
        d.world[2] = r.world.r[2];
        d.normal[0] = r.normal.r[0];
        d.normal[1] = r.normal.r[1];
        d.normal[2] = r.normal.r[2];
        if (r.sky) { // di theo camera (skybox Unity la camera-relative); shader ep depth = xa vo cuc
            d.world[0].w += cam.position.x;
            d.world[1].w += cam.position.y;
            d.world[2].w += cam.position.z;
            d.normal[0].w = 1.0f;
        } else {
            d.normal[0].w = 0.0f;
        }
    }
    if (instanceCount) {
        void* p = dev->mapBuffer(slot.instanceBuffer);
        std::memcpy(p, m_instanceScratch.data(), static_cast<usize>(instanceCount) * sizeof(InstanceData));
        dev->unmapBuffer(slot.instanceBuffer);
    }

    CommandList* cmd = dev->beginCommandList();
    if (!m_uploads.empty()) {
        cmd->pushDebugGroup("scene_upload");
        for (usize i = 0; i < m_uploads.size(); ++i) {
            const PendingUpload& up = m_uploads[i];
            for (u32 m = 0; m < up.mipCount; ++m) {
                cmd->copyBufferToTexture(up.staging, up.mipOffset[m], up.texture, m, 0);
            }
            dev->destroyBuffer(up.staging); // backend xoa tre theo fence
        }
        m_uploads.clear();
        cmd->popDebugGroup();
    }

    ColorAttachment ca;
    ca.texture = rt.color;
    ca.load = LoadOp::Clear;
    ca.store = StoreOp::Store;
    for (u32 i = 0; i < 4; ++i) {
        ca.clear.color[i] = light.clearColor[i];
    }
    RenderPassDesc rp;
    rp.colors = Span<const ColorAttachment>(&ca, 1);
    rp.depth.texture = rt.depth;
    rp.depth.load = LoadOp::Clear;
    rp.depth.store = StoreOp::DontCare;
    rp.depth.clear.depth = 0.0f;
    rp.width = rt.width;
    rp.height = rt.height;
    rp.debugName = "scene_main";
    cmd->pushDebugGroup("scene");
    cmd->beginRenderPass(rp);
    PipelineHandle curPso;
    u32 curMat = ~0u, curMesh = ~0u;
    u32 draws = 0, skyDraws = 0;
    u64 tris = 0;
    for (usize i = 0; i < batches.size(); ++i) {
        const Batch& b = batches[i];
        const GpuMesh& gm = m_meshes[b.mesh];
        const GpuMaterial& mat = m_materials[b.material];
        const PipelineHandle pso = getPipeline(mat, gm.vertexStride, b.sky);
        if (!pso.isValid()) {
            continue;
        }
        if (!(pso == curPso)) {
            cmd->setPipeline(pso);
            curPso = pso;
            cmd->setBindGroup(0, slot.frameGroup); // sau setPipeline (Vulkan can pipeline layout)
            curMat = ~0u;
        }
        if (b.material != curMat) {
            cmd->setBindGroup(1, mat.group);
            curMat = b.material;
        }
        if (b.mesh != curMesh) {
            cmd->setVertexBuffer(0, gm.vb);
            cmd->setIndexBuffer(gm.ib, gm.indexFormat);
            curMesh = b.mesh;
        }
        cmd->setVertexBuffer(1, slot.instanceBuffer, static_cast<u64>(b.firstInstance) * sizeof(InstanceData));
        const MeshLod& lod = gm.lods[b.lod];
        cmd->drawIndexed(lod.indexCount, b.instanceCount, lod.indexOffset, 0, 0);
        ++draws;
        skyDraws += b.sky ? 1u : 0u;
        tris += static_cast<u64>(lod.indexCount / 3) * b.instanceCount;
    }
    cmd->endRenderPass();
    cmd->popDebugGroup();
    CommandList* lists[] = {cmd};
    dev->submit(Span<CommandList* const>(lists, 1));
    m_stats.drawCalls = draws;
    m_stats.skyDraws = skyDraws;
    m_stats.instances = instanceCount;
    m_stats.triangles = tris;
    m_stats.recordMs = sw.elapsedMs();
    m_slot = (m_slot + 1) % static_cast<u32>(m_slots.size());
}

} // namespace te::renderer
