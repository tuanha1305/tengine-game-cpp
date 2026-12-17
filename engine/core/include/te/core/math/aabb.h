#pragma once
#include <te/core/math/mat.h>

namespace te {

struct AABB {
    float3 min{+3.402823466e+38f, +3.402823466e+38f, +3.402823466e+38f};
    float3 max{-3.402823466e+38f, -3.402823466e+38f, -3.402823466e+38f};

    constexpr AABB() noexcept = default;
    constexpr AABB(float3 mn, float3 mx) noexcept : min(mn), max(mx) {}
    static constexpr AABB empty() noexcept { return AABB(); }
    static constexpr AABB fromCenterExtents(float3 c, float3 e) noexcept { return {c - e, c + e}; }

    constexpr bool isValid() const noexcept { return min.x <= max.x && min.y <= max.y && min.z <= max.z; }
    constexpr float3 center() const noexcept { return (min + max) * 0.5f; }
    constexpr float3 extents() const noexcept { return (max - min) * 0.5f; }
    constexpr float3 size() const noexcept { return max - min; }
    constexpr void expand(float3 p) noexcept {
        min = te::min(min, p);
        max = te::max(max, p);
    }
    constexpr void expand(const AABB& b) noexcept {
        min = te::min(min, b.min);
        max = te::max(max, b.max);
    }
    constexpr bool contains(float3 p) const noexcept {
        return p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y && p.z >= min.z && p.z <= max.z;
    }
    constexpr bool intersects(const AABB& b) const noexcept {
        return min.x <= b.max.x && max.x >= b.min.x && min.y <= b.max.y && max.y >= b.min.y && min.z <= b.max.z &&
               max.z >= b.min.z;
    }
    constexpr f32 surfaceArea() const noexcept {
        const float3 d = size();
        return 2.0f * (d.x * d.y + d.y * d.z + d.z * d.x);
    }
};

// Bien doi AABB qua affine: ket qua la AABB bao quanh hop da xoay (Arvo).
inline AABB transform(const float3x4& m, const AABB& b) noexcept {
    const float3 c = transformPoint(m, b.center());
    const float3 e = b.extents();
    const float3 ne{abs(m.r[0].x) * e.x + abs(m.r[0].y) * e.y + abs(m.r[0].z) * e.z,
                    abs(m.r[1].x) * e.x + abs(m.r[1].y) * e.y + abs(m.r[1].z) * e.z,
                    abs(m.r[2].x) * e.x + abs(m.r[2].y) * e.y + abs(m.r[2].z) * e.z};
    return AABB::fromCenterExtents(c, ne);
}

} // namespace te
