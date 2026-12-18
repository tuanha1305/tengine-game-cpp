#include <te/world/spatial_grid.h>

#include <te/core/assert.h>

#include <cmath>

namespace te::world {

SpatialGrid::SpatialGrid(f32 cellSize) { init(cellSize); }

void SpatialGrid::init(f32 cellSize) {
    clear();
    m_cellSize = cellSize > 0.01f ? cellSize : 0.01f;
    m_invCell = 1.0f / m_cellSize;
}

void SpatialGrid::clear() {
    m_items.clear();
    m_cells.clear();
}

i32 SpatialGrid::coord(f32 v) const noexcept {
    const f32 f = std::floor(v * m_invCell);
    // kep de khong tran i32 khi toa do vo ly (NaN/inf -> 0)
    if (!(f > -1.0e9f)) return f < 0.0f ? -1000000000 : 0;
    if (f > 1.0e9f) return 1000000000;
    return static_cast<i32>(f);
}

u64 SpatialGrid::cellOf(float3 p) const noexcept { return cellKey(coord(p.x), coord(p.z)); }

void SpatialGrid::addToCell(u64 key, u32 id) { m_cells.getOrCreate(key).pushBack(id); }

void SpatialGrid::removeFromCell(u64 key, u32 id) {
    Vector<u32>* ids = m_cells.find(key);
    if (!ids) return;
    for (usize i = 0; i < ids->size(); ++i) {
        if ((*ids)[i] == id) {
            ids->eraseSwap(i);
            break;
        }
    }
    if (ids->empty()) m_cells.erase(key);
}

bool SpatialGrid::insert(u32 id, float3 pos) {
    if (m_items.find(id)) {
        update(id, pos);
        return false;
    }
    Item it;
    it.pos = pos;
    it.cell = cellOf(pos);
    m_items.insert(id, it);
    addToCell(it.cell, id);
    return true;
}

bool SpatialGrid::update(u32 id, float3 pos) {
    Item* it = m_items.find(id);
    if (!it) {
        insert(id, pos);
        return false;
    }
    const u64 cell = cellOf(pos);
    it->pos = pos;
    if (cell != it->cell) {
        removeFromCell(it->cell, id);
        it->cell = cell;
        addToCell(cell, id);
    }
    return true;
}

bool SpatialGrid::remove(u32 id) {
    Item* it = m_items.find(id);
    if (!it) return false;
    removeFromCell(it->cell, id);
    m_items.erase(id);
    return true;
}

bool SpatialGrid::contains(u32 id) const noexcept { return m_items.contains(id); }

bool SpatialGrid::position(u32 id, float3& out) const noexcept {
    const Item* it = m_items.find(id);
    if (!it) return false;
    out = it->pos;
    return true;
}

template <typename F>
void SpatialGrid::forEachInCells(float3 mn, float3 mx, F&& fn) const {
    const i32 x0 = coord(mn.x), x1 = coord(mx.x);
    const i32 z0 = coord(mn.z), z1 = coord(mx.z);
    // Vung qua lon (hon so cell dang co) -> duyet toan bo item thay vi N^2 cell rong.
    const i64 span = (static_cast<i64>(x1) - x0 + 1) * (static_cast<i64>(z1) - z0 + 1);
    if (span > static_cast<i64>(m_cells.size()) * 2 + 16) {
        m_items.forEach([&](const u32& id, const Item& it) { fn(id, it); });
        return;
    }
    for (i32 cx = x0; cx <= x1; ++cx) {
        for (i32 cz = z0; cz <= z1; ++cz) {
            const Vector<u32>* ids = m_cells.find(cellKey(cx, cz));
            if (!ids) continue;
            for (const u32 id : *ids) {
                const Item* it = m_items.find(id);
                TE_ASSERT(it);
                fn(id, *it);
            }
        }
    }
}

void SpatialGrid::queryRadius(float3 c, f32 r, Vector<u32>& out) const {
    out.clear();
    if (r < 0.0f) return;
    const f32 r2 = r * r;
    forEachInCells(c - float3(r, r, r), c + float3(r, r, r), [&](u32 id, const Item& it) {
        if (lengthSq(it.pos - c) <= r2) out.pushBack(id);
    });
}

void SpatialGrid::queryRadiusXZ(float3 c, f32 r, Vector<u32>& out) const {
    out.clear();
    if (r < 0.0f) return;
    const f32 r2 = r * r;
    forEachInCells(c - float3(r, 0.0f, r), c + float3(r, 0.0f, r), [&](u32 id, const Item& it) {
        const f32 dx = it.pos.x - c.x, dz = it.pos.z - c.z;
        if (dx * dx + dz * dz <= r2) out.pushBack(id);
    });
}

void SpatialGrid::queryBox(float3 mn, float3 mx, Vector<u32>& out) const {
    out.clear();
    forEachInCells(mn, mx, [&](u32 id, const Item& it) {
        if (it.pos.x >= mn.x && it.pos.x <= mx.x && it.pos.y >= mn.y && it.pos.y <= mx.y && it.pos.z >= mn.z &&
            it.pos.z <= mx.z) {
            out.pushBack(id);
        }
    });
}

bool SpatialGrid::nearest(float3 c, f32 r, u32& outId, u32 exclude) const {
    f32 best = r * r;
    bool found = false;
    forEachInCells(c - float3(r, r, r), c + float3(r, r, r), [&](u32 id, const Item& it) {
        if (id == exclude) return;
        const f32 d2 = lengthSq(it.pos - c);
        if (d2 <= best) {
            best = d2;
            outId = id;
            found = true;
        }
    });
    return found;
}

} // namespace te::world
