#pragma once
// Navmesh Detour (docs/02 §4.8): asset "navmesh/<zone>" (1 tile dtCreateNavMeshData, cook bang Recast o tools/cooker)
// -> dtNavMesh + dtNavMeshQuery. Duong di tra ve danh sach diem thang (findStraightPath). Chua: tile streaming, crowd.
#include <te/core/containers/vector.h>
#include <te/core/math/aabb.h>

class dtNavMesh;
class dtNavMeshQuery;

namespace te::nav {

struct NavMeshStats {
    u32 polys = 0, vertices = 0;
    usize bytes = 0;
};

class NavMesh {
public:
    NavMesh() = default;
    TE_API ~NavMesh();
    TE_NONCOPYABLE(NavMesh);

    // blob = asset NavMesh (giu ban sao du lieu tile). false = hong / Detour tu choi.
    TE_API bool load(Span<const u8> blob);
    TE_API void clear();
    bool valid() const noexcept { return m_mesh != nullptr; }
    const NavMeshStats& stats() const noexcept { return m_stats; }
    AABB bounds() const noexcept { return m_bounds; }
    f32 agentRadius() const noexcept { return m_agentRadius; }

    // Diem tren navmesh gan p nhat trong hop +-ext. false = khong co poly.
    TE_API bool nearestPoint(float3 p, float3 ext, float3& out) const;
    // Duong di start -> end (diem thang, ke ca end; start khong gom). 0 = khong tim duoc. Diem cuoi la diem gan end nhat
    // toi duoc (duong di mot phan van tra ve).
    TE_API u32 findPath(float3 start, float3 end, float3* out, u32 maxOut, float3 ext = float3(2.0f, 4.0f, 2.0f)) const;
    // Tia tren navmesh (khong qua canh ngoai): true = cham tuong, hit = diem cham; false = di thang toi end duoc.
    TE_API bool raycast(float3 start, float3 end, float3& hit) const;

private:
    dtNavMesh* m_mesh = nullptr;
    dtNavMeshQuery* m_query = nullptr;
    Vector<u8> m_data{systemAllocator(), MemTag::Physics};
    NavMeshStats m_stats;
    AABB m_bounds;
    f32 m_agentRadius = 0.4f;
};

} // namespace te::nav
