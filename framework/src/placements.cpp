#include <te/framework/placements.h>

#include <te/core/log.h>
#include <te/platform/platform.h>
#include <te/resource/asset_format.h>

#include <cstdio>
#include <cstring>

namespace te::framework {

resource::AssetId Placement::sceneId() const noexcept { return resource::makeAssetId(scene); }

bool PlacementTable::parse(Span<const u8> text) {
    items.clear();
    skipped = 0;
    zone[0] = '\0';
    const char* s = reinterpret_cast<const char*>(text.data());
    const usize n = text.size();
    usize i = 0;
    bool header = false;
    while (i < n) {
        usize e = i;
        while (e < n && s[e] != '\n') ++e;
        usize len = e - i;
        while (len && (s[i + len - 1] == '\r' || s[i + len - 1] == ' ')) --len;
        char line[320];
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        std::memcpy(line, s + i, len);
        line[len] = '\0';
        i = e + 1;
        if (!len || line[0] == '#') continue;
        if (!header) {
            int ver = 0;
            char z[64] = {};
            if (std::sscanf(line, "teplace %d %63s", &ver, z) < 1 || ver != 1) {
                TE_LOG_WARN("framework", "placements: header sai '%s'", line);
                return false;
            }
            std::memcpy(zone, z, sizeof(zone));
            header = true;
            continue;
        }
        Placement p;
        float x = 0, y = 0, z = 0, yaw = 0, sc = 1;
        char nm[32] = {};
        const int got = std::sscanf(line, "%95s %f %f %f %f %f %31s", p.scene, &x, &y, &z, &yaw, &sc, nm);
        if (got < 4) {
            ++skipped;
            continue;
        }
        p.pos = float3(x, y, z);
        p.yaw = got >= 5 ? yaw : 0.0f;
        p.scale = got >= 6 && sc > 0.0f ? sc : 1.0f;
        std::memcpy(p.name, nm, sizeof(p.name));
        items.pushBack(p);
    }
    return header;
}

void PlacementTable::write(Vector<u8>& out) const {
    out.clear();
    char line[384];
    int n = std::snprintf(line, sizeof(line), "teplace 1 %s\n", zone[0] ? zone : "-");
    out.append(Span<const u8>(reinterpret_cast<const u8*>(line), static_cast<usize>(n)));
    for (const Placement& p : items) {
        n = std::snprintf(line, sizeof(line), "%s %.3f %.3f %.3f %.4f %.3f%s%s\n", p.scene, static_cast<f64>(p.pos.x),
                          static_cast<f64>(p.pos.y), static_cast<f64>(p.pos.z), static_cast<f64>(p.yaw), static_cast<f64>(p.scale),
                          p.name[0] ? " " : "", p.name);
        if (n > 0) out.append(Span<const u8>(reinterpret_cast<const u8*>(line), static_cast<usize>(n)));
    }
}

bool PlacementTable::load(const char* path) {
    Vector<u8> bytes;
    if (!platform::readFile(path, bytes)) return false;
    return parse(bytes.span());
}

bool PlacementTable::save(const char* path) const {
    Vector<u8> bytes;
    write(bytes);
    return platform::writeFileAtomic(path, bytes.span());
}

} // namespace te::framework
