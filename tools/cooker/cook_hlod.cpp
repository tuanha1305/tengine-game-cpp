#include "cook_hlod.h"

#include "cook_atlas.h"
#include "cook_merge.h"

#include <meshoptimizer.h>

#include <cmath>
#include <map>

namespace te::cook {

namespace {

struct CellKey {
    i32 cx, cz;
    bool operator<(const CellKey& o) const { return cx != o.cx ? cx < o.cx : cz < o.cz; }
};

// Simplify prim da bake (world) con ratio tam giac; nen dinh khong dung. Giu nguyen neu khong giam duoc.
void simplifyPrimitive(ImportedPrimitive& p, f32 ratio, f32 lightmapError) {
    const usize n = p.indices.size();
    if (n < 24 || ratio >= 1.0f) {
        return;
    }
    usize target = static_cast<usize>(static_cast<f32>(n) * ratio);
    target -= target % 3;
    if (target < 12) {
        target = 12;
    }
    std::vector<u32> dst(n);
    f32 err = 0.0f;
    // Proxy co lightmap: gioi han kich thuoc cum roi duoc loai theo tier de giu mai va cay o xa.
    const bool lightmapped = !p.uv1.empty();
    usize m = meshopt_simplify(dst.data(), p.indices.data(), n, &p.positions[0].x, p.positions.size(), sizeof(float3),
                               target, lightmapped ? lightmapError : 0.05f, lightmapped ? meshopt_SimplifyPrune : 0, &err);
    if ((m == 0 || m > target * 3 / 2) && !lightmapped) {
        // Sloppy co the gop dinh qua duong cat UV, noi cac dao lightmap cua hai instance khac nhau.
        // Giu ket qua bao toan topology cho mesh co UV1, ke ca khi chua dat ti le dich.
        m = meshopt_simplifySloppy(dst.data(), p.indices.data(), n, &p.positions[0].x, p.positions.size(),
                                   sizeof(float3), target, 0.2f, &err);
    }
    if (m == 0 || m >= n) {
        return;
    }
    dst.resize(m);
    // nen dinh
    std::vector<u32> remap(p.positions.size(), ~0u);
    ImportedPrimitive out;
    out.material = p.material;
    out.debugName = p.debugName;
    for (u32& i : dst) {
        if (remap[i] == ~0u) {
            remap[i] = static_cast<u32>(out.positions.size());
            out.positions.push_back(p.positions[i]);
            out.normals.push_back(p.normals[i]);
            out.uv0.push_back(p.uv0[i]);
            if (i < p.uv1.size()) out.uv1.push_back(p.uv1[i]);
        }
        i = remap[i];
    }
    out.indices = std::move(dst);
    p = std::move(out);
}

} // namespace

void buildCells(ImportedScene& scene, std::vector<DecodedImage>& images, std::vector<MaterialClass>& classes,
                const CellOptions& opt, CellAssignment& out, CellStats& stats) {
    out = CellAssignment{};
    out.nodeCell.assign(scene.nodes.size(), -1);
    out.hlodNodeCell.assign(scene.nodes.size(), -1);
    if (opt.cellSize <= 0.0f) {
        return;
    }
    out.cellSize = opt.cellSize;
    const f32 hlodDistance = opt.hlodDistance > 0.0f ? opt.hlodDistance : 2.0f * opt.cellSize;
    const f32 globalExtent = opt.globalExtent > 0.0f ? opt.globalExtent : 2.5f * opt.cellSize;

    std::vector<float3x4> world(scene.nodes.size());
    std::map<CellKey, usize> cellIndex;
    std::map<std::pair<usize, i32>, ImportedPrimitive> groups; // (cell, material) -> prim gop
    const usize nodeCount = scene.nodes.size();
    for (usize ni = 0; ni < nodeCount; ++ni) {
        const ImportedNode& n = scene.nodes[ni];
        world[ni] = n.parent < 0 ? n.local : world[static_cast<usize>(n.parent)] * n.local;
        if (n.mesh < 0 || static_cast<usize>(n.mesh) >= scene.meshes.size()) {
            continue;
        }
        const ImportedMesh& m = scene.meshes[static_cast<usize>(n.mesh)];
        if (m.primitives.empty()) {
            continue;
        }
        // node HLOD duoc khi moi prim tinh (cung tieu chi merge) va khong qua lon
        bool ok = true;
        AABB bb;
        for (const ImportedPrimitive& p : m.primitives) {
            ok = ok && isStaticMergeable(p, classes, scene);
            for (const float3& v : p.positions) {
                bb.expand(transformPoint(world[ni], v));
            }
        }
        if (!ok || !bb.isValid() || maxComponent(bb.size()) > globalExtent) {
            ++stats.globalNodes;
            continue;
        }
        const float3 c = bb.center();
        const CellKey key{static_cast<i32>(std::floor(c.x / opt.cellSize)), static_cast<i32>(std::floor(c.z / opt.cellSize))};
        auto it = cellIndex.find(key);
        if (it == cellIndex.end()) {
            CellInfo ci;
            ci.cx = key.cx;
            ci.cz = key.cz;
            ci.hlodDistance = opt.hlod ? hlodDistance : 0.0f;
            out.cells.push_back(ci);
            it = cellIndex.emplace(key, out.cells.size() - 1).first;
        }
        const usize cell = it->second;
        out.nodeCell[ni] = static_cast<i32>(cell);
        out.cells[cell].bounds.expand(bb);
        if (!opt.hlod) {
            continue;
        }
        for (const ImportedPrimitive& p : m.primitives) {
            ImportedPrimitive& g = groups[{cell, p.material}];
            if (g.debugName.empty()) {
                g.material = p.material;
                g.debugName = "hlod/" + std::to_string(key.cx) + "_" + std::to_string(key.cz) + "/" +
                              scene.materials[static_cast<usize>(p.material)].name;
            }
            appendBakedPrimitive(g, p, world[ni], scene.nodes[ni].lightmapST);
            ++stats.hlodInstances;
        }
    }
    stats.cells = static_cast<u32>(out.cells.size());
    if (groups.empty()) {
        return;
    }
    // HLOD atlas: dua nhom (cell, material) vao mesh tam, atlas chi tren mesh tam (texture downscale, nhom theo
    // template) -> nhieu material trong 1 cell thanh 1 material -> gop lai theo (cell, material moi).
    const usize meshBase = scene.meshes.size();
    std::vector<usize> groupCell;
    for (auto& [key, prim] : groups) {
        ImportedMesh tmp;
        tmp.name = prim.debugName;
        tmp.primitives.push_back(std::move(prim));
        scene.meshes.push_back(std::move(tmp));
        groupCell.push_back(key.first);
    }
    if (opt.hlodTexture) {
        std::vector<u8> mask(scene.meshes.size(), 0);
        for (usize i = meshBase; i < scene.meshes.size(); ++i) mask[i] = 1;
        AtlasOptions ao;
        ao.pageSize = opt.hlodAtlasPage;
        ao.maxTile = opt.hlodAtlasPage / 2;
        ao.tileDownscale = opt.hlodTexture;
        ao.meshMask = &mask;
        ao.mergeSideFlags = true;
        ao.wrapTiledUv = true;
        ao.namePrefix = "hlod_atlas";
        AtlasStats as;
        buildAtlases(scene, images, classes, ao, as);
        stats.hlodAtlasPages = as.pages;
        stats.hlodAtlasMaterialsIn = as.materialsIn;
    }
    std::map<std::pair<usize, i32>, ImportedPrimitive> merged;
    for (usize i = meshBase; i < scene.meshes.size(); ++i) {
        ImportedPrimitive& p = scene.meshes[i].primitives[0];
        const usize cell = groupCell[i - meshBase];
        ImportedPrimitive& g = merged[{cell, p.material}];
        if (g.debugName.empty()) {
            g.material = p.material;
            g.debugName = "hlod/" + std::to_string(out.cells[cell].cx) + "_" + std::to_string(out.cells[cell].cz) + "/" +
                          scene.materials[static_cast<usize>(p.material)].name;
        }
        appendBakedPrimitive(g, p, float3x4::identity());
    }
    scene.meshes.resize(meshBase);
    // proxy: simplify + mesh/node moi
    auto emitProxy = [&](ImportedPrimitive&& prim, usize cell) {
        ImportedMesh nm;
        nm.name = prim.debugName;
        nm.primitives.push_back(std::move(prim));
        scene.meshes.push_back(std::move(nm));
        ImportedNode node;
        node.name = scene.meshes.back().name;
        node.local = float3x4::identity();
        node.parent = -1;
        node.mesh = static_cast<i32>(scene.meshes.size() - 1);
        scene.nodes.push_back(node);
        out.nodeCell.push_back(-1);
        out.hlodNodeCell.push_back(static_cast<i32>(cell));
    };
    std::map<std::pair<usize, i32>, ImportedPrimitive> levelPrims; // proxy muc hien tai (de gop len muc tren)
    for (auto& [key, prim] : merged) {
        stats.hlodTrianglesIn += prim.indices.size() / 3;
        simplifyPrimitive(prim, opt.hlodRatio, opt.lightmapError);
        stats.hlodTrianglesOut += prim.indices.size() / 3;
        levelPrims[key] = prim;
        emitProxy(std::move(prim), key.first);
        ++stats.hlodMeshes;
    }
    stats.levels = 1;
    // --- muc cao hon: o nhom 2x2 cua muc duoi, gop proxy con roi simplify tiep ---
    usize levelBegin = 0, levelEnd = out.cells.size(); // cell cua muc hien tai
    for (u32 level = 1; level < opt.hlodLevels && levelEnd - levelBegin > 1; ++level) {
        std::map<CellKey, usize> groupIndex;
        for (usize c = levelBegin; c < levelEnd; ++c) {
            CellInfo& child = out.cells[c];
            const CellKey gk{static_cast<i32>(std::floor(static_cast<f32>(child.cx) / 2.0f)),
                             static_cast<i32>(std::floor(static_cast<f32>(child.cz) / 2.0f))};
            auto it = groupIndex.find(gk);
            if (it == groupIndex.end()) {
                CellInfo gi;
                gi.cx = gk.cx;
                gi.cz = gk.cz;
                gi.level = level;
                gi.hlodDistance = hlodDistance * static_cast<f32>(1u << level);
                out.cells.push_back(gi);
                it = groupIndex.emplace(gk, out.cells.size() - 1).first;
            }
            CellInfo& g = out.cells[it->second];
            g.bounds.expand(child.bounds);
            child.parent = static_cast<i32>(it->second);
        }
        if (groupIndex.size() == levelEnd - levelBegin) {
            // moi o 1 nhom: khong giam gi -> bo muc nay
            for (usize c = levelBegin; c < levelEnd; ++c) out.cells[c].parent = -1;
            out.cells.resize(levelEnd);
            break;
        }
        std::map<std::pair<usize, i32>, ImportedPrimitive> groupPrims;
        for (auto& [key, prim] : levelPrims) {
            const i32 parent = out.cells[key.first].parent;
            if (parent < 0) continue;
            ImportedPrimitive& g = groupPrims[{static_cast<usize>(parent), key.second}];
            if (g.debugName.empty()) {
                g.material = prim.material;
                g.debugName = "hlod" + std::to_string(level + 1) + "/" + std::to_string(out.cells[static_cast<usize>(parent)].cx) +
                              "_" + std::to_string(out.cells[static_cast<usize>(parent)].cz) + "/" +
                              scene.materials[static_cast<usize>(prim.material)].name;
            }
            appendBakedPrimitive(g, prim, float3x4::identity());
        }
        levelPrims.clear();
        for (auto& [key, prim] : groupPrims) {
            simplifyPrimitive(prim, opt.hlodGroupRatio, opt.lightmapError);
            stats.groupTrianglesOut += prim.indices.size() / 3;
            levelPrims[key] = prim;
            emitProxy(std::move(prim), key.first);
            ++stats.groupMeshes;
        }
        stats.groupCells += static_cast<u32>(out.cells.size() - levelEnd);
        stats.levels = level + 1;
        levelBegin = levelEnd;
        levelEnd = out.cells.size();
    }
}

} // namespace te::cook
