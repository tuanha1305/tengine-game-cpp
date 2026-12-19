#include "cook_vfx.h"

#include "cook_mesh.h"
#include "import_gltf.h"

#include <te/core/log.h>
#include <te/core/math/math.h>
#include <te/core/time.h>
#include <te/platform/platform.h>
#include <te/resource/asset_views.h>

#include <pugixml.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace te::cook {

using namespace resource;
namespace fs = std::filesystem;

namespace {

constexpr u32 kMaxEmitters = 16;

std::string safeStem(const fs::path& p) {
    std::string stem = p.stem().string();
    for (char& c : stem) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) c = '_';
    }
    return stem;
}

bool parseHexColor(const char* s, u32& out) {
    while (*s == ' ') ++s;
    if (*s != '#') return false;
    const usize n = std::strlen(s + 1);
    usize len = 0;
    while (len < n && s[1 + len] != ' ' && s[1 + len] != '>') ++len;
    if (len != 6 && len != 8) return false;
    u32 v = 0;
    for (usize i = 1; i <= len; ++i) {
        const char c = s[i];
        u32 d;
        if (c >= '0' && c <= '9') d = static_cast<u32>(c - '0');
        else if (c >= 'a' && c <= 'f') d = static_cast<u32>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = static_cast<u32>(c - 'A' + 10);
        else return false;
        v = (v << 4) | d;
    }
    if (len == 6) v = (v << 8) | 0xFFu;
    const u32 r = v >> 24, g = (v >> 16) & 0xFFu, b = (v >> 8) & 0xFFu, a = v & 0xFFu;
    out = r | (g << 8) | (b << 16) | (a << 24); // R byte thap (khop UiNodeData)
    return true;
}

// "a,b" | "a" -> [a, b]
void parseRange(const char* s, f32& a, f32& b, f32 defA, f32 defB) {
    a = defA;
    b = defB;
    if (!s || !*s) return;
    char* end = nullptr;
    a = static_cast<f32>(std::strtod(s, &end));
    b = a;
    while (end && (*end == ' ' || *end == ',')) {
        const bool comma = *end == ',';
        ++end;
        if (comma || (*end >= '0' && *end <= '9') || *end == '-' || *end == '.') {
            b = static_cast<f32>(std::strtod(end, &end));
            break;
        }
    }
}
float3 parseVec3(const char* s, float3 def) {
    if (!s || !*s) return def;
    float3 v = def;
    char* end = nullptr;
    v.x = static_cast<f32>(std::strtod(s, &end));
    if (end && *end) {
        while (*end == ' ' || *end == ',') ++end;
        v.y = static_cast<f32>(std::strtod(end, &end));
        while (*end == ' ' || *end == ',') ++end;
        v.z = static_cast<f32>(std::strtod(end, &end));
    } else {
        v.y = v.z = v.x;
    }
    return v;
}
float2 parseVec2(const char* s, float2 def) {
    if (!s || !*s) return def;
    float2 v = def;
    char* end = nullptr;
    v.x = static_cast<f32>(std::strtod(s, &end));
    if (end && *end) {
        while (*end == ' ' || *end == ',') ++end;
        v.y = static_cast<f32>(std::strtod(end, &end));
    } else {
        v.y = v.x;
    }
    return v;
}
bool parseBool(const char* s, bool def) {
    if (!s || !*s) return def;
    return !(std::strcmp(s, "false") == 0 || std::strcmp(s, "0") == 0 || std::strcmp(s, "off") == 0 || std::strcmp(s, "no") == 0);
}

// gradient "#c0 > #c1 > #c2" (1..8 moc, cach deu) -> LUT 8 mau
bool parseGradient(const char* s, u32 lut[8]) {
    u32 stops[8];
    u32 n = 0;
    const char* p = s;
    while (p && *p && n < 8) {
        while (*p == ' ' || *p == '>') ++p;
        if (!*p) break;
        if (!parseHexColor(p, stops[n])) return false;
        ++n;
        while (*p && *p != '>') ++p;
    }
    if (n == 0) return false;
    for (u32 i = 0; i < 8; ++i) {
        if (n == 1) {
            lut[i] = stops[0];
            continue;
        }
        const f32 t = static_cast<f32>(i) / 7.0f * static_cast<f32>(n - 1);
        const u32 a = static_cast<u32>(t);
        const u32 b = std::min(a + 1, n - 1);
        const f32 k = t - static_cast<f32>(a);
        u32 out = 0;
        for (u32 ch = 0; ch < 4; ++ch) {
            const f32 ca = static_cast<f32>((stops[a] >> (ch * 8)) & 0xFFu), cb = static_cast<f32>((stops[b] >> (ch * 8)) & 0xFFu);
            const u32 c = static_cast<u32>(lerp(ca, cb, k) + 0.5f) & 0xFFu;
            out |= c << (ch * 8);
        }
        lut[i] = out;
    }
    return true;
}

struct Ctx {
    PakSetWriter* pak = nullptr;
    TextureEncoder* enc = nullptr;
    VfxCookStats* stats = nullptr;
    fs::path dir;
    std::map<std::string, AssetId> textures, meshes;

    AssetId textureRef(const char* v) {
        if (!v || !*v) return kInvalidAssetId;
        std::string name = v;
        if (name.rfind("@tex/", 0) == 0) name = name.substr(5);
        auto it = textures.find(name);
        if (it != textures.end()) return it->second;
        const std::string logical = "vfx/" + name;
        const AssetId id = makeAssetId(logical.c_str());
        if (pak->contains(id)) return textures[name] = id;
        ImportedImage img;
        img.name = name;
        Vector<u8> bytes;
        const char* exts[] = {".png", ".jpg", ".tga", ".bmp"};
        bool found = false;
        for (const char* ext : exts) {
            const std::string p = (dir / (name + ext)).generic_string();
            if (platform::readFile(p.c_str(), bytes)) {
                found = true;
                break;
            }
        }
        if (!found) {
            TE_LOG_WARN("cooker", "  vfx: thieu anh '%s' (%s/%s.png)", v, dir.generic_string().c_str(), name.c_str());
            ++stats->missing;
            return textures[name] = kInvalidAssetId;
        }
        img.encoded.assign(bytes.data(), bytes.data() + bytes.size());
        DecodedImage dec;
        if (!decodeImage(img, dec)) {
            ++stats->missing;
            return textures[name] = kInvalidAssetId;
        }
        Vector<u8> blob;
        if (enc->encode(dec, true, blob) == 0) {
            ++stats->errors;
            return textures[name] = kInvalidAssetId;
        }
        if (!pak->add(logical.c_str(), AssetType::Texture, blob.span())) {
            TE_LOG_WARN("cooker", "  vfx: texture '%s' trung ten", logical.c_str());
        } else {
            ++stats->textures;
            stats->bytes += blob.size();
        }
        return textures[name] = id;
    }

    AssetId meshRef(const char* v) {
        if (!v || !*v) return kInvalidAssetId;
        const std::string key = v;
        auto it = meshes.find(key);
        if (it != meshes.end()) return it->second;
        const fs::path file = dir / key;
        const std::string logical = "vfx/mesh/" + safeStem(file);
        const AssetId id = makeAssetId(logical.c_str());
        if (pak->contains(id)) return meshes[key] = id;
        ImportedScene sc;
        if (!importGltf(file.generic_string().c_str(), sc) || sc.meshes.empty() || sc.meshes[0].primitives.empty()) {
            TE_LOG_WARN("cooker", "  vfx: khong nhap duoc mesh '%s'", file.generic_string().c_str());
            ++stats->missing;
            return meshes[key] = kInvalidAssetId;
        }
        const ImportedPrimitive& prim = sc.meshes[0].primitives[0];
        if (prim.uv0.empty()) TE_LOG_WARN("cooker", "  vfx: mesh '%s' khong co UV (texture se lech)", key.c_str());
        if (!prim.joints.empty()) {
            TE_LOG_WARN("cooker", "  vfx: mesh '%s' co skin, khong dung duoc cho particle", key.c_str());
            ++stats->errors;
            return meshes[key] = kInvalidAssetId;
        }
        MeshCookResult r;
        if (!cookMesh(prim, false, r)) {
            ++stats->errors;
            return meshes[key] = kInvalidAssetId;
        }
        if (!pak->add(logical.c_str(), AssetType::Mesh, r.blob.span())) {
            TE_LOG_WARN("cooker", "  vfx: mesh '%s' trung ten", logical.c_str());
        } else {
            ++stats->meshes;
            stats->bytes += r.blob.size();
        }
        return meshes[key] = id;
    }
};

bool parseEmitter(Ctx& ctx, const pugi::xml_node& n, VfxEmitterData& e, const char* effectName) {
    auto attr = [&](const char* name) -> const char* {
        const pugi::xml_attribute a = n.attribute(name);
        return a ? a.as_string() : nullptr;
    };
    auto num = [&](const char* name, f32 def) {
        const pugi::xml_attribute a = n.attribute(name);
        return a ? a.as_float(def) : def;
    };
    const char* ename = attr("name") ? attr("name") : "?";
    bool ok = true;
    // hinh ve
    if (const char* m = attr("mode")) {
        if (!std::strcmp(m, "billboard")) e.renderMode = static_cast<u8>(VfxRenderMode::Billboard);
        else if (!std::strcmp(m, "stretched")) e.renderMode = static_cast<u8>(VfxRenderMode::Stretched);
        else if (!std::strcmp(m, "mesh")) e.renderMode = static_cast<u8>(VfxRenderMode::Mesh);
        else if (!std::strcmp(m, "trail")) e.renderMode = static_cast<u8>(VfxRenderMode::Trail);
        else if (!std::strcmp(m, "ring")) e.renderMode = static_cast<u8>(VfxRenderMode::Ring);
        else {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: mode '%s' khong hop le (billboard|stretched|mesh|trail|ring)", effectName, ename, m);
            ok = false;
        }
    }
    if (const char* b = attr("blend")) {
        if (!std::strcmp(b, "additive")) e.blend = static_cast<u8>(VfxBlend::Additive);
        else if (!std::strcmp(b, "alpha")) e.blend = static_cast<u8>(VfxBlend::Alpha);
        else {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: blend '%s' khong hop le (additive|alpha)", effectName, ename, b);
            ok = false;
        }
    }
    if (const char* s = attr("shape")) {
        if (!std::strcmp(s, "point")) e.shape = static_cast<u8>(VfxShape::Point);
        else if (!std::strcmp(s, "sphere")) e.shape = static_cast<u8>(VfxShape::Sphere);
        else if (!std::strcmp(s, "cone")) e.shape = static_cast<u8>(VfxShape::Cone);
        else if (!std::strcmp(s, "box")) e.shape = static_cast<u8>(VfxShape::Box);
        else if (!std::strcmp(s, "circle")) e.shape = static_cast<u8>(VfxShape::Circle);
        else {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: shape '%s' khong hop le", effectName, ename, s);
            ok = false;
        }
    }
    e.texture = ctx.textureRef(attr("texture"));
    if (e.renderMode == static_cast<u8>(VfxRenderMode::Mesh)) {
        e.mesh = ctx.meshRef(attr("mesh"));
        if (e.mesh == kInvalidAssetId) {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: mode mesh can mesh=\"<file.glb>\"", effectName, ename);
            ok = false;
        }
    }
    e.maxParticles = static_cast<u32>(std::max(1.0f, num("max", 64.0f)));
    e.priority = static_cast<u8>(clamp(num("priority", 128.0f), 0.0f, 255.0f));
    e.duration = num("duration", 2.0f);
    e.delay = num("delay", 0.0f);
    e.rate = num("rate", 10.0f);
    e.burstCount = static_cast<u32>(std::max(0.0f, num("burst", 0.0f)));
    e.burstTime = num("burstTime", 0.0f);
    if (attr("life") && !std::strcmp(attr("life"), "inf")) e.lifeMin = e.lifeMax = 1.0f; // node: VfxNode_RemoveOnLife tat (parseNode)
    else parseRange(attr("life"), e.lifeMin, e.lifeMax, 1.0f, 1.0f);
    parseRange(attr("speed"), e.speedMin, e.speedMax, 1.0f, 1.0f);
    parseRange(attr("size"), e.sizeMin, e.sizeMax, 0.5f, 0.5f);
    e.sizeEndScale = num("sizeEnd", 1.0f);
    parseRange(attr("rotation"), e.rotMin, e.rotMax, 0.0f, 0.0f);
    e.direction = parseVec3(attr("direction"), float3(0.0f, 1.0f, 0.0f));
    e.spread = num("angle", num("spread", 0.0f));
    e.shapeRadius = num("radius", 0.0f);
    e.shapeExtents = parseVec3(attr("extents"), float3(0.0f, 0.0f, 0.0f));
    e.gravity = parseVec3(attr("gravity"), float3(0.0f, 0.0f, 0.0f));
    e.drag = num("drag", 0.0f);
    e.stretch = num("stretch", 1.0f);
    e.inheritVelocity = num("inherit", 0.0f);
    e.softDistance = num("soft", 0.0f);
    e.uvScroll = parseVec2(attr("uvScroll"), float2(0.0f, 0.0f));
    e.trailLife = num("trailLife", 0.3f);
    e.trailMinDist = num("trailStep", 0.05f);
    if (const char* fb = attr("flipbook")) { // "CxR" | "CxR@fps"
        int c = 1, r = 1;
        float fps = 0.0f;
        if (std::sscanf(fb, "%dx%d@%f", &c, &r, &fps) >= 2) {
            e.flipCols = static_cast<u16>(std::max(1, c));
            e.flipRows = static_cast<u16>(std::max(1, r));
            e.flipFps = fps;
        } else {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: flipbook '%s' (dang CxR hoac CxR@fps)", effectName, ename, fb);
            ok = false;
        }
    }
    if (const char* col = attr("color")) {
        if (!parseGradient(col, e.colorLut)) {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: color '%s' (dang #RRGGBB[AA] > #... toi da 8 moc)", effectName, ename, col);
            ok = false;
        }
    }
    u32 flags = 0;
    if (parseBool(attr("loop"), true)) flags |= VfxFlag_Loop;
    if (parseBool(attr("local"), false)) flags |= VfxFlag_Local;
    if (e.softDistance > 0.0f) flags |= VfxFlag_Soft;
    if (parseBool(attr("upright"), false)) flags |= VfxFlag_Upright;
    if (parseBool(attr("randomRotation"), false)) flags |= VfxFlag_RandomRotation;
    if (parseBool(attr("prewarm"), false)) flags |= VfxFlag_Prewarm;
    if (e.inheritVelocity != 0.0f) flags |= VfxFlag_InheritVelocity;
    if (parseBool(attr("shell"), false)) flags |= VfxFlag_Shell;
    e.flags = flags;
    // uoc luong fill (m^2 trung binh tren man, don vi tuong doi) de tool/artist so sanh
    const f32 lifeAvg = 0.5f * (e.lifeMin + e.lifeMax), sizeAvg = 0.5f * (e.sizeMin + e.sizeMax);
    const f32 alive = std::min(static_cast<f32>(e.maxParticles), e.rate * lifeAvg + static_cast<f32>(e.burstCount));
    e.fillCost = alive * sizeAvg * sizeAvg * 0.5f * (1.0f + e.sizeEndScale * e.sizeEndScale);
    if (e.lifeMax <= 0.0f || e.maxParticles == 0) {
        TE_LOG_ERROR("cooker", "  vfx '%s'/%s: life/max phai > 0", effectName, ename);
        ok = false;
    }
    return ok;
}


// ----- v13: node kieu Effekseer -----
// "x,y,z" hoac "x,y,z~x,y,z" (ngau nhien trong khoang). Tra false neu co attr ma sai cu phap.
bool parseVec3Range(const char* s, float3& a, float3& b, float3 def) {
    a = b = def;
    if (!s || !*s) return true;
    float ax, ay, az, bx, by, bz;
    const int n = std::sscanf(s, "%f,%f,%f~%f,%f,%f", &ax, &ay, &az, &bx, &by, &bz);
    if (n == 3) {
        a = b = float3(ax, ay, az);
        return true;
    }
    if (n == 6) {
        a = float3(ax, ay, az);
        b = float3(bx, by, bz);
        return true;
    }
    float v;
    if (std::sscanf(s, "%f", &v) == 1 && !std::strchr(s, ',')) { // 1 so -> ca 3 truc
        a = b = float3(v, v, v);
        return true;
    }
    return false;
}
bool parseEase(const char* s, u8& out) {
    static const char* const names[] = {"linear",  "inQuad",  "outQuad",  "inOutQuad", "inCubic", "outCubic", "inOutCubic", "inQuart",
                                        "outQuart", "inOutQuart", "inBack", "outBack", "inOutBack", "outBounce", "inOutSine"};
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<usize>(VfxEase::Count));
    if (!s) return true;
    for (u32 i = 0; i < static_cast<u32>(VfxEase::Count); ++i) {
        if (!std::strcmp(s, names[i])) {
            out = static_cast<u8>(i);
            return true;
        }
    }
    return false;
}
bool parseBind(const char* s, u8& out) {
    if (!s) return true;
    if (!std::strcmp(s, "none")) out = static_cast<u8>(VfxBind::NotBind);
    else if (!std::strcmp(s, "create")) out = static_cast<u8>(VfxBind::WhenCreating);
    else if (!std::strcmp(s, "always")) out = static_cast<u8>(VfxBind::Always);
    else return false;
    return true;
}
bool parseTrigger(const char* s, u8& out) {
    if (!s) return true;
    if (!std::strcmp(s, "none")) out = static_cast<u8>(VfxTrigger::None);
    else if (!std::strcmp(s, "parentDie")) out = static_cast<u8>(VfxTrigger::ParentRemoved);
    else if (!std::strncmp(s, "trigger", 7) && s[7] >= '1' && s[7] <= '4' && !s[8]) out = static_cast<u8>(s[7] - '0');
    else return false;
    return true;
}
// Duong cong "t:x,y,z;t:x,y,z;..." (t trong [0,1], tang dan) -> 3 bang 16 mau (x, y, z) noi suy tuyen tinh
bool parseCurve(const char* s, std::vector<f32>& curves, u16& index) {
    index = kVfxNoCurve;
    if (!s || !*s) return true;
    struct Key {
        f32 t;
        float3 v;
    };
    std::vector<Key> keys;
    const char* p = s;
    while (*p) {
        while (*p == ' ' || *p == ';') ++p;
        if (!*p) break;
        Key k;
        int used = 0;
        if (std::sscanf(p, "%f:%f,%f,%f%n", &k.t, &k.v.x, &k.v.y, &k.v.z, &used) != 4) return false;
        if (!keys.empty() && k.t < keys.back().t) return false;
        keys.push_back(k);
        p += used;
    }
    if (keys.size() < 2) return false;
    if (curves.size() / kVfxCurveSamples + 3 > 0xFFFE) return false;
    index = static_cast<u16>(curves.size() / kVfxCurveSamples);
    f32 tab[3][kVfxCurveSamples];
    for (u32 i = 0; i < kVfxCurveSamples; ++i) {
        const f32 t = static_cast<f32>(i) / static_cast<f32>(kVfxCurveSamples - 1);
        usize k = 0;
        while (k + 2 < keys.size() && keys[k + 1].t < t) ++k;
        const Key& a = keys[k];
        const Key& b = keys[k + 1];
        const f32 u = b.t > a.t ? clamp((t - a.t) / (b.t - a.t), 0.0f, 1.0f) : (t >= b.t ? 1.0f : 0.0f);
        const float3 v = a.v + (b.v - a.v) * u;
        tab[0][i] = v.x;
        tab[1][i] = v.y;
        tab[2][i] = v.z;
    }
    for (u32 c = 0; c < 3; ++c)
        for (u32 i = 0; i < kVfxCurveSamples; ++i) curves.push_back(tab[c][i]);
    return true;
}
// Tham so 3 truc (pos/rot/scale): <prefix>="a~b" (gia tri), <prefix>Vel, <prefix>Acc -> PVA; <prefix>End (+ <prefix>Ease) -> Easing;
// <prefix>Curve -> Curve. Khong co attr nao -> None (legacy).
bool parseVec3Param(const pugi::xml_node& n, const char* prefix, VfxVec3Param& out, std::vector<f32>& curves, float3 defA,
                    const char* effectName, const char* ename) {
    char key[32];
    auto at = [&](const char* suffix) -> const char* {
        std::snprintf(key, sizeof(key), "%s%s", prefix, suffix);
        const pugi::xml_attribute a = n.attribute(key);
        return a ? a.as_string() : nullptr;
    };
    const char* v = at("");
    const char* vel = at("Vel");
    const char* acc = at("Acc");
    const char* end = at("End");
    const char* ease = at("Ease");
    const char* curve = at("Curve");
    if (!v && !vel && !acc && !end && !curve) return true;
    bool ok = parseVec3Range(v, out.aMin, out.aMax, defA);
    if (curve) {
        out.type = static_cast<u8>(VfxParamType::Curve);
        if (!parseCurve(curve, curves, out.curve)) {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: %sCurve '%s' (dang t:x,y,z;t:x,y,z..., >= 2 moc, t tang)", effectName, ename, prefix, curve);
            ok = false;
        }
    } else if (end) {
        out.type = static_cast<u8>(VfxParamType::Easing);
        ok = parseVec3Range(end, out.bMin, out.bMax, defA) && ok;
        if (!parseEase(ease, out.ease)) {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: %sEase '%s' khong hop le", effectName, ename, prefix, ease);
            ok = false;
        }
    } else {
        out.type = static_cast<u8>(VfxParamType::PVA);
        ok = parseVec3Range(vel, out.bMin, out.bMax, float3()) && ok;
        ok = parseVec3Range(acc, out.cMin, out.cMax, float3()) && ok;
    }
    if (!ok) TE_LOG_ERROR("cooker", "  vfx '%s'/%s: tham so '%s*' sai cu phap (x,y,z hoac x,y,z~x,y,z)", effectName, ename, prefix);
    return ok;
}

// Cac thuoc tinh node (v13) tren cung <Emitter>/<Node>; e da parse xong (legacy)
bool parseNode(Ctx& ctx, const pugi::xml_node& n, const VfxEmitterData& e, VfxNodeData& nd, std::vector<f32>& curves, const char* effectName) {
    (void)ctx;
    auto attr = [&](const char* name) -> const char* {
        const pugi::xml_attribute a = n.attribute(name);
        return a ? a.as_string() : nullptr;
    };
    auto num = [&](const char* name, f32 def) {
        const pugi::xml_attribute a = n.attribute(name);
        return a ? a.as_float(def) : def;
    };
    const char* ename = attr("name") ? attr("name") : "?";
    bool ok = true;
    u32 flags = VfxNode_RemoveOnLife | VfxNode_LegacyRate;
    // bam cha: mac dinh theo local (cu): local -> always, khong -> create
    const u8 defBind = static_cast<u8>((e.flags & VfxFlag_Local) ? VfxBind::Always : VfxBind::WhenCreating);
    nd.bindPos = nd.bindRot = nd.bindScale = defBind;
    if (!parseBind(attr("bind"), nd.bindPos)) ok = false;
    nd.bindRot = nd.bindScale = nd.bindPos;
    if (!parseBind(attr("bindPos"), nd.bindPos) || !parseBind(attr("bindRot"), nd.bindRot) || !parseBind(attr("bindScale"), nd.bindScale)) {
        TE_LOG_ERROR("cooker", "  vfx '%s'/%s: bind* phai la none|create|always", effectName, ename);
        ok = false;
    }
    // sinh kieu Effekseer: interval/offset/maxGen/count
    if (attr("interval") || attr("maxGen") || attr("offset") || attr("count")) {
        flags &= ~static_cast<u32>(VfxNode_LegacyRate);
        parseRange(attr("interval"), nd.genIntervalMin, nd.genIntervalMax, 0.0f, 0.0f);
        parseRange(attr("offset"), nd.genOffsetMin, nd.genOffsetMax, 0.0f, 0.0f);
        nd.maxGeneration = static_cast<u32>(std::max(0.0f, num("maxGen", 0.0f)));
        f32 c0, c1;
        parseRange(attr("count"), c0, c1, 1.0f, 1.0f);
        nd.genBurstMin = static_cast<u16>(clamp(c0, 1.0f, 65535.0f));
        nd.genBurstMax = static_cast<u16>(clamp(std::max(c0, c1), 1.0f, 65535.0f));
        if (nd.genIntervalMax <= 0.0f && nd.maxGeneration != 1 && nd.maxGeneration != 0) {
            TE_LOG_WARN("cooker", "  vfx '%s'/%s: interval 0 -> chi sinh 1 lan (maxGen bo qua)", effectName, ename);
        }
    }
    if (attr("life") && !std::strcmp(attr("life"), "inf")) flags &= ~static_cast<u32>(VfxNode_RemoveOnLife);
    if (parseBool(attr("removeOnParent"), false)) flags |= VfxNode_RemoveOnParent;
    if (parseBool(attr("removeOnChildren"), false)) flags |= VfxNode_RemoveOnChildren;
    if (parseBool(attr("uniformScale"), false)) flags |= VfxNode_UniformScale;
    if (parseBool(attr("noDepth"), false)) flags |= VfxNode_NoDepth;
    if (parseBool(attr("aim"), false)) flags |= VfxNode_Aim;
    if (parseBool(attr("ringUvRadial"), false)) flags |= VfxNode_RingUvRadial;
    if (parseBool(attr("soundOnce"), false)) flags |= VfxNode_SoundOnce;
    // tham so chuyen dong
    ok = parseVec3Param(n, "pos", nd.pos, curves, float3(), effectName, ename) && ok;
    ok = parseVec3Param(n, "rot", nd.rot, curves, float3(), effectName, ename) && ok;
    ok = parseVec3Param(n, "scale", nd.scale, curves, float3(1.0f, 1.0f, 1.0f), effectName, ename) && ok;
    // billboard
    if (const char* b = attr("billboard")) {
        if (!std::strcmp(b, "billboard")) nd.billboard = static_cast<u8>(VfxBillboard::Billboard);
        else if (!std::strcmp(b, "y")) nd.billboard = static_cast<u8>(VfxBillboard::YAxis);
        else if (!std::strcmp(b, "fixed")) nd.billboard = static_cast<u8>(VfxBillboard::Fixed);
        else {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: billboard '%s' (billboard|y|fixed)", effectName, ename, b);
            ok = false;
        }
    }
    // ring
    nd.ringSegments = static_cast<u8>(clamp(num("ringSegments", 24.0f), 3.0f, 64.0f));
    nd.ringInner = clamp(num("ringInner", 0.0f), 0.0f, 1.0f);
    nd.ringCenter = clamp(num("ringCenter", 0.5f), 0.0f, 1.0f);
    parseRange(attr("ringAngle"), nd.ringAngleStart, nd.ringAngleEnd, 0.0f, 360.0f);
    if (attr("ringAngle") && !std::strchr(attr("ringAngle"), ',')) { // 1 so = goc quat tu 0
        nd.ringAngleStart = 0.0f;
        nd.ringAngleEnd = num("ringAngle", 360.0f);
    }
    if (const char* rc = attr("ringColors")) { // "#in > #mid > #out" (1..3 mau)
        u32 lut[8];
        if (!parseGradient(rc, lut)) {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: ringColors '%s' (dang #in > #mid > #out)", effectName, ename, rc);
            ok = false;
        } else {
            nd.ringColorInner = lut[0];
            nd.ringColorCenter = lut[3];
            nd.ringColorOuter = lut[7];
        }
    }
    // trail width
    if (const char* tw = attr("trailWidth")) {
        float a = 1.0f, b = 1.0f, c = 0.0f;
        const int k = std::sscanf(tw, "%f,%f,%f", &a, &b, &c);
        if (k < 1) {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: trailWidth '%s' (front[,mid[,back]])", effectName, ename, tw);
            ok = false;
        } else {
            nd.trailWidthFront = a;
            nd.trailWidthMid = k >= 2 ? b : a;
            nd.trailWidthBack = k >= 3 ? c : 0.0f;
        }
    }
    // uv / flipbook
    if (const char* r = attr("uvRect")) {
        float x, y, w, h;
        if (std::sscanf(r, "%f,%f,%f,%f", &x, &y, &w, &h) == 4) nd.uvRect = float4(x, y, w, h);
        else {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: uvRect '%s' (x,y,w,h)", effectName, ename, r);
            ok = false;
        }
    }
    if (const char* fl = attr("flipLoop")) {
        if (!std::strcmp(fl, "once")) nd.flipLoop = 0;
        else if (!std::strcmp(fl, "loop")) nd.flipLoop = 1;
        else if (!std::strcmp(fl, "pingpong")) nd.flipLoop = 2;
        else {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: flipLoop '%s' (once|loop|pingpong)", effectName, ename, fl);
            ok = false;
        }
    }
    nd.fadeIn = std::max(0.0f, num("fadeIn", 0.0f));
    nd.fadeOut = std::max(0.0f, num("fadeOut", 0.0f));
    nd.depthOffset = num("depthOffset", 0.0f);
    nd.pivot = parseVec2(attr("pivot"), float2(0.0f, 0.0f));
    if (const char* lod = attr("lod")) { // "low,mid,high" / "mid,high" / "high"
        u8 mask = 0;
        if (std::strstr(lod, "low")) mask |= 1;
        if (std::strstr(lod, "mid")) mask |= 2;
        if (std::strstr(lod, "high")) mask |= 4;
        if (!mask) {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: lod '%s' (low,mid,high)", effectName, ename, lod);
            ok = false;
        }
        nd.lodMask = mask;
    }
    // trigger
    if (!parseTrigger(attr("start"), nd.startTrigger) || !parseTrigger(attr("stopOn"), nd.stopTrigger) || !parseTrigger(attr("killOn"), nd.killTrigger)) {
        TE_LOG_ERROR("cooker", "  vfx '%s'/%s: start/stopOn/killOn phai la trigger1..4|parentDie|none", effectName, ename);
        ok = false;
    }
    // tham so dong "scale:0,speed:1,life:2,rate:3,alpha:0,length:3"
    if (const char* dyn = attr("dyn")) {
        u32 nb = 0;
        const char* p = dyn;
        while (*p && ok) {
            while (*p == ' ' || *p == ',') ++p;
            if (!*p) break;
            char tname[16];
            int idx = -1, used = 0;
            if (std::sscanf(p, "%15[a-zA-Z]:%d%n", tname, &idx, &used) != 2 || idx < 0 || idx >= static_cast<int>(kVfxDynParams)) {
                TE_LOG_ERROR("cooker", "  vfx '%s'/%s: dyn '%s' (dang target:param, param 0..3)", effectName, ename, dyn);
                ok = false;
                break;
            }
            p += used;
            VfxDynTarget t = VfxDynTarget::None;
            if (!std::strcmp(tname, "scale")) t = VfxDynTarget::Scale;
            else if (!std::strcmp(tname, "speed")) t = VfxDynTarget::Speed;
            else if (!std::strcmp(tname, "life")) t = VfxDynTarget::Life;
            else if (!std::strcmp(tname, "rate")) t = VfxDynTarget::Rate;
            else if (!std::strcmp(tname, "alpha")) t = VfxDynTarget::Alpha;
            else if (!std::strcmp(tname, "length")) t = VfxDynTarget::Length;
            else {
                TE_LOG_ERROR("cooker", "  vfx '%s'/%s: dyn target '%s' (scale|speed|life|rate|alpha|length)", effectName, ename, tname);
                ok = false;
                break;
            }
            if (nb >= kVfxDynParams) {
                TE_LOG_ERROR("cooker", "  vfx '%s'/%s: dyn qua %u gan", effectName, ename, kVfxDynParams);
                ok = false;
                break;
            }
            nd.dynBind[nb++] = static_cast<u8>((static_cast<u8>(t) << 4) | static_cast<u8>(idx + 1));
        }
    }
    // am thanh
    if (const char* snd = attr("sound")) {
        nd.sound = makeAssetId(snd);
        parseRange(attr("soundVolume"), nd.soundVolumeMin, nd.soundVolumeMax, 1.0f, 1.0f);
        parseRange(attr("soundPitch"), nd.soundPitchMin, nd.soundPitchMax, 1.0f, 1.0f);
    }
    // luc truong (<= 2)
    u32 nf = 0;
    for (pugi::xml_node f = n.child("Force"); f; f = f.next_sibling("Force")) {
        if (nf >= 2) {
            TE_LOG_WARN("cooker", "  vfx '%s'/%s: qua 2 <Force>, bo phan con lai", effectName, ename);
            break;
        }
        VfxForce& ff = nd.force[nf++];
        const char* t = f.attribute("type").as_string();
        if (!std::strcmp(t, "gravity")) ff.type = static_cast<u8>(VfxForceType::Gravity);
        else if (!std::strcmp(t, "drag")) ff.type = static_cast<u8>(VfxForceType::Drag);
        else if (!std::strcmp(t, "vortex")) ff.type = static_cast<u8>(VfxForceType::Vortex);
        else if (!std::strcmp(t, "turbulence")) ff.type = static_cast<u8>(VfxForceType::Turbulence);
        else if (!std::strcmp(t, "attract")) ff.type = static_cast<u8>(VfxForceType::Attract);
        else if (!std::strcmp(t, "wind")) ff.type = static_cast<u8>(VfxForceType::Wind);
        else {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: <Force type=\"%s\"> (gravity|drag|vortex|turbulence|attract|wind)", effectName, ename, t);
            ok = false;
        }
        ff.power = f.attribute("power").as_float(1.0f);
        ff.center = parseVec3(f.attribute("center").as_string(nullptr), float3());
        const char* axisAttr = f.attribute("axis") ? f.attribute("axis").as_string() : f.attribute("dir").as_string(nullptr);
        ff.axis = parseVec3(axisAttr, ff.type == static_cast<u8>(VfxForceType::Gravity) ? float3(0.0f, -1.0f, 0.0f) : float3(0.0f, 1.0f, 0.0f));
        ff.minDist = f.attribute("min").as_float(0.0f);
        ff.maxDist = f.attribute("max").as_float(0.0f);
        ff.falloff = ff.maxDist > ff.minDist ? 1u : 0u;
        ff.extra = f.attribute("freq") ? f.attribute("freq").as_float(1.0f) : f.attribute("control").as_float(0.0f);
    }
    // kill rule
    if (const pugi::xml_node k = n.child("Kill")) {
        const char* t = k.attribute("type").as_string();
        if (!std::strcmp(t, "plane")) {
            nd.killType = static_cast<u8>(VfxKillType::Plane);
            nd.killMin = float3(0.0f, k.attribute("y").as_float(0.0f), 0.0f);
        } else if (!std::strcmp(t, "box")) {
            nd.killType = static_cast<u8>(VfxKillType::Box);
            nd.killMin = parseVec3(k.attribute("min").as_string(nullptr), float3(-1.0f, -1.0f, -1.0f));
            nd.killMax = parseVec3(k.attribute("max").as_string(nullptr), float3(1.0f, 1.0f, 1.0f));
        } else if (!std::strcmp(t, "sphere")) {
            nd.killType = static_cast<u8>(VfxKillType::Sphere);
            nd.killMin = parseVec3(k.attribute("center").as_string(nullptr), float3());
            nd.killMax = float3(k.attribute("radius").as_float(1.0f), 0.0f, 0.0f);
        } else {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: <Kill type=\"%s\"> (plane|box|sphere)", effectName, ename, t);
            ok = false;
        }
        if (parseBool(k.attribute("inside").as_string(nullptr), false)) flags |= VfxNode_KillInside;
    }
    nd.flags = flags;
    return ok;
}

bool cookEffect(Ctx& ctx, const fs::path& file, VfxCookStats& stats) {
    pugi::xml_document doc;
    const pugi::xml_parse_result pr = doc.load_file(file.string().c_str());
    if (!pr) {
        TE_LOG_ERROR("cooker", "  vfx '%s': loi XML: %s", file.generic_string().c_str(), pr.description());
        ++stats.errors;
        return false;
    }
    const pugi::xml_node root = doc.child("Effect");
    if (!root) {
        TE_LOG_ERROR("cooker", "  vfx '%s': khong co <Effect>", file.generic_string().c_str());
        ++stats.errors;
        return false;
    }
    const std::string stem = safeStem(file);
    const char* nameAttr = root.attribute("name").as_string();
    const std::string name = nameAttr && *nameAttr ? nameAttr : stem;
    std::vector<VfxEmitterData> emitters;
    std::vector<VfxNodeData> nodes;
    std::vector<std::string> names;
    std::vector<f32> curves;
    bool ok = true;
    bool overflow = false;
    u32 childCount = 0;
    // cay node: <Emitter>/<Node> long nhau (con nam trong cha) hoac parent="ten" (cha phai khai bao truoc)
    auto isNodeElem = [](const pugi::xml_node& n) { return !std::strcmp(n.name(), "Emitter") || !std::strcmp(n.name(), "Node"); };
    auto collect = [&](auto& self, const pugi::xml_node& parentElem, u8 parentIdx) -> void {
        for (pugi::xml_node n = parentElem.first_child(); n; n = n.next_sibling()) {
            if (!isNodeElem(n)) continue;
            if (emitters.size() >= kMaxEmitters) {
                overflow = true;
                return;
            }
            VfxEmitterData e;
            VfxNodeData nd;
            ok = parseEmitter(ctx, n, e, name.c_str()) && ok;
            ok = parseNode(ctx, n, e, nd, curves, name.c_str()) && ok;
            nd.parent = parentIdx;
            if (const char* pn = n.attribute("parent").as_string(nullptr)) {
                u8 found = kVfxNoParent;
                for (u32 i = 0; i < names.size(); ++i)
                    if (names[i] == pn) found = static_cast<u8>(i);
                if (found == kVfxNoParent) {
                    TE_LOG_ERROR("cooker", "  vfx '%s'/%s: parent=\"%s\" khong tim thay (cha phai khai bao truoc)", name.c_str(),
                                 n.attribute("name").as_string("?"), pn);
                    ok = false;
                } else nd.parent = found;
            }
            if (nd.parent != kVfxNoParent) ++childCount;
            const u8 idx = static_cast<u8>(emitters.size());
            emitters.push_back(e);
            nodes.push_back(nd);
            names.push_back(n.attribute("name").as_string(""));
            self(self, n, idx);
        }
    };
    collect(collect, root, kVfxNoParent);
    if (overflow) TE_LOG_WARN("cooker", "  vfx '%s': qua %u node, bo phan con lai", name.c_str(), kMaxEmitters);
    if (emitters.empty()) {
        TE_LOG_ERROR("cooker", "  vfx '%s': khong co <Emitter>", name.c_str());
        ++stats.errors;
        return false;
    }
    if (!ok) {
        ++stats.errors;
        return false;
    }
    // bounds: max(radius hinh + speedMax*lifeMax + size) ; duration: lon nhat emitter khong lap (0 neu co lap)
    f32 radius = 0.5f, duration = 0.0f;
    bool loops = false;
    for (usize i = 0; i < emitters.size(); ++i) {
        const VfxEmitterData& e = emitters[i];
        const VfxNodeData& nd = nodes[i];
        const f32 shape = std::max({e.shapeRadius, e.shapeExtents.x, e.shapeExtents.y, e.shapeExtents.z});
        const f32 g = length(e.gravity) * 0.5f * e.lifeMax * e.lifeMax;
        const f32 life = (nd.flags & VfxNode_RemoveOnLife) ? e.lifeMax : 3.0f;
        auto mx = [](float3 a, float3 b) { return std::max({std::abs(a.x), std::abs(a.y), std::abs(a.z), std::abs(b.x), std::abs(b.y), std::abs(b.z)}); };
        f32 extra = mx(nd.pos.aMin, nd.pos.aMax);
        if (nd.pos.type == static_cast<u8>(VfxParamType::PVA)) extra += mx(nd.pos.bMin, nd.pos.bMax) * life + mx(nd.pos.cMin, nd.pos.cMax) * 0.5f * life * life;
        else if (nd.pos.type == static_cast<u8>(VfxParamType::Easing)) extra = std::max(extra, mx(nd.pos.bMin, nd.pos.bMax));
        const f32 sc = nd.scale.type == static_cast<u8>(VfxParamType::None) ? std::max(1.0f, e.sizeEndScale)
                                                                            : std::max(1.0f, std::max(mx(nd.scale.aMin, nd.scale.aMax), mx(nd.scale.bMin, nd.scale.bMax)));
        radius = std::max(radius, shape + extra + e.speedMax * life + g + e.sizeMax * sc);
        const bool legacy = (nd.flags & VfxNode_LegacyRate) != 0;
        if (legacy && (e.flags & VfxFlag_Loop)) loops = true;
        else if (!legacy && nd.maxGeneration == 0 && nd.genIntervalMax > 0.0f && nd.parent == kVfxNoParent) loops = true;
        else duration = std::max(duration, e.delay + (legacy ? e.duration : nd.genOffsetMax + nd.genIntervalMax * static_cast<f32>(nd.maxGeneration)) + life);
    }
    if (childCount) radius *= 1.5f; // con sinh tu hat cha dang bay
    VfxEffectHeader h;
    h.header.type = static_cast<u16>(AssetType::VfxEffect);
    h.emitterCount = static_cast<u32>(emitters.size());
    h.emittersOffset = alignUp(static_cast<u32>(sizeof(VfxEffectHeader)), 16u);
    h.nodesOffset = alignUp(h.emittersOffset + h.emitterCount * static_cast<u32>(sizeof(VfxEmitterData)), 16u);
    h.curvesOffset = alignUp(h.nodesOffset + h.emitterCount * static_cast<u32>(sizeof(VfxNodeData)), 16u);
    h.curveCount = static_cast<u32>(curves.size() / kVfxCurveSamples);
    h.nameOffset = alignUp(h.curvesOffset + static_cast<u32>(curves.size() * sizeof(f32)), 16u);
    h.nameSize = static_cast<u32>(name.size() + 1);
    h.boundsRadius = radius;
    h.duration = loops ? 0.0f : duration;
    h.header.size = alignUp(h.nameOffset + h.nameSize, 16u);
    Vector<u8> blob;
    blob.resize(h.header.size, 0);
    std::memcpy(blob.data(), &h, sizeof(h));
    std::memcpy(blob.data() + h.emittersOffset, emitters.data(), emitters.size() * sizeof(VfxEmitterData));
    std::memcpy(blob.data() + h.nodesOffset, nodes.data(), nodes.size() * sizeof(VfxNodeData));
    if (!curves.empty()) std::memcpy(blob.data() + h.curvesOffset, curves.data(), curves.size() * sizeof(f32));
    std::memcpy(blob.data() + h.nameOffset, name.c_str(), name.size() + 1);
    const std::string logical = "vfx/" + stem;
    if (!ctx.pak->add(logical.c_str(), AssetType::VfxEffect, blob.span())) {
        TE_LOG_ERROR("cooker", "  vfx '%s': trung ten", logical.c_str());
        ++stats.errors;
        return false;
    }
    ++stats.effects;
    stats.emitters += h.emitterCount;
    stats.bytes += blob.size();
    f32 cost = 0.0f;
    for (const VfxEmitterData& e : emitters) cost += e.fillCost;
    TE_LOG_INFO("cooker", "  vfx '%s': %u node (%u con, %u curve), ban kinh %.1f m, %s, chi phi fill ~%.2f m^2", logical.c_str(), h.emitterCount,
                childCount, h.curveCount, static_cast<f64>(radius), loops ? "lap" : "mot lan", static_cast<f64>(cost));
    return true;
}

} // namespace

bool cookVfx(const std::string& pathStr, PakSetWriter& pak, TextureEncoder& rgba8, VfxCookStats& stats) {
    Stopwatch sw;
    std::error_code ec;
    const fs::path path(pathStr);
    Ctx ctx;
    ctx.pak = &pak;
    ctx.enc = &rgba8;
    ctx.stats = &stats;
    bool ok = true;
    if (fs::is_directory(path, ec)) {
        ctx.dir = path;
        std::vector<fs::path> files;
        for (const auto& e : fs::directory_iterator(path, ec)) {
            if (e.is_regular_file() && e.path().extension() == ".xml") files.push_back(e.path());
        }
        std::sort(files.begin(), files.end());
        for (const auto& f : files) ok = cookEffect(ctx, f, stats) && ok;
    } else {
        ctx.dir = path.parent_path();
        ok = cookEffect(ctx, path, stats);
    }
    stats.ms += sw.elapsedMs();
    return ok;
}

} // namespace te::cook
