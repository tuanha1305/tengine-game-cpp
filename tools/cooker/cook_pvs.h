#pragma once
// PVS don gian theo cell (docs/02 §Culling, docs/06 §7 buoc 10): voi moi cap cell level 0 (A, B) ban N doan thang
// ngau nhien (diem nhin o tam mat trong hop A: y <= day + eyeHeight -> diem bat ky trong hop B) qua BVH tam giac
// tinh opaque/unlit (khong
// sky, khong skin, khong alpha test/blend) da bake world; co doan khong bi chan -> B thay duoc tu A. O lan can (3x3)
// luon thay nhau. Ket qua: bitset hang i (cell bang scene i, ke ca Global o 0) x cot j; cell nhom = OR cua con.
// Bao thu theo huong "thay": lay mau thieu chi lam mat vat (pop) chu khong ve thua, nen so tia nen du lon (256).
#include "cook_hlod.h"
#include "cook_material.h"
#include "cook_types.h"

namespace te::cook {

struct PvsOptions {
    bool enabled = true;
    u32 rays = 256;        // doan thang moi cap cell
    f32 eyeHeight = 4.0f;  // diem nhin: y trong [day hop A, day + eyeHeight] (nguoi choi di tren dat); dich: ca hop B
    u32 threads = 0;       // 0 = so core
    u32 seed = 12345;
};

struct PvsStats {
    u32 cells = 0, pairs = 0, visiblePairs = 0, triangles = 0;
    f64 ms = 0.0;
};

// cellTableCount = cells.cells.size() + 1 (Global o index 0; cell c -> hang c + 1). bits.size() = tableCount * stride.
void buildPvs(const ImportedScene& scene, const std::vector<MaterialClass>& classes, const CellAssignment& cells,
              const PvsOptions& opt, std::vector<u8>& bits, u32& stride, PvsStats& stats);

} // namespace te::cook
