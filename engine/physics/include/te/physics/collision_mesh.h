#pragma once
// Collision tinh (docs/02 §4.8): asset "collision/<zone>" (te/resource/asset_format.h CollisionHeader) = shape (mesh duy nhat,
// BVH tam giac cuc bo) + instance (world/inverse, BVH muc tren). Truy van: ray (t theo don vi dir), tam giac the gioi trong hop
// (cho capsule controller). buildCollisionMesh dung o cooker va test; khong phu thuoc renderer.
#include <te/core/containers/vector.h>
#include <te/core/math/aabb.h>
#include <te/resource/asset_views.h>

namespace te::physics {

struct Triangle {
    float3 a, b, c;
    u32 layers = 0;   // CollisionLayer_*
    u32 instance = 0; // index instance trong asset
};

struct RayHit {
    f32 t = 0.0f; // origin + dir * t
    float3 point;
    float3 normal; // don vi, huong ve phia tia toi
    u32 instance = ~0u;
    u32 layers = 0;
};

struct CollisionBuildShape {
    Span<const float3> positions;
    Span<const u32> indices; // 3/tam giac
};
struct CollisionBuildInstance {
    u32 shape = 0;
    float3x4 world;
    u32 layers = resource::CollisionLayer_Static;
};
struct CollisionBuildStats {
    u32 shapes = 0, instances = 0, triangles = 0, nodes = 0, topNodes = 0;
    u32 shapesSkipped = 0; // shape khong co tam giac
    usize bytes = 0;
};
// Blob asset Collision tu shape + instance (instance tro shape rong bi bo). false = khong co gi.
TE_API bool buildCollisionMesh(Span<const CollisionBuildShape> shapes, Span<const CollisionBuildInstance> instances,
                               Vector<u8>& out, CollisionBuildStats* stats = nullptr);

class CollisionMesh {
public:
    CollisionMesh() = default;
    TE_NONCOPYABLE(CollisionMesh);
    // Giu ban sao blob (asset da giai nen). false = blob hong.
    TE_API bool load(Span<const u8> blob);
    TE_API bool load(Vector<u8>&& blob);
    TE_API void clear();
    bool valid() const noexcept { return m_view.valid(); }
    AABB bounds() const noexcept {
        return m_view.valid() ? AABB(m_view.header->boundsMin, m_view.header->boundsMax) : AABB();
    }
    u32 instanceCount() const noexcept { return m_view.valid() ? m_view.header->instanceCount : 0; }
    u32 shapeCount() const noexcept { return m_view.valid() ? m_view.header->shapeCount : 0; }
    u32 triangleCount() const noexcept { return m_view.valid() ? m_view.header->triangleCount : 0; }
    usize bytes() const noexcept { return m_blob.size(); }

    // Tia origin + dir * t, t trong (0, maxT]; dir khong can don vi. Tam giac 2 mat. false = khong trung.
    TE_API bool raycast(float3 origin, float3 dir, f32 maxT, RayHit& hit, u32 layerMask = ~0u) const;
    // Tam giac (the gioi) co hop giao box; tra ve so ghi (toi da maxOut; qua thi bo bot).
    TE_API u32 queryTriangles(const AABB& box, Triangle* out, u32 maxOut, u32 layerMask = ~0u) const;
    // Tam giac cua 1 instance (the gioi) theo index tam giac cuc bo.
    TE_API Triangle triangle(u32 instance, u32 tri) const;

private:
    float3 vertex(const resource::CollisionShape& s, u32 i) const noexcept;
    Vector<u8> m_blob{systemAllocator(), MemTag::Physics};
    resource::CollisionView m_view;
};

} // namespace te::physics
