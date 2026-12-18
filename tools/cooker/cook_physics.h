#pragma once
// Collision + navmesh cua zone (docs/02 §4.8): tam giac tinh (opaque/alpha_test, khong skin, khong troi) cua scene goc
// (truoc atlas/merge) -> "collision/<zone>" (shape = mesh duy nhat + instance, BVH 2 muc; te/physics/collision_mesh.h)
// va "navmesh/<zone>" (Recast -> 1 tile Detour; te/physics/navmesh.h).
#include "cook_material.h"
#include "cook_types.h"

#include <te/resource/manifest.h>

#include <vector>

namespace te::cook {

struct PhysicsCookOptions {
    bool collision = true;
    bool navmesh = true;
    f32 minInstanceSize = 0.5f; // instance co canh dai nhat < N m bo qua (do vat nho)
    // Recast (don vi m): o 0.3 m, cao 0.2 m; nhan vat 1.8 m / ban kinh 0.4 / buoc 0.5 / doc 45 do
    f32 navCellSize = 0.3f, navCellHeight = 0.2f;
    f32 agentHeight = 1.8f, agentRadius = 0.4f, agentMaxClimb = 0.5f, agentMaxSlopeDeg = 45.0f;
    f32 navEdgeMaxLen = 12.0f, navEdgeMaxError = 1.3f, navRegionMinSize = 8.0f, navRegionMergeSize = 20.0f;
    f32 navDetailSampleDist = 6.0f, navDetailSampleMaxError = 1.0f;
};

struct PhysicsCookStats {
    u32 zones = 0;
    u32 shapes = 0, instances = 0, instancesSkipped = 0, triangles = 0;
    u64 collisionBytes = 0;
    u32 navPolys = 0, navVertices = 0;
    u64 navBytes = 0;
    f64 collisionMs = 0.0, navMs = 0.0;
};

// Cook collision + navmesh cua 1 zone vao pak. false = loi (khong co tam giac khong phai loi: chi bo qua).
bool cookZonePhysics(const ImportedScene& scene, const std::vector<MaterialClass>& classes, const PhysicsCookOptions& opt,
                     resource::PakSetWriter& pak, PhysicsCookStats& stats);

} // namespace te::cook
