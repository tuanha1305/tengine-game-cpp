#include "cook_physics.h"

#include <te/core/log.h>
#include <te/core/time.h>
#include <te/physics/collision_mesh.h>

#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <Recast.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace te::cook {

namespace {

// Mesh duy nhat -> shape (primitive du dieu kien gop lai), node khong skin dung mesh -> instance.
struct CollectedShapes {
    std::vector<std::vector<float3>> positions; // theo mesh
    std::vector<std::vector<u32>> indices;
    std::vector<bool> terrain; // mesh co primitive splat
    std::vector<physics::CollisionBuildInstance> instances;
    u32 instancesSkipped = 0;
};

bool collidable(const ImportedPrimitive& p, const std::vector<MaterialClass>& classes) {
    if (!p.joints.empty() || p.material < 0 || static_cast<usize>(p.material) >= classes.size()) return false;
    const MaterialClass& c = classes[static_cast<usize>(p.material)];
    if (c.sky) return false;
    return c.tmpl == resource::MaterialTemplate::Opaque || c.tmpl == resource::MaterialTemplate::AlphaTest;
}

void collect(const ImportedScene& scene, const std::vector<MaterialClass>& classes, f32 minInstanceSize,
             CollectedShapes& out) {
    const usize nm = scene.meshes.size();
    out.positions.resize(nm);
    out.indices.resize(nm);
    out.terrain.assign(nm, false);
    std::vector<AABB> localBounds(nm);
    for (usize mi = 0; mi < nm; ++mi) {
        for (const ImportedPrimitive& p : scene.meshes[mi].primitives) {
            if (!collidable(p, classes)) continue;
            const u32 base = static_cast<u32>(out.positions[mi].size());
            for (const float3& v : p.positions) {
                out.positions[mi].push_back(v);
                localBounds[mi].expand(v);
            }
            for (usize i = 0; i + 2 < p.indices.size(); i += 3) {
                out.indices[mi].push_back(base + p.indices[i]);
                out.indices[mi].push_back(base + p.indices[i + 1]);
                out.indices[mi].push_back(base + p.indices[i + 2]);
            }
            if (scene.materials[static_cast<usize>(p.material)].splat) out.terrain[mi] = true;
        }
    }
    std::vector<float3x4> world(scene.nodes.size());
    for (usize ni = 0; ni < scene.nodes.size(); ++ni) {
        const ImportedNode& n = scene.nodes[ni];
        world[ni] = n.parent < 0 ? n.local : world[static_cast<usize>(n.parent)] * n.local;
        if (n.mesh < 0 || static_cast<usize>(n.mesh) >= nm || n.skin >= 0) continue;
        const usize mi = static_cast<usize>(n.mesh);
        if (out.indices[mi].empty()) continue;
        const AABB wb = transform(world[ni], localBounds[mi]);
        const float3 sz = wb.size();
        if (!out.terrain[mi] && std::max({sz.x, sz.y, sz.z}) < minInstanceSize) {
            ++out.instancesSkipped;
            continue;
        }
        physics::CollisionBuildInstance inst;
        inst.shape = static_cast<u32>(mi);
        inst.world = world[ni];
        inst.layers = resource::CollisionLayer_Static | (out.terrain[mi] ? resource::CollisionLayer_Terrain : 0u);
        out.instances.push_back(inst);
    }
}

bool cookCollision(const ImportedScene& scene, const CollectedShapes& cs, resource::PakSetWriter& pak,
                   PhysicsCookStats& stats) {
    Stopwatch sw;
    std::vector<physics::CollisionBuildShape> shapes(cs.positions.size());
    for (usize i = 0; i < cs.positions.size(); ++i) {
        shapes[i].positions = Span<const float3>(cs.positions[i].data(), cs.positions[i].size());
        shapes[i].indices = Span<const u32>(cs.indices[i].data(), cs.indices[i].size());
    }
    Vector<u8> blob;
    physics::CollisionBuildStats bs;
    if (!physics::buildCollisionMesh(Span<const physics::CollisionBuildShape>(shapes.data(), shapes.size()),
                                     Span<const physics::CollisionBuildInstance>(cs.instances.data(), cs.instances.size()),
                                     blob, &bs)) {
        TE_LOG_INFO("cooker", "  collision: zone '%s' khong co tam giac tinh -> bo qua", scene.name.c_str());
        return true;
    }
    const std::string path = "collision/" + scene.name;
    if (!pak.add(path.c_str(), resource::AssetType::Collision, blob.span())) {
        TE_LOG_ERROR("cooker", "collision: khong them duoc '%s'", path.c_str());
        return false;
    }
    stats.shapes += bs.shapes;
    stats.instances += bs.instances;
    stats.instancesSkipped += cs.instancesSkipped;
    stats.triangles += bs.triangles;
    stats.collisionBytes += bs.bytes;
    stats.collisionMs += sw.elapsedMs();
    TE_LOG_INFO("cooker", "  collision '%s': %u shape (%u tam giac, %u node BVH), %u instance (%u bo vi nho), %.1f MB (%.0f ms)",
                path.c_str(), bs.shapes, bs.triangles, bs.nodes, bs.instances, cs.instancesSkipped,
                static_cast<f64>(bs.bytes) / 1e6, sw.elapsedMs());
    return true;
}

struct RecastLog : rcContext {
    RecastLog() : rcContext(true) {}
    void doLog(const rcLogCategory category, const char* msg, const int) override {
        if (category == RC_LOG_ERROR) TE_LOG_ERROR("cooker", "  recast: %s", msg);
        else if (category == RC_LOG_WARNING) TE_LOG_WARN("cooker", "  recast: %s", msg);
    }
};

bool cookNavMesh(const ImportedScene& scene, const CollectedShapes& cs, const PhysicsCookOptions& opt,
                 resource::PakSetWriter& pak, PhysicsCookStats& stats) {
    Stopwatch sw;
    // tam giac the gioi (Recast: float xyz + int idx)
    std::vector<float> verts;
    std::vector<int> tris;
    AABB bounds;
    for (const physics::CollisionBuildInstance& in : cs.instances) {
        const std::vector<float3>& pos = cs.positions[in.shape];
        const std::vector<u32>& idx = cs.indices[in.shape];
        const int base = static_cast<int>(verts.size() / 3);
        for (const float3& p : pos) {
            const float3 w = transformPoint(in.world, p);
            verts.push_back(w.x);
            verts.push_back(w.y);
            verts.push_back(w.z);
            bounds.expand(w);
        }
        for (usize i = 0; i + 2 < idx.size(); i += 3) {
            tris.push_back(base + static_cast<int>(idx[i]));
            tris.push_back(base + static_cast<int>(idx[i + 1]));
            tris.push_back(base + static_cast<int>(idx[i + 2]));
        }
    }
    const int nverts = static_cast<int>(verts.size() / 3), ntris = static_cast<int>(tris.size() / 3);
    if (ntris == 0 || !bounds.isValid()) {
        TE_LOG_INFO("cooker", "  navmesh: zone '%s' khong co tam giac -> bo qua", scene.name.c_str());
        return true;
    }
    rcConfig cfg;
    std::memset(&cfg, 0, sizeof(cfg));
    cfg.cs = opt.navCellSize;
    cfg.ch = opt.navCellHeight;
    cfg.walkableSlopeAngle = opt.agentMaxSlopeDeg;
    cfg.walkableHeight = static_cast<int>(std::ceil(opt.agentHeight / cfg.ch));
    cfg.walkableClimb = static_cast<int>(std::floor(opt.agentMaxClimb / cfg.ch));
    cfg.walkableRadius = static_cast<int>(std::ceil(opt.agentRadius / cfg.cs));
    cfg.maxEdgeLen = static_cast<int>(opt.navEdgeMaxLen / cfg.cs);
    cfg.maxSimplificationError = opt.navEdgeMaxError;
    cfg.minRegionArea = static_cast<int>(opt.navRegionMinSize * opt.navRegionMinSize);
    cfg.mergeRegionArea = static_cast<int>(opt.navRegionMergeSize * opt.navRegionMergeSize);
    cfg.maxVertsPerPoly = 6;
    cfg.detailSampleDist = opt.navDetailSampleDist < 0.9f ? 0.0f : cfg.cs * opt.navDetailSampleDist;
    cfg.detailSampleMaxError = cfg.ch * opt.navDetailSampleMaxError;
    const float bmin[3] = {bounds.min.x, bounds.min.y, bounds.min.z}, bmax[3] = {bounds.max.x, bounds.max.y, bounds.max.z};
    rcVcopy(cfg.bmin, bmin);
    rcVcopy(cfg.bmax, bmax);
    rcCalcGridSize(cfg.bmin, cfg.bmax, cfg.cs, &cfg.width, &cfg.height);

    RecastLog ctx;
    bool ok = false;
    rcHeightfield* solid = rcAllocHeightfield();
    rcCompactHeightfield* chf = rcAllocCompactHeightfield();
    rcContourSet* cset = rcAllocContourSet();
    rcPolyMesh* pmesh = rcAllocPolyMesh();
    rcPolyMeshDetail* dmesh = rcAllocPolyMeshDetail();
    unsigned char* navData = nullptr;
    int navDataSize = 0;
    std::vector<unsigned char> areas(static_cast<usize>(ntris), 0);
    do {
        if (!solid || !chf || !cset || !pmesh || !dmesh) break;
        if (!rcCreateHeightfield(&ctx, *solid, cfg.width, cfg.height, cfg.bmin, cfg.bmax, cfg.cs, cfg.ch)) break;
        // di duoc = |phap tuyen.y| >= cos(doc) (2 mat: mesh nguoc chieu kim dong ho van la san)
        const f32 thr = std::cos(radians(cfg.walkableSlopeAngle));
        for (int t = 0; t < ntris; ++t) {
            const usize ti = static_cast<usize>(t) * 3;
            const float* a = &verts[static_cast<usize>(tris[ti]) * 3];
            const float* b = &verts[static_cast<usize>(tris[ti + 1]) * 3];
            const float* c = &verts[static_cast<usize>(tris[ti + 2]) * 3];
            const float3 n = cross(float3(b[0], b[1], b[2]) - float3(a[0], a[1], a[2]),
                                   float3(c[0], c[1], c[2]) - float3(a[0], a[1], a[2]));
            const f32 len = length(n);
            if (len > 0.0f && std::fabs(n.y) / len >= thr) areas[static_cast<usize>(t)] = RC_WALKABLE_AREA;
        }
        if (!rcRasterizeTriangles(&ctx, verts.data(), nverts, tris.data(), areas.data(), ntris, *solid, cfg.walkableClimb)) break;
        rcFilterLowHangingWalkableObstacles(&ctx, cfg.walkableClimb, *solid);
        rcFilterLedgeSpans(&ctx, cfg.walkableHeight, cfg.walkableClimb, *solid);
        rcFilterWalkableLowHeightSpans(&ctx, cfg.walkableHeight, *solid);
        if (!rcBuildCompactHeightfield(&ctx, cfg.walkableHeight, cfg.walkableClimb, *solid, *chf)) break;
        if (!rcErodeWalkableArea(&ctx, cfg.walkableRadius, *chf)) break;
        if (!rcBuildDistanceField(&ctx, *chf)) break;
        if (!rcBuildRegions(&ctx, *chf, 0, cfg.minRegionArea, cfg.mergeRegionArea)) break;
        if (!rcBuildContours(&ctx, *chf, cfg.maxSimplificationError, cfg.maxEdgeLen, *cset)) break;
        if (!rcBuildPolyMesh(&ctx, *cset, cfg.maxVertsPerPoly, *pmesh)) break;
        if (!rcBuildPolyMeshDetail(&ctx, *pmesh, *chf, cfg.detailSampleDist, cfg.detailSampleMaxError, *dmesh)) break;
        if (pmesh->npolys == 0) {
            TE_LOG_WARN("cooker", "  navmesh '%s': Recast khong ra poly nao (%dx%d o)", scene.name.c_str(), cfg.width,
                        cfg.height);
            ok = true;
            break;
        }
        if (pmesh->nverts >= 0xffff || pmesh->npolys >= 0xffff) {
            TE_LOG_ERROR("cooker", "  navmesh '%s': %d dinh / %d poly vuot gioi han 1 tile Detour (tang --nav-cell)",
                         scene.name.c_str(), pmesh->nverts, pmesh->npolys);
            break;
        }
        for (int i = 0; i < pmesh->npolys; ++i) {
            if (pmesh->areas[i] == RC_WALKABLE_AREA) {
                pmesh->areas[i] = 0;
                pmesh->flags[i] = 1;
            }
        }
        dtNavMeshCreateParams params;
        std::memset(&params, 0, sizeof(params));
        params.verts = pmesh->verts;
        params.vertCount = pmesh->nverts;
        params.polys = pmesh->polys;
        params.polyAreas = pmesh->areas;
        params.polyFlags = pmesh->flags;
        params.polyCount = pmesh->npolys;
        params.nvp = pmesh->nvp;
        params.detailMeshes = dmesh->meshes;
        params.detailVerts = dmesh->verts;
        params.detailVertsCount = dmesh->nverts;
        params.detailTris = dmesh->tris;
        params.detailTriCount = dmesh->ntris;
        params.walkableHeight = opt.agentHeight;
        params.walkableRadius = opt.agentRadius;
        params.walkableClimb = opt.agentMaxClimb;
        rcVcopy(params.bmin, pmesh->bmin);
        rcVcopy(params.bmax, pmesh->bmax);
        params.cs = cfg.cs;
        params.ch = cfg.ch;
        params.buildBvTree = true;
        if (!dtCreateNavMeshData(&params, &navData, &navDataSize)) {
            TE_LOG_ERROR("cooker", "  navmesh '%s': dtCreateNavMeshData that bai", scene.name.c_str());
            break;
        }
        resource::NavMeshHeader h;
        h.header.type = static_cast<u16>(resource::AssetType::NavMesh);
        h.dataOffset = sizeof(resource::NavMeshHeader);
        h.dataSize = static_cast<u32>(navDataSize);
        h.cellSize = cfg.cs;
        h.cellHeight = cfg.ch;
        h.agentRadius = opt.agentRadius;
        h.agentHeight = opt.agentHeight;
        h.agentMaxClimb = opt.agentMaxClimb;
        h.agentMaxSlopeDeg = opt.agentMaxSlopeDeg;
        h.boundsMin = float3(pmesh->bmin[0], pmesh->bmin[1], pmesh->bmin[2]);
        h.boundsMax = float3(pmesh->bmax[0], pmesh->bmax[1], pmesh->bmax[2]);
        h.polyCount = static_cast<u32>(pmesh->npolys);
        h.vertexCount = static_cast<u32>(pmesh->nverts);
        h.header.size = (h.dataOffset + h.dataSize + 7u) & ~7u;
        Vector<u8> blob;
        blob.resize(h.header.size, 0);
        std::memcpy(blob.data(), &h, sizeof(h));
        std::memcpy(blob.data() + h.dataOffset, navData, static_cast<usize>(navDataSize));
        const std::string path = "navmesh/" + scene.name;
        if (!pak.add(path.c_str(), resource::AssetType::NavMesh, blob.span())) {
            TE_LOG_ERROR("cooker", "navmesh: khong them duoc '%s'", path.c_str());
            break;
        }
        stats.navPolys += h.polyCount;
        stats.navVertices += h.vertexCount;
        stats.navBytes += h.header.size;
        TE_LOG_INFO("cooker", "  navmesh '%s': %dx%d o %.2f m <- %d tam giac; %u poly, %u dinh, %u tam giac chi tiet, %.1f KB (%.0f ms)",
                    path.c_str(), cfg.width, cfg.height, static_cast<f64>(cfg.cs), ntris, h.polyCount, h.vertexCount,
                    static_cast<u32>(dmesh->ntris), static_cast<f64>(h.header.size) / 1e3, sw.elapsedMs());
        ok = true;
    } while (false);
    if (navData) dtFree(navData);
    rcFreePolyMeshDetail(dmesh);
    rcFreePolyMesh(pmesh);
    rcFreeContourSet(cset);
    rcFreeCompactHeightfield(chf);
    rcFreeHeightField(solid);
    stats.navMs += sw.elapsedMs();
    return ok;
}

} // namespace

bool cookZonePhysics(const ImportedScene& scene, const std::vector<MaterialClass>& classes, const PhysicsCookOptions& opt,
                     resource::PakSetWriter& pak, PhysicsCookStats& stats) {
    if (!opt.collision && !opt.navmesh) return true;
    CollectedShapes cs;
    collect(scene, classes, opt.minInstanceSize, cs);
    if (cs.instances.empty()) return true;
    ++stats.zones;
    if (opt.collision && !cookCollision(scene, cs, pak, stats)) return false;
    if (opt.navmesh && !cookNavMesh(scene, cs, opt, pak, stats)) return false;
    return true;
}

} // namespace te::cook
