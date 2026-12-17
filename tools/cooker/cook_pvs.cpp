#include "cook_pvs.h"

#include <te/core/log.h>
#include <te/core/time.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>

namespace te::cook {

namespace {

struct Tri {
    float3 a, b, c;
};

struct BvhNode {
    AABB bounds;
    u32 first = 0, count = 0; // la: [first, first+count) trong order
    u32 left = 0, right = 0;  // node trong: con
};

class TriBvh {
public:
    void build(std::vector<Tri>&& tris) {
        m_tris = std::move(tris);
        m_nodes.clear();
        if (m_tris.empty()) {
            return;
        }
        m_order.resize(m_tris.size());
        m_centers.resize(m_tris.size());
        for (usize i = 0; i < m_tris.size(); ++i) {
            m_order[i] = static_cast<u32>(i);
            m_centers[i] = (m_tris[i].a + m_tris[i].b + m_tris[i].c) * (1.0f / 3.0f);
        }
        m_nodes.reserve(m_tris.size() / 4 + 16);
        buildNode(0, static_cast<u32>(m_tris.size()));
    }
    bool empty() const noexcept { return m_nodes.empty(); }
    usize triangleCount() const noexcept { return m_tris.size(); }

    // Doan [p, q] co cham tam giac nao khong (t trong (eps, 1 - eps)).
    bool occluded(const float3& p, const float3& q) const {
        if (m_nodes.empty()) {
            return false;
        }
        const float3 d = q - p;
        const float3 inv{1.0f / (d.x != 0.0f ? d.x : 1e-30f), 1.0f / (d.y != 0.0f ? d.y : 1e-30f),
                         1.0f / (d.z != 0.0f ? d.z : 1e-30f)};
        u32 stack[64];
        u32 sp = 0;
        stack[sp++] = 0;
        while (sp) {
            const BvhNode& n = m_nodes[stack[--sp]];
            if (!segmentHitsBox(p, inv, n.bounds)) {
                continue;
            }
            if (n.count) {
                for (u32 i = 0; i < n.count; ++i) {
                    if (segmentHitsTri(p, d, m_tris[m_order[n.first + i]])) {
                        return true;
                    }
                }
            } else {
                stack[sp++] = n.left;
                stack[sp++] = n.right;
            }
        }
        return false;
    }

private:
    static bool segmentHitsBox(const float3& p, const float3& inv, const AABB& b) {
        f32 tmin = 0.0f, tmax = 1.0f;
        const f32 po[3] = {p.x, p.y, p.z}, io[3] = {inv.x, inv.y, inv.z};
        const f32 bmin[3] = {b.min.x, b.min.y, b.min.z}, bmax[3] = {b.max.x, b.max.y, b.max.z};
        for (int k = 0; k < 3; ++k) {
            f32 t0 = (bmin[k] - po[k]) * io[k], t1 = (bmax[k] - po[k]) * io[k];
            if (t0 > t1) std::swap(t0, t1);
            tmin = t0 > tmin ? t0 : tmin;
            tmax = t1 < tmax ? t1 : tmax;
            if (tmin > tmax) return false;
        }
        return true;
    }
    static bool segmentHitsTri(const float3& p, const float3& d, const Tri& t) {
        // Moller-Trumbore, 2 mat
        const float3 e1 = t.b - t.a, e2 = t.c - t.a;
        const float3 h = cross(d, e2);
        const f32 det = dot(e1, h);
        if (std::fabs(det) < 1e-12f) return false;
        const f32 f = 1.0f / det;
        const float3 s = p - t.a;
        const f32 u = f * dot(s, h);
        if (u < 0.0f || u > 1.0f) return false;
        const float3 q = cross(s, e1);
        const f32 v = f * dot(d, q);
        if (v < 0.0f || u + v > 1.0f) return false;
        const f32 tt = f * dot(e2, q);
        return tt > 1e-4f && tt < 1.0f - 1e-4f;
    }
    u32 buildNode(u32 first, u32 count) {
        const u32 idx = static_cast<u32>(m_nodes.size());
        m_nodes.push_back(BvhNode{});
        AABB bb, cb;
        for (u32 i = 0; i < count; ++i) {
            const Tri& t = m_tris[m_order[first + i]];
            bb.expand(t.a);
            bb.expand(t.b);
            bb.expand(t.c);
            cb.expand(m_centers[m_order[first + i]]);
        }
        m_nodes[idx].bounds = bb;
        if (count <= 8) {
            m_nodes[idx].first = first;
            m_nodes[idx].count = count;
            return idx;
        }
        const float3 ext = cb.size();
        const int axis = ext.x >= ext.y && ext.x >= ext.z ? 0 : (ext.y >= ext.z ? 1 : 2);
        u32* begin = m_order.data() + first;
        u32* mid = begin + count / 2;
        std::nth_element(begin, mid, begin + count, [&](u32 a, u32 b) {
            const float3& ca = m_centers[a];
            const float3& cb2 = m_centers[b];
            return axis == 0 ? ca.x < cb2.x : axis == 1 ? ca.y < cb2.y : ca.z < cb2.z;
        });
        const u32 half = count / 2;
        const u32 l = buildNode(first, half);
        const u32 r = buildNode(first + half, count - half);
        m_nodes[idx].left = l;
        m_nodes[idx].right = r;
        return idx;
    }

    std::vector<Tri> m_tris;
    std::vector<u32> m_order;
    std::vector<float3> m_centers;
    std::vector<BvhNode> m_nodes;
};

struct Lcg {
    u64 s;
    explicit Lcg(u64 seed) : s(seed * 6364136223846793005ull + 1442695040888963407ull) {}
    f32 next() {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<f32>((s >> 40) & 0xFFFFFFu) / 16777216.0f;
    }
    float3 inBox(const AABB& b) {
        return float3(b.min.x + (b.max.x - b.min.x) * next(), b.min.y + (b.max.y - b.min.y) * next(),
                      b.min.z + (b.max.z - b.min.z) * next());
    }
};

} // namespace

void buildPvs(const ImportedScene& scene, const std::vector<MaterialClass>& classes, const CellAssignment& cells,
              const PvsOptions& opt, std::vector<u8>& bits, u32& stride, PvsStats& stats) {
    Stopwatch sw;
    stats = PvsStats{};
    bits.clear();
    stride = 0;
    const u32 tableCount = static_cast<u32>(cells.cells.size()) + 1;
    if (!opt.enabled || cells.cells.empty()) {
        return;
    }
    // --- occluder: tam giac tinh opaque/unlit (khong sky, khong skin), node goc (khong phai proxy HLOD) ---
    std::vector<Tri> tris;
    std::vector<float3x4> world(scene.nodes.size());
    for (usize ni = 0; ni < scene.nodes.size(); ++ni) {
        const ImportedNode& n = scene.nodes[ni];
        world[ni] = n.parent < 0 ? n.local : world[static_cast<usize>(n.parent)] * n.local;
        if (n.mesh < 0 || static_cast<usize>(n.mesh) >= scene.meshes.size()) continue;
        if (ni < cells.hlodNodeCell.size() && cells.hlodNodeCell[ni] >= 0) continue;
        for (const ImportedPrimitive& p : scene.meshes[static_cast<usize>(n.mesh)].primitives) {
            if (p.material < 0 || static_cast<usize>(p.material) >= classes.size() || !p.joints.empty()) continue;
            const MaterialClass& c = classes[static_cast<usize>(p.material)];
            if (c.sky || (c.tmpl != resource::MaterialTemplate::Opaque && c.tmpl != resource::MaterialTemplate::Unlit)) {
                continue;
            }
            for (usize i = 0; i + 2 < p.indices.size(); i += 3) {
                Tri t;
                t.a = transformPoint(world[ni], p.positions[p.indices[i]]);
                t.b = transformPoint(world[ni], p.positions[p.indices[i + 1]]);
                t.c = transformPoint(world[ni], p.positions[p.indices[i + 2]]);
                tris.push_back(t);
            }
        }
    }
    stats.triangles = static_cast<u32>(tris.size());
    TriBvh bvh;
    bvh.build(std::move(tris));

    stride = ((tableCount + 7) / 8 + 3) & ~3u;
    bits.assign(static_cast<usize>(tableCount) * stride, 0);
    auto set = [&](u32 row, u32 col) { bits[static_cast<usize>(row) * stride + (col >> 3)] |= static_cast<u8>(1u << (col & 7)); };
    auto get = [&](u32 row, u32 col) { return (bits[static_cast<usize>(row) * stride + (col >> 3)] >> (col & 7)) & 1u; };
    // Global thay het va duoc thay tu moi noi
    for (u32 i = 0; i < tableCount; ++i) {
        set(i, 0);
        set(0, i);
        set(i, i);
    }
    std::vector<u32> level0;
    for (usize c = 0; c < cells.cells.size(); ++c) {
        if (cells.cells[c].level == 0) level0.push_back(static_cast<u32>(c));
    }
    stats.cells = static_cast<u32>(level0.size());
    // cap (a < b)
    std::vector<std::pair<u32, u32>> pairs;
    for (usize i = 0; i < level0.size(); ++i) {
        for (usize j = i + 1; j < level0.size(); ++j) {
            pairs.emplace_back(level0[i], level0[j]);
        }
    }
    stats.pairs = static_cast<u32>(pairs.size());
    std::vector<u8> visible(pairs.size(), 0);
    std::atomic<usize> next{0};
    auto work = [&]() {
        for (;;) {
            const usize k = next.fetch_add(1);
            if (k >= pairs.size()) break;
            const CellInfo& A = cells.cells[pairs[k].first];
            const CellInfo& B = cells.cells[pairs[k].second];
            if (std::abs(A.cx - B.cx) <= 1 && std::abs(A.cz - B.cz) <= 1) {
                visible[k] = 1; // lan can luon thay
                continue;
            }
            AABB eyeA = A.bounds, eyeB = B.bounds;
            eyeA.max.y = std::min(eyeA.max.y, eyeA.min.y + opt.eyeHeight);
            eyeB.max.y = std::min(eyeB.max.y, eyeB.min.y + opt.eyeHeight);
            Lcg rng(opt.seed + k * 7919u);
            for (u32 r = 0; r < opt.rays; ++r) {
                // doi xung: nua so tia nhin tu A sang B, nua con lai tu B sang A
                const bool fromA = (r & 1u) == 0;
                const float3 p = rng.inBox(fromA ? eyeA : eyeB), q = rng.inBox(fromA ? B.bounds : A.bounds);
                if (!bvh.occluded(p, q)) {
                    visible[k] = 1;
                    break;
                }
            }
        }
    };
    const u32 nThreads = std::max(1u, opt.threads ? opt.threads : std::thread::hardware_concurrency());
    std::vector<std::thread> pool;
    for (u32 t = 1; t < nThreads && t < pairs.size(); ++t) pool.emplace_back(work);
    work();
    for (std::thread& t : pool) t.join();
    for (usize k = 0; k < pairs.size(); ++k) {
        if (visible[k]) {
            set(pairs[k].first + 1, pairs[k].second + 1);
            set(pairs[k].second + 1, pairs[k].first + 1);
            ++stats.visiblePairs;
        }
    }
    // cell nhom: cot = OR cua con (con co index nho hon cha vi cha them sau), hang nhom khong dung
    for (usize c = 0; c < cells.cells.size(); ++c) {
        const i32 parent = cells.cells[c].parent;
        if (parent < 0) continue;
        for (u32 row = 0; row < tableCount; ++row) {
            if (get(row, static_cast<u32>(c) + 1)) set(row, static_cast<u32>(parent) + 1);
        }
    }
    stats.ms = sw.elapsedMs();
}

} // namespace te::cook
