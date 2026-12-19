#include "cook_merge.h"

#include <cmath>
#include <map>

namespace te::cook {

namespace {

struct CellKey {
    i32 material, cx, cz;
    bool operator<(const CellKey& o) const {
        if (material != o.material) return material < o.material;
        if (cx != o.cx) return cx < o.cx;
        return cz < o.cz;
    }
};

f32 det3(const float3x4& m) {
    const float3 a = m.column(0), b = m.column(1), c = m.column(2);
    return dot(a, cross(b, c));
}

void smoothNormals(const ImportedPrimitive& p, std::vector<float3>& out) {
    out.assign(p.positions.size(), float3{0, 0, 0});
    for (usize i = 0; i + 2 < p.indices.size(); i += 3) {
        const u32 ia = p.indices[i], ib = p.indices[i + 1], ic = p.indices[i + 2];
        if (ia >= out.size() || ib >= out.size() || ic >= out.size()) continue;
        const float3 n = cross(p.positions[ib] - p.positions[ia], p.positions[ic] - p.positions[ia]);
        out[ia] += n;
        out[ib] += n;
        out[ic] += n;
    }
    for (float3& n : out) {
        const f32 l = length(n);
        n = l > 1e-12f ? n / l : float3{0, 1, 0};
    }
}

} // namespace

bool isStaticMergeable(const ImportedPrimitive& p, const std::vector<MaterialClass>& classes, const ImportedScene& scene) {
    using resource::MaterialTemplate;
    if (!p.joints.empty() || p.indices.empty()) return false;
    if (p.material < 0 || static_cast<usize>(p.material) >= classes.size()) return false; // material mac dinh: bo
    const MaterialClass& c = classes[static_cast<usize>(p.material)];
    if (c.sky || scene.materials[static_cast<usize>(p.material)].splat) return false;
    return c.tmpl == MaterialTemplate::Opaque || c.tmpl == MaterialTemplate::AlphaTest ||
           c.tmpl == MaterialTemplate::Unlit;
}

void appendBakedPrimitive(ImportedPrimitive& g, const ImportedPrimitive& p, const float3x4& w, const float4& lightmapST) {
    const float3x4 nm = normalMatrix(w);
    const bool flip = det3(w) < 0.0f;
    const u32 base = static_cast<u32>(g.positions.size());
    std::vector<float3> normals;
    const std::vector<float3>* srcN = &p.normals;
    if (p.normals.size() != p.positions.size()) {
        smoothNormals(p, normals);
        srcN = &normals;
    }
    for (usize v = 0; v < p.positions.size(); ++v) {
        g.positions.push_back(transformPoint(w, p.positions[v]));
        g.normals.push_back(normalize(transformVector(nm, (*srcN)[v])));
        g.uv0.push_back(v < p.uv0.size() ? p.uv0[v] : float2{0, 0});
    }
    const bool pUv1 = p.uv1.size() == p.positions.size();
    if (pUv1 || !g.uv1.empty()) {
        g.uv1.resize(base, float2{0, 0}); // prim truoc khong co uv1 -> 0
        for (usize v = 0; v < p.positions.size(); ++v) {
            g.uv1.push_back(pUv1 ? float2{p.uv1[v].x * lightmapST.x + lightmapST.z, p.uv1[v].y * lightmapST.y + lightmapST.w}
                                 : float2{0, 0});
        }
    }
    for (usize i = 0; i + 2 < p.indices.size(); i += 3) {
        g.indices.push_back(base + p.indices[i]);
        g.indices.push_back(base + p.indices[flip ? i + 2 : i + 1]);
        g.indices.push_back(base + p.indices[flip ? i + 1 : i + 2]);
    }
}

void mergeStaticMeshes(ImportedScene& scene, const std::vector<MaterialClass>& classes, const MergeOptions& opt,
                       MergeStats& stats) {
    if (opt.maxInstances == 0) return;
    // world transform + so node dung moi mesh
    std::vector<float3x4> world(scene.nodes.size());
    std::vector<u32> users(scene.meshes.size(), 0);
    for (usize i = 0; i < scene.nodes.size(); ++i) {
        const ImportedNode& n = scene.nodes[i];
        world[i] = n.parent < 0 ? n.local : world[static_cast<usize>(n.parent)] * n.local;
        if (n.mesh >= 0 && static_cast<usize>(n.mesh) < users.size()) ++users[static_cast<usize>(n.mesh)];
    }
    // prim nao gop: [mesh][prim]
    std::vector<std::vector<u8>> take(scene.meshes.size());
    for (usize mi = 0; mi < scene.meshes.size(); ++mi) {
        const ImportedMesh& m = scene.meshes[mi];
        take[mi].assign(m.primitives.size(), 0);
        if (users[mi] == 0 || users[mi] > opt.maxInstances) continue;
        for (usize pi = 0; pi < m.primitives.size(); ++pi) {
            take[mi][pi] = isStaticMergeable(m.primitives[pi], classes, scene) ? 1 : 0;
        }
    }
    std::map<CellKey, ImportedPrimitive> groups;
    const usize nodeCount = scene.nodes.size();
    for (usize ni = 0; ni < nodeCount; ++ni) {
        ImportedNode& n = scene.nodes[ni];
        if (n.mesh < 0) continue;
        const usize mi = static_cast<usize>(n.mesh);
        const ImportedMesh& m = scene.meshes[mi];
        const float3x4& w = world[ni];
        for (usize pi = 0; pi < m.primitives.size(); ++pi) {
            if (!take[mi][pi]) continue;
            const ImportedPrimitive& p = m.primitives[pi];
            // o theo tam bounds world
            AABB bb;
            for (const float3& v : p.positions) bb.expand(transformPoint(w, v));
            const float3 c = bb.center();
            CellKey key{p.material, 0, 0};
            if (opt.cellSize > 0.0f) {
                key.cx = static_cast<i32>(std::floor(c.x / opt.cellSize));
                key.cz = static_cast<i32>(std::floor(c.z / opt.cellSize));
            }
            ImportedPrimitive& g = groups[key];
            if (g.debugName.empty()) {
                g.material = p.material;
                g.debugName = "merged/" + scene.materials[static_cast<usize>(p.material)].name + "/" +
                              std::to_string(key.cx) + "_" + std::to_string(key.cz);
            }
            appendBakedPrimitive(g, p, w, n.lightmapST);
            ++stats.instancesMerged;
            stats.verticesMerged += p.positions.size();
        }
    }
    // bo prim da gop khoi mesh goc; node het mesh -> mesh = -1
    for (usize mi = 0; mi < scene.meshes.size(); ++mi) {
        ImportedMesh& m = scene.meshes[mi];
        bool any = false;
        for (u8 t : take[mi]) any = any || t != 0;
        if (!any) continue;
        std::vector<ImportedPrimitive> rest;
        for (usize pi = 0; pi < m.primitives.size(); ++pi) {
            if (take[mi][pi]) {
                ++stats.primitivesMerged;
            } else {
                rest.push_back(std::move(m.primitives[pi]));
            }
        }
        m.primitives.swap(rest);
    }
    for (usize ni = 0; ni < nodeCount; ++ni) {
        ImportedNode& n = scene.nodes[ni];
        if (n.mesh >= 0 && scene.meshes[static_cast<usize>(n.mesh)].primitives.empty()) {
            n.mesh = -1;
            ++stats.nodesEmptied;
        }
    }
    // mesh + node moi cho moi nhom (identity, goc zone)
    for (auto& [key, prim] : groups) {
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
        ++stats.groups;
    }
}

} // namespace te::cook
