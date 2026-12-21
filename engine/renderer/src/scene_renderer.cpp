#include <te/renderer/scene_renderer.h>

#include <te/core/cvar.h>
#include <te/resource/asset_views.h>
#include <te/resource/texture_decode.h>

#include "compiled/scene_frag.glsl.h"
#include "compiled/scene_frag.msl.h"
#include "compiled/scene_frag.spv.h"
#include "compiled/scene_opaque_frag.glsl.h"
#include "compiled/scene_opaque_frag.msl.h"
#include "compiled/scene_opaque_frag.spv.h"
#include "compiled/scene_skinned_vert.glsl.h"
#include "compiled/scene_skinned_vert.msl.h"
#include "compiled/scene_skinned_vert.spv.h"
#include "compiled/scene_vert.glsl.h"
#include "compiled/scene_vert.msl.h"
#include "compiled/scene_vert.spv.h"
#include "compiled/shadow_frag.glsl.h"
#include "compiled/shadow_frag.msl.h"
#include "compiled/shadow_frag.spv.h"
#include "compiled/prepass_frag.glsl.h"
#include "compiled/prepass_frag.msl.h"
#include "compiled/prepass_frag.spv.h"
#include "compiled/shadow_skinned_vert.glsl.h"
#include "compiled/shadow_skinned_vert.msl.h"
#include "compiled/shadow_skinned_vert.spv.h"
#include "compiled/shadow_vert.glsl.h"
#include "compiled/shadow_vert.msl.h"
#include "compiled/shadow_vert.spv.h"
#include "compiled/blob_frag.glsl.h"
#include "compiled/blob_frag.msl.h"
#include "compiled/blob_frag.spv.h"
#include "compiled/blob_vert.glsl.h"
#include "compiled/blob_vert.msl.h"
#include "compiled/blob_vert.spv.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <utility>

namespace te::renderer {

// r.debugView: 0 tat, 1 normal, 2 albedo, 3 uv, 4 chi anh sang, 5 LOD, 6 HLOD proxy, 7 bong, 8 probe (scene.frag)
static CVarInt g_cvDebugView("r.debugView", 0, "Debug view cua SceneRenderer (0 tat, 1 normal, 2 albedo, 3 uv, 4 anh sang, 5 LOD, 6 HLOD, 7 bong, 8 probe)", CVar_Cheat);
// Bong (roadmap 54, docs/03 Â§4): tier Low = blob duoi chan skin; Mid = CSM 1 cascade chi caster dong + bong tinh bake;
// High = CSM 2 cascade, caster tinh gan cung do bong.
static CVarInt g_cvShadow("r.shadow", 2, "Bong dong: 0 blob, 1 CSM 1 cascade (caster dong), 2 CSM 2 cascade (+ caster tinh)", CVar_Tier);
static CVarInt g_cvShadowRes("r.shadowRes", 1024, "Canh moi cascade (texel)", CVar_Tier);
static CVarFloat g_cvShadowDist("r.shadowDist", 20.0f, "Ban kinh cascade 0 quanh camera (m)", CVar_Tier);
static CVarFloat g_cvShadowDist2("r.shadowDist2", 60.0f, "Ban kinh cascade 1 (m)", CVar_Tier);
static CVarFloat g_cvShadowBias("r.shadowBias", 0.0005f, "Depth bias CSM (don vi depth [0,1])", 0);
static CVarFloat g_cvShadowStrength("r.shadowStrength", 0.85f, "Do dam bong mat troi (0..1)", 0);
static CVarBool g_cvShadowStatic("r.shadowStatic", true, "Dung ban do bong tinh (bake) cua zone", 0);
static CVarBool g_cvProbes("r.probes", true, "Dung probe SH (bake) cho ambient theo instance", 0);
static CVarInt g_cvMsaa("r.msaa", 4, "MSAA pass chinh: 1 tat, 2/4/8 mau (kep theo GPU); alpha test dung alpha-to-coverage", CVar_Tier);
static CVarBool g_cvFog("r.fog", true, "Suong theo khoang cach (SceneLighting::fogColor/fogDensity/fogStart)", 0);
static CVarBool g_cvTonemap("r.tonemap", true, "Tonemap ACES fitted truoc khi ra sRGB (SceneLighting::exposure)", 0);
static CVarInt g_cvTerrainDetail("r.terrainDetail", 1, "Terrain splat: 0 = 1 tap/lop, 1 = 2 tap chong lap + bien thien macro", CVar_Tier);
static CVarInt g_cvCellBudget("r.cellBudget", 25, "So cell chi tiet (level 0) toi da moi zone: 9 = 3x3 (Low), 25 = 5x5; 0 = khong gioi han (chi theo hlodDistance)", CVar_Tier);
// r.drawMask (debug hieu nang): bit 1 opaque, 2 alpha test, 4 unlit, 8 blend, 16 troi, 32 skinned, 64 terrain splat,
// 128 bong blob, 256 proxy HLOD, 512 noi dung cell chi tiet. Tat bit = khong ve lop do (do xem lop nao ton GPU).
static CVarInt g_cvDrawMask("r.drawMask", 0xFFFF, "Mat na lop ve (debug): 1 opaque 2 alphaTest 4 unlit 8 blend 16 troi 32 skinned 64 terrain 128 blob 256 hlod 512 cell", CVar_Cheat);
// Alpha test (la cay) la lop ton GPU nhat tren mobile (overdraw x shader day du, discard tat LRZ): depth prepass 1 tap
// roi ve mau voi depth EQUAL -> moi pixel shade 1 lan. Redmi Note 11 008_SZ: alpha test 38 ms -> xem docs/04.
static CVarBool g_cvPipelineWarmup("r.pipelineWarmup", true, "Tao san pipeline (chinh/prepass/bong) khi material len GPU thay vi luc ve lan dau (tranh khung o frame dau)");
static CVarFloat g_cvTerrainFarDist("r.terrainFarDist", 0.0f, "Khoang cach (m) tu do terrain chi ve lop trong so lon nhat (1 tap); 0 = tat (tier Low 60, Mid 120)", CVar_Tier);
static CVarFloat g_cvLodBias("r.lodBias", 1.0f, "Nhan nguong screenSize khi chon LOD mesh (>1 = chuyen LOD xa som hon, it tam giac; tier Low 2)", CVar_Tier);
static CVarBool g_cvTrilinear("r.trilinear", true, "Loc mip tuyen tinh (trilinear) cho texture material; tat = bilinear (tier Low). Ap luc init", CVar_Tier);
static CVarBool g_cvShadowStaticPcf("r.shadowStaticPcf", true, "Bong tinh (bake) loc PCF 2x2 (4 tap); tat = 1 tap (tier Low)", CVar_Tier);
static CVarBool g_cvAlphaPrepass("r.alphaPrepass", true, "Depth prepass cho material alpha test (chi khi khong MSAA)", CVar_Tier);
static CVarInt g_cvMaxSkins("r.maxSkins", 0, "So nhan vat skin toi da moi frame (N gan camera nhat duoc animate/ve/do bong, con lai an; 0 = khong gioi han; tier Low 48, Mid 96)", CVar_Tier);
static CVarFloat g_cvViewDistance("r.viewDistance", 0.0f, "Tam nhin (m): vat (khong phai troi) xa hon bi cat khoi frame; 0 = khong gioi han. Nen di cung suong", CVar_Tier);
static CVarFloat g_cvHlodScale("r.hlodScale", 1.0f, "Nhan vao khoang cach chuyen cell sang proxy HLOD (x cfg.hlodDistanceScale); nho = nhieu proxy hon", CVar_Tier);
static CVarInt g_cvAnisotropy("r.anisotropy", 8, "Loc di huong texture material: 1 tat, 2..16 (ap dung luc init renderer)", CVar_Tier);


using namespace te::rhi;
using namespace te::resource;

namespace {
constexpr te::float3x4 kIdentity3x4 = te::float3x4::identity();


struct FrameUbo {
    float4x4 viewProj;
    float4 cameraPos;
    float4 lightDir;
    float4 skyColor;
    float4 groundColor;
    float4 params;       // x time, y debug view, z so cascade (0 = khong bong dong), w co bong tinh
    float4x4 staticViewProj;
    float4x4 shadowViewProj[2];
    float4 shadowParams; // x 1/atlasW, y 1/atlasH, z normal offset c0, w normal offset c1 (m)
    float4 staticParams; // x 1/W, y 1/H, z depth bias, w normal offset (m)
    float4 shadowMisc;   // x do dam, y so cascade, z depth bias dong, w dung probe
    float4 frameMisc;    // x MSAA alpha-to-coverage (1), y terrain 2 tap (1), z mat do suong, w suong bat dau (m)
    float4 fogColor;     // rgb mau suong (linear), w exposure tonemap (0 = tat)
    float4 quality;      // x bong tinh 1 tap (1) / PCF 4 tap (0), y terrain xa chi lop troi (m, 0 = tat), zw du phong
    float4 env0;         // che do env: x bat, y night, z che do suong Unity, w he so aerial
    float4 env1;         // x suong bat dau, y ket thuc, z mat do, w aerial bat
    float4 envSun;       // rgb mat troi (linear)
    float4 envAmbient;   // rgb ambient (linear)
    float4 envHaze;      // rgb haze (linear)
    float4 envTint;      // rgba tint lop nui nen
};
static_assert(sizeof(FrameUbo) == 528);
struct ShadowUbo {
    float4x4 viewProj;
};
struct MaterialUbo {
    float4 baseColor;
    float4 params;  // x cutoff, y unlit, z noTexture, w splat (1) / nuoc (2)
    float4 tiling;  // splat: so lan lap moi lop
    float4 params2; // x lightmap, y mask, z glow, w wind
    float4 params3; // x backdrop, y skybox, z chieu sang 2 mat, w LightmapSpecular (1): tiling = (key xyz, gloss)
    float4 params4; // LightmapSpecular: highlight rgb, w fillPower; WaterDepth: waveST2
    float4 params5; // x bake dem (1), y mask dem (1), z nuoc do sau mau (1 haze, 2 cube), w bed (1)
    float4 params6; // WaterDepth: wavePower
    float4 params7; // WaterDepth: depthPower
    float4 params8; // WaterDepth: reflectTint rgb, w bed cao nhat
    float4 params9; // WaterDepth: bed x0, z0, canh, thap nhat
};
// Material dung layerTextures[] (splat 4 lop; nuoc sau waveA/waveB/bed; bake dem lit/mask)?
inline bool materialUsesLayers(u32 flags) noexcept {
    return (flags & (MaterialFlag_Splat | MaterialFlag_WaterDepth | MaterialFlag_NightBake)) != 0;
}
// Duyet moi texture material tham chieu (theo co): base, lop splat/nuoc sau/bake dem, lightmap, mask, glow.
template <class F>
void forEachMaterialTexture(const MaterialHeader& mh, F&& fn) {
    fn(mh.baseColorTexture);
    if (materialUsesLayers(mh.header.flags)) {
        for (u32 k = 0; k < kMaterialMaxLayers; ++k) fn(mh.layerTextures[k]);
    }
    if (mh.header.flags & MaterialFlag_Lightmap) fn(mh.lightmapTexture);
    if (mh.header.flags & MaterialFlag_LightmapMask) fn(mh.maskTexture);
    if (mh.header.flags & MaterialFlag_Glow) fn(mh.glowTexture);
}
struct InstanceData {
    float4 world[3];
    float4 normal[3];
    float4 probe0; // ambient probe huong len (rgb) + sky visibility
    float4 probe1; // ambient probe huong xuong (rgb) + co probe (1)
    float4 lightmapST; // uv1 * xy + zw
};
static_assert(sizeof(InstanceData) == 144);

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
    sd.bytecode = pickShader(caps.backend, Span<const u8>(k_scene_skinned_vert_spv, k_scene_skinned_vert_spv_size),
                             Span<const u8>(k_scene_skinned_vert_msl, k_scene_skinned_vert_msl_size),
                             Span<const u8>(k_scene_skinned_vert_glsl, k_scene_skinned_vert_glsl_size));
    sd.debugName = "scene_skinned.vert";
    m_vsSkinned = dev->createShader(sd);
    sd.stage = ShaderStage::Fragment;
    sd.bytecode = pickShader(caps.backend, Span<const u8>(k_scene_frag_spv, k_scene_frag_spv_size),
                             Span<const u8>(k_scene_frag_msl, k_scene_frag_msl_size),
                             Span<const u8>(k_scene_frag_glsl, k_scene_frag_glsl_size));
    sd.debugName = "scene.frag";
    m_fs = dev->createShader(sd);
    sd.bytecode = pickShader(caps.backend, Span<const u8>(k_scene_opaque_frag_spv, k_scene_opaque_frag_spv_size),
                             Span<const u8>(k_scene_opaque_frag_msl, k_scene_opaque_frag_msl_size),
                             Span<const u8>(k_scene_opaque_frag_glsl, k_scene_opaque_frag_glsl_size));
    sd.debugName = "scene_opaque.frag";
    m_fsOpaque = dev->createShader(sd);
    sd.bytecode = pickShader(caps.backend, Span<const u8>(k_shadow_frag_spv, k_shadow_frag_spv_size),
                             Span<const u8>(k_shadow_frag_msl, k_shadow_frag_msl_size),
                             Span<const u8>(k_shadow_frag_glsl, k_shadow_frag_glsl_size));
    sd.debugName = "shadow.frag";
    m_fsShadow = dev->createShader(sd);
    sd.bytecode = pickShader(caps.backend, Span<const u8>(k_prepass_frag_spv, k_prepass_frag_spv_size),
                             Span<const u8>(k_prepass_frag_msl, k_prepass_frag_msl_size),
                             Span<const u8>(k_prepass_frag_glsl, k_prepass_frag_glsl_size));
    sd.debugName = "prepass.frag";
    m_fsPrepass = dev->createShader(sd);
    sd.bytecode = pickShader(caps.backend, Span<const u8>(k_blob_frag_spv, k_blob_frag_spv_size),
                             Span<const u8>(k_blob_frag_msl, k_blob_frag_msl_size),
                             Span<const u8>(k_blob_frag_glsl, k_blob_frag_glsl_size));
    sd.debugName = "blob.frag";
    m_fsBlob = dev->createShader(sd);
    sd.stage = ShaderStage::Vertex;
    sd.bytecode = pickShader(caps.backend, Span<const u8>(k_shadow_vert_spv, k_shadow_vert_spv_size),
                             Span<const u8>(k_shadow_vert_msl, k_shadow_vert_msl_size),
                             Span<const u8>(k_shadow_vert_glsl, k_shadow_vert_glsl_size));
    sd.debugName = "shadow.vert";
    m_vsShadow = dev->createShader(sd);
    sd.bytecode = pickShader(caps.backend, Span<const u8>(k_shadow_skinned_vert_spv, k_shadow_skinned_vert_spv_size),
                             Span<const u8>(k_shadow_skinned_vert_msl, k_shadow_skinned_vert_msl_size),
                             Span<const u8>(k_shadow_skinned_vert_glsl, k_shadow_skinned_vert_glsl_size));
    sd.debugName = "shadow_skinned.vert";
    m_vsShadowSkinned = dev->createShader(sd);
    sd.bytecode = pickShader(caps.backend, Span<const u8>(k_blob_vert_spv, k_blob_vert_spv_size),
                             Span<const u8>(k_blob_vert_msl, k_blob_vert_msl_size),
                             Span<const u8>(k_blob_vert_glsl, k_blob_vert_glsl_size));
    sd.debugName = "blob.vert";
    m_vsBlob = dev->createShader(sd);
    if (!m_vs.isValid() || !m_vsSkinned.isValid() || !m_fs.isValid() || !m_fsOpaque.isValid() || !m_vsShadow.isValid() ||
        !m_vsShadowSkinned.isValid() || !m_fsShadow.isValid() || !m_vsBlob.isValid() || !m_fsBlob.isValid() ||
        !m_fsPrepass.isValid()) {
        TE_LOG_ERROR("renderer", "Khong tao duoc shader scene");
        return false;
    }

    const BindGroupLayoutEntry frameEntries[] = {{0, BindingType::UniformBuffer, 1, static_cast<u8>(kVS | kFS)},
                                                 {1, BindingType::SampledTexture, 1, kFS}, // bong tinh RG8
                                                 {2, BindingType::Sampler, 1, kFS},
                                                 {3, BindingType::SampledTexture, 1, kFS}, // atlas CSM D32
                                                 {4, BindingType::Sampler, 1, kFS}};       // compare
    const BindGroupLayoutEntry materialEntries[] = {
        {0, BindingType::SampledTexture, 1, kFS}, {1, BindingType::Sampler, 1, kFS},
        {2, BindingType::UniformBuffer, 1, static_cast<u8>(kVS | kFS)}, {3, BindingType::SampledTexture, 1, kFS},
        {4, BindingType::SampledTexture, 1, kFS}, {5, BindingType::SampledTexture, 1, kFS},
        {6, BindingType::SampledTexture, 1, kFS}, // 3..6: lop splat (terrain), white neu khong dung
        {7, BindingType::SampledTexture, 1, kFS}, // lightmap
        {8, BindingType::SampledTexture, 1, kFS}, // mask bong
        {9, BindingType::SampledTexture, 1, kFS}, // glow
        {10, BindingType::SampledTexture, 1, kFS}, // lightmap dem (NightBake)
        {11, BindingType::SampledTexture, 1, kFS}}; // mask dem
    BindGroupLayoutDesc ld;
    ld.entries = Span<const BindGroupLayoutEntry>(frameEntries, 5);
    ld.debugName = "scene_set0_frame";
    m_frameLayout = dev->createBindGroupLayout(ld);
    const BindGroupLayoutEntry shadowEntries[] = {{0, BindingType::UniformBufferDynamic, 1, kVS}};
    ld.entries = Span<const BindGroupLayoutEntry>(shadowEntries, 1);
    ld.debugName = "shadow_set0";
    m_shadowLayout = dev->createBindGroupLayout(ld);
    m_shadowUboStride = alignUp(static_cast<u32>(sizeof(ShadowUbo)), caps.uniformBufferAlignment);
    ld.entries = Span<const BindGroupLayoutEntry>(materialEntries, 12);
    ld.debugName = "scene_set1_material";
    m_materialLayout = dev->createBindGroupLayout(ld);
    const BindGroupLayoutEntry skinEntries[] = {{0, BindingType::UniformBufferDynamic, 1, kVS}};
    ld.entries = Span<const BindGroupLayoutEntry>(skinEntries, 1);
    ld.debugName = "scene_set2_skin";
    m_skinLayout = dev->createBindGroupLayout(ld);
    m_skinStride = alignUp(kSkeletonMaxJoints * static_cast<u32>(sizeof(float3x4)), caps.uniformBufferAlignment);
    m_emptyLayout = dev->createBindGroupLayout(BindGroupLayoutDesc{});

    SamplerDesc smd;
    smd.minFilter = smd.magFilter = Filter::Linear;
    smd.mipFilter = g_cvTrilinear.get() ? Filter::Linear : Filter::Nearest; // Low: bilinear (1 mip) = nua so texel doc
    smd.addressU = smd.addressV = AddressMode::Repeat;
    {
        const i32 a = g_cvAnisotropy.get();
        const u32 aniso = cfg.anisotropic ? static_cast<u32>(a < 1 ? 1 : a > 16 ? 16 : a) : 1u;
        smd.maxAnisotropy = static_cast<f32>(aniso);
        m_stats.anisotropy = aniso;
    }
    m_sampler = dev->createSampler(smd);
    smd.addressV = AddressMode::ClampToEdge; // nui nen: lap ngang, kep doc
    m_backdropSampler = dev->createSampler(smd);
    {
        SamplerDesc st;
        st.minFilter = st.magFilter = st.mipFilter = Filter::Nearest;
        st.addressU = st.addressV = st.addressW = AddressMode::ClampToEdge;
        m_staticSampler = dev->createSampler(st);
        SamplerDesc sc;
        sc.minFilter = sc.magFilter = Filter::Linear;
        sc.mipFilter = Filter::Nearest;
        sc.addressU = sc.addressV = sc.addressW = AddressMode::ClampToEdge;
        sc.compareEnable = true;
        sc.compareOp = CompareOp::LessEqual;
        m_shadowSampler = dev->createSampler(sc);
    }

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
        // RG8 1x1 (255,255) = depth16 65535 = troi: khong bong tinh
        td.format = Format::RG8_UNORM;
        td.debugName = "no_shadow";
        m_noShadowTexture = dev->createTexture(td);
        const u8 sky[2] = {255, 255};
        bd.size = 2;
        up.staging = dev->createBuffer(bd, Span<const u8>(sky, 2));
        up.texture = m_noShadowTexture;
        m_uploads.pushBack(up);
    }
    ensureShadowAtlas(16, 1); // atlas gia (luon co de bind group hop le); render() doi theo r.shadow/r.shadowRes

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
        s.frameGroupDirty = true;
        refreshFrameGroup(s);
        BindGroupDesc gd;
        bd.size = static_cast<u64>(m_shadowUboStride) * kMaxCascades;
        bd.usage = BufferUsage::Uniform;
        bd.memory = MemoryUsage::CpuToGpu;
        bd.debugName = "shadow_ubo";
        s.shadowUbo = dev->createBuffer(bd);
        BindGroupEntry she;
        she.binding = 0;
        she.buffer = s.shadowUbo;
        she.bufferRange = sizeof(ShadowUbo);
        gd.layout = m_shadowLayout;
        gd.entries = Span<const BindGroupEntry>(&she, 1);
        gd.debugName = "shadow_frame";
        s.shadowGroup = dev->createBindGroup(gd);
        bd.size = static_cast<u64>(sizeof(float4)) * (cfg.maxSkinnedInstancesPerFrame ? cfg.maxSkinnedInstancesPerFrame : 1u);
        bd.usage = BufferUsage::Vertex;
        bd.debugName = "blob_instances";
        s.blobBuffer = dev->createBuffer(bd);
        bd.size = static_cast<u64>(m_skinStride) * (cfg.maxSkinnedInstancesPerFrame ? cfg.maxSkinnedInstancesPerFrame : 1u);
        bd.usage = BufferUsage::Uniform;
        bd.memory = MemoryUsage::CpuToGpu;
        bd.debugName = "scene_skin_palettes";
        s.skinBuffer = dev->createBuffer(bd);
        BindGroupEntry se;
        se.binding = 0;
        se.buffer = s.skinBuffer;
        se.bufferRange = m_skinStride;
        gd.layout = m_skinLayout;
        gd.entries = Span<const BindGroupEntry>(&se, 1);
        gd.debugName = "scene_skin";
        s.skinGroup = dev->createBindGroup(gd);
    }
    m_instanceScratch.resize(static_cast<usize>(cfg.maxInstancesPerFrame) * sizeof(InstanceData));
    m_changeSerial = res->changeSerial();
    m_initialized = true;
    return true;
}

static void eraseIndexIf(HashMap<AssetId, u32>& index, AssetId id, u32 idx) {
    const u32* p = index.find(id);
    if (p && *p == idx) { // muc cu (hot-reload) khong con trong index -> khong xoa ban moi
        index.erase(id);
    }
}

void SceneRenderer::shutdown() {
    if (!m_initialized) {
        return;
    }
    m_dev->waitIdle();
    unloadScene();
    destroyGpuResources();
    for (usize i = 0; i < m_slots.size(); ++i) {
        m_dev->destroyBindGroup(m_slots[i].frameGroup);
        m_dev->destroyBuffer(m_slots[i].frameUbo);
        m_dev->destroyBuffer(m_slots[i].instanceBuffer);
        m_dev->destroyBindGroup(m_slots[i].skinGroup);
        m_dev->destroyBuffer(m_slots[i].skinBuffer);
        m_dev->destroyBindGroup(m_slots[i].shadowGroup);
        m_dev->destroyBuffer(m_slots[i].shadowUbo);
        m_dev->destroyBuffer(m_slots[i].blobBuffer);
    }
    m_slots.clear();
    if (m_blobPipeline.isValid()) m_dev->destroyPipeline(m_blobPipeline);
    m_blobPipeline = PipelineHandle{};
    if (m_shadowAtlas.isValid()) m_dev->destroyTexture(m_shadowAtlas);
    m_shadowAtlas = TextureHandle{};
    m_shadowAtlasRes = m_shadowAtlasCount = 0;
    m_dev->destroyTexture(m_noShadowTexture);
    m_dev->destroyTexture(m_whiteTexture);
    m_dev->destroySampler(m_sampler);
    m_dev->destroySampler(m_backdropSampler);
    m_dev->destroySampler(m_staticSampler);
    m_dev->destroySampler(m_shadowSampler);
    m_dev->destroyBindGroupLayout(m_frameLayout);
    m_dev->destroyBindGroupLayout(m_materialLayout);
    m_dev->destroyBindGroupLayout(m_skinLayout);
    m_dev->destroyBindGroupLayout(m_emptyLayout);
    m_dev->destroyBindGroupLayout(m_shadowLayout);
    m_dev->destroyShader(m_vs);
    m_dev->destroyShader(m_vsSkinned);
    m_dev->destroyShader(m_fs);
    m_dev->destroyShader(m_fsOpaque);
    m_dev->destroyShader(m_vsShadow);
    m_dev->destroyShader(m_vsShadowSkinned);
    m_dev->destroyShader(m_fsShadow);
    m_dev->destroyShader(m_fsPrepass);
    m_dev->destroyShader(m_vsBlob);
    m_dev->destroyShader(m_fsBlob);
    m_initialized = false;
    m_dev = nullptr;
}

// ---------------------------------------------------------------------------
// Cache GPU: refcount + LRU
// ---------------------------------------------------------------------------
SceneRenderer::CacheEntry& SceneRenderer::entry(Kind k, u32 index) noexcept {
    switch (k) {
    case Kind::Mesh: return m_meshes[index];
    case Kind::Texture: return m_textures[index];
    case Kind::Skeleton: return m_skeletons[index];
    case Kind::Animation: return m_animations[index];
    default: return m_materials[index];
    }
}

SceneRenderer::Kind SceneRenderer::kindOf(AssetType type) noexcept {
    switch (type) {
    case AssetType::Mesh: return Kind::Mesh;
    case AssetType::Texture: return Kind::Texture;
    case AssetType::Skeleton: return Kind::Skeleton;
    case AssetType::Animation: return Kind::Animation;
    default: return Kind::Material;
    }
}

HashMap<AssetId, u32>& SceneRenderer::indexOf(Kind k) noexcept {
    switch (k) {
    case Kind::Mesh: return m_meshIndex;
    case Kind::Texture: return m_textureIndex;
    case Kind::Skeleton: return m_skeletonIndex;
    case Kind::Animation: return m_animationIndex;
    default: return m_materialIndex;
    }
}

const HashMap<AssetId, u32>& SceneRenderer::indexOf(Kind k) const noexcept {
    return const_cast<SceneRenderer*>(this)->indexOf(k);
}

u32 SceneRenderer::initialRefs(AssetId id) {
    u32 refs = 0;
    if (const Requested* r = m_requested.find(id)) {
        refs = r->waiters;
        m_requested.erase(id);
    }
    return refs;
}

void SceneRenderer::onCreated(Kind k, u32 index) {
    CacheEntry& e = entry(k, index);
    e.alive = true;
    e.refs = initialRefs(e.id);
    e.unusedSerial = 0;
    if (e.refs == 0) { // khong ai cho (scene da go giua chung) -> vao LRU ngay
        e.unusedSerial = ++m_unusedSerial;
        m_unused.pushBack(Unused{k, index, e.unusedSerial});
        m_stats.gpuUnusedBytes += e.bytes;
    }
}

void SceneRenderer::addRef(Kind k, u32 index) {
    CacheEntry& e = entry(k, index);
    if (e.refs == 0) { // revive tu LRU (muc trong m_unused bo lazy qua serial)
        e.unusedSerial = 0;
        m_stats.gpuUnusedBytes -= e.bytes;
    }
    ++e.refs;
}

void SceneRenderer::release(Kind k, u32 index) {
    CacheEntry& e = entry(k, index);
    TE_ASSERT(e.alive && e.refs > 0);
    if (--e.refs == 0) {
        e.unusedSerial = ++m_unusedSerial;
        m_unused.pushBack(Unused{k, index, e.unusedSerial});
        m_stats.gpuUnusedBytes += e.bytes;
    }
}

void SceneRenderer::evictEntry(Kind k, u32 index) {
    CacheEntry& e = entry(k, index);
    TE_ASSERT(e.alive && e.refs == 0);
    m_stats.gpuUnusedBytes -= e.bytes;
    ++m_stats.evictions;
    switch (k) {
    case Kind::Mesh: {
        GpuMesh& m = m_meshes[index];
        m_stats.gpuVertexBytes -= m.vertexBytes;
        m_stats.gpuIndexBytes -= m.bytes - m.vertexBytes;
        m_dev->destroyBuffer(m.vb);
        m_dev->destroyBuffer(m.ib);
        eraseIndexIf(m_meshIndex, m.id, index);
        --m_stats.meshes;
        m_freeMeshes.pushBack(index);
        break;
    }
    case Kind::Texture: {
        GpuTexture& t = m_textures[index];
        for (usize i = 0; i < m_uploads.size();) { // staging chua ghi lenh cho texture nay
            if (m_uploads[i].texture == t.tex) {
                m_dev->destroyBuffer(m_uploads[i].staging);
                m_uploads.eraseSwap(i);
            } else {
                ++i;
            }
        }
        m_dev->destroyTexture(t.tex);
        eraseIndexIf(m_textureIndex, t.id, index);
        m_stats.gpuTextureBytes -= t.bytes;
        --m_stats.textures;
        m_freeTextures.pushBack(index);
        break;
    }
    case Kind::Skeleton:
    case Kind::Animation: {
        Vector<CpuAsset>& arr = k == Kind::Skeleton ? m_skeletons : m_animations;
        CpuAsset& c = arr[index];
        c.blob = Vector<u8>(systemAllocator(), MemTag::Renderer);
        eraseIndexIf(indexOf(k), c.id, index);
        if (k == Kind::Skeleton) {
            --m_stats.skeletons;
            m_freeSkeletons.pushBack(index);
        } else {
            --m_stats.animations;
            m_freeAnimations.pushBack(index);
        }
        break;
    }
    default: {
        GpuMaterial& m = m_materials[index];
        m_dev->destroyBindGroup(m.group);
        m_dev->destroyBuffer(m.ubo);
        eraseIndexIf(m_materialIndex, m.id, index);
        --m_stats.materials;
        for (u32 i = 0; i < kMaterialTextureSlots; ++i) {
            if (m.textures[i] != ~0u) {
                release(Kind::Texture, m.textures[i]);
                m.textures[i] = ~0u;
            }
        }
        m_freeMaterials.pushBack(index);
        break;
    }
    }
    e.alive = false;
    e.refs = 0;
    e.unusedSerial = 0;
}

void SceneRenderer::evictToBudget(u64 budget) {
    usize i = 0;
    while (i < m_unused.size()) {
        const u64 resident = m_stats.gpuVertexBytes + m_stats.gpuIndexBytes + m_stats.gpuTextureBytes;
        if (resident <= budget && budget != 0) {
            break; // budget 0 (trim) -> xoa het 0 ref, ke ca muc khong ton byte GPU (material, skeleton, clip)
        }
        const Unused u = m_unused[i];
        const CacheEntry& e = entry(u.kind, u.index);
        if (e.alive && e.refs == 0 && e.unusedSerial == u.serial) {
            evictEntry(u.kind, u.index); // co the day them texture vao cuoi m_unused
        }
        m_unused.erase(i); // muc cu (revive/da xoa) hoac vua xoa
    }
    // don muc cu con lai
    for (usize k = 0; k < m_unused.size();) {
        const Unused u = m_unused[k];
        const CacheEntry& e = entry(u.kind, u.index);
        if (!e.alive || e.refs != 0 || e.unusedSerial != u.serial) {
            m_unused.erase(k);
        } else {
            ++k;
        }
    }
    const u64 resident = m_stats.gpuVertexBytes + m_stats.gpuIndexBytes + m_stats.gpuTextureBytes;
    if (resident > budget && budget != 0) {
        if (!m_budgetWarned) {
            m_budgetWarned = true;
            TE_LOG_WARN("renderer", "cache GPU %.1f MB vuot ngan sach %.1f MB nhung moi muc deu dang dung",
                        static_cast<double>(resident) / 1e6, static_cast<double>(budget) / 1e6);
        }
    } else {
        m_budgetWarned = false;
    }
}

void SceneRenderer::trim(u64 keepBytes) {
    evictToBudget(keepBytes);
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
    bool started = false; // da dua vao job (pumpDecodes sap xep theo uu tien truoc khi chay)
    JobSystem* jobs = nullptr; // co -> mip lon chia theo hang block cho nhieu worker (giam do tre 1 texture)

    // 1 dai hang block cua 1 mip (anh ASTC con hop le: cac hang block lien tiep)
    struct Slab {
        TextureDecode* d;
        const u8* data;
        usize size;
        u32 w, h;
        u8* out;
    };
    static constexpr u32 kMaxSlabs = 8;
    Slab slabs[kMaxSlabs];
    std::atomic<u32> slabFail{0};
    JobCounter slabCounter;

    static void slabJob(void* data, u32) {
        Slab* s = static_cast<Slab*>(data);
        if (!resource::decodeAstcMip(s->d->bw, s->d->bh, s->d->srgb, s->data, s->size, s->w, s->h, s->out)) {
            s->d->slabFail.store(1, std::memory_order_release);
        }
    }

    static void job(void* data, u32 index) {
        TE_UNUSED(index);
        TextureDecode* d = static_cast<TextureDecode*>(data);
        const TextureView tv = TextureView::parse(d->blob.span());
        bool ok = tv.valid();
        for (u32 m = 0; ok && m < tv.header->mipCount; ++m) {
            const u32 w = tv.header->width >> m ? tv.header->width >> m : 1u;
            const u32 h = tv.header->height >> m ? tv.header->height >> m : 1u;
            const Span<const u8> mip = tv.mip(m);
            u8* out = d->rgba.data() + d->mipOffset[m];
            const u32 blockRows = (h + d->bh - 1) / d->bh;
            u32 k = d->jobs ? d->jobs->workerCount() + 1u : 1u;
            if (k > kMaxSlabs) k = kMaxSlabs;
            if (k < 2 || h < 512 || blockRows < k * 8) {
                ok = resource::decodeAstcMip(d->bw, d->bh, d->srgb, mip.data(), mip.size(), w, h, out);
                continue;
            }
            const u32 blocksPerRow = (w + d->bw - 1) / d->bw;
            const u32 rowsPer = (blockRows + k - 1) / k;
            u32 n = 0;
            for (u32 r0 = 0; r0 < blockRows && n < k; r0 += rowsPer, ++n) {
                const u32 r1 = r0 + rowsPer < blockRows ? r0 + rowsPer : blockRows;
                Slab& sl = d->slabs[n];
                sl.d = d;
                sl.data = mip.data() + static_cast<usize>(r0) * blocksPerRow * 16u;
                sl.size = static_cast<usize>(r1 - r0) * blocksPerRow * 16u;
                sl.w = w;
                sl.h = (r1 * d->bh < h ? r1 * d->bh : h) - r0 * d->bh;
                sl.out = out + static_cast<usize>(r0) * d->bh * w * 4u;
            }
            for (u32 i = 1; i < n; ++i) {
                d->jobs->run(&slabJob, &d->slabs[i], &d->slabCounter);
            }
            slabJob(&d->slabs[0], 0);
            d->jobs->wait(d->slabCounter); // worker nay cung chay slab
            ok = d->slabFail.load(std::memory_order_acquire) == 0;
        }
        d->state.store(ok ? 1u : 2u, std::memory_order_release);
    }
};

namespace {
template <typename T>
u32 allocSlot(Vector<T>& arr, Vector<u32>& freeList) {
    if (!freeList.empty()) {
        const u32 i = freeList.back();
        freeList.popBack();
        arr[i] = T{};
        return i;
    }
    arr.pushBack(T{});
    return static_cast<u32>(arr.size() - 1);
}
} // namespace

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
    const TextureHandle tex = m_dev->createTexture(td);
    if (!tex.isValid()) {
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
    up.texture = tex;
    up.mipCount = h.mipCount;
    for (u32 m = 0; m < h.mipCount; ++m) {
        up.mipOffset[m] = srcMipOffset[m];
    }
    m_uploads.pushBack(up);
    const u32 idx = allocSlot(m_textures, m_freeTextures);
    GpuTexture& gt = m_textures[idx];
    gt.id = id;
    gt.bytes = srcBytes;
    gt.tex = tex;
    gt.width = h.width;
    gt.height = h.height;
    gt.mips = h.mipCount;
    m_textureIndex.insert(id, idx);
    m_stats.gpuTextureBytes += srcBytes;
    ++m_stats.textures;
    onCreated(Kind::Texture, idx);
    return idx;
}

u32 SceneRenderer::createMesh(AssetId id, const MeshView& mv) {
    const MeshHeader& h = *mv.header;
    const u32 idx = allocSlot(m_meshes, m_freeMeshes);
    GpuMesh& gm = m_meshes[idx];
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
    gm.meshFlags = h.header.flags;
    gm.lodCount = h.lodCount;
    for (u32 l = 0; l < h.lodCount; ++l) {
        gm.lods[l] = h.lods[l];
    }
    gm.posOffset = h.posOffset;
    gm.posScale = h.posScale;
    gm.boundsRadius = length(h.bounds.extents());
    gm.skinned = (h.header.flags & MeshFlag_HasSkin) != 0;
    gm.skinRadius = gm.skinned ? h.skinRadius : 0.0f;
    gm.id = id;
    gm.vertexBytes = mv.vertexData().size();
    gm.bytes = gm.vertexBytes + mv.indexData().size();
    m_meshIndex.insert(id, idx);
    m_stats.gpuVertexBytes += mv.vertexData().size();
    m_stats.gpuIndexBytes += mv.indexData().size();
    ++m_stats.meshes;
    onCreated(Kind::Mesh, idx);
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
    return assetResolved(id, AssetType::Texture);
}

bool SceneRenderer::assetResolved(AssetId id, AssetType type) const noexcept {
    const HashMap<AssetId, u32>& index = indexOf(kindOf(type));
    if ((type == AssetType::Texture && id == kInvalidAssetId) || index.contains(id)) {
        return true;
    }
    const Requested* r = m_requested.find(id);
    return r && r->state == 2;
}

u32 SceneRenderer::createMaterial(AssetId id, const MaterialHeader& mh) {
    const u32 idx = allocSlot(m_materials, m_freeMaterials);
    GpuMaterial& gm = m_materials[idx];
    gm.id = id;
    gm.tmpl = static_cast<MaterialTemplate>(mh.templateId);
    gm.doubleSided = (mh.header.flags & MaterialFlag_DoubleSided) != 0;
    gm.depthWrite = (mh.header.flags & MaterialFlag_NoDepthWrite) == 0;
    gm.sortClass = sortClassOf(gm.tmpl);
    // Texture giu ref: pending material da giu (addRef/waiters) dung tap nay -> material tiep quan, release khi xoa.
    const u32 texIdx = textureOrWhite(mh.baseColorTexture);
    gm.textures[0] = texIdx;
    const bool splatFlag = (mh.header.flags & MaterialFlag_Splat) != 0 && mh.baseColorTexture != kInvalidAssetId;
    const bool splat = splatFlag && texIdx != ~0u;
    gm.splat = splat;
    // layerTextures: splat 4 lop | nuoc sau (waveA, waveB, bed, cube) | bake dem (lit dem, mask dem)
    const bool waterDepth = gm.tmpl == MaterialTemplate::Water && (mh.header.flags & MaterialFlag_WaterDepth) != 0;
    const bool nightBake = (mh.header.flags & (MaterialFlag_Lightmap | MaterialFlag_NightBake)) ==
                           (MaterialFlag_Lightmap | MaterialFlag_NightBake) && !splatFlag && !waterDepth;
    u32 layerIdx[kMaterialMaxLayers] = {~0u, ~0u, ~0u, ~0u};
    if (splatFlag || waterDepth || nightBake) {
        for (u32 k = 0; k < kMaterialMaxLayers; ++k) {
            gm.textures[1 + k] = textureOrWhite(mh.layerTextures[k]);
            layerIdx[k] = splat || waterDepth ? gm.textures[1 + k] : ~0u;
        }
    }
    if (nightBake) { // bake dem o slot 8/9 (binding 10/11); slot 1..4 van giu ref (khong bind)
        gm.textures[8] = gm.textures[1];
        gm.textures[9] = (mh.header.flags & MaterialFlag_NightMask) ? gm.textures[2] : ~0u;
        gm.textures[1] = gm.textures[2] = ~0u;
    }
    const bool alphaTest = gm.tmpl == MaterialTemplate::AlphaTest || (mh.header.flags & MaterialFlag_AlphaTest) != 0;
    gm.alphaTest = alphaTest;
    // env: lightmap (uv1) / mask / glow; chi bat khi texture co that (thieu -> white, cong thuc van chay)
    const u32 mf = mh.header.flags;
    gm.textures[5] = (mf & MaterialFlag_Lightmap) ? textureOrWhite(mh.lightmapTexture) : ~0u;
    gm.textures[6] = (mf & MaterialFlag_LightmapMask) ? textureOrWhite(mh.maskTexture) : ~0u;
    gm.textures[7] = (mf & MaterialFlag_Glow) ? textureOrWhite(mh.glowTexture) : ~0u;
    gm.lightmap = (mf & MaterialFlag_Lightmap) != 0 && gm.textures[5] != ~0u;
    gm.backdrop = (mf & MaterialFlag_Backdrop) != 0;
    MaterialUbo ubo;
    ubo.baseColor = mh.baseColor;
    ubo.params = float4(alphaTest ? (mh.alphaCutoff > 0.0f ? mh.alphaCutoff : 0.5f) : 0.0f,
                        gm.backdrop || gm.tmpl == MaterialTemplate::Unlit || gm.tmpl == MaterialTemplate::Additive ? 1.0f : 0.0f,
                        texIdx == ~0u ? 1.0f : 0.0f, gm.tmpl == MaterialTemplate::Water ? 2.0f : splat ? 1.0f : 0.0f);
    ubo.tiling = mh.layerTiling;
    const bool eventBake = (mf & MaterialFlag_EventBake) != 0;
    ubo.params2 = float4(gm.lightmap ? (eventBake ? 2.0f : 1.0f) : 0.0f, gm.lightmap && gm.textures[6] != ~0u ? 1.0f : 0.0f,
                         gm.textures[7] != ~0u ? 1.0f : 0.0f, (mf & MaterialFlag_Wind) ? 1.0f : 0.0f);
    ubo.params3 = float4(gm.backdrop ? 1.0f : 0.0f, (mf & MaterialFlag_Skybox) ? 1.0f : 0.0f,
                         (mf & MaterialFlag_TwoSidedLit) || splat ? 1.0f : 0.0f,
                         (mf & MaterialFlag_LightmapSpecular) && gm.lightmap ? 1.0f : 0.0f);
    ubo.params4 = mh.extra;
    const bool bed = waterDepth && (mh.header.flags & MaterialFlag_WaterBed) && layerIdx[2] != ~0u;
    const bool cube = waterDepth && (mf & MaterialFlag_WaterCube) && layerIdx[3] != ~0u;
    ubo.params5 = float4(nightBake && gm.textures[8] != ~0u ? 1.0f : 0.0f, nightBake && gm.textures[9] != ~0u ? 1.0f : 0.0f,
                         waterDepth && layerIdx[0] != ~0u ? (cube ? 2.0f : 1.0f) : 0.0f, bed ? 1.0f : 0.0f);
    ubo.params6 = mh.extra2;
    ubo.params7 = mh.extra3;
    ubo.params8 = mh.extra4;
    ubo.params9 = mh.extra5;
    gm.uboBaseColor = ubo.baseColor;
    gm.uboParams = ubo.params;
    gm.uboTiling = ubo.tiling;
    gm.uboParams2 = ubo.params2;
    gm.uboParams3 = ubo.params3;
    gm.uboParams4 = ubo.params4;
    gm.uboParams5 = ubo.params5;
    gm.uboParams6 = ubo.params6;
    gm.uboParams7 = ubo.params7;
    gm.uboParams8 = ubo.params8;
    gm.uboParams9 = ubo.params9;
    BufferDesc bd;
    bd.size = m_materialUboStride;
    bd.usage = BufferUsage::Uniform | BufferUsage::TransferDst;
    bd.debugName = "scene_material_ubo";
    gm.ubo = m_dev->createBuffer(bd, Span<const u8>(reinterpret_cast<const u8*>(&ubo), sizeof(ubo)));
    if (g_cvPipelineWarmup.get()) {
        // Warm-up: pipeline cho stride tinh (pos+normal+uv) va skinned; bien the prepass/EQUAL neu alpha test; bong neu
        // r.shadow > 0. Tao luc material len GPU (trai deu qua cac frame nap async) thay vi khung o lan ve dau tien.
        const u32 before = static_cast<u32>(m_pipelines.size());
        const u32 flagsStatic = MeshFlag_HasNormal | MeshFlag_HasUv0 | (gm.lightmap ? MeshFlag_HasUv1 : 0u);
        const u32 strideStatic = meshVertexStride(flagsStatic);
        const u32 strideSkin = meshVertexStride(MeshFlag_HasNormal | MeshFlag_HasUv0 | MeshFlag_HasSkin);
        getPipeline(gm, strideStatic, flagsStatic, false, false, false);
        if (gm.tmpl != MaterialTemplate::Water && gm.tmpl != MaterialTemplate::Additive && !gm.lightmap) {
            getPipeline(gm, strideSkin, MeshFlag_HasSkin, false, true, false);
        }
        if (gm.alphaTest && m_sampleCount == 1) {
            getPrepassPipeline(gm, strideStatic, flagsStatic, false);
            getPipeline(gm, strideStatic, flagsStatic, false, false, true);
        }
        if (g_cvShadow.get() > 0 && gm.tmpl != MaterialTemplate::AlphaBlend && gm.tmpl != MaterialTemplate::Additive &&
            gm.tmpl != MaterialTemplate::Water) {
            getShadowPipeline(gm, strideStatic, false);
        }
        m_stats.pipelinesWarm += static_cast<u32>(m_pipelines.size()) - before;
    }
    BindGroupEntry e[12];
    e[0].binding = 0;
    e[0].texture = texIdx == ~0u ? m_whiteTexture : m_textures[texIdx].tex;
    e[1].binding = 1;
    e[1].sampler = gm.backdrop ? m_backdropSampler : m_sampler;
    e[2].binding = 2;
    e[2].buffer = gm.ubo;
    e[2].bufferRange = sizeof(MaterialUbo);
    for (u32 k = 0; k < kMaterialMaxLayers; ++k) {
        e[3 + k].binding = 3 + k;
        e[3 + k].texture = layerIdx[k] == ~0u ? m_whiteTexture : m_textures[layerIdx[k]].tex;
    }
    for (u32 k = 0; k < 5; ++k) {
        e[7 + k].binding = 7 + k;
        e[7 + k].texture = gm.textures[5 + k] == ~0u ? m_whiteTexture : m_textures[gm.textures[5 + k]].tex;
    }
    BindGroupDesc gd;
    gd.layout = m_materialLayout;
    gd.entries = Span<const BindGroupEntry>(e, 12);
    gd.debugName = mh.name;
    gm.group = m_dev->createBindGroup(gd);
    gm.bytes = 0; // UBO nho, khong tinh ngan sach
    m_materialIndex.insert(id, idx);
    ++m_stats.materials;
    onCreated(Kind::Material, idx);
    return idx;
}

u32 SceneRenderer::createCpuAsset(AssetId id, AssetType type, Vector<u8>&& blob) {
    const Kind k = kindOf(type);
    Vector<CpuAsset>& arr = k == Kind::Skeleton ? m_skeletons : m_animations;
    Vector<u32>& freeList = k == Kind::Skeleton ? m_freeSkeletons : m_freeAnimations;
    const u32 idx = allocSlot(arr, freeList);
    CpuAsset& c = arr[idx];
    c.id = id;
    c.blob = std::move(blob);
    c.bytes = 0; // CPU, khong tinh ngan sach GPU
    indexOf(k).insert(id, idx);
    if (k == Kind::Skeleton) {
        ++m_stats.skeletons;
    } else {
        ++m_stats.animations;
    }
    onCreated(k, idx);
    return idx;
}

// ---------------------------------------------------------------------------
// Scene + nap async
// ---------------------------------------------------------------------------
SceneRenderer::Scene* SceneRenderer::sceneOf(SceneHandle h) noexcept {
    if (!h.isValid()) {
        return nullptr;
    }
    const u32 idx = (h.value & 0xFFFFu) - 1u;
    const u32 gen = h.value >> 16;
    if (idx >= m_scenes.size() || !m_scenes[idx].alive || m_scenes[idx].gen != gen) {
        return nullptr;
    }
    return &m_scenes[idx];
}

const SceneRenderer::Scene* SceneRenderer::sceneOf(SceneHandle h) const noexcept {
    return const_cast<SceneRenderer*>(this)->sceneOf(h);
}

void SceneRenderer::enqueueLoad(AssetId id, AssetType type) {
    ++m_stats.loadTotal;
    m_loadQueue.pushBack(QueuedLoad{id, type, m_loadSeq++});
}

f32 SceneRenderer::priorityOf(AssetId id) const noexcept {
    const Requested* r = m_requested.find(id);
    return r ? r->priority : kFarPriority;
}

f32 SceneRenderer::recordPriority(const PendingRenderable& p) const noexcept {
    const float3 q = min(max(m_camPos, p.bounds.min), p.bounds.max);
    f32 d = distance(q, m_camPos);
    if (m_cfg.loadPriorityOutsideBias > 0.0f) {
        const float3 c = p.bounds.center(), e = p.bounds.extents();
        for (u32 i = 0; i < 6; ++i) {
            const float3 n(m_frustum[i].x, m_frustum[i].y, m_frustum[i].z);
            const f32 r = e.x * abs(n.x) + e.y * abs(n.y) + e.z * abs(n.z);
            if (dot(n, c) + m_frustum[i].w + r < 0.0f) {
                d += m_cfg.loadPriorityOutsideBias;
                break;
            }
        }
    }
    return d;
}

// Moi update(): uu tien cua asset dang cho = min khoang cach cac record (scene + cell chi tiet) can no;
// texture = min cua material dang cho no.
void SceneRenderer::updateLoadPriorities() {
    if (!m_cfg.loadPriorityByDistance || !m_hasCam || m_requested.size() == 0) {
        return;
    }
    m_requested.forEach([](const AssetId&, Requested& r) { r.priority = kFarPriority; });
    auto bump = [&](AssetId id, f32 p) {
        if (Requested* r = m_requested.find(id)) {
            if (p < r->priority) r->priority = p;
        }
    };
    auto scan = [&](const Scene& sc, const Vector<u32>& pending) {
        for (usize i = 0; i < pending.size(); ++i) {
            const PendingRenderable& p = sc.records[pending[i]];
            const f32 d = recordPriority(p);
            bump(p.mesh, d);
            bump(p.material, d);
            if (p.skeleton != kInvalidAssetId) bump(p.skeleton, d);
        }
    };
    for (usize s = 0; s < m_scenes.size(); ++s) {
        const Scene& sc = m_scenes[s];
        if (!sc.alive) continue;
        scan(sc, sc.pending);
        if (sc.clip != kInvalidAssetId) bump(sc.clip, 0.0f); // clip dang phat: uu tien cao nhat
        for (usize ci = 0; ci < sc.cells.size(); ++ci) {
            const Cell& cell = sc.cells[ci];
            if (cell.detail) scan(sc, cell.pending);
            // proxy sap ve (cell dang proxy, hoac chi tiet chua xong) moi uu tien; proxy du phong nap sau cung
            if (cell.proxyWanted && !cell.covered && (cell.level > 0 ? cell.proxyMode : !cell.showDetail)) {
                scan(sc, cell.hlodPending);
            }
        }
    }
    for (usize i = 0; i < m_pendingMaterials.size(); ++i) {
        const PendingMaterial& pm = m_pendingMaterials[i];
        const f32 p = priorityOf(pm.id);
        forEachMaterialTexture(pm.header, [&](AssetId t) { bump(t, p); });
    }
}

void SceneRenderer::updateNearReady() {
    if (m_nearReady || !m_hasCam || m_stats.scenes == 0) {
        return;
    }
    const f32 near = m_cfg.loadNearDistance;
    f64 ms = 0.0;
    auto anyNear = [&](const Scene& sc, const Vector<u32>& pending) {
        for (usize i = 0; i < pending.size(); ++i) {
            const PendingRenderable& p = sc.records[pending[i]];
            const float3 q = min(max(m_camPos, p.bounds.min), p.bounds.max);
            if (distance(q, m_camPos) <= near) {
                return true;
            }
        }
        return false;
    };
    for (usize s = 0; s < m_scenes.size(); ++s) {
        const Scene& sc = m_scenes[s];
        if (!sc.alive) continue;
        if (anyNear(sc, sc.pending)) return;
        for (usize ci = 0; ci < sc.cells.size(); ++ci) {
            const Cell& cell = sc.cells[ci];
            if (cell.detail && anyNear(sc, cell.pending)) return;
            if (cell.proxyWanted && !cell.covered && (cell.level > 0 ? cell.proxyMode : !cell.showDetail) &&
                anyNear(sc, cell.hlodPending)) {
                return;
            }
        }
        const f64 e = sc.sw.elapsedMs();
        if (ms == 0.0 || e < ms) ms = e;
    }
    m_nearReady = true;
    m_stats.loadNearReady = true;
    m_stats.loadNearMs = ms;
}

// Scene can asset id: da co -> ref ngay; dang nap -> dang ky cho (ref khi tao); chua -> yeu cau nap.
void SceneRenderer::want(Vector<AssetId>& list, AssetId id, AssetType type) {
    list.pushBack(id);
    const Kind k = kindOf(type);
    if (const u32* i = indexOf(k).find(id)) {
        addRef(k, *i);
        return;
    }
    if (Requested* r = m_requested.find(id)) {
        if (r->state == 1) {
            ++r->waiters;
        }
        return;
    }
    m_requested.insert(id, Requested{1, 1});
    enqueueLoad(id, type);
}

// Yeu cau mesh (truoc) + material (sau, de renderable hien som) cua cac record, moi id 1 lan.
void SceneRenderer::wantRecords(Scene& sc, const Vector<u32>& recs, Vector<AssetId>& meshes, Vector<AssetId>& mats) {
    HashMap<AssetId, u8> seen;
    for (usize i = 0; i < recs.size(); ++i) {
        const AssetId m = sc.records[recs[i]].mesh;
        if (!seen.contains(m)) {
            seen.insert(m, u8{1});
            want(meshes, m, AssetType::Mesh);
        }
    }
    seen.clear();
    for (usize i = 0; i < recs.size(); ++i) {
        const AssetId m = sc.records[recs[i]].material;
        if (!seen.contains(m)) {
            seen.insert(m, u8{1});
            want(mats, m, AssetType::Material);
        }
    }
}

void SceneRenderer::releaseList(Vector<AssetId>& ids, AssetType type) {
    const Kind k = kindOf(type);
    const HashMap<AssetId, u32>& index = indexOf(k);
    for (usize i = 0; i < ids.size(); ++i) {
        if (const u32* idx = index.find(ids[i])) {
            release(k, *idx);
        } else if (Requested* r = m_requested.find(ids[i])) {
            if (r->state == 1 && r->waiters > 0) {
                --r->waiters; // dang nap: khi tao se khong co ref -> vao LRU
            }
        }
    }
    ids.clear();
}

void SceneRenderer::releaseRefs(Vector<AssetId>& meshes, Vector<AssetId>& mats) {
    releaseList(meshes, AssetType::Mesh);
    releaseList(mats, AssetType::Material);
}

bool SceneRenderer::listResolved(const Vector<AssetId>& ids, AssetType type) const noexcept {
    for (usize i = 0; i < ids.size(); ++i) {
        if (!assetResolved(ids[i], type)) return false;
    }
    return true;
}

bool SceneRenderer::wantsResolved(const Vector<AssetId>& meshes, const Vector<AssetId>& mats) const noexcept {
    return listResolved(meshes, AssetType::Mesh) && listResolved(mats, AssetType::Material);
}

void SceneRenderer::setCellDetail(Scene& sc, u32 slot, u32 cellIdx, bool on) {
    Cell& cell = sc.cells[cellIdx];
    if (cell.detail == on) {
        return;
    }
    cell.detail = on;
    if (on) {
        cell.pending.clear();
        for (u32 i = 0; i < cell.count; ++i) {
            cell.pending.pushBack(cell.first + i);
        }
        wantRecords(sc, cell.pending, cell.wantMeshes, cell.wantMaterials);
        return;
    }
    for (usize i = 0; i < m_renderables.size();) {
        const Renderable& r = m_renderables[i];
        if (r.scene == slot && r.cell == cellIdx && !r.hlod) {
            eraseRenderable(i);
        } else {
            ++i;
        }
    }
    cell.pending.clear();
    cell.showDetail = false;
    releaseRefs(cell.wantMeshes, cell.wantMaterials);
}

void SceneRenderer::setCellProxy(Scene& sc, u32 slot, u32 cellIdx, bool on) {
    Cell& cell = sc.cells[cellIdx];
    if (cell.proxyWanted == on) {
        return;
    }
    cell.proxyWanted = on;
    cell.proxyReady = false;
    if (on) {
        cell.hlodPending.clear();
        for (u32 i = 0; i < cell.hlodCount; ++i) {
            cell.hlodPending.pushBack(cell.hlodFirst + i);
        }
        wantRecords(sc, cell.hlodPending, cell.hlodWantMeshes, cell.hlodWantMaterials);
        return;
    }
    for (usize i = 0; i < m_renderables.size();) {
        const Renderable& r = m_renderables[i];
        if (r.scene == slot && r.cell == cellIdx && r.hlod) {
            eraseRenderable(i);
        } else {
            ++i;
        }
    }
    cell.hlodPending.clear();
    releaseRefs(cell.hlodWantMeshes, cell.hlodWantMaterials);
}

// PVS: cell camera = cell level 0 co (cx, cz) trung o luoi cua camera; pvsVisible tu hang do, pvsLoad = OR hang cua
// cell camera va cac cell lan can (3x3) de chi tiet nap truoc khi buoc sang o ke.
void SceneRenderer::updateCellPvs(Scene& sc, const float3& camPos) {
    sc.camCell = -1;
    const u8* rows[9];
    u32 rowCount = 0;
    if (m_cfg.pvs && !sc.pvs.empty() && sc.cellSize > 0.0f) {
        const i32 gx = static_cast<i32>(te::floor(camPos.x / sc.cellSize));
        const i32 gz = static_cast<i32>(te::floor(camPos.z / sc.cellSize));
        for (usize ci = 0; ci < sc.cells.size(); ++ci) {
            const Cell& c = sc.cells[ci];
            if (c.level != 0 || c.global) continue;
            if (c.cx == gx && c.cz == gz) {
                // PVS cook theo nguoi dung di tren dat: camera cao hon hop cell (bay) -> khong ap PVS
                if (camPos.y <= c.bounds.max.y + 2.0f && camPos.y >= c.bounds.min.y - 2.0f) {
                    sc.camCell = static_cast<i32>(ci);
                }
            } else if (rowCount < 8 && c.cx >= gx - 1 && c.cx <= gx + 1 && c.cz >= gz - 1 && c.cz <= gz + 1) {
                rows[rowCount++] = sc.pvs.data() + ci * sc.pvsStride;
            }
        }
    }
    if (sc.camCell < 0) {
        for (usize ci = 0; ci < sc.cells.size(); ++ci) {
            sc.cells[ci].pvsVisible = sc.cells[ci].pvsLoad = true;
        }
        return;
    }
    const u8* camRow = sc.pvs.data() + static_cast<usize>(sc.camCell) * sc.pvsStride;
    for (usize ci = 0; ci < sc.cells.size(); ++ci) {
        Cell& c = sc.cells[ci];
        c.pvsVisible = SceneView::pvsBit(camRow, static_cast<u32>(ci));
        bool load = c.pvsVisible;
        for (u32 r = 0; !load && r < rowCount; ++r) {
            load = SceneView::pvsBit(rows[r], static_cast<u32>(ci));
        }
        c.pvsLoad = load;
    }
}

void SceneRenderer::selectCells(Scene& sc, u32 slot, const float3& camPos) {
    updateCellPvs(sc, camPos);
    // 1. proxyMode theo khoang cach camera -> hop cell (hysteresis)
    for (usize ci = 0; ci < sc.cells.size(); ++ci) {
        Cell& cell = sc.cells[ci];
        if (cell.alwaysDetail) {
            continue;
        }
        const float3 p = min(max(camPos, cell.bounds.min), cell.bounds.max);
        const f32 d = distance(p, camPos);
        const f32 thr = cell.hlodDistance * m_cfg.hlodDistanceScale * (g_cvHlodScale.get() > 0.05f ? g_cvHlodScale.get() : 0.05f);
        if (!cell.proxyMode && d > thr) {
            cell.proxyMode = true;
        } else if (cell.proxyMode && d < thr / m_cfg.hlodHysteresis) {
            cell.proxyMode = false;
        }
    }
    // 1b. ngan sach cell chi tiet theo tier (r.cellBudget): giu N cell level 0 gan camera nhat, phan con lai ve proxy
    // (cell dang chi tiet duoc uu tien 15% de khong nhap nhay o ranh gioi).
    const i32 budget = g_cvCellBudget.get();
    if (budget > 0) {
        m_cellOrder.clear();
        m_cellOrderDist.clear();
        for (usize ci = 0; ci < sc.cells.size(); ++ci) {
            const Cell& cell = sc.cells[ci];
            if (cell.alwaysDetail || cell.level != 0 || cell.proxyMode) {
                continue;
            }
            const float3 p = min(max(camPos, cell.bounds.min), cell.bounds.max);
            m_cellOrder.pushBack(static_cast<u32>(ci));
            m_cellOrderDist.pushBack(distance(p, camPos) * (cell.detail ? 0.85f : 1.0f));
        }
        if (m_cellOrder.size() > static_cast<usize>(budget)) {
            // chon N nho nhat (n <= vai chuc: insertion sort du)
            for (usize i = 1; i < m_cellOrder.size(); ++i) {
                const u32 c = m_cellOrder[i];
                const f32 d = m_cellOrderDist[i];
                usize j = i;
                while (j > 0 && m_cellOrderDist[j - 1] > d) {
                    m_cellOrder[j] = m_cellOrder[j - 1];
                    m_cellOrderDist[j] = m_cellOrderDist[j - 1];
                    --j;
                }
                m_cellOrder[j] = c;
                m_cellOrderDist[j] = d;
            }
            for (usize i = static_cast<usize>(budget); i < m_cellOrder.size(); ++i) {
                sc.cells[m_cellOrder[i]].proxyMode = true;
                ++m_cellsBudgetCut;
            }
        }
    }
    // 2. che: to tien (cell nhom) dang proxyMode va proxy da san sang
    for (usize ci = 0; ci < sc.cells.size(); ++ci) {
        Cell& cell = sc.cells[ci];
        cell.covered = false;
        u32 p = cell.parent;
        for (u32 depth = 0; p != ~0u && p < sc.cells.size() && depth < 16; ++depth) {
            const Cell& anc = sc.cells[p];
            if (!anc.alwaysDetail && anc.proxyMode && anc.proxyReady) {
                cell.covered = true;
                break;
            }
            p = anc.parent;
        }
    }
    // 3. ap dung: chi tiet (level 0) khi gan, khong bi che, PVS cho nap; proxy giu khi khong bi che
    for (usize ci = 0; ci < sc.cells.size(); ++ci) {
        Cell& cell = sc.cells[ci];
        if (cell.alwaysDetail) {
            continue;
        }
        if (cell.level == 0) {
            setCellDetail(sc, slot, static_cast<u32>(ci), !cell.covered && !cell.proxyMode && cell.pvsLoad);
        }
        setCellProxy(sc, slot, static_cast<u32>(ci), !cell.covered);
    }
}

// contentReady: noi dung cell da hien du (de cha biet con can ve proxy che cho con hay khong). Con truoc cha (cooker
// them cell nhom sau cell con) nen 1 luot theo index la du.
void SceneRenderer::updateCellReady(Scene& sc) {
    for (usize ci = 0; ci < sc.cells.size(); ++ci) {
        Cell& cell = sc.cells[ci];
        cell.proxyReady = cell.proxyWanted && cell.hlodPending.empty();
        if (cell.alwaysDetail) {
            cell.contentReady = cell.level == 0 ? cell.pending.empty() : true;
        } else if (cell.level == 0) {
            cell.contentReady = cell.proxyMode ? cell.proxyReady : (cell.showDetail || cell.proxyReady);
        } else {
            cell.contentReady = cell.proxyMode ? cell.proxyReady : true; // con: cap nhat ben duoi
        }
    }
    for (usize ci = 0; ci < sc.cells.size(); ++ci) { // con chua du -> cha (khong proxyMode) chua du
        const Cell& cell = sc.cells[ci];
        if (cell.parent != ~0u && cell.parent < sc.cells.size() && !cell.contentReady && !cell.covered) {
            Cell& par = sc.cells[cell.parent];
            if (!par.proxyMode) par.contentReady = false;
        }
    }
}

bool SceneRenderer::parseScene(Scene& sc, Span<const u8> loaded) {
    Vector<u8> blob(systemAllocator(), MemTag::Renderer);
    if (loaded.empty() && !m_res->loadBlob(sc.id, blob, AssetType::Scene)) {
        return false;
    }
    const SceneView sv = SceneView::parse(loaded.empty() ? Span<const u8>(blob) : loaded);
    if (!sv.valid()) {
        TE_LOG_ERROR("renderer", "scene %016llx hong", static_cast<unsigned long long>(sc.id));
        return false;
    }
    const Span<const SceneNode> nodes = sv.nodes();
    sc.nodeWorld.resize(nodes.size());
    for (usize i = 0; i < nodes.size(); ++i) {
        const SceneNode& n = nodes[i];
        sc.nodeWorld[i] = (n.parent == kSceneNoParent || n.parent >= i) ? sc.root * n.local : sc.nodeWorld[n.parent] * n.local;
    }
    const Span<const SceneRenderable> rends = sv.renderables();
    sc.records.resize(rends.size());
    for (usize i = 0; i < rends.size(); ++i) {
        const SceneRenderable& r = rends[i];
        PendingRenderable& p = sc.records[i];
        p.node = r.node;
        p.flags = r.flags;
        p.mesh = r.mesh;
        p.material = r.material;
        p.skeleton = (r.flags & SceneRenderableFlag_Skinned) ? r.skeleton : kInvalidAssetId;
        p.localBounds = r.worldBounds;
        p.bounds = r.worldBounds.isValid() ? transform(sc.root, r.worldBounds) : r.worldBounds;
        p.hlod = (r.flags & SceneRenderableFlag_Hlod) != 0;
        p.lightmapST = r.lightmapST;
    }
    // cell: record thuoc cell nao; scene-level pending = global + HLOD + cell luon chi tiet
    const Span<const SceneCell> cells = sv.cells();
    sc.cells.reserve(cells.size());
    sc.cellSize = sv.header->cellSize;
    const bool rootIdentity = std::memcmp(&sc.root, &kIdentity3x4, sizeof(float3x4)) == 0;
    sc.dynamic = !rootIdentity;
    for (usize i = 0; i < rends.size() && !sc.dynamic; ++i) {
        sc.dynamic = (rends[i].flags & SceneRenderableFlag_Skinned) != 0;
    }
    releaseLightBake(sc);
    if (rootIdentity && sv.header->lightBake != kInvalidAssetId) {
        loadLightBake(sc, sv.header->lightBake);
    }
    sc.environment = sv.header->environment;
    if (sv.hasPvs() && m_cfg.pvs && rootIdentity) { // PVS tinh trong luoi goc scene: scene dat theo root bo qua PVS
        sc.pvsStride = sv.header->pvsStride;
        sc.pvs.resize(static_cast<usize>(cells.size()) * sc.pvsStride);
        if (!sc.pvs.empty()) {
            std::memcpy(sc.pvs.data(), sv.pvsRow(0), sc.pvs.size());
        }
    }
    for (usize ci = 0; ci < cells.size(); ++ci) {
        const SceneCell& scell = cells[ci];
        Cell cell;
        cell.localBounds = scell.bounds;
        cell.bounds = scell.bounds.isValid() ? transform(sc.root, scell.bounds) : scell.bounds;
        cell.first = scell.firstRenderable;
        cell.count = scell.renderableCount;
        cell.hlodFirst = scell.firstHlod;
        cell.hlodCount = scell.hlodCount;
        cell.hlodDistance = scell.hlodDistance;
        cell.level = scell.level;
        cell.parent = scell.parent == kSceneNoCell ? ~0u : scell.parent;
        cell.cx = scell.cx;
        cell.cz = scell.cz;
        cell.global = (scell.flags & SceneCellFlag_Global) != 0;
        // Staged equipment has its own lifetime and moves between cells with its owner.
        // A rigid socket mesh must be resident before the atomic swap, even if cooked with HLOD.
        cell.alwaysDetail = !loaded.empty() || sc.link.driver.isValid() || cell.global || scell.hlodDistance <= 0.0f || scell.hlodCount == 0 || !m_cfg.hlod;
        cell.detail = cell.alwaysDetail && cell.level == 0;
        cell.showDetail = cell.detail;
        for (u32 i = 0; i < cell.count; ++i) {
            if (cell.first + i < sc.records.size()) sc.records[cell.first + i].cell = static_cast<u32>(ci);
        }
        for (u32 i = 0; i < cell.hlodCount; ++i) {
            if (cell.hlodFirst + i < sc.records.size()) sc.records[cell.hlodFirst + i].cell = static_cast<u32>(ci);
        }
        sc.cells.pushBack(std::move(cell));
    }
    m_renderables.reserve(m_renderables.size() + rends.size());
    for (usize i = 0; i < sc.records.size(); ++i) {
        const PendingRenderable& p = sc.records[i];
        if (p.node >= nodes.size()) {
            ++sc.missing;
            continue;
        }
        if (p.hlod) {
            continue; // proxy: nap theo cell (setCellProxy)
        }
        if (p.cell == ~0u || (sc.cells[p.cell].alwaysDetail && sc.cells[p.cell].level == 0)) {
            sc.pending.pushBack(static_cast<u32>(i));
        }
    }
    wantRecords(sc, sc.pending, sc.wantMeshes, sc.wantMaterials);
    for (usize i = 0; i < sc.pending.size(); ++i) { // skeleton cua record skinned (1 lan/id)
        const AssetId sk = sc.records[sc.pending[i]].skeleton;
        if (sk == kInvalidAssetId) continue;
        bool seen = false;
        for (usize k = 0; k < sc.wantSkeletons.size() && !seen; ++k) seen = sc.wantSkeletons[k] == sk;
        if (!seen) want(sc.wantSkeletons, sk, AssetType::Skeleton);
    }
    if (sc.controlled) {
        const auto plan = sc.plan;
        sc.controlled = false;
        setPosePlan(SceneHandle{(sc.gen << 16) | (static_cast<u32>(&sc - m_scenes.data()) + 1)}, plan);
    } else if (sc.clip != kInvalidAssetId) {
        want(sc.wantAnimations, sc.clip, AssetType::Animation);
    }
    // proxy cua moi cell co HLOD: giu san (chua co camera -> khong cell nao bi che)
    const u32 slot = static_cast<u32>(&sc - m_scenes.data());
    for (usize ci = 0; ci < sc.cells.size(); ++ci) {
        if (!sc.cells[ci].alwaysDetail) {
            setCellProxy(sc, slot, static_cast<u32>(ci), true);
        }
    }
    sc.bounds = sv.header->bounds;
    if (!sc.bounds.isValid()) {
        sc.bounds = AABB(float3(-1, -1, -1), float3(1, 1, 1));
    }
    sc.localBounds = sc.bounds;
    sc.bounds = transform(sc.root, sc.bounds);
    return true;
}

bool SceneRenderer::setSceneRoot(SceneHandle h, const float3x4& root) {
    Scene* scp = sceneOf(h);
    if (!scp) {
        return false;
    }
    Scene& sc = *scp;
    const float3x4 delta = root * inverse(sc.root);
    sc.root = root;
    for (usize i = 0; i < sc.nodeWorld.size(); ++i) {
        sc.nodeWorld[i] = delta * sc.nodeWorld[i];
    }
    for (usize i = 0; i < sc.records.size(); ++i) {
        PendingRenderable& p = sc.records[i];
        p.bounds = p.localBounds.isValid() ? transform(root, p.localBounds) : p.localBounds;
    }
    for (usize i = 0; i < sc.cells.size(); ++i) {
        Cell& c = sc.cells[i];
        c.bounds = c.localBounds.isValid() ? transform(root, c.localBounds) : c.localBounds;
    }
    sc.bounds = transform(root, sc.localBounds);
    if (std::memcmp(&root, &kIdentity3x4, sizeof(float3x4)) != 0 && !sc.pvs.empty()) {
        sc.pvs.clear(); // PVS tinh trong luoi goc scene
        sc.pvsStride = 0;
    }
    // A moving actor touches its own joints and meshes only. Keep the actor's pose in
    // model space, including when the animation update was skipped by distance LOD.
    for (u32 idx : sc.skinIndices) {
        SkinInstance& skin = m_skins[idx];
        skin.world = root;
        if (!skin.model.empty()) skin.bounds = animation::jointBounds(root, skin.model.span(), skin.radius);
    }
    for (const auto& p : sc.records) {
        if (p.liveIndex == ~0u) continue;
        Renderable& r = m_renderables[p.liveIndex];
        if (r.skin == ~0u) {
            r.world = delta * r.world;
            r.normal = normalMatrix(sc.nodeWorld[p.node]);
            r.bounds = p.bounds;
            if (!r.sky) assignProbe(r);
        } else if (m_skins[r.skin].bounds.isValid()) {
            r.bounds = m_skins[r.skin].bounds;
        }
    }
    m_boundsDirty = true;
    return true;
}

float3x4 SceneRenderer::sceneRoot(SceneHandle h) const noexcept {
    const Scene* sc = sceneOf(h);
    return sc ? sc->root : float3x4::identity();
}

void SceneRenderer::onLoadFailed(AssetId id, AssetType type) {
    ++m_stats.loadFailed;
    if (type == AssetType::Material) {
        // material thieu/hong -> material mac dinh (van ve duoc, van giu ref cua scene); dem "done" khi tao
        TE_LOG_WARN("renderer", "material %016llx thieu -> mac dinh", static_cast<unsigned long long>(id));
        PendingMaterial pm;
        pm.id = id;
        pm.header.header.type = static_cast<u16>(AssetType::Material);
        m_pendingMaterials.pushBack(pm);
        return;
    }
    if (Requested* r = m_requested.find(id)) {
        r->state = 2;
        r->waiters = 0;
    }
    ++m_stats.loadDone;
}

// Dua giai nen ASTC vao job theo uu tien (gan truoc). Khong gioi han so job (hang job FIFO, worker lay dan);
// all = bo qua uu tien (waitScene).
void SceneRenderer::pumpDecodes(bool all) {
    if (m_decodes.empty()) {
        return;
    }
    JobSystem* jobs = m_res->jobs();
    u32 running = 0, pendingCount = 0;
    for (usize i = 0; i < m_decodes.size(); ++i) {
        const TextureDecode* d = m_decodes[i];
        if (!d->started) {
            ++pendingCount;
        } else if (d->state.load(std::memory_order_acquire) == 0) {
            ++running;
        }
    }
    if (pendingCount == 0) {
        return;
    }
    const u32 cap = ~0u;
    if (!all && pendingCount > 1 && m_cfg.loadPriorityByDistance && m_hasCam) {
        std::sort(m_decodes.begin(), m_decodes.end(), [&](const TextureDecode* a, const TextureDecode* b) {
            if (a->started != b->started) return a->started; // dang chay len dau (khong anh huong)
            return priorityOf(a->id) < priorityOf(b->id);
        });
    }
    for (usize i = 0; i < m_decodes.size() && running < cap; ++i) {
        TextureDecode* d = m_decodes[i];
        if (d->started) continue;
        d->started = true;
        ++running;
        if (jobs) {
            jobs->run(&TextureDecode::job, d, &m_decodeCounter);
        } else {
            TextureDecode::job(d, 0);
        }
    }
}

void SceneRenderer::pumpRequests() {
    if (m_cfg.loadPriorityByDistance && m_hasCam && m_loadQueue.size() > 1) {
        std::sort(m_loadQueue.begin(), m_loadQueue.end(), [&](const QueuedLoad& a, const QueuedLoad& b) {
            const f32 pa = priorityOf(a.id), pb = priorityOf(b.id);
            return pa != pb ? pa < pb : a.seq < b.seq;
        });
    }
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
        a.seq = m_loadSeq++;
        a.blob = Vector<u8>(systemAllocator(), MemTag::Renderer);
        const bool ok = m_res->takeBlob(pl.handle, a.blob);
        m_loads.eraseSwap(i);
        if (takeStale(a.id, a.type)) {
            continue; // ban cu (pak da doi) -> bo, da yeu cau lai
        }
        if (ok) {
            onBlobLoaded(std::move(a));
        } else {
            onLoadFailed(a.id, a.type);
        }
    }
    // giai nen ASTC xong -> hang cho tao GPU
    for (usize i = 0; i < m_decodes.size();) {
        TextureDecode* d = m_decodes[i];
        const u32 st = d->started ? d->state.load(std::memory_order_acquire) : 0u;
        if (st == 0) {
            ++i;
            continue;
        }
        m_decodes.eraseSwap(i);
        if (takeStale(d->id, AssetType::Texture)) {
            systemAllocator().destroy(d, MemTag::Renderer);
            continue;
        }
        if (st == 1) {
            ReadyAsset a;
            a.id = d->id;
            a.type = AssetType::Texture;
            a.seq = m_loadSeq++;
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
        // pending material giu ref texture (tranh LRU xoa truoc khi material tao); createMaterial tiep quan
        auto wantTex = [&](AssetId tid) {
            if (tid == kInvalidAssetId) {
                return;
            }
            if (const u32* i = m_textureIndex.find(tid)) {
                addRef(Kind::Texture, *i);
            } else if (Requested* r = m_requested.find(tid)) {
                if (r->state == 1) {
                    ++r->waiters;
                }
            } else {
                m_requested.insert(tid, Requested{1, 1});
                enqueueLoad(tid, AssetType::Texture);
            }
        };
        forEachMaterialTexture(pm.header, wantTex);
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
            d->jobs = m_res->jobs();
            m_decodes.pushBack(d); // chay o pumpDecodes (theo uu tien)
            return;
        }
        m_ready.pushBack(std::move(a));
        return;
    }
    case AssetType::Mesh:
    case AssetType::Skeleton:
    case AssetType::Animation: m_ready.pushBack(std::move(a)); return;
    default: onLoadFailed(a.id, a.type); return;
    }
}

void SceneRenderer::createReadyAssets(bool unlimited) {
    const u64 budget = (unlimited || m_cfg.uploadBudgetBytesPerFrame == 0) ? ~0ull : m_cfg.uploadBudgetBytesPerFrame;
    if (m_cfg.loadPriorityByDistance && m_hasCam && m_ready.size() > 1 && budget != ~0ull) {
        std::sort(m_ready.begin(), m_ready.end(), [&](const ReadyAsset& a, const ReadyAsset& b) {
            const f32 pa = priorityOf(a.id), pb = priorityOf(b.id);
            return pa != pb ? pa < pb : a.seq < b.seq;
        });
    }
    u64 used = 0;
    usize done = 0;
    while (done < m_ready.size()) {
        ReadyAsset& a = m_ready[done];
        u64 cost = 0;
        if (a.type == AssetType::Mesh || a.type == AssetType::Skeleton || a.type == AssetType::Animation) {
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
        if (takeStale(a.id, a.type)) {
            if (a.decode) {
                systemAllocator().destroy(a.decode, MemTag::Renderer);
                a.decode = nullptr;
            }
            ++done;
            continue;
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
        } else if (a.type == AssetType::Skeleton || a.type == AssetType::Animation) {
            const bool ok = a.type == AssetType::Skeleton ? SkeletonView::parse(a.blob.span()).valid()
                                                          : AnimationView::parse(a.blob.span()).valid();
            if (!ok) {
                TE_LOG_WARN("renderer", "%s %016llx hong", assetTypeName(a.type), static_cast<unsigned long long>(a.id));
                onLoadFailed(a.id, a.type);
            } else {
                createCpuAsset(a.id, a.type, std::move(a.blob));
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
        bool ready = true;
        forEachMaterialTexture(mh, [&](AssetId t) { ready = ready && textureResolved(t); });
        if (!ready) {
            ++i;
            continue;
        }
        if (const Requested* r = m_requested.find(pm.id); r && r->stale) {
            dropPendingMaterialRefs(pm);
            const AssetId id = pm.id;
            m_pendingMaterials.eraseSwap(i);
            takeStale(id, AssetType::Material);
            continue;
        }
        createMaterial(pm.id, mh);
        ++m_stats.loadDone;
        m_pendingMaterials.eraseSwap(i);
    }
}

void SceneRenderer::activateRenderables(Scene& sc, u32 slot, Vector<u32>& pending) {
    for (usize i = 0; i < pending.size();) {
        const PendingRenderable& p = sc.records[pending[i]];
        const u32* mesh = m_meshIndex.find(p.mesh);
        if (!mesh) {
            const Requested* r = m_requested.find(p.mesh);
            if (r && r->state == 2) { // mesh hong/thieu -> bo renderable
                ++sc.missing;
                pending.eraseSwap(i);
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
        u32 skin = ~0u;
        if (p.skeleton != kInvalidAssetId) {
            const u32* sk = m_skeletonIndex.find(p.skeleton);
            if (!sk) {
                const Requested* r = m_requested.find(p.skeleton);
                if (r && r->state == 2) { // skeleton hong/thieu -> bo renderable (mesh skinned khong ve tinh duoc)
                    ++sc.missing;
                    pending.eraseSwap(i);
                    continue;
                }
                ++i;
                continue;
            }
            skin = findOrCreateSkin(slot, p.node, *sk);
        }
        const GpuMesh& gm = m_meshes[*mesh];
        Renderable out;
        out.mesh = *mesh;
        out.material = *mat;
        out.scene = slot;
        out.record = pending[i];
        out.cell = p.cell;
        out.hlod = p.hlod;
        out.skin = skin;
        // world * dequant: dequant = translate(posOffset) * scale(posScale)
        const float3x4 dequant{{gm.posScale.x, 0, 0, gm.posOffset.x},
                               {0, gm.posScale.y, 0, gm.posOffset.y},
                               {0, 0, gm.posScale.z, gm.posOffset.z}};
        if (skin != ~0u) {
            // Skinned vertices are dequantized before skinning. The instance root is applied last.
            out.world = dequant;
            out.normal = float3x4::identity();
            SkinInstance& si = m_skins[skin];
            if (gm.skinRadius > si.radius) si.radius = gm.skinRadius;
            if (!gm.skinned) {
                TE_LOG_WARN("renderer", "mesh %016llx khong co joints/weights nhung renderable skinned",
                            static_cast<unsigned long long>(p.mesh));
            }
        } else {
            out.world = sc.nodeWorld[p.node] * dequant;
            out.normal = normalMatrix(sc.nodeWorld[p.node]);
        }
        out.bounds = p.bounds;
        out.sky = (p.flags & SceneRenderableFlag_Sky) != 0;
        out.backdrop = out.sky && (p.flags & SceneRenderableFlag_Backdrop) != 0;
        out.lightmapST = p.lightmapST;
        if (skin == ~0u && !out.sky) {
            assignProbe(out);
        }
        sc.records[out.record].liveIndex = static_cast<u32>(m_renderables.size());
        m_renderables.pushBack(out);
        ++sc.renderables;
        pending.eraseSwap(i);
    }
}

void SceneRenderer::activateAll() {
    for (usize s = 0; s < m_scenes.size(); ++s) {
        Scene& sc = m_scenes[s];
        if (!sc.alive) {
            continue;
        }
        if (!sc.pending.empty()) {
            activateRenderables(sc, static_cast<u32>(s), sc.pending);
        }
        for (usize ci = 0; ci < sc.cells.size(); ++ci) {
            Cell& cell = sc.cells[ci];
            if (cell.detail && !cell.alwaysDetail) {
                if (!cell.pending.empty()) {
                    activateRenderables(sc, static_cast<u32>(s), cell.pending);
                }
                cell.showDetail = cell.pending.empty();
            }
            if (cell.proxyWanted && !cell.hlodPending.empty()) {
                activateRenderables(sc, static_cast<u32>(s), cell.hlodPending);
            }
        }
        updateCellReady(sc);
    }
    m_stats.renderables = static_cast<u32>(m_renderables.size());
}

void SceneRenderer::finishScenes() {
    for (usize s = 0; s < m_scenes.size(); ++s) {
        Scene& sc = m_scenes[s];
        if (!sc.alive || sc.ready || !sc.pending.empty() || !wantsResolved(sc.wantMeshes, sc.wantMaterials) ||
            !listResolved(sc.wantSkeletons, AssetType::Skeleton)) {
            continue;
        }
        sc.ready = true;
        m_stats.loadMs = sc.sw.elapsedMs();
        TE_LOG_INFO("renderer",
                    "scene %016llx san sang: %u renderable (%u bo), %u cell, %.0f ms | cache %u mesh, %u material, %u "
                    "texture (%u that bai), vb %.1f MB ib %.1f MB tex %.1f MB (%.1f MB 0 ref), %u frame tao GPU",
                    static_cast<unsigned long long>(sc.id), sc.renderables, sc.missing,
                    static_cast<u32>(sc.cells.size()), m_stats.loadMs, m_stats.meshes, m_stats.materials,
                    m_stats.textures, m_stats.loadFailed, static_cast<double>(m_stats.gpuVertexBytes) / 1e6,
                    static_cast<double>(m_stats.gpuIndexBytes) / 1e6, static_cast<double>(m_stats.gpuTextureBytes) / 1e6,
                    static_cast<double>(m_stats.gpuUnusedBytes) / 1e6, m_stats.loadFrames);
    }
}

void SceneRenderer::releaseSceneRefs(Scene& sc) {
    releaseLightBake(sc);
    releaseRefs(sc.wantMeshes, sc.wantMaterials);
    releaseList(sc.wantSkeletons, AssetType::Skeleton);
    releaseList(sc.wantAnimations, AssetType::Animation);
    releaseSkins(static_cast<u32>(&sc - m_scenes.data()));
    for (usize ci = 0; ci < sc.cells.size(); ++ci) {
        releaseRefs(sc.cells[ci].wantMeshes, sc.cells[ci].wantMaterials);
        releaseRefs(sc.cells[ci].hlodWantMeshes, sc.cells[ci].hlodWantMaterials);
        sc.cells[ci].pending.clear();
        sc.cells[ci].hlodPending.clear();
        sc.cells[ci].proxyWanted = false;
        sc.cells[ci].proxyReady = false;
    }
}

void SceneRenderer::eraseRenderable(usize index) {
    const Renderable& removed = m_renderables[index];
    m_scenes[removed.scene].records[removed.record].liveIndex = ~0u;
    m_renderables.eraseSwap(index);
    if (index < m_renderables.size()) {
        const Renderable& moved = m_renderables[index];
        m_scenes[moved.scene].records[moved.record].liveIndex = static_cast<u32>(index);
    }
}

void SceneRenderer::recomputeBounds() const noexcept {
    m_boundsDirty = false;
    m_sceneBounds = AABB();
    for (usize s = 0; s < m_scenes.size(); ++s) {
        if (m_scenes[s].alive) {
            m_sceneBounds.expand(m_scenes[s].bounds);
        }
    }
}

// ---------------------------------------------------------------------------
// Hot-reload
// ---------------------------------------------------------------------------
bool SceneRenderer::takeStale(AssetId id, AssetType type) {
    Requested* r = m_requested.find(id);
    if (!r || !r->stale) {
        return false;
    }
    r->stale = false;
    r->state = 1;
    enqueueLoad(id, type); // waiters giu nguyen: scene van dang cho ban moi
    return true;
}

void SceneRenderer::dropPendingMaterialRefs(const PendingMaterial& pm) {
    auto drop = [&](AssetId tid) {
        if (tid == kInvalidAssetId) {
            return;
        }
        if (const u32* i = m_textureIndex.find(tid)) {
            release(Kind::Texture, *i);
        } else if (Requested* r = m_requested.find(tid)) {
            if (r->state == 1 && r->waiters > 0) {
                --r->waiters;
            }
        }
    };
    forEachMaterialTexture(pm.header, drop);
}

// Bo muc cache cu khoi index (ban moi se duoc nap vao slot khac); 0 ref -> xoa ngay, con ref -> xoa khi ve 0 (LRU).
void SceneRenderer::detachCacheEntry(Kind k, AssetId id) {
    HashMap<AssetId, u32>& index = indexOf(k);
    const u32* p = index.find(id);
    if (!p) {
        return;
    }
    const u32 idx = *p;
    index.erase(id);
    ++m_stats.hotEvictions;
    CacheEntry& e = entry(k, idx);
    if (e.refs == 0) {
        evictEntry(k, idx);
    } else {
        TE_LOG_DEBUG("renderer", "hot-reload: muc %016llx con %u ref, xoa khi ve 0", static_cast<unsigned long long>(id),
                     e.refs);
    }
}

// Nap lai scene tai cho (giu handle): go renderable + ref, doc lai header scene, chon lai cell.
void SceneRenderer::reloadScene(u32 slot) {
    Scene& sc = m_scenes[slot];
    for (usize i = 0; i < m_renderables.size();) {
        if (m_renderables[i].scene == slot) {
            eraseRenderable(i);
        } else {
            ++i;
        }
    }
    releaseSceneRefs(sc);
    const u32 gen = sc.gen;
    const AssetId id = sc.id;
    const auto root = sc.root;
    const auto link = sc.link;
    const auto plan = sc.plan;
    const bool visible = sc.visible, controlled = sc.controlled, hideMesh = sc.hideMesh;
    const AssetId clip = sc.clip;
    const bool clipLoop = sc.clipLoop;
    const f32 clipSpeed = sc.clipSpeed, clipBlendSec = sc.clipBlendSec;
    sc = Scene();
    sc.gen = gen;
    sc.id = id;
    sc.root = root;
    sc.visible = visible;
    sc.hideMesh = hideMesh;
    sc.link = link;
    sc.link.linked = false;
    sc.plan = plan;
    sc.controlled = controlled;
    sc.clip = clip;
    sc.clipLoop = clipLoop;
    sc.clipSpeed = clipSpeed;
    sc.clipBlendSec = clipBlendSec;
    sc.alive = true;
    sc.sw.reset();
    ++m_stats.hotScenes;
    if (!parseScene(sc)) {
        TE_LOG_ERROR("renderer", "hot-reload: scene %016llx hong sau khi doi, go", static_cast<unsigned long long>(id));
        releaseSceneRefs(sc);
        sc.alive = false;
        sc.gen = (gen + 1u) & 0xFFFFu;
        if (sc.gen == 0) {
            sc.gen = 1;
        }
        --m_stats.scenes;
        return;
    }
    if (m_hasCam) {
        selectCells(sc, slot, m_camPos);
    }
}

void SceneRenderer::applyAssetChanges() {
    const Span<const AssetId> ch = m_res->changesSince(m_changeSerial);
    if (ch.empty()) {
        return;
    }
    m_changeSerial = m_res->changeSerial();
    HashMap<AssetId, u8> changed;
    for (usize i = 0; i < ch.size(); ++i) {
        if (!changed.contains(ch[i])) {
            changed.insert(ch[i], u8{1});
        }
    }
    // material dung texture doi -> cung doi (bind group giu texture cu)
    for (usize i = 0; i < m_materials.size(); ++i) {
        const GpuMaterial& m = m_materials[i];
        if (!m.alive || changed.contains(m.id)) {
            continue;
        }
        for (u32 t = 0; t < kMaterialTextureSlots; ++t) {
            if (m.textures[t] != ~0u && changed.contains(m_textures[m.textures[t]].id)) {
                changed.insert(m.id, u8{1});
                break;
            }
        }
    }
    for (usize i = 0; i < m_pendingMaterials.size(); ++i) {
        const PendingMaterial& pm = m_pendingMaterials[i];
        if (changed.contains(pm.id)) {
            continue;
        }
        bool hit = false;
        forEachMaterialTexture(pm.header, [&](AssetId t) { hit = hit || changed.contains(t); });
        if (hit) {
            changed.insert(pm.id, u8{1});
        }
    }
    // yeu cau dang nap -> ban ve la cu; da that bai -> cho thu lai (asset moi them vao pak)
    Vector<AssetId> failed;
    changed.forEach([&](const AssetId& id, const u8&) {
        if (Requested* r = m_requested.find(id)) {
            if (r->state == 2) {
                failed.pushBack(id);
            } else {
                r->stale = true;
            }
        }
    });
    for (usize i = 0; i < failed.size(); ++i) {
        m_requested.erase(failed[i]);
    }
    for (usize i = 0; i < m_loadQueue.size(); ++i) { // chua gui -> se doc ban moi, khong stale
        if (Requested* r = m_requested.find(m_loadQueue[i].id)) {
            r->stale = false;
        }
    }
    // scene bi anh huong: id scene doi, hoac record dung mesh/material doi (ke ca that bai truoc do)
    Vector<u32> affected;
    for (usize s = 0; s < m_scenes.size(); ++s) {
        const Scene& sc = m_scenes[s];
        if (!sc.alive) {
            continue;
        }
        bool hit = changed.contains(sc.id) || (sc.clip != kInvalidAssetId && changed.contains(sc.clip));
        for (AssetId id : sc.wantAnimations) hit |= changed.contains(id);
        for (usize r = 0; !hit && r < sc.records.size(); ++r) {
            hit = changed.contains(sc.records[r].mesh) || changed.contains(sc.records[r].material) ||
                  (sc.records[r].skeleton != kInvalidAssetId && changed.contains(sc.records[r].skeleton));
        }
        if (hit) {
            affected.pushBack(static_cast<u32>(s));
        }
    }
    for (usize i = 0; i < affected.size(); ++i) { // tha ref truoc de muc cu ve 0
        Scene& sc = m_scenes[affected[i]];
        for (usize r = 0; r < m_renderables.size();) {
            if (m_renderables[r].scene == affected[i]) {
                eraseRenderable(r);
            } else {
                ++r;
            }
        }
        releaseSceneRefs(sc);
        sc.pending.clear();
    }
    // bo muc cache cu: material truoc (tha texture), roi mesh, roi texture
    changed.forEach([&](const AssetId& id, const u8&) { detachCacheEntry(Kind::Material, id); });
    changed.forEach([&](const AssetId& id, const u8&) { detachCacheEntry(Kind::Mesh, id); });
    changed.forEach([&](const AssetId& id, const u8&) { detachCacheEntry(Kind::Texture, id); });
    changed.forEach([&](const AssetId& id, const u8&) { detachCacheEntry(Kind::Skeleton, id); });
    changed.forEach([&](const AssetId& id, const u8&) { detachCacheEntry(Kind::Animation, id); });
    for (usize i = 0; i < affected.size(); ++i) {
        reloadScene(affected[i]);
    }
    m_stats.hotAssets += static_cast<u32>(ch.size());
    m_stats.renderables = static_cast<u32>(m_renderables.size());
    recomputeBounds();
    cancelLoadsIfIdle();
    TE_LOG_INFO("renderer", "hot-reload: %u asset doi (%u ke ca material lien quan), nap lai %u scene, bo %u muc cache",
                static_cast<u32>(ch.size()), changed.size(), static_cast<u32>(affected.size()), m_stats.hotEvictions);
}

// Khong con scene nao -> bo moi yeu cau dang bay (ket qua khong ai dung).
void SceneRenderer::cancelLoadsIfIdle() {
    if (m_stats.scenes != 0) {
        return;
    }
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
    // pending material dang giu ref texture da tao -> tra lai
    for (usize i = 0; i < m_pendingMaterials.size(); ++i) {
        const MaterialHeader& mh = m_pendingMaterials[i].header;
        forEachMaterialTexture(mh, [&](AssetId tid) {
            if (tid == kInvalidAssetId) return;
            if (const u32* t = m_textureIndex.find(tid)) release(Kind::Texture, *t);
        });
    }
    m_pendingMaterials.clear();
    // giu muc "that bai" (khong yeu cau lai, khong lap canh bao); bo muc dang nap
    Vector<AssetId> loading(systemAllocator(), MemTag::Renderer);
    m_requested.forEach([&](const AssetId& id, const Requested& r) {
        if (r.state == 1) {
            loading.pushBack(id);
        }
    });
    for (usize i = 0; i < loading.size(); ++i) {
        m_requested.erase(loading[i]);
    }
}

SceneHandle SceneRenderer::addScene(AssetId sceneId) {
    return addScene(sceneId, float3x4::identity());
}

SceneHandle SceneRenderer::addScene(AssetId sceneId, const float3x4& root) {
    return addLoadedScene(sceneId, root, {});
}

void SceneRenderer::hideDriverMesh(SceneHandle h, bool hidden) {
    if (Scene* sc = sceneOf(h)) sc->hideMesh = hidden;
}

SceneHandle SceneRenderer::addLoadedScene(AssetId sceneId, const float3x4& root, Span<const u8> loaded) {
    TE_ASSERT(m_initialized);
    u32 slot = ~0u;
    for (usize i = 0; i < m_scenes.size(); ++i) {
        if (!m_scenes[i].alive) {
            slot = static_cast<u32>(i);
            break;
        }
    }
    if (slot == ~0u) {
        if (m_scenes.size() >= 0xFFFFu) {
            return SceneHandle{};
        }
        m_scenes.emplaceBack();
        slot = static_cast<u32>(m_scenes.size() - 1);
    }
    Scene& sc = m_scenes[slot];
    const u32 gen = sc.gen;
    sc = Scene();
    sc.gen = gen;
    sc.id = sceneId;
    sc.root = root;
    sc.sw.reset();
    m_nearReady = false;
    m_stats.loadNearReady = false;
    m_stats.loadNearMs = 0;
    sc.alive = true;
    if (!parseScene(sc, loaded)) {
        releaseSceneRefs(sc);
        sc.alive = false;
        cancelLoadsIfIdle();
        return SceneHandle{};
    }
    ++m_stats.scenes;
    recomputeBounds();
    if (m_hasCam) {
        selectCells(sc, slot, m_camPos);
    }
    TE_LOG_INFO("renderer",
                "scene %016llx: %u node, %u renderable, %u cell; muc scene %u renderable = %u mesh + %u material "
                "(hang cho %u asset, ngan sach %u KB/frame)",
                static_cast<unsigned long long>(sceneId), static_cast<u32>(sc.nodeWorld.size()),
                static_cast<u32>(sc.records.size()), static_cast<u32>(sc.cells.size()),
                static_cast<u32>(sc.pending.size()), static_cast<u32>(sc.wantMeshes.size()),
                static_cast<u32>(sc.wantMaterials.size()), static_cast<u32>(m_loadQueue.size()),
                m_cfg.uploadBudgetBytesPerFrame >> 10);
    return SceneHandle{(gen << 16) | (slot + 1u)};
}

void SceneRenderer::removeScene(SceneHandle h) {
    Scene* sc = sceneOf(h);
    if (!sc) {
        return;
    }
    const u32 slot = static_cast<u32>(sc - m_scenes.data());
    for (usize i = 0; i < m_renderables.size();) {
        if (m_renderables[i].scene == slot) {
            eraseRenderable(i);
        } else {
            ++i;
        }
    }
    releaseSceneRefs(*sc);
    sc->pending.clear();
    sc->records = Vector<PendingRenderable>(systemAllocator(), MemTag::Renderer);
    sc->cells = Vector<Cell>(systemAllocator(), MemTag::Renderer);
    sc->nodeWorld = Vector<float3x4>(systemAllocator(), MemTag::Renderer);
    sc->alive = false;
    sc->gen = (sc->gen + 1u) & 0xFFFFu;
    if (sc->gen == 0) {
        sc->gen = 1;
    }
    --m_stats.scenes;
    m_stats.renderables = static_cast<u32>(m_renderables.size());
    recomputeBounds();
    cancelLoadsIfIdle();
    if (m_cfg.gpuBudgetBytes) {
        evictToBudget(m_cfg.gpuBudgetBytes);
    }
}

bool SceneRenderer::requestScene(AssetId sceneId) {
    unloadScene();
    return addScene(sceneId).isValid();
}

bool SceneRenderer::loadScene(AssetId sceneId) {
    if (!requestScene(sceneId)) {
        return false;
    }
    waitScene();
    return true;
}

void SceneRenderer::unloadScene() {
    for (usize i = 0; i < m_scenes.size(); ++i) {
        if (m_scenes[i].alive) {
            removeScene(SceneHandle{(m_scenes[i].gen << 16) | (static_cast<u32>(i) + 1u)});
        }
    }
    m_items.clear();
    m_stats.loadTotal = m_stats.loadDone = m_stats.loadFailed = m_stats.loadFrames = 0;
    m_stats.loadMs = 0;
}

bool SceneRenderer::isSceneReady() const noexcept {
    if (m_stats.scenes == 0) {
        return false;
    }
    for (usize i = 0; i < m_scenes.size(); ++i) {
        if (m_scenes[i].alive && !m_scenes[i].ready) {
            return false;
        }
    }
    return true;
}

AssetId SceneRenderer::sceneId(SceneHandle h) const noexcept {
    const Scene* sc = sceneOf(h);
    return sc ? sc->id : kInvalidAssetId;
}

bool SceneRenderer::isSceneReady(SceneHandle h) const noexcept {
    const Scene* sc = sceneOf(h);
    return sc && sc->ready;
}

AABB SceneRenderer::sceneBounds(SceneHandle h) const noexcept {
    const Scene* sc = sceneOf(h);
    return sc ? sc->bounds : AABB();
}

AssetId SceneRenderer::sceneEnvironment(SceneHandle h) const noexcept {
    const Scene* sc = sceneOf(h);
    return sc ? sc->environment : kInvalidAssetId;
}

void SceneRenderer::update() {
    applyAssetChanges();
    if (m_stats.scenes == 0) {
        return;
    }
    if (m_hasCam) {
        for (usize s = 0; s < m_scenes.size(); ++s) {
            if (m_scenes[s].alive) {
                selectCells(m_scenes[s], static_cast<u32>(s), m_camPos);
            }
        }
    }
    updateLoadPriorities();
    pollLoads();
    pumpRequests();
    pumpDecodes(false);
    createReadyAssets(false);
    resolveMaterials();
    activateAll();
    updateSkins();
    finishScenes();
    updateNearReady();
    if (m_cfg.gpuBudgetBytes) {
        evictToBudget(m_cfg.gpuBudgetBytes);
    }
}

void SceneRenderer::waitScene() {
    JobSystem* jobs = m_res->jobs();
    while (m_stats.scenes != 0 && !isSceneReady()) {
        pumpRequests();
        m_res->waitLoads();
        pollLoads(); // blob -> decode pending
        pumpDecodes(true);
        if (jobs) {
            jobs->wait(m_decodeCounter);
        }
        pollLoads();
        createReadyAssets(true);
        resolveMaterials();
        activateAll();
        updateSkins();
        finishScenes();
        if (m_loadQueue.empty() && m_loads.empty() && m_decodes.empty() && m_ready.empty() && !isSceneReady()) {
            // Khong con gi dang bay ma scene chua xong -> loi logic (pending material cho texture khong den). Thoat.
            TE_LOG_ERROR("renderer", "waitScene: ket thuc som, %u pending material",
                         static_cast<u32>(m_pendingMaterials.size()));
            break;
        }
    }
    if (m_cfg.gpuBudgetBytes) {
        evictToBudget(m_cfg.gpuBudgetBytes);
    }
}

// Attribute pass mau/prepass (scene.vert): 0..10 co dinh, 13 uv1 / 14 color (mesh khong co -> tro vao offset hop le trong
// stride: uv0 / pos, shader khong doc), 15 lightmap ST (instance), 11/12 joints+weights o cuoi vertex (skinned).
static u32 sceneVertexAttributes(u32 vertexStride, u32 meshFlags, bool skinned, VertexAttribute out[16]) {
    const bool hasUv1 = (meshFlags & MeshFlag_HasUv1) != 0;
    const bool hasColor = (meshFlags & MeshFlag_HasColor) != 0;
    const VertexAttribute attrs[] = {
        {0, 0, Format::RGBA16_SNORM, 0},      {1, 0, Format::RG16_SNORM, 8},        {2, 0, Format::RG16_FLOAT_VERTEX, 12},
        {3, 1, Format::RGBA32_FLOAT, 0},      {4, 1, Format::RGBA32_FLOAT, 16},     {5, 1, Format::RGBA32_FLOAT, 32},
        {6, 1, Format::RGBA32_FLOAT, 48},     {7, 1, Format::RGBA32_FLOAT, 64},     {8, 1, Format::RGBA32_FLOAT, 80},
        {9, 1, Format::RGBA32_FLOAT, 96},     {10, 1, Format::RGBA32_FLOAT, 112}, // probe
        {13, 0, Format::RG16_FLOAT_VERTEX, hasUv1 ? meshUv1Offset(meshFlags) : 12u},
        {14, 0, Format::RGBA8_UNORM, hasColor ? meshColorOffset(meshFlags) : 0u},
        {15, 1, Format::RGBA32_FLOAT, 128}, // lightmap ST
        // skinned: joints + weights o cuoi vertex (stride - 8, stride - 4)
        {11, 0, Format::RGBA8_UINT, vertexStride >= 24 ? vertexStride - 8 : 16},
        {12, 0, Format::RGBA8_UNORM, vertexStride >= 24 ? vertexStride - 4 : 20},
    };
    // The skinned variant consumes joints and weights instead of the static UV1 and color.
    for (u32 i = 0; i < 11; ++i) out[i] = attrs[i];
    out[11] = attrs[skinned ? 14 : 11];
    out[12] = attrs[skinned ? 15 : 12];
    out[13] = attrs[13];
    return 14;
}

static u32 vertexLayoutKeyBits(u32 meshFlags) {
    return ((meshFlags & MeshFlag_HasUv1) ? 1u << 24 : 0u) | ((meshFlags & MeshFlag_HasColor) ? 1u << 25 : 0u);
}

PipelineHandle SceneRenderer::getPipeline(const GpuMaterial& mat, u32 vertexStride, u32 meshFlags, bool sky, bool skinned,
                                          bool prepassEqual) {
    PipelineKey key;
    const bool depthWrite = mat.depthWrite && !sky;
    const bool doubleSided = mat.doubleSided || sky;
    const u32 sampleBits = m_sampleCount >= 8 ? 3u : m_sampleCount >= 4 ? 2u : m_sampleCount >= 2 ? 1u : 0u;
    // Khong cutoff va khong blend -> scene_opaque.frag (khong discard: early-Z/LRZ tren GPU mobile)
    const bool opaqueFs = !mat.alphaTest && mat.tmpl != MaterialTemplate::AlphaBlend && mat.tmpl != MaterialTemplate::Additive &&
                          mat.tmpl != MaterialTemplate::Water;
    key.value = static_cast<u32>(mat.tmpl) | (doubleSided ? 1u << 8 : 0u) | (depthWrite ? 1u << 9 : 0u) |
                (sky ? 1u << 10 : 0u) | (skinned ? 1u << 11 : 0u) | (opaqueFs ? 1u << 12 : 0u) | (prepassEqual ? 1u << 13 : 0u) |
                (sampleBits << 14) | (vertexStride << 16) | vertexLayoutKeyBits(meshFlags);
    for (usize i = 0; i < m_pipelineKeys.size(); ++i) {
        if (m_pipelineKeys[i] == key) {
            return m_pipelines[i];
        }
    }
    const DeviceCaps& caps = m_dev->caps();
    const VertexBinding bindings[] = {{vertexStride, false}, {static_cast<u32>(sizeof(InstanceData)), true}};
    VertexAttribute attrs[16];
    const u32 attrCount = sceneVertexAttributes(vertexStride, meshFlags, skinned, attrs);
    const BindGroupLayoutHandle layouts[] = {m_frameLayout, m_materialLayout, m_skinLayout};
    ColorTargetState ct;
    ct.format = caps.swapchainFormat;
    switch (mat.tmpl) {
    case MaterialTemplate::AlphaBlend:
    case MaterialTemplate::Water:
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
    pd.vertex = skinned ? m_vsSkinned : m_vs;
    pd.fragment = opaqueFs ? m_fsOpaque : m_fs;
    pd.vertexBindings = Span<const VertexBinding>(bindings, 2);
    pd.vertexAttributes = Span<const VertexAttribute>(attrs, attrCount);
    pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(layouts, skinned ? 3u : 2u);
    pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
    pd.depthStencil.format = Format::D32_FLOAT;
    pd.depthStencil.depthTest = true;
    pd.depthStencil.depthWrite = depthWrite && !prepassEqual;
    pd.depthStencil.depthCompare = prepassEqual ? CompareOp::Equal : CompareOp::GreaterEqual; // sau prepass: chi pixel da ghi
    pd.cullMode = doubleSided ? CullMode::None : CullMode::Back;
    pd.frontFace = FrontFace::CCW;
    pd.sampleCount = m_sampleCount;
    pd.alphaToCoverage = m_sampleCount > 1 && mat.tmpl == MaterialTemplate::AlphaTest; // scene.frag xuat alpha lam sac quanh cutoff
    pd.debugName = prepassEqual ? "alpha_equal" : skinned ? "skinned" : materialTemplateName(mat.tmpl);
    const PipelineHandle pso = m_dev->createRenderPipeline(pd);
    if (!pso.isValid()) {
        TE_LOG_ERROR("renderer", "Khong tao duoc pipeline %s", pd.debugName);
    }
    m_pipelines.pushBack(pso);
    m_pipelineKeys.pushBack(key);
    m_stats.pipelines = static_cast<u32>(m_pipelines.size());
    return pso;
}

PipelineHandle SceneRenderer::getPrepassPipeline(const GpuMaterial& mat, u32 vertexStride, u32 meshFlags, bool skinned) {
    PipelineKey key;
    const bool doubleSided = mat.doubleSided;
    const u32 sampleBits = m_sampleCount >= 8 ? 3u : m_sampleCount >= 4 ? 2u : m_sampleCount >= 2 ? 1u : 0u;
    key.value = (3u << 12) | (doubleSided ? 1u << 8 : 0u) | (skinned ? 1u << 11 : 0u) | (sampleBits << 14) | (vertexStride << 16) |
                vertexLayoutKeyBits(meshFlags);
    for (usize i = 0; i < m_pipelineKeys.size(); ++i) {
        if (m_pipelineKeys[i] == key) {
            return m_pipelines[i];
        }
    }
    const DeviceCaps& caps = m_dev->caps();
    // Cung vertex shader + attribute + cull nhu pass mau -> depth trung khop (EQUAL)
    const VertexBinding bindings[] = {{vertexStride, false}, {static_cast<u32>(sizeof(InstanceData)), true}};
    VertexAttribute attrs[16];
    const u32 attrCount = sceneVertexAttributes(vertexStride, meshFlags, skinned, attrs);
    const BindGroupLayoutHandle layouts[] = {m_frameLayout, m_materialLayout, m_skinLayout};
    ColorTargetState ct;
    ct.format = caps.swapchainFormat;
    ct.writeMask = 0; // chi depth
    RenderPipelineDesc pd;
    pd.vertex = skinned ? m_vsSkinned : m_vs;
    pd.fragment = m_fsPrepass;
    pd.vertexBindings = Span<const VertexBinding>(bindings, 2);
    pd.vertexAttributes = Span<const VertexAttribute>(attrs, attrCount);
    pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(layouts, skinned ? 3u : 2u);
    pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
    pd.depthStencil.format = Format::D32_FLOAT;
    pd.depthStencil.depthTest = true;
    pd.depthStencil.depthWrite = true;
    pd.depthStencil.depthCompare = CompareOp::GreaterEqual;
    pd.cullMode = doubleSided ? CullMode::None : CullMode::Back;
    pd.frontFace = FrontFace::CCW;
    pd.sampleCount = m_sampleCount;
    pd.debugName = "alpha_prepass";
    const PipelineHandle pso = m_dev->createRenderPipeline(pd);
    if (!pso.isValid()) {
        TE_LOG_ERROR("renderer", "Khong tao duoc pipeline %s", pd.debugName);
    }
    m_pipelines.pushBack(pso);
    m_pipelineKeys.pushBack(key);
    m_stats.pipelines = static_cast<u32>(m_pipelines.size());
    return pso;
}

PipelineHandle SceneRenderer::getShadowPipeline(const GpuMaterial& mat, u32 vertexStride, bool skinned) {
    PipelineKey key;
    const bool alphaTest = mat.tmpl == MaterialTemplate::AlphaTest;
    key.value = (1u << 12) | (alphaTest ? 1u << 13 : 0u) | (skinned ? 1u << 11 : 0u) | (vertexStride << 16);
    for (usize i = 0; i < m_pipelineKeys.size(); ++i) {
        if (m_pipelineKeys[i] == key) {
            return m_pipelines[i];
        }
    }
    const VertexBinding bindings[] = {{vertexStride, false}, {static_cast<u32>(sizeof(InstanceData)), true}};
    const VertexAttribute attrs[] = {
        {0, 0, Format::RGBA16_SNORM, 0},  {2, 0, Format::RG16_FLOAT_VERTEX, 12},
        {3, 1, Format::RGBA32_FLOAT, 0},  {4, 1, Format::RGBA32_FLOAT, 16},     {5, 1, Format::RGBA32_FLOAT, 32},
        {11, 0, Format::RGBA8_UINT, vertexStride >= 24 ? vertexStride - 8 : 16},
        {12, 0, Format::RGBA8_UNORM, vertexStride >= 24 ? vertexStride - 4 : 20},
        {6, 1, Format::RGBA32_FLOAT, 48}, {7, 1, Format::RGBA32_FLOAT, 64},
        {8, 1, Format::RGBA32_FLOAT, 80}, {15, 1, Format::RGBA32_FLOAT, 128},
    };
    const BindGroupLayoutHandle layouts[] = {m_shadowLayout, m_materialLayout, m_skinLayout};
    RenderPipelineDesc pd;
    pd.vertex = skinned ? m_vsShadowSkinned : m_vsShadow;
    pd.fragment = m_fsShadow;
    pd.vertexBindings = Span<const VertexBinding>(bindings, 2);
    pd.vertexAttributes = Span<const VertexAttribute>(attrs, skinned ? 11u : 5u);
    pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(layouts, skinned ? 3u : 2u);
    pd.colorTargets = Span<const ColorTargetState>();
    pd.depthStencil.format = Format::D32_FLOAT;
    pd.depthStencil.depthTest = true;
    pd.depthStencil.depthWrite = true;
    pd.depthStencil.depthCompare = CompareOp::LessEqual; // depth chuan (gan = 0), clear 1
    pd.cullMode = CullMode::None; // 2 mat: la/vai 1 mat van do bong; normal offset + bias chong acne
    pd.frontFace = FrontFace::CCW;
    pd.debugName = skinned ? "shadow_skinned" : (alphaTest ? "shadow_alpha" : "shadow");
    const PipelineHandle pso = m_dev->createRenderPipeline(pd);
    if (!pso.isValid()) {
        TE_LOG_ERROR("renderer", "Khong tao duoc pipeline %s", pd.debugName);
    }
    m_pipelines.pushBack(pso);
    m_pipelineKeys.pushBack(key);
    m_stats.pipelines = static_cast<u32>(m_pipelines.size());
    return pso;
}

void SceneRenderer::ensureShadowAtlas(u32 res, u32 cascades) {
    res = res < 16 ? 16u : res > 4096 ? 4096u : res;
    cascades = cascades < 1 ? 1u : cascades > kMaxCascades ? kMaxCascades : cascades;
    if (m_shadowAtlas.isValid() && m_shadowAtlasRes == res && m_shadowAtlasCount == cascades) {
        return;
    }
    if (m_shadowAtlas.isValid()) {
        m_dev->destroyTexture(m_shadowAtlas); // backend xoa tre theo fence
    }
    TextureDesc td;
    td.width = res * cascades;
    td.height = res;
    td.format = Format::D32_FLOAT;
    td.usage = TextureUsage::RenderTarget | TextureUsage::Sampled;
    td.debugName = "shadow_atlas";
    m_shadowAtlas = m_dev->createTexture(td);
    m_shadowAtlasRes = res;
    m_shadowAtlasCount = cascades;
    markFrameGroupsDirty();
}

void SceneRenderer::markFrameGroupsDirty() {
    for (usize i = 0; i < m_slots.size(); ++i) {
        m_slots[i].frameGroupDirty = true;
    }
}

void SceneRenderer::refreshFrameGroup(FrameSlot& slot) {
    if (!slot.frameGroupDirty) {
        return;
    }
    slot.frameGroupDirty = false;
    if (slot.frameGroup.isValid()) {
        m_dev->destroyBindGroup(slot.frameGroup); // slot nay da qua fence (framesInFlight) -> an toan
    }
    TextureHandle staticTex = m_noShadowTexture;
    if (m_staticScene != ~0u && m_staticScene < m_scenes.size() && m_scenes[m_staticScene].shadowTex.isValid()) {
        staticTex = m_scenes[m_staticScene].shadowTex;
    }
    BindGroupEntry e[5];
    e[0].binding = 0;
    e[0].buffer = slot.frameUbo;
    e[0].bufferRange = sizeof(FrameUbo);
    e[1].binding = 1;
    e[1].texture = staticTex;
    e[2].binding = 2;
    e[2].sampler = m_staticSampler;
    e[3].binding = 3;
    e[3].texture = m_shadowAtlas;
    e[4].binding = 4;
    e[4].sampler = m_shadowSampler;
    BindGroupDesc gd;
    gd.layout = m_frameLayout;
    gd.entries = Span<const BindGroupEntry>(e, 5);
    gd.debugName = "scene_frame";
    slot.frameGroup = m_dev->createBindGroup(gd);
}

void SceneRenderer::loadLightBake(Scene& sc, AssetId id) {
    Vector<u8> blob(systemAllocator(), MemTag::Renderer);
    if (!m_res->loadBlob(id, blob, AssetType::LightBake)) {
        TE_LOG_WARN("renderer", "scene %016llx: khong nap duoc light bake %016llx", static_cast<unsigned long long>(sc.id),
                    static_cast<unsigned long long>(id));
        return;
    }
    const LightBakeView lv = LightBakeView::parse(blob.span());
    if (!lv.valid()) {
        TE_LOG_WARN("renderer", "light bake %016llx hong", static_cast<unsigned long long>(id));
        return;
    }
    if (lv.hasShadow()) {
        TextureDesc td;
        td.width = lv.header->shadowWidth;
        td.height = lv.header->shadowHeight;
        td.format = Format::RG8_UNORM;
        td.usage = TextureUsage::Sampled | TextureUsage::TransferDst;
        td.debugName = "static_shadow";
        sc.shadowTex = m_dev->createTexture(td);
        if (sc.shadowTex.isValid()) {
            const Span<const u8> px = lv.shadow();
            BufferDesc bd;
            bd.size = px.size();
            bd.usage = BufferUsage::TransferSrc;
            bd.memory = MemoryUsage::CpuToGpu;
            bd.debugName = "static_shadow_staging";
            PendingUpload up;
            up.staging = m_dev->createBuffer(bd, px);
            up.texture = sc.shadowTex;
            up.mipCount = 1;
            up.mipOffset[0] = 0;
            m_uploads.pushBack(up);
        }
    }
    sc.bake = static_cast<Vector<u8>&&>(blob);
    sc.hasBake = true;
    markFrameGroupsDirty();
    TE_LOG_INFO("renderer", "light bake: bong %ux%u (texel %.2f m), %u probe (%ux%u, buoc %.0f m)", lv.header->shadowWidth,
                lv.header->shadowHeight, static_cast<f64>(lv.header->texelSize), lv.header->probeCount, lv.header->gridX,
                lv.header->gridZ, static_cast<f64>(lv.header->probeSpacing));
}

void SceneRenderer::releaseLightBake(Scene& sc) {
    if (sc.shadowTex.isValid()) {
        m_dev->destroyTexture(sc.shadowTex);
        sc.shadowTex = TextureHandle{};
    }
    if (sc.hasBake) {
        sc.bake.clear();
        sc.hasBake = false;
        if (m_staticScene == static_cast<u32>(&sc - m_scenes.data())) {
            m_staticScene = ~0u;
        }
        markFrameGroupsDirty();
    }
}

bool SceneRenderer::sampleProbe(const float3& p, float4& probe0, float4& probe1) const noexcept {
    for (usize i = 0; i < m_scenes.size(); ++i) {
        const Scene& sc = m_scenes[i];
        if (!sc.alive || !sc.hasBake) continue;
        const LightBakeView lv = LightBakeView::parse(sc.bake.span());
        if (!lv.valid() || !lv.header->probeCount) continue;
        const AABB& b = lv.header->bounds;
        if (p.x < b.min.x - 4.0f || p.x > b.max.x + 4.0f || p.z < b.min.z - 4.0f || p.z > b.max.z + 4.0f) continue;
        f32 sh[12];
        f32 sky = 1.0f;
        if (!lv.sample(p, sh, sky)) continue;
        const float3 up = LightBakeView::evalSh(sh, float3(0.0f, 1.0f, 0.0f));
        const float3 dn = LightBakeView::evalSh(sh, float3(0.0f, -1.0f, 0.0f));
        // probe tren mat dat: huong xuong = bounce tu dat; chuan hoa de troi thoang -> len = 1 (nhu hemisphere cu)
        probe0 = float4(min(up.x, 1.5f), min(up.y, 1.5f), min(up.z, 1.5f), sky);
        const f32 k = 1.0f / 0.35f; // bounce mac dinh cua cooker -> dat thoang = 1
        probe1 = float4(min(dn.x * k, 1.5f), min(dn.y * k, 1.5f), min(dn.z * k, 1.5f), 1.0f);
        return true;
    }
    return false;
}

void SceneRenderer::assignProbe(Renderable& r) noexcept {
    const float3 c = r.bounds.isValid() ? r.bounds.center() : r.world.translation();
    float3 q = c;
    if (r.bounds.isValid()) {
        q.y = r.bounds.min.y + min(1.2f, r.bounds.size().y * 0.5f); // gan chan (probe o 1,2 m tren dat)
    }
    if (!sampleProbe(q, r.probe0, r.probe1)) {
        r.probe0 = float4(0, 0, 0, 0);
        r.probe1 = float4(0, 0, 0, 0);
    }
}

bool SceneRenderer::renderableActive(const Renderable& r) const noexcept {
    if (!m_scenes[r.scene].drawable()) return false;
    if (r.skin != ~0u && m_skins[r.skin].hidden) return false;
    if (r.cell == ~0u) return true;
    const Cell& cell = m_scenes[r.scene].cells[r.cell];
    if (cell.covered || !cell.pvsVisible) return false;
    if (r.hlod) {
        return cell.level > 0 ? (cell.proxyMode || !cell.contentReady) : (cell.proxyMode || !cell.showDetail);
    }
    return cell.showDetail || cell.alwaysDetail;
}

void SceneRenderer::buildCascades(const SceneCamera& cam, const SceneLighting& light, u32 count, u32 res,
                                  float4x4* viewProj, f32* texelWorld) {
    const float3 L = normalize(light.lightDir);
    const float4 r2 = cam.view.row(2);
    const float3 forward = normalize(float3(-r2.x, -r2.y, -r2.z));
    const float3 up = std::fabs(L.y) > 0.99f ? float3(0.0f, 0.0f, 1.0f) : float3(0.0f, 1.0f, 0.0f);
    const f32 radii[kMaxCascades] = {g_cvShadowDist.get() > 1.0f ? g_cvShadowDist.get() : 1.0f,
                                     g_cvShadowDist2.get() > 1.0f ? g_cvShadowDist2.get() : 1.0f};
    constexpr f32 kBack = 100.0f; // caster toi da 100 m ve phia mat troi
    for (u32 k = 0; k < count; ++k) {
        const f32 r = radii[k];
        const float3 center = cam.position + forward * (r * 0.5f);
        const float4x4 view = float4x4::lookAt(center + L * (r + kBack), center, up);
        const f32 texel = 2.0f * r / static_cast<f32>(res);
        // snap mep cua so theo texel trong khong gian anh sang (goc the gioi lam moc) -> bong khong rung khi camera di
        const float3 o = transformPoint(view, float3(0.0f, 0.0f, 0.0f));
        const f32 l = -r + std::fmod(std::fmod(o.x + r, texel) + texel, texel);
        const f32 b = -r + std::fmod(std::fmod(o.y + r, texel) + texel, texel);
        viewProj[k] = float4x4::orthographic(l, l + 2.0f * r, b, b + 2.0f * r, 0.0f, 2.0f * (r + kBack)) * view;
        texelWorld[k] = texel;
    }
}

void SceneRenderer::collectCasters(const SceneCamera& cam, const float4x4& viewProj, bool statics,
                                   Vector<CasterItem>& out) {
    out.clear();
    Plane planes[6];
    extractFrustum(viewProj, planes);
    const f32 tanHalf = cam.tanHalfFovY > 1e-4f ? cam.tanHalfFovY : 0.5f;
    for (usize i = 0; i < m_renderables.size(); ++i) {
        const Renderable& r = m_renderables[i];
        if (r.sky || !r.bounds.isValid()) continue;
        const Scene& sc = m_scenes[r.scene];
        if (!sc.alive || (!sc.dynamic && !statics)) continue;
        if (!renderableActive(r) || !aabbInFrustum(planes, r.bounds)) continue;
        const GpuMesh& gm = m_meshes[r.mesh];
        u32 lod = 0;
        if (gm.lodCount > 1) {
            const f32 dist = length(r.bounds.center() - cam.position);
            const f32 radius = length(r.bounds.extents());
            const f32 screen = dist > 1e-3f ? radius / (dist * tanHalf) : 10.0f;
            while (lod + 1 < gm.lodCount && screen < gm.lods[lod].screenSize) {
                ++lod;
            }
        }
        out.pushBack(CasterItem{static_cast<u32>(i), lod});
    }
    std::sort(out.data(), out.data() + out.size(), [this](const CasterItem& a, const CasterItem& b) {
        const Renderable& ra = m_renderables[a.renderable];
        const Renderable& rb = m_renderables[b.renderable];
        if (ra.material != rb.material) return ra.material < rb.material;
        if (ra.mesh != rb.mesh) return ra.mesh < rb.mesh;
        return a.lod < b.lod;
    });
}

void SceneRenderer::destroyGpuResources() {
    for (usize i = 0; i < m_uploads.size(); ++i) {
        m_dev->destroyBuffer(m_uploads[i].staging);
    }
    m_uploads.clear();
    for (usize i = 0; i < m_materials.size(); ++i) {
        if (m_materials[i].alive) {
            m_dev->destroyBindGroup(m_materials[i].group);
            m_dev->destroyBuffer(m_materials[i].ubo);
        }
    }
    for (usize i = 0; i < m_meshes.size(); ++i) {
        if (m_meshes[i].alive) {
            m_dev->destroyBuffer(m_meshes[i].vb);
            m_dev->destroyBuffer(m_meshes[i].ib);
        }
    }
    for (usize i = 0; i < m_textures.size(); ++i) {
        if (m_textures[i].alive) {
            m_dev->destroyTexture(m_textures[i].tex);
        }
    }
    for (usize i = 0; i < m_pipelines.size(); ++i) {
        m_dev->destroyPipeline(m_pipelines[i]);
    }
    m_materials.clear();
    m_meshes.clear();
    m_textures.clear();
    m_skeletons.clear();
    m_animations.clear();
    m_skins.clear();
    m_freeMaterials.clear();
    m_freeMeshes.clear();
    m_freeTextures.clear();
    m_freeSkeletons.clear();
    m_freeAnimations.clear();
    m_freeSkins.clear();
    m_unused.clear();
    m_pipelines.clear();
    m_pipelineKeys.clear();
    m_materialIndex.clear();
    m_meshIndex.clear();
    m_textureIndex.clear();
    m_skeletonIndex.clear();
    m_animationIndex.clear();
    m_scenes.clear();
    m_renderables.clear();
    m_sceneBounds = AABB();
    m_stats = SceneRenderStats{};
}

// ---------------------------------------------------------------------------
// Skinning: skin instance (scene, node) -> pose -> palette
// ---------------------------------------------------------------------------
u32 SceneRenderer::findOrCreateSkin(u32 slot, u32 node, u32 skeletonIdx) {
    for (usize i = 0; i < m_skins.size(); ++i) {
        const SkinInstance& s = m_skins[i];
        if (s.alive && s.scene == slot && s.node == node && s.skeleton == skeletonIdx) {
            return static_cast<u32>(i);
        }
    }
    const u32 idx = allocSlot(m_skins, m_freeSkins);
    SkinInstance& s = m_skins[idx];
    s.alive = true;
    s.scene = slot;
    s.node = node;
    s.skeleton = skeletonIdx;
    m_scenes[slot].skinIndices.pushBack(idx);
    s.world = m_scenes[slot].root;
    s.animSerial = m_scenes[slot].animSerial - 1u; // khac -> updateSkins nhan clip cua scene ngay
    ++m_stats.skins;
    return idx;
}

void SceneRenderer::releaseSkins(u32 slot) {
    m_scenes[slot].skinIndices.clear();
    for (usize i = 0; i < m_skins.size(); ++i) {
        SkinInstance& s = m_skins[i];
        if (s.alive && s.scene == slot) {
            ++m_skeletonRevision;
            s = SkinInstance{};
            m_freeSkins.pushBack(static_cast<u32>(i));
            --m_stats.skins;
        }
    }
}

void SceneRenderer::playAnimation(SceneHandle h, AssetId clip, bool loop, f32 speed, f32 blendSec) {
    Scene* sc = sceneOf(h);
    if (!sc) {
        return;
    }
    releaseList(sc->wantAnimations, AssetType::Animation);
    sc->controlled = false;
    sc->clip = clip;
    sc->clipLoop = loop;
    sc->clipSpeed = speed;
    sc->clipBlendSec = blendSec;
    ++sc->animSerial;
    if (clip != kInvalidAssetId) {
        want(sc->wantAnimations, clip, AssetType::Animation);
    }
}

void SceneRenderer::selectVisibleSkins() {
    // r.maxSkins (tier Low 48): chi N skin gan camera nhat duoc animate/ve; con lai hidden (renderableActive -> false
    // cho ca pass chinh va bong). Khoang cach tinh tu hop joint frame truoc (hoac goc instance khi chua co pose).
    const i32 cap = g_cvMaxSkins.get();
    u32 alive = 0;
    for (SkinInstance& s : m_skins) {
        s.hidden = false;
        if (s.alive && !m_scenes[s.scene].link.driver.isValid() && m_scenes[s.scene].visible) ++alive;
    }
    if (cap <= 0 || !m_hasCam || alive <= static_cast<u32>(cap)) return;
    m_skinDist.resize(m_skins.size());
    m_skinOrder.clear();
    for (usize i = 0; i < m_skins.size(); ++i) {
        const SkinInstance& s = m_skins[i];
        if (!s.alive || m_scenes[s.scene].link.driver.isValid() || !m_scenes[s.scene].visible) continue;
        const float3 q = s.bounds.isValid() ? min(max(m_camPos, s.bounds.min), s.bounds.max) : s.world.translation();
        m_skinDist[i] = lengthSq(q - m_camPos);
        m_skinOrder.pushBack(static_cast<u32>(i));
    }
    u32* begin = m_skinOrder.data();
    u32* nth = begin + cap;
    u32* end = begin + m_skinOrder.size();
    std::nth_element(begin, nth, end, [this](u32 a, u32 b) { return m_skinDist[a] < m_skinDist[b]; });
    for (u32* it = nth; it != end; ++it) m_skins[*it].hidden = true;
}

void SceneRenderer::updateSkins() {
    m_stats.sharedPoses = m_stats.boneLod = 0;
    if (m_skins.empty()) {
        m_stats.skinsAnimated = m_stats.skinsLod = m_stats.skinsFrozen = m_stats.skinsHidden = 0;
        m_stats.animMs = 0;
        return;
    }
    Stopwatch sw;
    u32 animated = 0, lodSkipped = 0, frozen = 0, hidden = 0;
    ++m_skinFrame;
    m_poseCache.clear();
    selectVisibleSkins();
    const u32 lodInterval = m_cfg.animLodInterval > 1 ? m_cfg.animLodInterval : 1u;
    for (usize i = 0; i < m_skins.size(); ++i) {
        SkinInstance& s = m_skins[i];
        s.paletteOffset = ~0u;
        s.probeReady = false;
        s.sharedWith = ~0u;
        if (!s.alive || m_scenes[s.scene].link.driver.isValid() || !m_scenes[s.scene].visible) continue;
        if (s.hidden) {
            ++hidden;
            s.pendingDt += m_dt; // khi hien lai, lay mau bu thoi gian da troi (nhu anim LOD)
            continue;
        }
        const Scene& sc = m_scenes[s.scene];
        if (!sc.alive || s.skeleton >= m_skeletons.size() || !m_skeletons[s.skeleton].alive) continue;
        const SkeletonView skel = SkeletonView::parse(m_skeletons[s.skeleton].blob.span());
        if (!skel.valid()) continue;
        const u32 n = skel.jointCount();
        const bool fresh = s.pose.size() != n;
        const bool distant = m_hasCam && m_cfg.animLodDistance > 0 &&
            distance(s.world.translation(), m_camPos) > m_cfg.animLodDistance;
        // anim LOD: da co pose + khong doi clip -> xa thi thua frame, rat xa thi dung
        if (!fresh && m_hasCam && s.animSerial == sc.animSerial && s.blendT >= 1.0f) {
            const float3 q = s.bounds.isValid() ? min(max(m_camPos, s.bounds.min), s.bounds.max) : s.world.translation();
            const f32 d = distance(q, m_camPos);
            if (m_cfg.animFreezeDistance > 0.0f && d > m_cfg.animFreezeDistance) {
                ++frozen;
                continue;
            }
            if (d > m_cfg.animLodDistance && lodInterval > 1 && (m_skinFrame + static_cast<u32>(i)) % lodInterval != 0) {
                s.pendingDt += m_dt;
                ++lodSkipped;
                continue;
            }
        }
        if (fresh) {
            s.pose.resize(n);
            s.prevPose.resize(n);
            s.model.resize(n);
            s.palette.resize(n);
            animation::bindPose(skel, s.pose.span());
        }
        if (s.animSerial != sc.animSerial) { // doi clip: blend tu pose hien tai
            s.animSerial = sc.animSerial;
            s.clipId = sc.clip;
            s.loop = sc.clipLoop;
            s.speed = sc.clipSpeed;
            s.blendSec = sc.clipBlendSec;
            s.clipIndex = ~0u;
            s.trackMap.clear();
            s.time = 0.0f;
            if (!fresh && s.blendSec > 0.0f) {
                for (u32 j = 0; j < n; ++j) s.prevPose[j] = s.pose[j];
                s.blendT = 0.0f;
            } else {
                s.blendT = 1.0f;
            }
        }
        if (!sc.controlled && s.clipId != kInvalidAssetId && s.clipIndex == ~0u) {
            if (const u32* ci = m_animationIndex.find(s.clipId)) {
                const AnimationView clip = AnimationView::parse(m_animations[*ci].blob.span());
                if (clip.valid()) {
                    s.clipIndex = *ci;
                    animation::buildTrackMap(clip, skel, s.trackMap);
                    s.reducedMap.resize(s.trackMap.size());
                    for (usize t = 0; t < s.trackMap.size(); ++t) {
                        const u16 j = s.trackMap[t];
                        s.reducedMap[t] = j;
                        if (j >= n) continue;
                        // Secondary joints keep their local bind transform and follow their parent at distance.
                        const auto offset = skel.joints()[j].nameOffset;
                        const char* name = skel.jointName(skel.joints()[j]);
                        if (offset >= skel.header->stringsSize || !std::memchr(name, 0, skel.header->stringsSize - offset)) continue;
                        if (std::strstr(name, "Finger") || std::strstr(name, "Hair") || std::strstr(name, "Cloth") ||
                            std::strstr(name, "QunBai")) s.reducedMap[t] = kSkeletonNoParent;
                    }
                }
            }
        }
        s.time += (m_dt + s.pendingDt) * s.speed;
        s.pendingDt = 0.0f;
        animation::bindPose(skel, s.pose.span());
        if (sc.controlled) {
            samplePlan(s, skel, sc.plan, animated);
        } else if (s.clipIndex != ~0u && m_animations[s.clipIndex].alive) {
            const AnimationView clip = AnimationView::parse(m_animations[s.clipIndex].blob.span());
            if (clip.valid()) {
                s.sampledTime = animation::wrapTime(s.time, clip.header->duration, s.loop);
                s.reduced = distant && !sc.link.driver.isValid();
                if (s.reduced) ++m_stats.boneLod;
                if (s.blendT >= 1.0f) {
                    const u64 key = hashCombine(hashCombine(s.clipId, s.skeleton), hashBytes(&s.sampledTime, sizeof(f32)));
                    if (const auto* other = m_poseCache.find(key)) {
                        const auto& src = m_skins[*other];
                        if (src.clipId == s.clipId && src.skeleton == s.skeleton && src.sampledTime == s.sampledTime &&
                            src.reduced == s.reduced) {
                            s.sharedWith = *other;
                            std::memcpy(s.pose.data(), src.pose.data(), n * sizeof(animation::JointPose));
                            std::memcpy(s.model.data(), src.model.data(), n * sizeof(float3x4));
                            std::memcpy(s.palette.data(), src.palette.data(), n * sizeof(float3x4));
                            ++m_stats.sharedPoses;
                        }
                    } else m_poseCache.insert(key, static_cast<u32>(i));
                }
                if (s.sharedWith == ~0u)
                    animation::sampleClip(clip, s.reduced ? s.reducedMap.span() : s.trackMap.span(), s.sampledTime, s.pose.span());
                ++animated;
            }
        } else if (s.clipId != kInvalidAssetId) {
            s.clipIndex = ~0u; // clip bi xoa (hot-reload) -> cho ban moi
        }
        if (s.blendT < 1.0f) {
            s.blendT = s.blendSec > 0.0f ? s.blendT + m_dt / s.blendSec : 1.0f;
            if (s.blendT >= 1.0f) {
                s.blendT = 1.0f;
            } else {
                animation::blendPose(s.prevPose.span(), s.pose.span(), s.blendT, s.pose.span());
            }
        }
        if (s.sharedWith == ~0u) {
            animation::computeModel(skel, s.pose.span(), s.model.span());
            animation::computePalette(skel, kIdentity3x4, s.model.span(), s.palette.span());
        }
        s.bounds = animation::jointBounds(s.world, s.model.span(), s.radius);
    }
    updateAttachments();
    for (usize i = 0; i < m_renderables.size(); ++i) {
        Renderable& r = m_renderables[i];
        if (r.skin != ~0u && m_skins[r.skin].bounds.isValid()) {
            r.bounds = m_skins[r.skin].bounds;
        }
    }
    m_stats.skinsAnimated = animated;
    m_stats.skinsLod = lodSkipped;
    m_stats.skinsFrozen = frozen;
    m_stats.skinsHidden = hidden;
    m_stats.animMs = sw.elapsedMs();
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------
void SceneRenderer::cullAndSort(const SceneCamera& cam, const float4x4& viewProj) {
    Plane planes[6];
    extractFrustum(viewProj, planes);
    for (u32 i = 0; i < 6; ++i) {
        m_frustum[i] = float4(planes[i].n.x, planes[i].n.y, planes[i].n.z, planes[i].d);
    }
    m_items.clear();
    for (u32 l = 0; l < kMeshMaxLods; ++l) {
        m_stats.lodHistogram[l] = 0;
    }
    const f32 tanHalf = cam.tanHalfFovY > 1e-4f ? cam.tanHalfFovY : 0.5f;
    // cell: frustum theo khoi + chon chi tiet/proxy
    u32 cellsTotal = 0, cellsDetail = 0, cellsLoading = 0, cellsVisible = 0, hlodVisible = 0;
    u32 cellGroups = 0, cellsCovered = 0, cellsPvs = 0;
    const f32 viewDist = g_cvViewDistance.get();
    u32 viewCulled = 0;
    const u32 drawMask = static_cast<u32>(g_cvDrawMask.get());
    u32 maskCulled = 0;
    const f32 lodBias = g_cvLodBias.get() > 0.1f ? g_cvLodBias.get() : 0.1f;
    auto masked = [&](const Renderable& r, const GpuMaterial& mat) {
        if (drawMask == 0xFFFFu) return false;
        u32 bits = r.sky ? 16u : (1u << mat.sortClass);
        if (r.skin != ~0u) bits |= 32u;
        if (mat.splat) bits |= 64u;
        if (r.cell != ~0u) bits |= r.hlod ? 256u : 512u;
        return (bits & drawMask) != bits;
    };
    for (usize s = 0; s < m_scenes.size(); ++s) {
        Scene& sc = m_scenes[s];
        if (!sc.alive) continue;
        for (usize ci = 0; ci < sc.cells.size(); ++ci) {
            Cell& cell = sc.cells[ci];
            if (cell.alwaysDetail && cell.level == 0 && cell.global) {
                cell.visible = true;
                continue;
            }
            cell.visible = !cell.covered && cell.pvsVisible && aabbInFrustum(planes, cell.bounds);
            if (cell.visible && viewDist > 0.0f) {
                const float3 p = min(max(cam.position, cell.bounds.min), cell.bounds.max);
                cell.visible = distance(p, cam.position) <= viewDist;
            }
            if (cell.level > 0) {
                cellGroups += cell.alwaysDetail ? 0u : 1u;
                continue;
            }
            if (cell.alwaysDetail) {
                continue; // cell level 0 khong proxy: nhu Global (nhung van cull theo hop + PVS)
            }
            ++cellsTotal;
            cellsVisible += cell.visible ? 1u : 0u;
            cellsDetail += cell.detail ? 1u : 0u;
            cellsLoading += (cell.detail && !cell.showDetail) ? 1u : 0u;
            cellsCovered += cell.covered ? 1u : 0u;
            cellsPvs += cell.pvsVisible ? 0u : 1u;
        }
    }
    m_stats.cells = cellsTotal;
    m_stats.cellsDetail = cellsDetail;
    m_stats.cellsLoading = cellsLoading;
    m_stats.cellsBudgetCut = m_cellsBudgetCut;
    m_cellsBudgetCut = 0;
    m_stats.viewCulled = viewCulled;
    m_stats.cellsVisible = cellsVisible;
    m_stats.cellGroups = cellGroups;
    m_stats.cellsCovered = cellsCovered;
    m_stats.cellsPvsCulled = cellsPvs;
    for (usize i = 0; i < m_renderables.size(); ++i) {
        const Renderable& r = m_renderables[i];
        if (r.cell != ~0u) {
            const Cell& cell = m_scenes[r.scene].cells[r.cell];
            if (!cell.visible) {
                continue; // ngoai frustum / PVS khong thay / bi cell nhom che
            }
            if (r.hlod) {
                // proxy: cell dang proxy, hoac noi dung ben duoi (chi tiet / con) chua hien du -> che tam
                const bool draw = cell.level > 0 ? (cell.proxyMode || !cell.contentReady)
                                                 : (cell.proxyMode || !cell.showDetail);
                if (!draw) continue;
                ++hlodVisible;
            } else if (!cell.showDetail && !cell.alwaysDetail) {
                continue; // chi tiet chua du (dang nap) -> proxy ve thay
            }
        }
        if (!m_scenes[r.scene].drawable()) continue;
        if (r.skin != ~0u && m_skins[r.skin].hidden) continue; // r.maxSkins
        const GpuMesh& gm = m_meshes[r.mesh];
        const GpuMaterial& mat = m_materials[r.material];
        if (masked(r, mat)) {
            ++maskCulled;
            continue;
        }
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
        if (viewDist > 0.0f) {
            const float3 p = min(max(cam.position, r.bounds.min), r.bounds.max);
            if (distance(p, cam.position) > viewDist) {
                ++viewCulled;
                continue;
            }
        }
        const f32 dist = length(r.bounds.center() - cam.position);
        u32 lod = 0;
        if (gm.lodCount > 1) {
            const f32 radius = length(r.bounds.extents());
            const f32 screen = dist > 1e-3f ? radius / (dist * tanHalf) : 10.0f;
            while (lod + 1 < gm.lodCount && screen < gm.lods[lod].screenSize * lodBias) {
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
            // opaque/alpha test/unlit: gan -> xa theo o 8 m (early-Z/LRZ loai pixel bi che), trong o gom material/mesh.
            // Vat lon (terrain cell, tuong dai) cong nua ban kinh -> ve sau vat nho gan hon, pixel bi nha/cay che khong shade.
            const f32 order = dist + 0.5f * length(r.bounds.extents());
            const u64 bucket = static_cast<u64>(min(order * (1.0f / 8.0f), 255.0f));
            key |= (bucket << 54) | (static_cast<u64>(r.material & 0xFFFFu) << 38) | (static_cast<u64>(r.mesh & 0xFFFFu) << 22) |
                   (static_cast<u64>(lod) << 20);
        }
        m_items.pushBack(DrawItem{key, static_cast<u32>(i), lod});
    }
    std::sort(m_items.data(), m_items.data() + m_items.size(),
              [](const DrawItem& a, const DrawItem& b) { return a.key < b.key; });
    m_stats.visible = static_cast<u32>(m_items.size());
    m_stats.hlodVisible = hlodVisible;
    m_stats.maskCulled = maskCulled;
}

u32 SceneRenderer::msaaSampleCount(const DeviceCaps& caps) noexcept {
    const i32 v = g_cvMsaa.get();
    u32 n = v >= 8 ? 8u : v >= 4 ? 4u : v >= 2 ? 2u : 1u;
    const u32 cap = caps.maxSampleCount >= 8 ? 8u : caps.maxSampleCount >= 4 ? 4u : caps.maxSampleCount >= 2 ? 2u : 1u;
    if (n > cap) n = cap;
    return n;
}

void SceneRenderer::render(const SceneRenderTarget& rt, const SceneCamera& cam, const SceneLighting& light,
                           f32 timeSec) {
    TE_ASSERT(m_initialized);
    m_camPos = cam.position;
    m_hasCam = true;
    m_dt = m_hasTime ? (timeSec > m_time ? (timeSec - m_time < 0.1f ? timeSec - m_time : 0.1f) : 0.0f) : 0.0f;
    m_time = timeSec;
    m_hasTime = true;
    update(); // chon cell theo camera + bom loader async: tao GPU theo ngan sach, renderable moi hien tu frame nay
    Device* dev = m_dev;
    FrameSlot& slot = m_slots[m_slot];
    const float4x4 viewProj = rt.preRotation * cam.proj * cam.view;
    m_sampleCount = rt.sampleCount > 1 && rt.msaaColor.isValid() ? rt.sampleCount : 1u;
    m_stats.msaa = m_sampleCount;

    Stopwatch sw;
    cullAndSort(cam, cam.proj * cam.view); // cull theo frustum chua xoay (xoay chi doi huong man hinh)
    m_stats.cullMs = sw.elapsedMs();
    sw.reset();

    // --- bong: che do + atlas + scene cap bong tinh ---
    const i32 shadowMode = g_cvShadow.get() < 0 ? 0 : g_cvShadow.get() > 2 ? 2 : g_cvShadow.get();
    const u32 cascadeCount = static_cast<u32>(shadowMode);
    const u32 shadowRes = static_cast<u32>(g_cvShadowRes.get() < 128 ? 128 : g_cvShadowRes.get() > 4096 ? 4096 : g_cvShadowRes.get());
    ensureShadowAtlas(cascadeCount ? shadowRes : 16u, cascadeCount ? cascadeCount : 1u);
    {
        u32 pick = ~0u;
        if (g_cvShadowStatic.get()) {
            for (usize i = 0; i < m_scenes.size(); ++i) {
                const Scene& sc = m_scenes[i];
                if (!sc.alive || !sc.hasBake || !sc.shadowTex.isValid()) continue;
                const LightBakeView lv = LightBakeView::parse(sc.bake.span());
                const bool inside = lv.valid() && cam.position.x >= lv.header->bounds.min.x && cam.position.x <= lv.header->bounds.max.x &&
                                    cam.position.z >= lv.header->bounds.min.z && cam.position.z <= lv.header->bounds.max.z;
                if (pick == ~0u || inside) pick = static_cast<u32>(i);
                if (inside) break;
            }
        }
        if (pick != m_staticScene) {
            m_staticScene = pick;
            markFrameGroupsDirty();
        }
    }
    refreshFrameGroup(slot);
    float4x4 cascadeVp[kMaxCascades];
    f32 cascadeTexel[kMaxCascades] = {0.0f, 0.0f};
    if (cascadeCount) {
        buildCascades(cam, light, cascadeCount, shadowRes, cascadeVp, cascadeTexel);
        for (u32 k = 0; k < cascadeCount; ++k) {
            collectCasters(cam, cascadeVp[k], shadowMode >= 2, m_casters[k]);
        }
    } else {
        for (u32 k = 0; k < kMaxCascades; ++k) m_casters[k].clear();
    }
    u32 probeScenes = 0;
    for (usize i = 0; i < m_scenes.size(); ++i) {
        probeScenes += (m_scenes[i].alive && m_scenes[i].hasBake) ? 1u : 0u;
    }
    const bool probesOn = g_cvProbes.get() && probeScenes != 0;

    // frame UBO
    {
        FrameUbo fu;
        fu.viewProj = viewProj;
        fu.cameraPos = float4(cam.position, 0.0f);
        fu.lightDir = float4(normalize(light.lightDir), light.lightIntensity);
        fu.skyColor = float4(light.skyColor, light.ambientScale);
        fu.groundColor = float4(light.groundColor, 0.0f);
        bool staticOn = false;
        fu.staticViewProj = float4x4::identity();
        fu.staticParams = float4(1.0f, 1.0f, 0.0f, 0.0f);
        if (m_staticScene != ~0u) {
            const LightBakeView lv = LightBakeView::parse(m_scenes[m_staticScene].bake.span());
            if (lv.valid() && lv.hasShadow()) {
                staticOn = true;
                fu.staticViewProj = lv.header->sunViewProj;
                fu.staticParams = float4(1.0f / static_cast<f32>(lv.header->shadowWidth),
                                         1.0f / static_cast<f32>(lv.header->shadowHeight), lv.header->depthBias,
                                         lv.header->texelSize * 0.8f);
            }
        }
        fu.params = float4(timeSec, static_cast<f32>(g_cvDebugView.get()), static_cast<f32>(cascadeCount), staticOn ? 1.0f : 0.0f);
        for (u32 k = 0; k < kMaxCascades; ++k) {
            fu.shadowViewProj[k] = k < cascadeCount ? cascadeVp[k] : float4x4::identity();
        }
        fu.shadowParams = float4(1.0f / static_cast<f32>(m_shadowAtlasRes * m_shadowAtlasCount),
                                 1.0f / static_cast<f32>(m_shadowAtlasRes), cascadeTexel[0] * 1.5f, cascadeTexel[1] * 1.5f);
        fu.shadowMisc = float4(g_cvShadowStrength.get(), static_cast<f32>(cascadeCount), g_cvShadowBias.get(), probesOn ? 1.0f : 0.0f);
        fu.frameMisc = float4(m_sampleCount > 1 ? 1.0f : 0.0f, g_cvTerrainDetail.get() > 0 ? 1.0f : 0.0f,
                              g_cvFog.get() ? (light.envMode ? 1.0f : light.fogDensity) : 0.0f, light.fogStart);
        fu.fogColor = float4(light.fogColor, g_cvTonemap.get() ? light.exposure : 0.0f);
        fu.quality = float4(g_cvShadowStaticPcf.get() ? 0.0f : 1.0f, g_cvTerrainFarDist.get(),
                            static_cast<f32>(light.bakeGroupA), static_cast<f32>(light.bakeGroupB));
        fu.env0 = float4(light.envMode ? 1.0f : 0.0f, light.night, static_cast<f32>(light.envFogMode), light.envFogScale);
        fu.env1 = float4(light.envFogStart, light.envFogEnd, light.envFogRate, light.envAerial ? 1.0f : 0.0f);
        fu.envSun = float4(light.envSun, 0.0f);
        fu.envAmbient = float4(light.envAmbient, light.bakeBlend);
        fu.envHaze = float4(light.envHaze, light.envSnow);
        fu.envTint = light.envTint;
        void* p = dev->mapBuffer(slot.frameUbo);
        std::memcpy(p, &fu, sizeof(fu));
        dev->unmapBuffer(slot.frameUbo);
        m_stats.staticShadow = staticOn;
        if (cascadeCount) {
            ShadowUbo su[kMaxCascades];
            u8* sp = static_cast<u8*>(dev->mapBuffer(slot.shadowUbo));
            for (u32 k = 0; k < cascadeCount; ++k) {
                su[k].viewProj = cascadeVp[k];
                std::memcpy(sp + static_cast<usize>(k) * m_shadowUboStride, &su[k], sizeof(ShadowUbo));
            }
            dev->unmapBuffer(slot.shadowUbo);
        }
    }

    // instance data theo thu tu da sort; gop draw
    struct Batch {
        u32 firstInstance, instanceCount, mesh, material, lod;
        bool sky;
        u32 skinOffset; // ~0u = khong skinned; else byte offset palette trong skinBuffer
    };
    Vector<Batch> batches(systemAllocator(), MemTag::Renderer);
    batches.reserve(m_items.size());
    Vector<Batch> shadowBatches[kMaxCascades];
    u32 instanceCount = 0;
    const u32 maxInst = m_cfg.maxInstancesPerFrame;
    auto* inst = reinterpret_cast<InstanceData*>(m_instanceScratch.data());
    // palette skin: ghi 1 lan moi skin instance duoc ve frame nay (pass chinh hoac pass bong); probe tai chan skin
    const u32 maxSkins = m_cfg.maxSkinnedInstancesPerFrame;
    u32 skinCount = 0, probed = 0, blocks = 0, used = kSkeletonMaxJoints;
    m_stats.paletteBytes = 0;
    for (auto& sc : m_scenes) sc.actorDrawn = sc.actorDropped = sc.actorCounted = false;
    auto actorOf = [&](const Renderable& r) -> Scene& {
        auto& sc = m_scenes[r.scene];
        if (Scene* driver = sceneOf(sc.link.driver)) return *driver;
        return sc;
    };
    u8* skinMap = nullptr;
    auto paletteOf = [&](const Renderable& r, u32& skinOffset) -> bool {
        skinOffset = ~0u;
        if (r.skin == ~0u) return true;
        SkinInstance& si = m_skins[r.skin];
        if (si.paletteOffset == ~0u) {
            auto& src = si.sharedWith != ~0u ? m_skins[si.sharedWith] : si;
            if (src.paletteOffset == ~0u) {
                if (skinCount >= maxSkins || src.palette.empty()) return false;
                if (!skinMap) skinMap = static_cast<u8*>(dev->mapBuffer(slot.skinBuffer));
                // Keep the existing 160-joint binding range. Small palettes share one dynamic offset.
                const u32 joints = static_cast<u32>(src.palette.size());
                if (used + joints > kSkeletonMaxJoints) {
                    ++blocks;
                    used = 0;
                }
                ++skinCount;
                src.paletteOffset = (blocks - 1) * m_skinStride;
                src.jointBase = used;
                const u32 bytes = joints * static_cast<u32>(sizeof(float3x4));
                std::memcpy(skinMap + src.paletteOffset + used * sizeof(float3x4), src.palette.data(), bytes);
                used += joints;
                m_stats.paletteBytes += bytes;
            }
            si.paletteOffset = src.paletteOffset;
            si.jointBase = src.jointBase;
        }
        if (probesOn && !si.probeReady) {
            si.probeReady = true;
            float3 q = si.world.translation();
            if (si.bounds.isValid()) q.y = si.bounds.min.y + 1.0f;
            if (!sampleProbe(q, si.probe0, si.probe1)) {
                si.probe0 = float4(0, 0, 0, 0);
                si.probe1 = float4(0, 0, 0, 0);
            }
        }
        skinOffset = si.paletteOffset;
        return true;
    };
    auto writeInstance = [&](const Renderable& r, u32 lod) {
        InstanceData& d = inst[instanceCount++];
        d.world[0] = r.world.r[0];
        d.world[1] = r.world.r[1];
        d.world[2] = r.world.r[2];
        d.normal[0] = r.normal.r[0];
        d.normal[1] = r.normal.r[1];
        d.normal[2] = r.normal.r[2];
        d.normal[1].w = static_cast<f32>(lod); // debug view LOD
        d.normal[2].w = r.hlod ? 1.0f : 0.0f;  // debug view HLOD
        if (r.sky) { // di theo camera (skybox Unity la camera-relative); shader ep depth = xa vo cuc
            if (!r.backdrop) { // backdrop (nui nen): co dinh trong the gioi, chi ep depth xa
                d.world[0].w += cam.position.x;
                d.world[1].w += cam.position.y;
                d.world[2].w += cam.position.z;
            }
            d.normal[0].w = r.backdrop ? 2.0f : 1.0f;
        } else {
            d.normal[0].w = 0.0f;
        }
        d.lightmapST = r.lightmapST;
        if (r.skin != ~0u) {
            const auto& skin = m_skins[r.skin];
            for (u32 j = 0; j < 3; ++j) d.normal[j] = skin.world.r[j];
            d.lightmapST = float4(static_cast<f32>(skin.jointBase), static_cast<f32>(lod), r.hlod ? 1.0f : 0.0f, 0);
            d.probe0 = m_skins[r.skin].probe0;
            d.probe1 = m_skins[r.skin].probe1;
        } else {
            d.probe0 = r.probe0;
            d.probe1 = r.probe1;
        }
        probed += d.probe1.w > 0.5f ? 1u : 0u;
    };
    auto pushBatch = [&](Vector<Batch>& list, const Renderable& r, u32 lod, u32 skinOffset) {
        if (!list.empty()) {
            Batch& b = list[list.size() - 1];
            if (b.mesh == r.mesh && b.material == r.material && b.lod == lod && b.sky == r.sky && b.skinOffset == skinOffset) {
                ++b.instanceCount;
                return;
            }
        }
        list.pushBack(Batch{instanceCount, 1, r.mesh, r.material, lod, r.sky, skinOffset});
    };
    for (usize i = 0; i < m_items.size(); ++i) {
        const DrawItem& it = m_items[i];
        const Renderable& r = m_renderables[it.renderable];
        if (instanceCount >= maxInst) {
            if (r.skin != ~0u) actorOf(r).actorDropped = true;
            continue;
        }
        u32 skinOffset;
        if (!paletteOf(r, skinOffset)) {
            actorOf(r).actorDropped = true;
            continue;
        }
        if (r.skin != ~0u) actorOf(r).actorDrawn = true;
        pushBatch(batches, r, it.lod, skinOffset);
        writeInstance(r, it.lod);
    }
    const u32 mainInstances = instanceCount;
    m_stats.actors = m_stats.actorsDrawn = m_stats.actorsHidden = m_stats.actorsDropped = 0;
    for (const auto& s : m_skins) {
        if (!s.alive) continue;
        auto& scene = m_scenes[s.scene];
        if (scene.link.driver.isValid() || !scene.visible || scene.actorCounted) continue;
        scene.actorCounted = true;
        ++m_stats.actors;
        if (scene.actorDrawn) ++m_stats.actorsDrawn;
        else if (s.hidden) ++m_stats.actorsHidden;
        else if (scene.actorDropped) ++m_stats.actorsDropped;
    }
    m_stats.actorsCulled = m_stats.actors - m_stats.actorsDrawn - m_stats.actorsHidden - m_stats.actorsDropped;
    u32 casterCount = 0;
    for (u32 k = 0; k < cascadeCount; ++k) {
        for (usize i = 0; i < m_casters[k].size() && instanceCount < maxInst; ++i) {
            const CasterItem& ci = m_casters[k][i];
            const Renderable& r = m_renderables[ci.renderable];
            u32 skinOffset;
            if (!paletteOf(r, skinOffset)) continue;
            pushBatch(shadowBatches[k], r, ci.lod, skinOffset);
            writeInstance(r, ci.lod);
            ++casterCount;
        }
    }
    if (skinMap) {
        dev->unmapBuffer(slot.skinBuffer);
    }
    if (instanceCount) {
        void* p = dev->mapBuffer(slot.instanceBuffer);
        std::memcpy(p, m_instanceScratch.data(), static_cast<usize>(instanceCount) * sizeof(InstanceData));
        dev->unmapBuffer(slot.instanceBuffer);
    }
    // blob (tier Low): 1 dia duoi chan moi skin dang song gan camera
    u32 blobCount = 0;
    if (shadowMode == 0 && maxSkins) {
        float4* bp = nullptr;
        for (usize i = 0; i < m_skins.size() && blobCount < maxSkins; ++i) {
            const SkinInstance& si = m_skins[i];
            if (!si.alive || si.hidden || !m_scenes[si.scene].visible || m_scenes[si.scene].link.driver.isValid() ||
                !si.bounds.isValid() || si.palette.empty()) continue;
            const float3 c = si.world.translation();
            if (distance(c, cam.position) > 80.0f) continue;
            if (!bp) bp = static_cast<float4*>(dev->mapBuffer(slot.blobBuffer));
            const f32 radius = si.radius > 0.4f ? (si.radius * 1.2f < 1.5f ? si.radius * 1.2f : 1.5f) : 0.5f; // dia hoi rong hon than de lo ra quanh chan
            bp[blobCount++] = float4(c.x, c.y, c.z, radius); // goc skin = chan nhan vat (bounds.min.y co the thap hon dat vi radius)
        }
        if (bp) dev->unmapBuffer(slot.blobBuffer);
    }

    CommandList* cmd = dev->beginCommandList();
    cmd->writeTimestamp(0); // moc GPU 0: dau frame renderer (upload + bong)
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

    // --- pass bong (depth-only, atlas cascade canh nhau); luon chay (atlas gia 16x16 khi tat) de layout texture hop le ---
    u32 shadowDraws = 0;
    {
        RenderPassDesc sp;
        sp.depth.texture = m_shadowAtlas;
        sp.depth.load = LoadOp::Clear;
        sp.depth.store = StoreOp::Store;
        sp.depth.clear.depth = 1.0f;
        sp.width = m_shadowAtlasRes * m_shadowAtlasCount;
        sp.height = m_shadowAtlasRes;
        sp.debugName = "scene_shadow";
        cmd->pushDebugGroup("shadow");
        cmd->beginRenderPass(sp);
        for (u32 k = 0; k < cascadeCount; ++k) {
            const Vector<Batch>& list = shadowBatches[k];
            if (list.empty()) continue;
            cmd->setViewport(static_cast<f32>(k * m_shadowAtlasRes), 0.0f, static_cast<f32>(m_shadowAtlasRes),
                             static_cast<f32>(m_shadowAtlasRes));
            cmd->setScissor(static_cast<i32>(k * m_shadowAtlasRes), 0, m_shadowAtlasRes, m_shadowAtlasRes);
            const u32 cascadeOffset = k * m_shadowUboStride;
            PipelineHandle curPso;
            u32 curMat = ~0u, curMesh = ~0u;
            for (usize i = 0; i < list.size(); ++i) {
                const Batch& b = list[i];
                const GpuMesh& gm = m_meshes[b.mesh];
                const GpuMaterial& mat = m_materials[b.material];
                const bool skinned = b.skinOffset != ~0u;
                const PipelineHandle pso = getShadowPipeline(mat, gm.vertexStride, skinned);
                if (!pso.isValid()) continue;
                if (!(pso == curPso)) {
                    cmd->setPipeline(pso);
                    curPso = pso;
                    cmd->setBindGroup(0, slot.shadowGroup, Span<const u32>(&cascadeOffset, 1));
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
                if (skinned) {
                    const u32 off = b.skinOffset;
                    cmd->setBindGroup(2, slot.skinGroup, Span<const u32>(&off, 1));
                }
                const MeshLod& lod = gm.lods[b.lod];
                cmd->drawIndexed(lod.indexCount, b.instanceCount, lod.indexOffset, 0, 0);
                ++shadowDraws;
            }
        }
        cmd->endRenderPass();
        cmd->popDebugGroup();
    }
    m_stats.shadowMs = sw.elapsedMs();
    cmd->writeTimestamp(1); // moc GPU 1: xong upload + pass bong, truoc pass chinh

    ColorAttachment ca;
    ca.texture = rt.color;
    ca.load = LoadOp::Clear;
    ca.store = StoreOp::Store;
    if (m_sampleCount > 1) {
        ca.texture = rt.msaaColor;       // ve MSAA, resolve ra swapchain trong pass (Vulkan/Metal) hoac blit (GLES3)
        ca.resolveTexture = rt.color;
        ca.store = StoreOp::DontCare;    // khong giu mau MSAA
    }
    for (u32 i = 0; i < 4; ++i) {
        ca.clear.color[i] = light.clearColor[i];
    }
    RenderPassDesc rp;
    rp.colors = Span<const ColorAttachment>(&ca, 1);
    rp.depth.texture = rt.depth;
    rp.depth.load = LoadOp::Clear;
    rp.depth.store = rt.storeDepth ? StoreOp::Store : StoreOp::DontCare;
    rp.depth.clear.depth = 0.0f;
    rp.width = rt.width;
    rp.height = rt.height;
    rp.debugName = "scene_main";
    cmd->pushDebugGroup("scene");
    cmd->beginRenderPass(rp);
    PipelineHandle curPso;
    u32 curMat = ~0u, curMesh = ~0u;
    u32 draws = 0, skyDraws = 0, skinnedDraws = 0, prepassDraws = 0;
    u64 tris = 0;
    // Thu tu trong pass: [opaque] -> [alpha test: depth prepass] -> [alpha test: mau, depth EQUAL] -> [unlit/troi/blend].
    // Prepass chi khi khong MSAA (A2C can coverage tu pass mau). r.alphaPrepass tat -> alpha test ve thang nhu cu.
    const bool prepass = g_cvAlphaPrepass.get() && m_sampleCount == 1;
    auto isAlphaTest = [&](const Batch& b) {
        const GpuMaterial& mat = m_materials[b.material];
        return prepass && !b.sky && mat.alphaTest && mat.tmpl != MaterialTemplate::AlphaBlend && mat.tmpl != MaterialTemplate::Additive;
    };
    enum class Phase : u8 { Opaque, Prepass, AlphaEqual, Rest };
    auto drawBatch = [&](const Batch& b, Phase phase) {
        const GpuMesh& gm = m_meshes[b.mesh];
        const GpuMaterial& mat = m_materials[b.material];
        const bool skinned = b.skinOffset != ~0u;
        const PipelineHandle pso = phase == Phase::Prepass
                                       ? getPrepassPipeline(mat, gm.vertexStride, gm.meshFlags, skinned)
                                       : getPipeline(mat, gm.vertexStride, gm.meshFlags, b.sky, skinned, phase == Phase::AlphaEqual);
        if (!pso.isValid()) {
            return;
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
        if (skinned) {
            const u32 off = b.skinOffset;
            cmd->setBindGroup(2, slot.skinGroup, Span<const u32>(&off, 1));
            if (phase != Phase::Prepass) ++skinnedDraws;
        }
        const MeshLod& lod = gm.lods[b.lod];
        cmd->drawIndexed(lod.indexCount, b.instanceCount, lod.indexOffset, 0, 0);
        if (phase == Phase::Prepass) {
            ++prepassDraws;
            return;
        }
        ++draws;
        skyDraws += b.sky ? 1u : 0u;
        tris += static_cast<u64>(lod.indexCount / 3) * b.instanceCount;
    };
    // sortClass 0/1 (opaque, alpha test) truoc; 2/3 (unlit/troi, blend) sau
    auto classOf = [&](const Batch& b) { return b.sky ? 2u : static_cast<u32>(m_materials[b.material].sortClass); };
    for (usize i = 0; i < batches.size(); ++i) {
        if (classOf(batches[i]) < 2 && !isAlphaTest(batches[i])) drawBatch(batches[i], Phase::Opaque);
    }
    if (prepass) {
        cmd->pushDebugGroup("alpha_prepass");
        for (usize i = 0; i < batches.size(); ++i) {
            if (classOf(batches[i]) < 2 && isAlphaTest(batches[i])) drawBatch(batches[i], Phase::Prepass);
        }
        cmd->popDebugGroup();
        for (usize i = 0; i < batches.size(); ++i) {
            if (classOf(batches[i]) < 2 && isAlphaTest(batches[i])) drawBatch(batches[i], Phase::AlphaEqual);
        }
    }
    for (usize i = 0; i < batches.size(); ++i) {
        if (classOf(batches[i]) >= 2) drawBatch(batches[i], Phase::Rest);
    }
    if (blobCount && (static_cast<u32>(g_cvDrawMask.get()) & 128u) == 0) {
        blobCount = 0; // r.drawMask: tat bong blob
    }
    if (blobCount) {
        if (m_blobPipeline.isValid() && m_blobSamples != m_sampleCount) {
            dev->waitIdle();
            dev->destroyPipeline(m_blobPipeline);
            m_blobPipeline = PipelineHandle{};
        }
        if (!m_blobPipeline.isValid()) {
            m_blobSamples = m_sampleCount;
            const VertexBinding bindings[] = {{static_cast<u32>(sizeof(float4)), true}};
            const VertexAttribute attrs[] = {{0, 0, Format::RGBA32_FLOAT, 0}};
            const BindGroupLayoutHandle layouts[] = {m_frameLayout};
            ColorTargetState ct;
            ct.format = dev->caps().swapchainFormat;
            ct.blendEnable = true;
            ct.srcColor = BlendFactor::SrcAlpha;
            ct.dstColor = BlendFactor::OneMinusSrcAlpha;
            ct.srcAlpha = BlendFactor::Zero;
            ct.dstAlpha = BlendFactor::One;
            RenderPipelineDesc pd;
            pd.vertex = m_vsBlob;
            pd.fragment = m_fsBlob;
            pd.vertexBindings = Span<const VertexBinding>(bindings, 1);
            pd.vertexAttributes = Span<const VertexAttribute>(attrs, 1);
            pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(layouts, 1);
            pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
            pd.depthStencil.format = Format::D32_FLOAT;
            pd.depthStencil.depthTest = true;
            pd.depthStencil.depthWrite = false;
            pd.depthStencil.depthCompare = CompareOp::GreaterEqual;
            pd.cullMode = CullMode::None;
            pd.sampleCount = m_sampleCount;
            pd.debugName = "blob_shadow";
            m_blobPipeline = dev->createRenderPipeline(pd);
        }
        if (m_blobPipeline.isValid()) {
            cmd->setPipeline(m_blobPipeline);
            cmd->setBindGroup(0, slot.frameGroup);
            cmd->setVertexBuffer(0, slot.blobBuffer);
            cmd->draw(6, blobCount, 0, 0);
            ++draws;
        }
    }
    if (rt.overlay) {
        cmd->pushDebugGroup("scene_overlay");
        rt.overlay(cmd, rt.overlayUser);
        cmd->popDebugGroup();
    }
    cmd->endRenderPass();
    cmd->popDebugGroup();
    cmd->writeTimestamp(2); // moc GPU 2: xong pass chinh
    CommandList* lists[] = {cmd};
    dev->submit(Span<CommandList* const>(lists, 1));
    m_stats.drawCalls = draws;
    m_stats.prepassDraws = prepassDraws;
    m_stats.skyDraws = skyDraws;
    m_stats.skinnedDraws = skinnedDraws;
    m_stats.palettes = skinCount;
    m_stats.instances = mainInstances;
    m_stats.triangles = tris;
    m_stats.shadowMode = static_cast<u32>(shadowMode);
    m_stats.cascades = cascadeCount;
    m_stats.shadowRes = cascadeCount ? m_shadowAtlasRes : 0u;
    m_stats.shadowCasters = casterCount;
    m_stats.shadowDraws = shadowDraws;
    m_stats.blobs = blobCount;
    m_stats.probeScenes = probeScenes;
    m_stats.probedInstances = probed;
    m_stats.recordMs = sw.elapsedMs() - m_stats.shadowMs;
    m_slot = (m_slot + 1) % static_cast<u32>(m_slots.size());
}


// ---------------------------------------------------------------------------
// Editor: tham so material (roadmap 64)
// ---------------------------------------------------------------------------
bool SceneRenderer::materialParams(AssetId id, MaterialParams& out) const noexcept {
    const u32* pi = m_materialIndex.find(id);
    if (!pi || *pi >= m_materials.size() || !m_materials[*pi].alive) return false;
    const GpuMaterial& gm = m_materials[*pi];
    out.baseColor = gm.uboBaseColor;
    out.alphaCutoff = gm.uboParams.x;
    out.layerTiling = gm.uboTiling;
    out.alphaTest = gm.alphaTest;
    out.unlit = gm.uboParams.y > 0.5f;
    out.splat = gm.splat;
    out.water = gm.tmpl == MaterialTemplate::Water;
    return true;
}

bool SceneRenderer::setMaterialParams(AssetId id, const MaterialParams& p) {
    const u32* pi = m_materialIndex.find(id);
    if (!pi || *pi >= m_materials.size() || !m_materials[*pi].alive || !m_dev) return false;
    GpuMaterial& gm = m_materials[*pi];
    gm.uboBaseColor = p.baseColor;
    if (gm.alphaTest) gm.uboParams.x = p.alphaCutoff > 0.0f ? p.alphaCutoff : 0.5f;
    gm.uboTiling = p.layerTiling;
    MaterialUbo ubo;
    ubo.baseColor = gm.uboBaseColor;
    ubo.params = gm.uboParams;
    ubo.tiling = gm.uboTiling;
    ubo.params2 = gm.uboParams2;
    ubo.params3 = gm.uboParams3;
    ubo.params4 = gm.uboParams4;
    ubo.params5 = gm.uboParams5;
    ubo.params6 = gm.uboParams6;
    ubo.params7 = gm.uboParams7;
    ubo.params8 = gm.uboParams8;
    ubo.params9 = gm.uboParams9;
    // Buffer moi + bind group moi (buffer cu co the dang duoc GPU doc; backend huy tre theo frame).
    BufferDesc bd;
    bd.size = m_materialUboStride;
    bd.usage = BufferUsage::Uniform | BufferUsage::TransferDst;
    bd.debugName = "scene_material_ubo";
    const BufferHandle nb = m_dev->createBuffer(bd, Span<const u8>(reinterpret_cast<const u8*>(&ubo), sizeof(ubo)));
    if (!nb.isValid()) return false;
    auto texOf = [&](u32 idx) { return idx == ~0u || idx >= m_textures.size() || !m_textures[idx].tex.isValid() ? m_whiteTexture : m_textures[idx].tex; };
    BindGroupEntry e[12];
    e[0].binding = 0;
    e[0].texture = texOf(gm.textures[0]);
    e[1].binding = 1;
    e[1].sampler = gm.backdrop ? m_backdropSampler : m_sampler;
    e[2].binding = 2;
    e[2].buffer = nb;
    e[2].bufferRange = sizeof(MaterialUbo);
    const bool layers = gm.splat || gm.uboParams5.z > 0.5f; // splat / nuoc sau dung slot 1..4
    for (u32 k = 0; k < kMaterialMaxLayers; ++k) {
        e[3 + k].binding = 3 + k;
        e[3 + k].texture = layers ? texOf(gm.textures[1 + k]) : m_whiteTexture;
    }
    for (u32 k = 0; k < 5; ++k) {
        e[7 + k].binding = 7 + k;
        e[7 + k].texture = texOf(gm.textures[5 + k]);
    }
    BindGroupDesc gd;
    gd.layout = m_materialLayout;
    gd.entries = Span<const BindGroupEntry>(e, 12);
    gd.debugName = "scene_material_edit";
    const BindGroupHandle ng = m_dev->createBindGroup(gd);
    if (!ng.isValid()) {
        m_dev->destroyBuffer(nb);
        return false;
    }
    if (gm.group.isValid()) m_dev->destroyBindGroup(gm.group);
    if (gm.ubo.isValid()) m_dev->destroyBuffer(gm.ubo);
    gm.group = ng;
    gm.ubo = nb;
    return true;
}

u32 SceneRenderer::forEachMaterial(MaterialVisitFn fn, void* user) const {
    u32 n = 0;
    for (const GpuMaterial& gm : m_materials) {
        if (!gm.alive) continue;
        ++n;
        if (!fn) continue;
        MaterialParams p;
        p.baseColor = gm.uboBaseColor;
        p.alphaCutoff = gm.uboParams.x;
        p.layerTiling = gm.uboTiling;
        p.alphaTest = gm.alphaTest;
        p.unlit = gm.uboParams.y > 0.5f;
        p.splat = gm.splat;
        p.water = gm.tmpl == MaterialTemplate::Water;
        fn(gm.id, p, user);
    }
    return n;
}

} // namespace te::renderer
