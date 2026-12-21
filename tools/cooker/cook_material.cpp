#include "cook_material.h"

#include <cctype>
#include <cstring>

namespace te::cook {

namespace {

std::string lower(const std::string& s) {
    std::string o = s;
    for (char& c : o) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return o;
}

bool has(const std::string& s, const char* needle) { return s.find(needle) != std::string::npos; }

} // namespace

MaterialClass classifyMaterial(const ImportedMaterial& m, bool textureHasAlpha, f32 alphaCoverage) {
    using resource::MaterialTemplate;
    MaterialClass c;
    const std::string n = lower(m.name);
    if (!m.forceTemplate.empty()) {
        c.reason = "override";
        if (m.forceTemplate == "alpha_test") {
            c.tmpl = MaterialTemplate::AlphaTest;
            c.doubleSided = true;
        } else if (m.forceTemplate == "alpha_blend") {
            c.tmpl = MaterialTemplate::AlphaBlend;
            c.doubleSided = true;
            c.depthWrite = false;
        } else if (m.forceTemplate == "additive") {
            c.tmpl = MaterialTemplate::Additive;
            c.doubleSided = true;
            c.depthWrite = false;
        } else if (m.forceTemplate == "unlit") {
            c.tmpl = MaterialTemplate::Unlit;
        } else if (m.forceTemplate == "water") {
            c.tmpl = MaterialTemplate::Water;
            c.doubleSided = true;
            c.depthWrite = false;
        } else {
            c.tmpl = MaterialTemplate::Opaque;
        }
        if (m.forceDoubleSided >= 0) c.doubleSided = m.forceDoubleSided != 0;
        if (m.forceDepthWrite >= 0) c.depthWrite = m.forceDepthWrite != 0;
        if (m.forceSky >= 0) c.sky = m.forceSky != 0;
        return c;
    }
    // Bang tien to/tu khoa tieng Trung pinyin cua base tham chieu (docs/06 §5) + ten tieng Anh thong dung.
    if (has(n, "lizi") || has(n, "liuguang") || has(n, "daoguang") || has(n, "glow") || has(n, "additive") ||
        has(n, "huo_") || n.rfind("huo", 0) == 0 || has(n, "fire") || has(n, "lightning") || has(n, "shandian")) {
        c.tmpl = MaterialTemplate::Additive;
        c.doubleSided = true;
        c.depthWrite = false;
        c.reason = "fx:additive";
        return c;
    }
    if (has(n, "star") || has(n, "milky") || has(n, "galaxy") || has(n, "xingkong")) {
        c.tmpl = MaterialTemplate::Additive; // billboard sao: nen den = trong suot
        c.doubleSided = true;
        c.depthWrite = false;
        c.sky = true;
        c.reason = "sky:additive";
        return c;
    }
    if (n.rfind("sun", 0) == 0 || n.rfind("moon", 0) == 0 || has(n, "taiyang") || has(n, "yueliang")) {
        c.tmpl = MaterialTemplate::AlphaBlend;
        c.doubleSided = true;
        c.depthWrite = false;
        c.sky = true;
        c.reason = "sky:billboard";
        return c;
    }
    if (has(n, "sky") || has(n, "tiankong") || has(n, "skybox")) {
        c.tmpl = MaterialTemplate::Unlit;
        c.doubleSided = false;
        c.sky = true;
        c.reason = "sky";
        return c;
    }
    if (has(n, "smoke") || has(n, "yanwu") || has(n, "wu_") || has(n, "fog") || has(n, "shui") ||
        has(n, "water") || has(n, "boli") || has(n, "glass") || has(n, "touming") || has(n, "cloud") ||
        has(n, "yun") || m.alphaMode == AlphaMode::Blend) {
        c.tmpl = MaterialTemplate::AlphaBlend;
        c.doubleSided = true;
        c.depthWrite = false;
        c.reason = m.alphaMode == AlphaMode::Blend ? "gltf:BLEND" : "name:blend";
        return c;
    }
    // Mat dat/duong/nui: kenh alpha cua texture la mask (specular/lightmap) chu khong phai trong suot -> opaque.
    const bool groundLike = has(n, "dimian") || has(n, "dizhuan") || has(n, "ground") || has(n, "floor") ||
                            has(n, "terrain") || has(n, "road") || has(n, "daolu") || has(n, "shan_") ||
                            has(n, "mountain") || has(n, "qiang") || has(n, "wall") || has(n, "pingtai") ||
                            has(n, "taizi") || has(n, "shiban") || has(n, "stone") || has(n, "rock") || has(n, "wa_");
    if (groundLike && m.alphaMode == AlphaMode::Opaque) {
        c.tmpl = MaterialTemplate::Opaque;
        c.doubleSided = false;
        c.reason = "name:ground";
        return c;
    }
    const bool leafLike = has(n, "shu") || has(n, "ye") || has(n, "cao") || has(n, "hua") || has(n, "guanmu") ||
                          has(n, "zhibei") || has(n, "leaf") || has(n, "grass") || has(n, "tree") || has(n, "flower") ||
                          has(n, "zhu") || has(n, "teng") || has(n, "lan") || has(n, "wang") || has(n, "net") ||
                          has(n, "qi_") || has(n, "qizhi") || has(n, "flag") || has(n, "deng") || has(n, "lantern");
    // Texture co alpha: cat (alpha test) neu coverage dang ke; gan nhu toan bo trong suot -> blend.
    if (m.alphaMode == AlphaMode::Mask || (textureHasAlpha && alphaCoverage < 0.995f)) {
        if (alphaCoverage < 0.25f && !leafLike) {
            c.tmpl = MaterialTemplate::AlphaBlend;
            c.doubleSided = true;
            c.depthWrite = false;
            c.reason = "alpha:low-coverage";
            return c;
        }
        c.tmpl = MaterialTemplate::AlphaTest;
        c.doubleSided = true; // la/luoi/co: hai mat
        c.reason = m.alphaMode == AlphaMode::Mask ? "gltf:MASK" : "alpha:texture";
        return c;
    }
    c.tmpl = MaterialTemplate::Opaque;
    c.doubleSided = false; // ep single-sided (docs/06 §6.7)
    c.reason = "opaque";
    return c;
}

void buildMaterialBlob(const ImportedMaterial& m, const MaterialClass& cls, resource::AssetId baseColorTexture,
                       const resource::AssetId* layerTextures, bool textureHasAlpha, Vector<u8>& outBlob,
                       const MaterialExtraTextures& extra) {
    using namespace resource;
    MaterialHeader h;
    h.header.type = static_cast<u16>(AssetType::Material);
    h.header.size = sizeof(MaterialHeader);
    h.header.flags = (cls.doubleSided ? MaterialFlag_DoubleSided : 0u) | (cls.depthWrite ? 0u : MaterialFlag_NoDepthWrite);
    // Trời (dome/panorama núi) có alpha trong texture -> cắt alpha dù template unlit.
    if (cls.sky && textureHasAlpha && cls.tmpl != MaterialTemplate::AlphaBlend && cls.tmpl != MaterialTemplate::Additive) {
        h.header.flags |= MaterialFlag_AlphaTest;
    }
    if (m.splat && layerTextures) {
        h.header.flags |= MaterialFlag_Splat;
        for (u32 k = 0; k < kMaterialMaxLayers; ++k) {
            h.layerTextures[k] = layerTextures[k];
        }
        h.layerTiling = m.splatTiling;
    }
    if (cls.tmpl == MaterialTemplate::Water) {
        // tiling.x = chu ky song/m, .y = toc do, .z = bien do m (override tiling=x,y,z); chua dat -> 0,12 / 0,8 / 0,6
        h.layerTiling = m.hasTiling ? m.splatTiling : float4(0.12f, 0.8f, 0.6f, 1.0f);
        if (m.waterDepth && extra.waveA != kInvalidAssetId) {
            // lacmap: FX/Water_WithColorDepth (map-render.js COLOR_DEPTH): 2 normal map song, bed, phan xa cube/haze
            h.header.flags |= MaterialFlag_WaterDepth;
            h.layerTextures[0] = extra.waveA;
            h.layerTextures[1] = extra.waveB != kInvalidAssetId ? extra.waveB : extra.waveA;
            h.layerTiling = m.waveST1;
            h.extra = m.waveST2;
            h.extra2 = m.wavePower;
            h.extra3 = m.depthPower;
            h.extra4 = float4(m.reflectTint.x, m.reflectTint.y, m.reflectTint.z, m.bedHigh);
            h.extra5 = m.bedRect;
            if (extra.bed != kInvalidAssetId) {
                h.header.flags |= MaterialFlag_WaterBed;
                h.layerTextures[2] = extra.bed;
            }
            if (extra.waterCube != kInvalidAssetId) {
                h.header.flags |= MaterialFlag_WaterCube;
                h.layerTextures[3] = extra.waterCube;
            }
        }
    }
    // lacmap: lightmap Unity + co shader game goc (docs/02 §4.10)
    if (extra.lightmap != kInvalidAssetId) {
        h.header.flags |= MaterialFlag_Lightmap;
        if (m.eventBake) h.header.flags |= MaterialFlag_EventBake;
        h.lightmapTexture = extra.lightmap;
        if (extra.mask != kInvalidAssetId) {
            h.header.flags |= MaterialFlag_LightmapMask;
            h.maskTexture = extra.mask;
        }
    }
    if (extra.glow != kInvalidAssetId) {
        h.header.flags |= MaterialFlag_Glow;
        h.glowTexture = extra.glow;
    }
    if (extra.lightmap != kInvalidAssetId && extra.nightLightmap != kInvalidAssetId && !m.splat) {
        // bake dem (SECOND_BAKE): layerTextures[0..1] (khong dung chung voi splat)
        h.header.flags |= MaterialFlag_NightBake;
        h.layerTextures[0] = extra.nightLightmap;
        if (extra.nightMask != kInvalidAssetId) {
            h.header.flags |= MaterialFlag_NightMask;
            h.layerTextures[1] = extra.nightMask;
        }
    }
    if (m.specular && extra.lightmap != kInvalidAssetId && !m.splat && cls.tmpl != MaterialTemplate::Water) {
        h.header.flags |= MaterialFlag_LightmapSpecular;
        h.layerTiling = float4(m.specKey.x, m.specKey.y, m.specKey.z, m.specGloss);
        h.extra = float4(m.specHighlight.x, m.specHighlight.y, m.specHighlight.z, m.specFill);
    }
    if (m.wind) h.header.flags |= MaterialFlag_Wind;
    if (m.backdrop) h.header.flags |= MaterialFlag_Backdrop;
    if (m.skybox) h.header.flags |= MaterialFlag_Skybox;
    if (m.twoSidedLit) h.header.flags |= MaterialFlag_TwoSidedLit;
    h.baseColorTexture = baseColorTexture;
    h.baseColor = m.baseColor;
    h.alphaCutoff = m.alphaMode == AlphaMode::Mask ? m.alphaCutoff : 0.5f;
    h.templateId = static_cast<u8>(cls.tmpl);
    std::strncpy(h.name, m.name.c_str(), sizeof(h.name) - 1);
    outBlob.clear();
    outBlob.resize(sizeof(h));
    std::memcpy(outBlob.data(), &h, sizeof(h));
}

} // namespace te::cook
