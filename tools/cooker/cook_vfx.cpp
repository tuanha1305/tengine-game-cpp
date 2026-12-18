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
        else {
            TE_LOG_ERROR("cooker", "  vfx '%s'/%s: mode '%s' khong hop le (billboard|stretched|mesh|trail)", effectName, ename, m);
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
    parseRange(attr("life"), e.lifeMin, e.lifeMax, 1.0f, 1.0f);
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
    bool ok = true;
    for (pugi::xml_node n = root.child("Emitter"); n; n = n.next_sibling("Emitter")) {
        if (emitters.size() >= kMaxEmitters) {
            TE_LOG_WARN("cooker", "  vfx '%s': qua %u emitter, bo phan con lai", name.c_str(), kMaxEmitters);
            break;
        }
        VfxEmitterData e;
        ok = parseEmitter(ctx, n, e, name.c_str()) && ok;
        emitters.push_back(e);
    }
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
    for (const VfxEmitterData& e : emitters) {
        const f32 shape = std::max({e.shapeRadius, e.shapeExtents.x, e.shapeExtents.y, e.shapeExtents.z});
        const f32 g = length(e.gravity) * 0.5f * e.lifeMax * e.lifeMax;
        radius = std::max(radius, shape + e.speedMax * e.lifeMax + g + e.sizeMax * std::max(1.0f, e.sizeEndScale));
        if (e.flags & VfxFlag_Loop) loops = true;
        else duration = std::max(duration, e.delay + e.duration + e.lifeMax);
    }
    VfxEffectHeader h;
    h.header.type = static_cast<u16>(AssetType::VfxEffect);
    h.emitterCount = static_cast<u32>(emitters.size());
    h.emittersOffset = alignUp(static_cast<u32>(sizeof(VfxEffectHeader)), 16u);
    h.nameOffset = h.emittersOffset + h.emitterCount * static_cast<u32>(sizeof(VfxEmitterData));
    h.nameSize = static_cast<u32>(name.size() + 1);
    h.boundsRadius = radius;
    h.duration = loops ? 0.0f : duration;
    h.header.size = alignUp(h.nameOffset + h.nameSize, 16u);
    Vector<u8> blob;
    blob.resize(h.header.size, 0);
    std::memcpy(blob.data(), &h, sizeof(h));
    std::memcpy(blob.data() + h.emittersOffset, emitters.data(), emitters.size() * sizeof(VfxEmitterData));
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
    TE_LOG_INFO("cooker", "  vfx '%s': %u emitter, ban kinh %.1f m, %s, chi phi fill ~%.2f m^2", logical.c_str(), h.emitterCount,
                static_cast<f64>(radius), loops ? "lap" : "mot lan", static_cast<f64>(cost));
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
