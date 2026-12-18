#include "cook_pvs.h"

#include "cook_bvh.h"

#include <te/core/log.h>
#include <te/core/time.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>

namespace te::cook {

namespace {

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
    parallelRun(opt.threads, pairs.size(), work);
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
