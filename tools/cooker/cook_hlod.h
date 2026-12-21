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
    f32 lightmapError = 0.01f; // sai so tuong doi khi loai cum roi tren proxy UV1
    f32 globalExtent = 0.0f;   // object co canh world > nguong -> Global; 0 = 2.5 x cellSize
    bool hlod = true;          // false: chi chia o (moi o hlodDistance = 0 -> luon chi tiet)
    u32 hlodTexture = 256;     // tile texture proxy downscale ve <= N (0 = khong atlas HLOD)
    u32 hlodAtlasPage = 1024;  // trang HLOD atlas
    u32 hlodLevels = 2;        // so muc HLOD: 1 = proxy moi o; k: them o nhom 2^(k-1) o (canh gap doi, hlodDistance gap doi)
    f32 hlodGroupRatio = 0.5f; // ti le tam giac giu lai khi gop proxy con thanh proxy nhom (moi muc)
};

struct CellStats {
    u32 cells = 0, hlodMeshes = 0, hlodInstances = 0, globalNodes = 0, hlodAtlasPages = 0, hlodAtlasMaterialsIn = 0;
    u64 hlodTrianglesIn = 0, hlodTrianglesOut = 0;
    u32 groupCells = 0, groupMeshes = 0, levels = 0; // o nhom (level >= 1)
    u64 groupTrianglesOut = 0;
};

struct CellInfo {
    i32 cx = 0, cz = 0; // don vi: cellSize * 2^level
    AABB bounds; // world, hop node chi tiet (o nhom: hop cac con)
    f32 hlodDistance = 0.0f;
    u32 level = 0;
    i32 parent = -1; // index cell cha trong cells (o nhom), -1 = goc
};

// Ket qua gan o: nodeCell[node] = index cell hoac -1 (Global / khong mesh); hlodNodeCell[node] = cell cua proxy
// (node HLOD moi them, ke ca o nhom level >= 1) hoac -1. cells: level 0 truoc, roi level 1, 2... (cha sau con).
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
