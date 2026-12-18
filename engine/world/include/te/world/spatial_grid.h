#pragma once
// Luoi khong gian (roadmap 44 "spatial index", 70 AOI): bang bam cell -> danh sach id, luoi 2D tren mat XZ (MMO mat dat),
// kiem tra khoang cach 3D. Dung cho AOI server dev (100 m quanh moi nguoi choi), tim NPC gan, trigger. Khong cap phat khi
// cap nhat vi tri trong cung cell; doi cell -> xoa/chen vao Vector cua cell (eraseSwap).
#include <te/core/containers/hash_map.h>
#include <te/core/containers/vector.h>
#include <te/core/math/all.h>

namespace te::world {

class SpatialGrid {
public:
    TE_API explicit SpatialGrid(f32 cellSize = 8.0f);
    TE_NONCOPYABLE(SpatialGrid);

    // Doi kich thuoc cell: xoa het (goi truoc khi them).
    TE_API void init(f32 cellSize);
    TE_API void clear();
    f32 cellSize() const noexcept { return m_cellSize; }

    // Them/cap nhat vi tri (id co roi -> di chuyen). false = id da co (insert) / chua co (update, se them).
    TE_API bool insert(u32 id, float3 pos);
    TE_API bool update(u32 id, float3 pos);
    TE_API bool remove(u32 id);
    TE_API bool contains(u32 id) const noexcept;
    TE_API bool position(u32 id, float3& out) const noexcept;
    u32 size() const noexcept { return m_items.size(); }
    u32 cellCount() const noexcept { return m_cells.size(); }

    // Id trong hinh cau (khoang cach 3D <= radius); out duoc xoa truoc. Thu tu khong xac dinh.
    TE_API void queryRadius(float3 center, f32 radius, Vector<u32>& out) const;
    // Nhu queryRadius nhung bo qua y (khoang cach tren mat XZ): AOI tren dia hinh khi server khong biet do cao.
    TE_API void queryRadiusXZ(float3 center, f32 radius, Vector<u32>& out) const;
    // Id trong hop AABB [mn, mx] (3 truc).
    TE_API void queryBox(float3 mn, float3 mx, Vector<u32>& out) const;
    // Id gan nhat trong ban kinh (bo qua `exclude`). false = khong co.
    TE_API bool nearest(float3 center, f32 radius, u32& outId, u32 exclude = ~0u) const;

private:
    struct Item {
        float3 pos;
        u64 cell = 0;
    };
    u64 cellOf(float3 p) const noexcept;
    static u64 cellKey(i32 cx, i32 cz) noexcept {
        return (static_cast<u64>(static_cast<u32>(cx)) << 32) | static_cast<u64>(static_cast<u32>(cz));
    }
    i32 coord(f32 v) const noexcept;
    void addToCell(u64 key, u32 id);
    void removeFromCell(u64 key, u32 id);
    template <typename F>
    void forEachInCells(float3 mn, float3 mx, F&& fn) const;

    f32 m_cellSize = 8.0f;
    f32 m_invCell = 1.0f / 8.0f;
    HashMap<u32, Item> m_items;
    HashMap<u64, Vector<u32>> m_cells;
};

} // namespace te::world
