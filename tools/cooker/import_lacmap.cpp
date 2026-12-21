#include "import_lacmap.h"

#include "cook_texture.h"
#include "json_lite.h"

#include <te/platform/platform.h>

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace te::cook {

namespace {

namespace fs = std::filesystem;
using json::Value;

f32 srgbToLinear(f32 c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }

bool readText(const fs::path& p, std::string& out) {
    Vector<u8> bytes;
    if (!platform::readFile(p.string().c_str(), bytes)) return false;
    out.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}

bool loadJson(const fs::path& p, Value& out, bool required) {
    std::string text;
    if (!readText(p, text)) {
        if (required) TE_LOG_ERROR("cooker", "lacmap: khong doc duoc '%s'", p.string().c_str());
        return false;
    }
    std::string err;
    if (!json::parse(text, out, err)) {
        TE_LOG_ERROR("cooker", "lacmap: '%s' JSON loi: %s", p.string().c_str(), err.c_str());
        return false;
    }
    return true;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// map-render.js: /shu(?!i)|cao|hua(?!ng)|guanmu|ye_|hudie|lanhu|zhu_|luoye|teng|skyshan|qi[z_]|shengzi|pian|^Light$|_wang|
//                 changlian|chuanglian|_toushi/i
bool cutByName(const std::string& raw) {
    const std::string n = lower(raw);
    auto findNot = [&](const char* word, char notNext) {
        usize pos = 0;
        const usize wl = std::strlen(word);
        while ((pos = n.find(word, pos)) != std::string::npos) {
            if (pos + wl >= n.size() || n[pos + wl] != notNext) return true;
            pos += 1;
        }
        return false;
    };
    auto has = [&](const char* w) { return n.find(w) != std::string::npos; };
    if (findNot("shu", 'i') || findNot("hua", 'n')) return true; // "hua" khong theo sau boi "ng": xap xi bang 'n'
    if (has("cao") || has("guanmu") || has("ye_") || has("hudie") || has("lanhu") || has("zhu_") || has("luoye") ||
        has("teng") || has("skyshan") || has("qiz") || has("qi_") || has("shengzi") || has("pian") || n == "light" ||
        has("_wang") || has("changlian") || has("chuanglian") || has("_toushi")) {
        return true;
    }
    return false;
}

// Luoi, phuong chim tu ten ("hua" khong theo "ng"): bu lai truong hop "huang" bi loai o tren
bool cutHuaExact(const std::string& raw) {
    const std::string n = lower(raw);
    usize pos = 0;
    while ((pos = n.find("hua", pos)) != std::string::npos) {
        if (n.compare(pos, 5, "huang") != 0) return true;
        pos += 3;
    }
    return false;
}

// map-render.js MIST_CARD: cac tam anh ban trong suot (den/suong) khong duoc che kin canh.
bool mistCard(const std::string& name) {
    if (name == "Light" || name.starts_with("teshu_wenli_") || name.starts_with("Unlit_SpotLightPian")) return true;
    if (name.starts_with("JG_deng0") && name.size() == 9) return name.back() >= '1' && name.back() <= '4';
    if (name.starts_with("Cloud")) return name.find_first_not_of("0123456789", 5) == std::string::npos;
    return name.starts_with("wenli_22") && name.size() == 10 && name.find_first_not_of("0123456789", 8) == std::string::npos;
}

// PNG RGBA8 khong nen (zlib stored block) de nhung anh sinh trong importer vao ImportedImage::encoded.
u32 crc32Png(const u8* d, usize n, u32 crc = 0xFFFFFFFFu) {
    static u32 table[256];
    static bool init = false;
    if (!init) {
        for (u32 i = 0; i < 256; ++i) {
            u32 c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        init = true;
    }
    for (usize i = 0; i < n; ++i) crc = table[(crc ^ d[i]) & 0xFFu] ^ (crc >> 8);
    return crc;
}
void putBe32(std::vector<u8>& v, u32 x) {
    v.push_back(static_cast<u8>(x >> 24));
    v.push_back(static_cast<u8>(x >> 16));
    v.push_back(static_cast<u8>(x >> 8));
    v.push_back(static_cast<u8>(x));
}
void pngChunk(std::vector<u8>& out, const char* type, const std::vector<u8>& data) {
    putBe32(out, static_cast<u32>(data.size()));
    const usize start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    putBe32(out, crc32Png(out.data() + start, out.size() - start) ^ 0xFFFFFFFFu);
}
std::vector<u8> encodePngRgba8(u32 w, u32 h, const std::vector<u8>& rgba) {
    std::vector<u8> raw;
    raw.reserve(static_cast<usize>(h) * (static_cast<usize>(w) * 4 + 1));
    for (u32 y = 0; y < h; ++y) {
        raw.push_back(0); // filter none
        raw.insert(raw.end(), rgba.begin() + static_cast<std::ptrdiff_t>(y) * w * 4, rgba.begin() + static_cast<std::ptrdiff_t>(y + 1) * w * 4);
    }
    std::vector<u8> z;
    z.push_back(0x78);
    z.push_back(0x01);
    usize off = 0;
    u32 a = 1, b = 0;
    for (u8 c : raw) {
        a = (a + c) % 65521u;
        b = (b + a) % 65521u;
    }
    while (off < raw.size() || raw.empty()) {
        const usize len = raw.size() - off > 65535 ? 65535 : raw.size() - off;
        z.push_back(off + len >= raw.size() ? 1 : 0);
        z.push_back(static_cast<u8>(len & 0xFFu));
        z.push_back(static_cast<u8>(len >> 8));
        z.push_back(static_cast<u8>(~len & 0xFFu));
        z.push_back(static_cast<u8>((~len >> 8) & 0xFFu));
        z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(off), raw.begin() + static_cast<std::ptrdiff_t>(off + len));
        off += len;
        if (raw.empty()) break;
    }
    putBe32(z, (b << 16) | a);
    std::vector<u8> out = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<u8> ihdr;
    putBe32(ihdr, w);
    putBe32(ihdr, h);
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
    pngChunk(out, "IHDR", ihdr);
    pngChunk(out, "IDAT", z);
    pngChunk(out, "IEND", {});
    return out;
}

float3x4 fromColumnMajor16(const Value& m) {
    // three.js Matrix4.fromArray (cot truoc): e[0..3] = cot 0 ...; hang r = (e[r], e[4+r], e[8+r], e[12+r])
    f32 e[16];
    for (usize i = 0; i < 16; ++i) e[i] = m.at(i).asF(i % 5 == 0 ? 1.0f : 0.0f);
    return float3x4{{e[0], e[4], e[8], e[12]}, {e[1], e[5], e[9], e[13]}, {e[2], e[6], e[10], e[14]}};
}

struct Importer {
    fs::path dir;
    std::string id;
    ImportedScene& out;
    LacMapStats& st;
    std::vector<u8> bin;
    Value data, env, backdrops, cutouts, skyJson, envTextures, waterData, waterProfiles;
    bool hasEnv = false, hasBackdrops = false, hasCutouts = false, hasSky = false, hasEnvTex = false, hasWater = false,
         hasWaterProfiles = false;
    std::map<std::string, i32> imageIndex; // ten file -> index anh
    std::map<std::string, i32> materialIndex; // "<mid>/<page>" -> index material
    std::map<i32, std::pair<std::string, std::string>> pageTextures; // trang -> (lit, mask)
    std::map<i32, std::pair<std::string, std::string>> nightPageTextures; // environment.groups[1] (bake dem)
    std::map<i32, std::pair<i32, i32>> eventPages; // trang -> atlas lightmap/mask theo nhom event
    std::set<i32> groundMaterials; // material dat (ground + apron): raster bed depth cho nuoc

    Importer(ImportedScene& o, LacMapStats& s) : out(o), st(s) {}

    // --- bin ---
    bool range(const Value& v, usize elemBytes, usize& off, usize& count) const {
        if (!v.isArray() || v.size() < 2) return false;
        off = static_cast<usize>(v.at(0).asI());
        count = static_cast<usize>(v.at(1).asI());
        return off + count * elemBytes <= bin.size();
    }
    const f32* floats(const Value& v, usize comps, usize& count) const {
        usize off;
        if (!range(v, comps * 4, off, count)) {
            count = 0;
            return nullptr;
        }
        return reinterpret_cast<const f32*>(bin.data() + off);
    }

    // --- anh ---
    i32 image(const std::string& file, bool linear, const char* sub = "tex") {
        if (file.empty()) return -1;
        const std::string key = std::string(sub) + "/" + file;
        auto it = imageIndex.find(key);
        if (it != imageIndex.end()) return it->second;
        ImportedImage img;
        img.name = key;
        img.linear = linear;
        Vector<u8> bytes;
        const fs::path p = dir / sub / file;
        i32 idx = -1;
        if (platform::readFile(p.string().c_str(), bytes)) {
            img.encoded.assign(bytes.data(), bytes.data() + bytes.size());
            idx = static_cast<i32>(out.images.size());
            out.images.push_back(std::move(img));
            ++st.images;
        } else {
            TE_LOG_WARN("cooker", "lacmap: thieu anh '%s'", p.string().c_str());
            ++st.missingImages;
        }
        imageIndex[key] = idx;
        return idx;
    }

    // Nuong pixel.a * pixel.r vao alpha, giu he so .18 o material. Anh goc co the duoc dung cho vat the dac.
    i32 mistImage(const std::string& file) {
        const std::string key = "mist/" + file;
        auto cached = imageIndex.find(key);
        if (cached != imageIndex.end()) return cached->second;
        const i32 src = image(file, false);
        DecodedImage decoded;
        if (src < 0 || !decodeImage(out.images[static_cast<usize>(src)], decoded)) return -1;
        for (usize i = 0; i < decoded.rgba.size(); i += 4) {
            const f32 red = srgbToLinear(decoded.rgba[i] / 255.0f);
            decoded.rgba[i + 3] = static_cast<u8>(decoded.rgba[i + 3] * red + 0.5f);
        }
        ImportedImage img;
        img.name = key;
        img.encoded = encodePngRgba8(decoded.width, decoded.height, decoded.rgba);
        const i32 idx = static_cast<i32>(out.images.size());
        out.images.push_back(std::move(img));
        ++st.images;
        imageIndex[key] = idx;
        return idx;
    }

    // Giu thu tu hang cua PNG. Atlas 3x2 cho 6 mat cube hoac toi da 6 nhom event, khong tang so sampler GLES.
    i32 atlas3x2(const std::string& key, const std::vector<std::string>& files, bool linear) {
        if (files.empty() || files.size() > 6) return -1;
        auto cached = imageIndex.find(key);
        if (cached != imageIndex.end()) return cached->second;
        u32 n = 0;
        std::vector<u8> rgba;
        for (usize face = 0; face < files.size(); ++face) {
            ImportedImage src;
            src.name = files[face];
            Vector<u8> bytes;
            if (platform::readFile((dir / src.name).string().c_str(), bytes)) {
                src.encoded.assign(bytes.begin(), bytes.end());
            }
            DecodedImage decoded;
            if (!decodeImage(src, decoded) || decoded.width != decoded.height || (face && n != decoded.width)) {
                TE_LOG_WARN("cooker", "lacmap: '%s' thieu hoac sai kich thuoc -> bo atlas '%s'", src.name.c_str(), key.c_str());
                ++st.missingImages;
                imageIndex[key] = -1;
                return -1;
            }
            if (!face) {
                n = decoded.width;
                rgba.resize(static_cast<usize>(n) * n * 6 * 4);
            }
            for (u32 y = 0; y < n; ++y) {
                const usize row = (face / 3) * n + y;
                std::memcpy(rgba.data() + (row * 3 + face % 3) * n * 4,
                            decoded.rgba.data() + static_cast<usize>(y) * n * 4, n * 4);
            }
        }
        ImportedImage atlas;
        atlas.name = key;
        atlas.linear = linear;
        atlas.encoded = encodePngRgba8(n * 3, n * 2, rgba);
        const i32 idx = static_cast<i32>(out.images.size());
        out.images.push_back(std::move(atlas));
        ++st.images;
        imageIndex[key] = idx;
        return idx;
    }

    i32 waterCube(const std::string& prefix) {
        if (prefix.empty() || prefix.find_first_of("/\\:") != std::string::npos) return -1;
        std::vector<std::string> faces;
        for (u32 i = 0; i < 6; ++i) faces.push_back("water/" + prefix + "-" + std::to_string(i) + ".png");
        return atlas3x2("water/cube/" + prefix, faces, false);
    }

    void eventBake(const Value& groups) {
        for (const auto& [page, source] : pageTextures) {
            std::vector<std::string> lit, mask;
            for (usize i = 0; i < groups.size(); ++i) {
                const auto& pair = groups.at(i)["pages"].at(static_cast<usize>(page));
                if (pair.at(0).asStr().empty() || (!source.second.empty() && pair.at(1).asStr().empty())) break;
                lit.push_back("tex/" + pair.at(0).asStr());
                if (!source.second.empty()) mask.push_back("tex/" + pair.at(1).asStr());
            }
            if (lit.size() != groups.size()) continue; // trang khong du nhom: dung nhom 0
            const std::string key = "event/" + std::to_string(page);
            const i32 a = atlas3x2(key + "/lit", lit, true);
            const i32 b = atlas3x2(key + "/mask", mask, true);
            if (a >= 0 && (mask.empty() || b >= 0)) eventPages[page] = {a, b};
        }
        TE_LOG_INFO("cooker", "lacmap: event bake %zu nhom, %zu/%zu trang", groups.size(), eventPages.size(), pageTextures.size());
    }

    i32 environmentImage(i64 asset, bool lut) {
        if (asset <= 0 || !hasEnvTex) return -1;
        const std::string idStr = std::to_string(asset);
        const std::string url = envTextures[idStr.c_str()]["url"].asStr();
        const std::string file = url.empty() ? idStr + ".png" : fs::path(url).filename().string();
        const i32 idx = image(file, lut, url.rfind("survey/", 0) == 0 ? "../survey" : "environment");
        if (idx >= 0 && lut) {
            ImportedImage& img = out.images[static_cast<usize>(idx)];
            img.raw = true;
            img.colorLut = true;
        }
        return idx;
    }

    // --- material theo (mid, page) ---
    i32 material(const std::string& mid, i32 page) {
        const std::string key = mid + "/" + std::to_string(page);
        auto it = materialIndex.find(key);
        if (it != materialIndex.end()) return it->second;
        const Value& m = data["materials"][mid.c_str()];
        const std::string kind = m["kind"].asStr();
        if (kind == "sky" || m.isNull()) {
            materialIndex[key] = -1;
            return -1;
        }
        ImportedMaterial im;
        im.name = m["name"].asStr().empty() ? mid : m["name"].asStr();
        if (page > 0) im.name += "@p" + std::to_string(page);
        im.forceDoubleSided = 1; // demo: DoubleSide cho moi vat
        if (kind == "water") {
            im.forceTemplate = "water";
            const Value& c = m["color"];
            if (c.isArray() && c.size() >= 3) {
                im.baseColor = float4(srgbToLinear(c.at(0).asF()), srgbToLinear(c.at(1).asF()), srgbToLinear(c.at(2).asF()), 0.75f);
            } else {
                im.baseColor = float4(0.07f, 0.22f, 0.34f, 0.75f);
            }
            im.splatTiling = float4(0.10f, 0.8f, 0.5f, 1.0f);
            im.hasTiling = true;
            // water/profiles.json (water-materials.js waterUniforms): kind "depth" = FX/Water_WithColorDepth -> WaterDepth
            const Value* prof = hasWaterProfiles ? waterProfiles["materials"].get(mid.c_str()) : nullptr;
            if (prof && (*prof)["kind"].asStr() == "depth") {
                auto vec4 = [](const Value& v, float4 def) {
                    return v.isArray() && v.size() >= 4 ? float4(v.at(0).asF(def.x), v.at(1).asF(def.y), v.at(2).asF(def.z), v.at(3).asF(def.w)) : def;
                };
                im.waveAImage = image((*prof)["a"]["file"].asStr(), true);
                im.waveBImage = image((*prof)["b"]["file"].asStr(), true);
                if (im.waveAImage >= 0) {
                    im.waterDepth = true;
                    im.waveST1 = vec4((*prof)["a"]["st"], im.waveST1);
                    im.waveST2 = vec4((*prof)["b"]["st"], im.waveST2);
                    im.wavePower = vec4((*prof)["bump"], im.wavePower);
                    im.depthPower = vec4((*prof)["optical"], im.depthPower);
                    im.reflectTint = vec4((*prof)["reflection"], im.reflectTint);
                    ++st.waterDepth;
                    const Value* wd = hasWater ? waterData.get(mid.c_str()) : nullptr;
                    if (wd && (*wd)["cube"].isObject()) {
                        im.waterCubeImage = waterCube((*wd)["cube"]["prefix"].asStr());
                        if (im.waterCubeImage >= 0) ++st.waterCube;
                    }
                }
            } else if (prof) {
                TE_LOG_INFO("cooker", "lacmap: nuoc '%s' kind '%s' -> nuoc don gian (chua ho tro)", im.name.c_str(), (*prof)["kind"].asStr().c_str());
            }
        } else if (kind == "ground") {
            im.forceTemplate = "opaque";
            im.forceDoubleSided = 0;
            im.splat = true;
            im.twoSidedLit = true;
            im.baseColorImage = image(m["control"].asStr(), true);
            const Value& layers = m["layers"];
            const Value& stv = m["st"];
            i32 firstLayer = -1;
            for (usize k = 0; k < 4; ++k) {
                const std::string f = layers.at(k).asStr();
                im.splatLayers[k] = f.empty() ? -1 : image(f, false);
                if (firstLayer < 0 && im.splatLayers[k] >= 0) firstLayer = im.splatLayers[k];
                const f32 tile = stv.at(k).at(0).asF(1.0f);
                f32* tilePtr = k == 0 ? &im.splatTiling.x : k == 1 ? &im.splatTiling.y : k == 2 ? &im.splatTiling.z : &im.splatTiling.w;
                *tilePtr = tile > 0.0f ? tile : 1.0f;
            }
            for (i32& l : im.splatLayers) if (l < 0) l = firstLayer;
            im.hasTiling = true;
        } else {
            const std::string mapFile = m["map"].asStr();
            const bool mist = mistCard(m["name"].asStr());
            im.baseColorImage = mist ? mistImage(mapFile) : image(mapFile, false);
            if (im.baseColorImage >= 0) {
                im.baseColor = float4(1, 1, 1, 1);
            } else {
                const bool ice = lower(im.name).find("bing") != std::string::npos;
                const u32 hex = ice ? 0x9bc9dcu : 0xb5a98bu;
                im.baseColor = float4(srgbToLinear(static_cast<f32>((hex >> 16) & 255u) / 255.0f),
                                      srgbToLinear(static_cast<f32>((hex >> 8) & 255u) / 255.0f),
                                      srgbToLinear(static_cast<f32>(hex & 255u) / 255.0f), 1.0f);
            }
            const std::string shaderRef = m["shaderRef"].asStr();
            const bool opaqueShader = hasCutouts && cutouts["opaque"].get(shaderRef.c_str()) != nullptr;
            const Value* cutoffV = hasCutouts ? cutouts["values"].get(mid.c_str()) : nullptr;
            const bool wind = m["wind"].asBool(false);
            const bool cut = !opaqueShader && (cutoffV != nullptr || wind || cutByName(im.name) || cutHuaExact(im.name));
            if (mist) {
                im.forceTemplate = "alpha_blend";
                im.alphaMode = AlphaMode::Blend;
                im.baseColor.w = im.baseColorImage >= 0 ? 0.18f : 0.0f;
            } else if (cut) {
                im.forceTemplate = "alpha_test";
                im.alphaMode = AlphaMode::Mask;
                im.alphaCutoff = cutoffV && cutoffV->isNumber() ? cutoffV->asF() : 0.36f;
                ++st.cut;
            } else {
                im.forceTemplate = "opaque";
            }
            im.wind = wind;
            if (wind) ++st.wind;
            const std::string glow = m["mask"].asStr();
            if (!glow.empty()) {
                im.glowImage = image(glow, true);
                if (im.glowImage >= 0) ++st.glow;
            }
        }
        if (page >= 0 && kind != "water") {
            auto pt = pageTextures.find(page);
            auto event = eventPages.find(page);
            if (event != eventPages.end()) {
                im.lightmapImage = event->second.first;
                im.lightmapMaskImage = event->second.second;
                im.eventBake = true;
                ++st.lightmapped;
            } else if (pt != pageTextures.end()) {
                im.lightmapImage = image(pt->second.first, true);
                if (!pt->second.second.empty()) im.lightmapMaskImage = image(pt->second.second, true);
                if (im.lightmapImage >= 0) ++st.lightmapped;
            }
            // bake thu hai (SECOND_BAKE: environment.groups[1] = dem) tron theo night
            auto npt = im.lightmapImage >= 0 && kind != "ground" ? nightPageTextures.find(page) : nightPageTextures.end();
            if (npt != nightPageTextures.end()) {
                im.nightLightmapImage = image(npt->second.first, true);
                if (!npt->second.second.empty()) im.nightMaskImage = image(npt->second.second, true);
                if (im.nightLightmapImage >= 0) ++st.nightBake;
            }
            // map-render.js: background.specular[mid] -> LIGHTMAP_SPECULAR (gach lat san)
            const Value* sp = hasBackdrops && im.lightmapImage >= 0 ? backdrops["specular"].get(mid.c_str()) : nullptr;
            if (sp) {
                const Value& keyDir = (*sp)["key"];
                const Value& hl = (*sp)["spec"];
                const Value& params = (*sp)["params"];
                float3 k(keyDir.at(0).asF(0), keyDir.at(1).asF(1), keyDir.at(2).asF(0));
                im.specular = true;
                im.specKey = lengthSq(k) > 1e-8f ? normalize(k) : float3(0, 1, 0);
                im.specHighlight = float3(hl.at(0).asF(0), hl.at(1).asF(0), hl.at(2).asF(0));
                im.specGloss = max(1.0f, params.at(2).asF(16.0f));
                im.specFill = (*sp)["strength"].asF(0.0f);
                const Value& main = (*sp)["main"];
                if (main.isArray() && (std::fabs(main.at(0).asF(1) - 1.0f) > 1e-3f || std::fabs(main.at(1).asF(1) - 1.0f) > 1e-3f ||
                                       std::fabs(main.at(2).asF(1) - 1.0f) > 1e-3f)) {
                    TE_LOG_WARN("cooker", "lacmap: specular '%s' mainTint khac 1 -> bo qua (chua ho tro)", im.name.c_str());
                }
                if (im.specFill > 0.0f) TE_LOG_WARN("cooker", "lacmap: specular '%s' co den phu (strength %.2f) -> chua ho tro", im.name.c_str(), static_cast<double>(im.specFill));
                ++st.specular;
            }
        }
        const i32 idx = static_cast<i32>(out.materials.size());
        if (kind == "ground") groundMaterials.insert(idx);
        out.materials.push_back(std::move(im));
        materialIndex[key] = idx;
        ++st.materials;
        return idx;
    }

    void addNode(const std::string& name, const float3x4& local, i32 mesh, const float4& st4) {
        ImportedNode n;
        n.name = name;
        n.local = local;
        n.parent = -1;
        n.mesh = mesh;
        n.lightmapST = st4;
        out.nodes.push_back(std::move(n));
    }

    // --- draw -> mesh + node theo instance ---
    void draws() {
        const Value& dr = data["draws"];
        const Value& attrs = data["attributes"];
        for (usize di = 0; di < dr.size(); ++di) {
            const Value& d = dr.at(di);
            const i64 ai = d.at(0).asI(-1);
            const std::string mid = d.at(2).asStr();
            const i32 page = static_cast<i32>(d.at(3).asI(-1));
            const Value& inst = d.at(4);
            if (ai < 0 || static_cast<usize>(ai) >= attrs.size()) continue;
            const i32 mat = material(mid, page);
            if (mat < 0) {
                ++st.skySkipped;
                continue;
            }
            const Value& a = attrs.at(static_cast<usize>(ai));
            usize vcount = 0, ncount = 0, ucount = 0, u2count = 0, icount = 0;
            const f32* pos = floats(a.at(0), 3, vcount);
            const f32* nrm = floats(a.at(1), 3, ncount);
            const f32* uv = floats(a.at(2), 2, ucount);
            const f32* uv2 = floats(a.at(3), 2, u2count);
            usize ioff = 0;
            if (!pos || vcount == 0 || !range(d.at(1), 4, ioff, icount) || icount < 3) continue;
            const ImportedMaterial& im = out.materials[static_cast<usize>(mat)];
            const Value& m = data["materials"][mid.c_str()];
            const Value& stv = m["st"];
            float4 st4(1, 1, 0, 0);
            if (!im.splat && im.forceTemplate != "water" && stv.isArray() && stv.size() >= 4 && stv.at(0).isNumber()) {
                st4 = float4(stv.at(0).asF(1), stv.at(1).asF(1), stv.at(2).asF(0), stv.at(3).asF(0));
            }
            ImportedPrimitive p;
            p.material = mat;
            p.debugName = im.name + "/" + std::to_string(di);
            p.positions.resize(vcount);
            for (usize i = 0; i < vcount; ++i) p.positions[i] = float3(pos[i * 3], pos[i * 3 + 1], pos[i * 3 + 2]);
            if (nrm && ncount == vcount) {
                p.normals.resize(vcount);
                for (usize i = 0; i < vcount; ++i) p.normals[i] = float3(nrm[i * 3], nrm[i * 3 + 1], nrm[i * 3 + 2]);
            }
            if (uv && ucount == vcount) {
                p.uv0.resize(vcount);
                const bool solid = !im.splat && im.forceTemplate != "water";
                for (usize i = 0; i < vcount; ++i) {
                    const f32 u = uv[i * 2], v = uv[i * 2 + 1];
                    if (solid) {
                        // map-render.js: tc = (u, 1-v); tile(tc, st) = (tc*xy+zw) roi lat y; texture flipY=false
                        // -> toa do mau = (u*sx+sz, 1 - ((1-v)*sy + sw))
                        p.uv0[i] = float2(u * st4.x + st4.z, 1.0f - ((1.0f - v) * st4.y + st4.w));
                    } else {
                        // ground: control lay tai (tc.x, 1-tc.y) = (u, v); lop tile(tc, s) = (u*s, v*s) mod 1 -> uv0 = (u, v)
                        p.uv0[i] = float2(u, v);
                    }
                }
            }
            if (uv2 && u2count == vcount && im.lightmapImage >= 0) {
                p.uv1.resize(vcount);
                for (usize i = 0; i < vcount; ++i) p.uv1[i] = float2(uv2[i * 2], uv2[i * 2 + 1]);
            }
            const u32* idx = reinterpret_cast<const u32*>(bin.data() + ioff);
            p.indices.assign(idx, idx + icount);
            bool bad = false;
            for (u32 x : p.indices) bad = bad || x >= vcount;
            if (bad) {
                TE_LOG_WARN("cooker", "lacmap: draw %zu index ngoai pham vi", di);
                continue;
            }
            ImportedMesh mesh;
            mesh.name = p.debugName;
            mesh.primitives.push_back(std::move(p));
            out.meshes.push_back(std::move(mesh));
            const i32 meshIdx = static_cast<i32>(out.meshes.size() - 1);
            ++st.meshes;
            ++st.draws;
            for (usize ii = 0; ii < inst.size(); ++ii) {
                const Value& row = inst.at(ii);
                if (!row.isArray() || row.size() < 16) continue;
                const float3x4 local = fromColumnMajor16(row);
                float4 lst(1, 1, 0, 0);
                if (row.size() >= 20 && im.lightmapImage >= 0) {
                    lst = float4(row.at(16).asF(1), row.at(17).asF(1), row.at(18).asF(0), row.at(19).asF(0));
                }
                addNode(im.name + "#" + std::to_string(di) + "_" + std::to_string(ii), local, meshIdx, lst);
                ++st.instances;
            }
        }
    }

    // --- apron: luoi mo rong terrain ngoai bien (pipeline/map_edges.py), albedo = lop dat dau tien, UV phang XZ ---
    void apron() {
        const Value& edge = data["edge"];
        if (!edge.isObject()) return;
        // material dat chinh (ground dau tien)
        const Value& mats = data["materials"];
        std::string ground;
        for (const auto& kv : mats.obj) {
            if (kv.second["kind"].asStr() == "ground") {
                ground = kv.first;
                break;
            }
        }
        if (ground.empty()) return;
        usize vcount = 0, ioff = 0, icount = 0;
        const f32* pos = floats(edge["position"], 3, vcount);
        if (!pos || vcount < 3 || !range(edge["index"], 4, ioff, icount) || icount < 3) return;
        const std::string layer0 = mats[ground.c_str()]["layers"].at(0).asStr();
        ImportedMaterial im;
        im.name = "apron";
        im.forceTemplate = "opaque";
        im.forceDoubleSided = 1;
        im.twoSidedLit = true;
        im.baseColorImage = image(layer0, false);
        im.baseColor = float4(0.92f, 0.92f, 0.92f, 1.0f);
        const i32 mat = static_cast<i32>(out.materials.size());
        out.materials.push_back(im);
        groundMaterials.insert(mat);
        ++st.materials;
        ImportedPrimitive p;
        p.material = mat;
        p.debugName = "apron";
        p.positions.resize(vcount);
        p.uv0.resize(vcount);
        for (usize i = 0; i < vcount; ++i) {
            p.positions[i] = float3(pos[i * 3], pos[i * 3 + 1], pos[i * 3 + 2]);
            p.uv0[i] = float2(pos[i * 3] * 0.18f, pos[i * 3 + 2] * 0.18f);
        }
        const u32* idx = reinterpret_cast<const u32*>(bin.data() + ioff);
        p.indices.assign(idx, idx + icount);
        for (u32& x : p.indices) if (x >= vcount) x = 0;
        // phap tuyen theo dien tich (computeVertexNormals)
        p.normals.assign(vcount, float3(0, 0, 0));
        for (usize i = 0; i + 2 < p.indices.size(); i += 3) {
            const float3 a = p.positions[p.indices[i]], b = p.positions[p.indices[i + 1]], c = p.positions[p.indices[i + 2]];
            const float3 n = cross(b - a, c - a);
            p.normals[p.indices[i]] += n;
            p.normals[p.indices[i + 1]] += n;
            p.normals[p.indices[i + 2]] += n;
        }
        for (float3& n : p.normals) {
            const f32 l = length(n);
            n = l > 1e-12f ? n / l : float3(0, 1, 0);
        }
        ImportedMesh mesh;
        mesh.name = "apron";
        mesh.primitives.push_back(std::move(p));
        out.meshes.push_back(std::move(mesh));
        addNode("apron", float3x4::identity(), static_cast<i32>(out.meshes.size() - 1), float4(1, 1, 0, 0));
        ++st.apron;
        ++st.meshes;
    }

    // --- bed depth cho nuoc do sau mau (map-render.js groundDepth): raster terrain + apron nhin tu tren xuong trong khung
    // edge.xz, cao do trong edge.height -> z = (high - y)/(high - low) (0 = cao nhat, 1 = khong co dat), ghi RG hi/lo depth16.
    void bed() {
        bool any = false;
        for (const ImportedMaterial& m : out.materials) any = any || m.waterDepth;
        const Value& edge = data["edge"];
        if (!any || !edge.isObject() || groundMaterials.empty()) return;
        const Value& xz = edge["xz"];
        const Value& hv = edge["height"];
        if (!xz.isArray() || xz.size() < 3 || !hv.isArray() || hv.size() < 2) return;
        const f32 x0 = xz.at(0).asF(), z0 = xz.at(1).asF(), size = xz.at(2).asF();
        const f32 low = hv.at(0).asF(), high = hv.at(1).asF();
        if (size <= 0.0f || high <= low) return;
        const u32 n = 1024;
        std::vector<f32> top(static_cast<usize>(n) * n, -1e30f);
        const f32 scale = static_cast<f32>(n) / size;
        u32 tris = 0;
        for (const ImportedNode& node : out.nodes) {
            if (node.mesh < 0) continue;
            const ImportedMesh& mesh = out.meshes[static_cast<usize>(node.mesh)];
            for (const ImportedPrimitive& p : mesh.primitives) {
                if (!groundMaterials.count(p.material)) continue;
                for (usize i = 0; i + 2 < p.indices.size(); i += 3) {
                    float3 v[3];
                    for (u32 k = 0; k < 3; ++k) v[k] = transformPoint(node.local, p.positions[p.indices[i + k]]);
                    // toa do texel lien tuc (tam texel i = i + 0.5)
                    f32 ux[3], uz[3];
                    f32 minx = 1e30f, maxx = -1e30f, minz = 1e30f, maxz = -1e30f;
                    for (u32 k = 0; k < 3; ++k) {
                        ux[k] = (v[k].x - x0) * scale;
                        uz[k] = (v[k].z - z0) * scale;
                        minx = min(minx, ux[k]);
                        maxx = max(maxx, ux[k]);
                        minz = min(minz, uz[k]);
                        maxz = max(maxz, uz[k]);
                    }
                    if (maxx < 0.0f || maxz < 0.0f || minx >= static_cast<f32>(n) || minz >= static_cast<f32>(n)) continue;
                    const f32 area = (ux[1] - ux[0]) * (uz[2] - uz[0]) - (ux[2] - ux[0]) * (uz[1] - uz[0]);
                    if (std::fabs(area) < 1e-12f) continue;
                    const i32 ix0 = max(0, static_cast<i32>(std::floor(minx - 0.5f))), ix1 = min(static_cast<i32>(n) - 1, static_cast<i32>(std::ceil(maxx - 0.5f)));
                    const i32 iz0 = max(0, static_cast<i32>(std::floor(minz - 0.5f))), iz1 = min(static_cast<i32>(n) - 1, static_cast<i32>(std::ceil(maxz - 0.5f)));
                    const f32 inv = 1.0f / area;
                    ++tris;
                    for (i32 iz = iz0; iz <= iz1; ++iz) {
                        const f32 pz = static_cast<f32>(iz) + 0.5f;
                        for (i32 ix = ix0; ix <= ix1; ++ix) {
                            const f32 px = static_cast<f32>(ix) + 0.5f;
                            const f32 w0 = ((ux[1] - px) * (uz[2] - pz) - (ux[2] - px) * (uz[1] - pz)) * inv;
                            const f32 w1 = ((ux[2] - px) * (uz[0] - pz) - (ux[0] - px) * (uz[2] - pz)) * inv;
                            const f32 w2 = 1.0f - w0 - w1;
                            if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;
                            const f32 y = w0 * v[0].y + w1 * v[1].y + w2 * v[2].y;
                            f32& t = top[static_cast<usize>(iz) * n + static_cast<usize>(ix)];
                            if (y > t) t = y;
                        }
                    }
                }
            }
        }
        std::vector<u8> rgba(static_cast<usize>(n) * n * 4);
        u32 covered = 0;
        for (usize i = 0; i < top.size(); ++i) {
            u32 v16 = 65535;
            if (top[i] > -1e29f) {
                const f32 z = clamp((high - top[i]) / (high - low), 0.0f, 0.9999f);
                v16 = static_cast<u32>(z * 65535.0f + 0.5f);
                ++covered;
            }
            rgba[i * 4 + 0] = static_cast<u8>(v16 >> 8);
            rgba[i * 4 + 1] = static_cast<u8>(v16 & 0xFFu);
            rgba[i * 4 + 2] = 0;
            rgba[i * 4 + 3] = 255;
        }
        ImportedImage img;
        img.name = "bed/" + id;
        img.linear = true;
        img.raw = true; // hi/lo 16 bit: khong nen ASTC
        img.encoded = encodePngRgba8(n, n, rgba);
        const i32 idx = static_cast<i32>(out.images.size());
        out.images.push_back(std::move(img));
        ++st.images;
        for (ImportedMaterial& m : out.materials) {
            if (!m.waterDepth) continue;
            m.bedImage = idx;
            m.bedRect = float4(x0, z0, size, low);
            m.bedHigh = high;
        }
        st.bed = true;
        TE_LOG_INFO("cooker", "lacmap: bed depth %ux%u tu %u tam giac dat, phu %.0f%%, cao do %.1f..%.1f", n, n, tris,
                    100.0 * covered / static_cast<double>(top.size()), static_cast<double>(low), static_cast<double>(high));
    }

    // --- lop nen troi (map-backdrop.js): nui + (bo qua lop may cuon) ---
    void backdrop() {
        if (!hasBackdrops) return;
        const Value& scene = backdrops["scenes"][id.c_str()];
        const Value& layers = scene["layers"];
        for (usize li = 0; li < layers.size(); ++li) {
            const Value& layer = layers.at(li);
            const std::string meshRef = layer["mesh"].asStr();
            const Value& mesh = backdrops["meshes"][meshRef.c_str()];
            const Value& materials = layer["materials"];
            if (!mesh.isObject()) continue;
            const Value& xyz = mesh["xyz"];
            const Value& uv = mesh["uv"];
            const Value& rgba = mesh["rgba"];
            const Value& parts = mesh["parts"];
            const usize vcount = xyz.size() / 3;
            if (vcount == 0) continue;
            for (usize slot = 0; slot < materials.size(); ++slot) {
                const std::string ref = materials.at(slot).asStr();
                if (ref.empty()) continue;
                const Value& bm = backdrops["materials"][ref.c_str()];
                if (bm["kind"].asStr() != "mountains") {
                    continue; // lop may cuon/cap: chua ho tro
                }
                const Value& part = parts.at(slot);
                if (part.size() < 3) continue;
                ImportedMaterial im;
                im.name = bm["name"].asStr().empty() ? ("backdrop" + std::to_string(li)) : bm["name"].asStr();
                im.forceTemplate = "alpha_blend";
                im.forceSky = 1;
                im.backdrop = true;
                im.forceDoubleSided = 1;
                im.forceDepthWrite = 0;
                const Value& tint = bm["tint"];
                im.baseColor = float4(tint.at(0).asF(1), tint.at(1).asF(1), tint.at(2).asF(1), tint.at(3).asF(1));
                const Value& main = bm["main"];
                im.baseColorImage = main.isObject() ? image(main["file"].asStr(), true) : -1;
                const i32 mat = static_cast<i32>(out.materials.size());
                out.materials.push_back(im);
                ++st.materials;
                ImportedPrimitive p;
                p.material = mat;
                p.debugName = "backdrop/" + im.name;
                p.positions.resize(vcount);
                for (usize i = 0; i < vcount; ++i) {
                    p.positions[i] = float3(xyz.at(i * 3).asF(), xyz.at(i * 3 + 1).asF(), xyz.at(i * 3 + 2).asF());
                }
                if (uv.size() >= vcount * 2) {
                    p.uv0.resize(vcount);
                    const float4 mst = main.isObject() && main["st"].isArray()
                                           ? float4(main["st"].at(0).asF(1), main["st"].at(1).asF(1), main["st"].at(2).asF(0), main["st"].at(3).asF(0))
                                           : float4(1, 1, 0, 0);
                    for (usize i = 0; i < vcount; ++i) {
                        // st = (u, 1-v); p = st*xy+zw; lay (p.x, 1-p.y)
                        const f32 sx = uv.at(i * 2).asF(), sy = 1.0f - uv.at(i * 2 + 1).asF();
                        p.uv0[i] = float2(sx * mst.x + mst.z, 1.0f - (sy * mst.y + mst.w));
                    }
                }
                if (rgba.size() >= vcount * 4) {
                    p.colors.resize(vcount);
                    for (usize i = 0; i < vcount; ++i) {
                        p.colors[i] = float4(rgba.at(i * 4).asF() / 255.0f, rgba.at(i * 4 + 1).asF() / 255.0f,
                                             rgba.at(i * 4 + 2).asF() / 255.0f, rgba.at(i * 4 + 3).asF() / 255.0f);
                    }
                }
                p.indices.resize(part.size());
                for (usize i = 0; i < part.size(); ++i) {
                    const i64 x = part.at(i).asI();
                    p.indices[i] = x >= 0 && static_cast<usize>(x) < vcount ? static_cast<u32>(x) : 0u;
                }
                const std::string meshName = p.debugName;
                ImportedMesh m;
                m.name = meshName;
                m.primitives.push_back(std::move(p));
                out.meshes.push_back(std::move(m));
                addNode(meshName, fromColumnMajor16(layer["matrix"]), static_cast<i32>(out.meshes.size() - 1), float4(1, 1, 0, 0));
                ++st.backdropLayers;
                ++st.meshes;
            }
        }
    }

    // --- panorama troi (map-sky.js / atmosphere.js makeSky): SkyCube cua sky.json + anh profile ban ngay ---
    void skybox(i32 skyImage) {
        if (!hasSky || skyImage < 0) return;
        const Value& cube = skyJson["SkyCube"];
        if (!cube.isArray() || cube.size() < 3) return;
        const Value& xyz = cube.at(0);
        const Value& uv = cube.at(1);
        const Value& idx = cube.at(2);
        const usize vcount = xyz.size() / 3;
        if (vcount == 0 || idx.size() < 3) return;
        ImportedMaterial im;
        im.name = "skybox";
        im.forceTemplate = "unlit";
        im.forceSky = 1;
        im.skybox = true;
        im.forceDoubleSided = 1;
        im.baseColorImage = skyImage;
        const i32 mat = static_cast<i32>(out.materials.size());
        out.materials.push_back(im);
        ++st.materials;
        ImportedPrimitive p;
        p.material = mat;
        p.debugName = "skybox";
        p.positions.resize(vcount);
        p.uv0.resize(vcount);
        for (usize i = 0; i < vcount; ++i) {
            p.positions[i] = float3(xyz.at(i * 3).asF(), xyz.at(i * 3 + 1).asF(), xyz.at(i * 3 + 2).asF());
            // uv = (a, clamp(.88 + (v - .5) * 4.5)); three Texture flipY -> TEngine lat y
            const f32 a = uv.at(i * 2).asF(), v = uv.at(i * 2 + 1).asF();
            const f32 ty = clamp(0.88f + (v - 0.5f) * 4.5f, 0.0f, 1.0f);
            p.uv0[i] = float2(a, 1.0f - ty);
        }
        p.indices.resize(idx.size());
        for (usize i = 0; i < idx.size(); ++i) {
            const i64 x = idx.at(i).asI();
            p.indices[i] = x >= 0 && static_cast<usize>(x) < vcount ? static_cast<u32>(x) : 0u;
        }
        ImportedMesh m;
        m.name = "skybox";
        m.primitives.push_back(std::move(p));
        out.meshes.push_back(std::move(m));
        // mesh goc nho (quanh camera) -> phong to de khong bi cat near plane; huong khong doi
        const f32 s = 1000.0f;
        addNode("skybox", float3x4{{s, 0, 0, 0}, {0, s, 0, 0}, {0, 0, s, 0}}, static_cast<i32>(out.meshes.size() - 1), float4(1, 1, 0, 0));
        st.skybox = true;
        ++st.meshes;
    }

    // --- moi truong (environment/<id>.json + backdrops.scenes[id].settings/slots + profiles) ---
    i32 environment() {
        using namespace resource;
        ImportedEnvironment& e = out.environment;
        e = ImportedEnvironment{};
        ZoneEnvHeader& h = e.header;
        h.header.type = static_cast<u16>(AssetType::ZoneEnv);
        static const Value kNoScene;
        const Value& scene = hasBackdrops ? backdrops["scenes"][id.c_str()] : kNoScene;
        const Value& settings = scene["settings"];
        // RenderSettings
        h.fog = float4(settings["mode"].asF(3.0f), settings["start"].asF(30.0f), settings["end"].asF(50.0f), settings["density"].asF(0.01f));
        const Value& fc = settings["color"];
        h.fogColor = float4(fc.at(0).asF(0.39f), fc.at(1).asF(0.55f), fc.at(2).asF(1.0f), 1.0f);
        const Value& am = settings["ambient"];
        h.ambient = float4(am.at(0).asF(0.63f), am.at(1).asF(0.76f), am.at(2).asF(0.93f), settings["intensity"].asF(1.0f));
        if (settings["fog"].asBool(true)) h.header.flags |= ZoneEnvFlag_Fog;
        // mat troi: Directional light manh nhat
        h.sunDir = float3(0.527f, 0.600f, -0.602f);
        h.sunIntensity = 1.2f;
        h.sunColor = float4(1.0f, 0.886f, 0.741f, 0.0f);
        f32 bestI = -1.0f;
        if (hasEnv) {
            const Value& lights = env["lights"];
            for (usize i = 0; i < lights.size(); ++i) {
                const Value& l = lights.at(i);
                if (l["kind"].asI() != 1) continue;
                const f32 in = l["intensity"].asF(1.0f);
                if (in <= bestI) continue;
                bestI = in;
                const Value& f = l["forward"];
                const float3 fwd(f.at(0).asF(), f.at(1).asF(), f.at(2).asF());
                if (lengthSq(fwd) > 1e-8f) h.sunDir = normalize(float3(0, 0, 0) - fwd);
                h.sunIntensity = in;
                const Value& c = l["rgb"];
                h.sunColor = float4(c.at(0).asF(1), c.at(1).asF(1), c.at(2).asF(1), 0.0f);
            }
        }
        // lich
        h.schedule = float4(4, 8, 16, 20);
        h.scheduleSlot[0] = 1;
        h.scheduleSlot[1] = 2;
        h.scheduleSlot[2] = 3;
        h.scheduleSlot[3] = 0;
        const std::string mode = hasEnv ? env["mode"].asStr() : "";
        if (mode == "event") h.header.flags |= ZoneEnvFlag_Event;
        if (mode == "cycle") {
            h.header.flags |= ZoneEnvFlag_Cycle;
            const Value& sch = env["schedule"];
            if (sch.size() == 4) {
                for (usize i = 0; i < 4; ++i) {
                    f32* hourPtr = i == 0 ? &h.schedule.x : i == 1 ? &h.schedule.y : i == 2 ? &h.schedule.z : &h.schedule.w;
                    *hourPtr = sch.at(i).at(0).asF();
                    h.scheduleSlot[i] = static_cast<u32>(sch.at(i).at(1).asI()) & 3u;
                }
            }
        }
        if (hasEnv) {
            const Value& sup = env["supported"];
            for (usize i = 0; i < sup.size(); ++i) {
                if (sup.at(i).asStr() == "rain") h.header.flags |= ZoneEnvFlag_RainSupported;
                if (sup.at(i).asStr() == "snow") h.header.flags |= ZoneEnvFlag_SnowSupported;
            }
        }
        // profile
        static const f32 kNights[4] = {1.0f, 0.31f, 0.0f, 0.16f};
        i32 daySky = -1;
        auto addProfile = [&](u32 slot, const Value& prof) {
            ZoneEnvProfile p;
            p.slot = slot;
            const i64 group = prof["group"].asI();
            if (mode == "event" && group >= 0 && group < 6 && static_cast<usize>(group) < env["groups"].size())
                p.bakeGroup = static_cast<u32>(group);
            p.night = kNights[slot & 3u];
            const std::string name = lower(prof["name"].asStr());
            if (name.find("night") != std::string::npos) p.flags |= ZoneEnvProfileFlag_Night;
            const Value& sun = prof["sun"];
            if (sun.size() >= 4) {
                p.sun = float4(sun.at(1).asF(1), sun.at(2).asF(1), sun.at(3).asF(1), sun.at(0).asF(1));
            } else {
                p.sun = float4(1.0f, 0.886f, 0.741f, 0.8f);
            }
            // khi hau: backdrops.profiles[slots[slot]]
            const Value* climate = nullptr;
            if (hasBackdrops) {
                const Value& slots = scene["slots"];
                const std::string ref = slots[std::to_string(slot).c_str()].asStr();
                if (!ref.empty()) climate = backdrops["profiles"].get(ref.c_str());
                if (!climate && !prof["ref"].asStr().empty()) climate = backdrops["profiles"].get(prof["ref"].asStr().c_str());
            }
            float4 color = h.fogColor;
            float4 mountains(1, 1, 1, 1);
            float4 fogHigh(h.fog.w, h.fog.y, h.fog.z, 0.0f), fogLow(h.fog.w, h.fog.y, h.fog.z, 0.0f);
            if (climate) {
                const Value& c = (*climate)["color"];
                if (c.size() >= 3) color = float4(c.at(0).asF(), c.at(1).asF(), c.at(2).asF(), 1.0f);
                const Value& mt = (*climate)["mountains"];
                if (mt.size() >= 3) mountains = float4(mt.at(0).asF(1), mt.at(1).asF(1), mt.at(2).asF(1), mt.at(3).asF(1));
                const Value& fog = (*climate)["fog"];
                const Value& fh = fog["High"];
                const Value& fl = fog["Low"];
                if (fh.isObject()) fogHigh = float4(fh["density"].asF(h.fog.w), fh["start"].asF(h.fog.y), fh["end"].asF(h.fog.z), 0.0f);
                if (fl.isObject()) fogLow = float4(fl["density"].asF(fogHigh.x), fl["start"].asF(fogHigh.y), fl["end"].asF(fogHigh.z), 0.0f);
            }
            p.haze = float4(srgbToLinear(color.x), srgbToLinear(color.y), srgbToLinear(color.z), 1.0f);
            p.mountains = mountains;
            p.fogHigh = fogHigh;
            p.fogLow = fogLow;
            p.ambient = float4(0, 0, 0, 0); // palette co dinh trong evalZoneEnv
            // anh troi
            const i32 skyImg = environmentImage(prof["sky"].asI(-1), false);
            if (slot == 2 && skyImg >= 0) daySky = skyImg;
            e.profiles.push_back(p);
            e.profileSkyImage.push_back(skyImg);
            e.profileLutImage.push_back(env["lut"].asBool(false) ? environmentImage(prof["lut"].asI(-1), true) : -1);
        };
        if (hasEnv && env["profiles"].isObject()) {
            for (const auto& kv : env["profiles"].obj) {
                const u32 slot = static_cast<u32>(std::atoi(kv.first.c_str()));
                if (slot > 19) continue;
                addProfile(slot, kv.second);
            }
        }
        if (e.profiles.empty()) {
            // khong co bang moi truong: 1 profile ban ngay tu RenderSettings (de lightmap van duoc ap dung)
            Value none;
            addProfile(2, none);
            h.header.flags &= ~static_cast<u32>(ZoneEnvFlag_Cycle);
        }
        e.present = true;
        st.environment = true;
        return daySky;
    }

    bool run() {
        // lightmap theo trang: environment.groups[0].pages uu tien, roi data.lights
        const Value& lights = data["lights"];
        for (usize i = 0; i < lights.size(); ++i) {
            pageTextures[static_cast<i32>(i)] = {lights.at(i).at(0).asStr(), lights.at(i).at(1).asStr()};
        }
        if (hasEnv) {
            const Value& groups = env["groups"];
            const Value& pages = groups.at(0)["pages"];
            for (usize i = 0; i < pages.size(); ++i) {
                if (!pages.at(i).at(0).asStr().empty()) {
                    pageTextures[static_cast<i32>(i)] = {pages.at(i).at(0).asStr(), pages.at(i).at(1).asStr()};
                }
            }
            // map-render.js: 2 nhom -> SECOND_BAKE, nhieu hon -> EVENT_BAKE.
            if (groups.size() == 2) {
                const Value& nightPages = groups.at(1)["pages"];
                for (usize i = 0; i < nightPages.size(); ++i) {
                    if (nightPages.at(i).isArray() && !nightPages.at(i).at(0).asStr().empty()) {
                        nightPageTextures[static_cast<i32>(i)] = {nightPages.at(i).at(0).asStr(), nightPages.at(i).at(1).asStr()};
                    }
                }
            } else if (groups.size() > 2 && groups.size() <= 6 && env["mode"].asStr() == "event") {
                eventBake(groups);
            } else if (groups.size() > 2) {
                TE_LOG_WARN("cooker", "lacmap: %zu nhom lightmap (event bake) -> chi dung nhom 0", groups.size());
            }
        }
        draws();
        apron();
        bed();
        backdrop();
        const i32 daySky = environment();
        skybox(daySky);
        return st.meshes > 0;
    }
};

} // namespace

bool isLacMapInput(const char* path) {
    const fs::path p(path);
    if (p.extension() != ".json") return false;
    std::error_code ec;
    return fs::exists(p.parent_path() / (p.stem().string() + ".bin"), ec);
}

bool importLacMap(const char* jsonPath, ImportedScene& out, LacMapStats& stats) {
    Importer im(out, stats);
    const fs::path jp(jsonPath);
    im.dir = jp.parent_path();
    im.id = jp.stem().string();
    out.name = im.id;
    if (!loadJson(jp, im.data, true)) return false;
    {
        Vector<u8> bytes;
        const fs::path bp = im.dir / (im.id + ".bin");
        if (!platform::readFile(bp.string().c_str(), bytes)) {
            TE_LOG_ERROR("cooker", "lacmap: khong doc duoc '%s'", bp.string().c_str());
            return false;
        }
        im.bin.assign(bytes.data(), bytes.data() + bytes.size());
    }
    im.hasEnv = loadJson(im.dir / "environment" / (im.id + ".json"), im.env, false);
    im.hasBackdrops = loadJson(im.dir / "environment" / "backdrops.json", im.backdrops, false);
    im.hasCutouts = loadJson(im.dir / "cutouts.json", im.cutouts, false);
    im.hasSky = loadJson(im.dir / "sky.json", im.skyJson, false);
    im.hasEnvTex = loadJson(im.dir / "environment" / "textures.json", im.envTextures, false);
    im.hasWater = loadJson(im.dir / "water" / (im.id + ".json"), im.waterData, false);
    im.hasWaterProfiles = loadJson(im.dir / "water" / "profiles.json", im.waterProfiles, false);
    if (!im.hasEnv) TE_LOG_WARN("cooker", "lacmap: khong co environment/%s.json -> profile ban ngay mac dinh", im.id.c_str());
    if (!im.run()) {
        TE_LOG_ERROR("cooker", "lacmap: '%s' khong co draw nao", jsonPath);
        return false;
    }
    return true;
}

} // namespace te::cook
