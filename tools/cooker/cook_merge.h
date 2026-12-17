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

} // namespace te::cook
