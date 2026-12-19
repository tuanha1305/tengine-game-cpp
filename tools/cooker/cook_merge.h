#pragma once
// Gop mesh tinh cung material (sau atlas) theo o khong gian: bake world transform vao dinh, 1 primitive moi cho moi
// (material, o). Mesh dung nhieu lan (> maxInstances) giu nguyen de instancing (tiet kiem bo nho). docs/06 §7 buoc 7.
#include "cook_material.h"
#include "cook_types.h"

namespace te::cook {

struct MergeOptions {
    u32 maxInstances = 4; // prim cua mesh duoc <= N node dung thi gop; 0 = tat
    f32 cellSize = 128.0f; // canh o (don vi the gioi); <= 0 = ca zone 1 o
};

struct MergeStats {
    u32 groups = 0, primitivesMerged = 0, instancesMerged = 0, nodesEmptied = 0;
    u64 verticesMerged = 0;
};

void mergeStaticMeshes(ImportedScene& scene, const std::vector<MaterialClass>& classes, const MergeOptions& opt,
                       MergeStats& stats);

// Prim tinh gop/HLOD duoc: co index, khong skin, material hop le, khong sky/splat, template opaque/alpha_test/unlit.
bool isStaticMergeable(const ImportedPrimitive& p, const std::vector<MaterialClass>& classes, const ImportedScene& scene);
// Them prim p (bake world transform w: vi tri, normal, lat winding neu det < 0; uv0 dien 0; bo color) vao g.
// lightmapST: uv1 cua p * xy + zw (lightmapScaleOffset cua node; lacmap) -> uv1 cua g (dien 0 neu p khong co uv1).
void appendBakedPrimitive(ImportedPrimitive& g, const ImportedPrimitive& p, const float3x4& w,
                          const float4& lightmapST = float4(1, 1, 0, 0));

} // namespace te::cook
