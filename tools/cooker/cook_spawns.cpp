#include "cook_spawns.h"

#include <te/core/hash.h>
#include <te/platform/platform.h>
#include <te/resource/asset_views.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace te::cook {

namespace {

// Luoi XZ cac tam giac tinh: ray thang dung (x, z) -> chi can xet o chua diem.
class GroundProbe {
public:
    GroundProbe(const ImportedScene& scene, const std::vector<MaterialClass>& classes) {
        std::vector<float3x4> world(scene.nodes.size());
        for (usize ni = 0; ni < scene.nodes.size(); ++ni) {
            const ImportedNode& n = scene.nodes[ni];
            world[ni] = n.parent < 0 ? n.local : world[static_cast<usize>(n.parent)] * n.local;
            if (n.mesh < 0 || static_cast<usize>(n.mesh) >= scene.meshes.size() || n.skin >= 0) continue;
            for (const ImportedPrimitive& p : scene.meshes[static_cast<usize>(n.mesh)].primitives) {
                if (p.material < 0 || static_cast<usize>(p.material) >= classes.size() || !p.joints.empty()) continue;
                const MaterialClass& c = classes[static_cast<usize>(p.material)];
                const ImportedMaterial& m = scene.materials[static_cast<usize>(p.material)];
                if (c.sky || c.tmpl != resource::MaterialTemplate::Opaque) continue;
                const u32 base = static_cast<u32>(m_pos.size());
                for (const float3& v : p.positions) {
                    const float3 w = transformPoint(world[ni], v);
                    m_pos.push_back(w);
                    m_bounds.expand(w);
                }
                for (usize i = 0; i + 2 < p.indices.size(); i += 3) {
                    m_tris.push_back({{base + p.indices[i], base + p.indices[i + 1], base + p.indices[i + 2]}, m.splat});
                }
            }
        }
        if (m_tris.empty() || !m_bounds.isValid()) return;
        const float3 size = m_bounds.size();
        m_nx = static_cast<u32>(std::max(1.0f, std::ceil(size.x / kCell)));
        m_nz = static_cast<u32>(std::max(1.0f, std::ceil(size.z / kCell)));
        m_cells.resize(static_cast<usize>(m_nx) * m_nz);
        for (u32 t = 0; t < m_tris.size(); ++t) {
            const Tri& tr = m_tris[t];
            const float3 &a = m_pos[tr.i[0]], &b = m_pos[tr.i[1]], &c = m_pos[tr.i[2]];
            const u32 x0 = cellX(std::min({a.x, b.x, c.x})), x1 = cellX(std::max({a.x, b.x, c.x}));
            const u32 z0 = cellZ(std::min({a.z, b.z, c.z})), z1 = cellZ(std::max({a.z, b.z, c.z}));
            for (u32 z = z0; z <= z1; ++z) {
                for (u32 x = x0; x <= x1; ++x) {
                    m_cells[static_cast<usize>(z) * m_nx + x].push_back(t);
                }
            }
        }
    }
    u32 triangles() const { return static_cast<u32>(m_tris.size()); }
    bool empty() const { return m_tris.empty(); }
    const AABB& bounds() const { return m_bounds; }

    // Ray xuong tai (x, z): nen = cao nhat trong terrain (splat), khong co terrain -> thap nhat; san (khong terrain)
    // cao hon nen <= floorMax -> lay san. false = khong trung gi.
    bool probe(f32 x, f32 z, f32& outY, bool& onFloor) const {
        if (empty() || x < m_bounds.min.x || x > m_bounds.max.x || z < m_bounds.min.z || z > m_bounds.max.z) {
            return false;
        }
        f32 terrain = -3.0e38f, lowest = 3.0e38f;
        bool hasTerrain = false, any = false;
        std::vector<f32> others;
        for (u32 t : m_cells[static_cast<usize>(cellZ(z)) * m_nx + cellX(x)]) {
            f32 y;
            if (!hitY(m_tris[t], x, z, y)) continue;
            any = true;
            lowest = std::min(lowest, y);
            if (m_tris[t].terrain) {
                hasTerrain = true;
                terrain = std::max(terrain, y);
            } else {
                others.push_back(y);
            }
        }
        if (!any) return false;
        const f32 ground = hasTerrain ? terrain : lowest;
        f32 best = ground;
        onFloor = false;
        for (f32 y : others) {
            if (y > best && y <= ground + kFloorMax) {
                best = y;
                onFloor = true;
            }
        }
        outY = best;
        return true;
    }

private:
    static constexpr f32 kCell = 4.0f;
    static constexpr f32 kFloorMax = 2.5f;
    struct Tri {
        u32 i[3];
        bool terrain;
    };
    u32 cellX(f32 x) const {
        const f32 f = std::floor((x - m_bounds.min.x) / kCell);
        return static_cast<u32>(std::clamp(f, 0.0f, static_cast<f32>(m_nx - 1)));
    }
    u32 cellZ(f32 z) const {
        const f32 f = std::floor((z - m_bounds.min.z) / kCell);
        return static_cast<u32>(std::clamp(f, 0.0f, static_cast<f32>(m_nz - 1)));
    }
    bool hitY(const Tri& t, f32 x, f32 z, f32& y) const {
        const float3 &a = m_pos[t.i[0]], &b = m_pos[t.i[1]], &c = m_pos[t.i[2]];
        const f32 det = (b.z - c.z) * (a.x - c.x) + (c.x - b.x) * (a.z - c.z);
        if (std::fabs(det) < 1e-12f) return false;
        const f32 l0 = ((b.z - c.z) * (x - c.x) + (c.x - b.x) * (z - c.z)) / det;
        const f32 l1 = ((c.z - a.z) * (x - c.x) + (a.x - c.x) * (z - c.z)) / det;
        const f32 l2 = 1.0f - l0 - l1;
        const f32 eps = -1e-4f;
        if (l0 < eps || l1 < eps || l2 < eps) return false;
        y = l0 * a.y + l1 * b.y + l2 * c.y;
        return true;
    }
    std::vector<float3> m_pos;
    std::vector<Tri> m_tris;
    std::vector<std::vector<u32>> m_cells;
    AABB m_bounds;
    u32 m_nx = 0, m_nz = 0;
};

struct StringTable {
    Vector<char> data;
    u32 add(const std::string& s) {
        const u32 off = static_cast<u32>(data.size());
        for (char c : s) data.pushBack(c);
        data.pushBack('\0');
        return off;
    }
};

} // namespace

bool loadSpawns(const char* path, SpawnSource& out) {
    Vector<u8> bytes;
    if (!platform::readFile(path, bytes)) {
        TE_LOG_ERROR("cooker", "Khong doc duoc file spawn '%s'", path);
        return false;
    }
    out.file = path;
    std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (text.size() >= 3 && static_cast<u8>(text[0]) == 0xEF && static_cast<u8>(text[1]) == 0xBB &&
        static_cast<u8>(text[2]) == 0xBF) {
        text.erase(0, 3); // BOM
    }
    std::istringstream in(text);
    std::string line;
    u32 lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ls(line);
        std::string tok;
        if (!(ls >> tok) || tok[0] == '#') continue;
        if (tok == "zone") {
            ls >> out.zone;
            continue;
        }
        if (tok != "npc") {
            TE_LOG_WARN("cooker", "%s:%u: bo qua '%s'", path, lineNo, tok.c_str());
            continue;
        }
        SpawnItem it;
        bool ok = true;
        while (ls >> tok) {
            const usize eq = tok.find('=');
            if (eq == std::string::npos) {
                TE_LOG_WARN("cooker", "%s:%u: token '%s' khong co '='", path, lineNo, tok.c_str());
                continue;
            }
            const std::string key = tok.substr(0, eq), val = tok.substr(eq + 1);
            if (key == "name") { // phan con lai cua dong
                std::string rest;
                std::getline(ls, rest);
                it.name = val + rest;
                break;
            } else if (key == "scene") it.scene = val;
            else if (key == "clip") it.clip = val == "none" ? std::string() : val;
            else if (key == "x") it.x = static_cast<f32>(std::atof(val.c_str()));
            else if (key == "z") it.z = static_cast<f32>(std::atof(val.c_str()));
            else if (key == "y") { it.y = static_cast<f32>(std::atof(val.c_str())); it.hasY = true; }
            else if (key == "yaw") it.yawDeg = static_cast<f32>(std::atof(val.c_str()));
            else if (key == "scale") it.scale = static_cast<f32>(std::atof(val.c_str()));
            else if (key == "uid") it.uid = static_cast<u32>(std::strtoul(val.c_str(), nullptr, 10));
            else if (key == "prefab") it.prefab = static_cast<u32>(std::strtoul(val.c_str(), nullptr, 10));
            else if (key == "static") it.isStatic = val == "1" || val == "true";
            else if (key == "quest") {
                unsigned q[4] = {0, 0, 0, 0};
                if (std::sscanf(val.c_str(), "%u,%u,%u,%u", &q[0], &q[1], &q[2], &q[3]) != 4 || q[1] > 7 || q[3] > 8) {
                    TE_LOG_WARN("cooker", "%s:%u: quest='%s' sai (can batdau,kieu<=7,ketthuc,kieu<=8)", path, lineNo,
                                val.c_str());
                } else {
                    for (int k = 0; k < 4; ++k) it.quest[k] = static_cast<u32>(q[k]);
                }
            } else TE_LOG_WARN("cooker", "%s:%u: key la '%s'", path, lineNo, key.c_str());
        }
        if (it.scene.empty()) {
            TE_LOG_WARN("cooker", "%s:%u: npc thieu scene=", path, lineNo);
            ok = false;
        }
        if (it.scale <= 0.0f) it.scale = 1.0f;
        if (ok) out.items.push_back(std::move(it));
    }
    if (out.zone.empty()) {
        TE_LOG_ERROR("cooker", "%s: thieu dong 'zone <ten>'", path);
        return false;
    }
    return true;
}

bool cookSpawnTable(const SpawnSource& src, const ImportedScene* zoneScene, const std::vector<MaterialClass>* classes,
                    resource::PakSetWriter& pak, SpawnCookStats& stats) {
    using namespace resource;
    Stopwatch sw;
    std::unique_ptr<GroundProbe> probe;
    if (zoneScene && classes) {
        probe = std::make_unique<GroundProbe>(*zoneScene, *classes);
    }
    StringTable strings;
    strings.add("");
    const u32 zoneName = strings.add(src.zone);
    std::vector<SpawnEntry> entries;
    entries.reserve(src.items.size());
    u32 grounded = 0, onFloorCount = 0, noGround = 0, gated = 0;
    for (const SpawnItem& it : src.items) {
        SpawnEntry e;
        e.position = float3(it.x, it.y, it.z);
        e.yaw = radians(it.yawDeg);
        e.scale = it.scale;
        e.scene = makeAssetId(("scenes/" + it.scene).c_str());
        e.clip = it.clip.empty() ? kInvalidAssetId : makeAssetId(("animations/" + it.scene + "/" + it.clip).c_str());
        e.uid = it.uid;
        e.nameOffset = strings.add(it.name);
        if (it.isStatic) e.flags |= SpawnFlag_Static;
        if (it.quest[0] != 0 && it.quest[1] != 0) {
            e.questStart = it.quest[0];
            e.startMode = static_cast<u8>(it.quest[1]);
            e.questEnd = it.quest[2];
            e.endMode = static_cast<u8>(it.quest[3]);
            ++gated;
        }
        if (!it.hasY && probe && !probe->empty()) {
            f32 y = 0.0f;
            bool onFloor = false;
            if (probe->probe(it.x, it.z, y, onFloor)) {
                e.position.y = y;
                e.flags |= SpawnFlag_Grounded;
                ++grounded;
                if (onFloor) ++onFloorCount;
            } else {
                ++noGround;
                TE_LOG_WARN("cooker", "  spawn '%s' (%s) tai (%.1f, %.1f): khong trung nen -> y = %.1f", it.name.c_str(),
                            it.scene.c_str(), static_cast<f64>(it.x), static_cast<f64>(it.z), static_cast<f64>(it.y));
            }
        } else if (!it.hasY) {
            ++noGround;
        }
        entries.push_back(e);
    }
    SpawnHeader h;
    h.header.type = static_cast<u16>(AssetType::SpawnTable);
    h.count = static_cast<u32>(entries.size());
    h.entriesOffset = alignUp(static_cast<u32>(sizeof(SpawnHeader)), 16u);
    h.stringsOffset = h.entriesOffset + h.count * static_cast<u32>(sizeof(SpawnEntry));
    h.stringsSize = static_cast<u32>(strings.data.size());
    h.zoneNameOffset = zoneName;
    h.header.size = alignUp(h.stringsOffset + h.stringsSize, 16u);
    Vector<u8> blob;
    blob.resize(h.header.size, 0);
    std::memcpy(blob.data(), &h, sizeof(h));
    if (!entries.empty()) {
        std::memcpy(blob.data() + h.entriesOffset, entries.data(), entries.size() * sizeof(SpawnEntry));
    }
    std::memcpy(blob.data() + h.stringsOffset, strings.data.data(), strings.data.size());
    if (!SpawnTableView::parse(blob.span()).valid()) {
        TE_LOG_ERROR("cooker", "bang spawn '%s' tu kiem tra loi", src.zone.c_str());
        return false;
    }
    const std::string path = "spawns/" + src.zone;
    if (!pak.add(path.c_str(), AssetType::SpawnTable, blob.span())) {
        TE_LOG_ERROR("cooker", "bang spawn '%s' trung id", path.c_str());
        return false;
    }
    ++stats.tables;
    stats.entries += h.count;
    stats.grounded += grounded;
    stats.onFloor += onFloorCount;
    stats.noGround += noGround;
    stats.gated += gated;
    TE_LOG_INFO("cooker",
                "  spawn '%s': %u NPC tu %s (%u theo nhiem vu); do nen %u (%u tren san), %u khong do, %u tam giac (%.0f ms)",
                path.c_str(), h.count, src.file.c_str(), gated, grounded, onFloorCount, noGround,
                probe ? probe->triangles() : 0u, sw.elapsedMs());
    return true;
}

} // namespace te::cook
