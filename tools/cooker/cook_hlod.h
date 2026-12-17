#pragma once
// Cell split + HLOD (docs/02 §World, docs/06 §7 buoc 10): chia zone thanh o cellSize x cellSize (XZ), gan node tinh
// vao o theo tam bounds world; moi o gop toan bo prim tinh theo material (bake world) roi simplify con hlodRatio
// tam giac -> mesh proxy "hlod/<cx>_<cz>/<material>" + node goc identity. Runtime: o xa hon hlodDistance chi ve proxy
// va khong can nap chi tiet (streaming theo o). Node khong HLOD duoc (sky, blend/additive, splat, skin, object
// khong lo) -> cell Global (luon chi tiet).
#include "cook_material.h"
#include "cook_texture.h"
#include "cook_types.h"

namespace te::cook {

struct CellOptions {
    f32 cellSize = 64.0f;      // <= 0 = khong chia
    f32 hlodDistance = 0.0f;   // 0 = 2 x cellSize
    f32 hlodRatio = 0.25f;     // ti le tam giac giu lai cho proxy
    f32 globalExtent = 0.0f;   // object co canh world > nguong -> Global; 0 = 2.5 x cellSize
    bool hlod = true;          // false: chi chia o (moi o hlodDistance = 0 -> luon chi tiet)
    u32 hlodTexture = 256;     // tile texture proxy downscale ve <= N (0 = khong atlas HLOD)
    u32 hlodAtlasPage = 1024;  // trang HLOD atlas
};

struct CellStats {
    u32 cells = 0, hlodMeshes = 0, hlodInstances = 0, globalNodes = 0, hlodAtlasPages = 0, hlodAtlasMaterialsIn = 0;
    u64 hlodTrianglesIn = 0, hlodTrianglesOut = 0;
};

struct CellInfo {
    i32 cx = 0, cz = 0;
    AABB bounds; // world, hop node chi tiet
    f32 hlodDistance = 0.0f;
};

// Ket qua gan o: nodeCell[node] = index cell hoac -1 (Global / khong mesh); hlodNodeCell[node] = cell cua proxy
// (node HLOD moi them) hoac -1.
struct CellAssignment {
    std::vector<CellInfo> cells;
    std::vector<i32> nodeCell;
    std::vector<i32> hlodNodeCell;
    f32 cellSize = 0.0f;
};

// images/classes: duoc noi them trang HLOD atlas + material HLOD (nhu buildAtlases).
void buildCells(ImportedScene& scene, std::vector<DecodedImage>& images, std::vector<MaterialClass>& classes,
                const CellOptions& opt, CellAssignment& out, CellStats& stats);

} // namespace te::cook
