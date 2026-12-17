#pragma once
#include <te/core/math/vec.h>

namespace te {

// Quaternion (x, y, z, w) - thu tu khop glTF.
struct alignas(16) quat {
    f32 x = 0, y = 0, z = 0, w = 1;
    constexpr quat() noexcept = default;
    constexpr quat(f32 x_, f32 y_, f32 z_, f32 w_) noexcept : x(x_), y(y_), z(z_), w(w_) {}
    static constexpr quat identity() noexcept { return {0, 0, 0, 1}; }
    constexpr float3 xyz() const noexcept { return {x, y, z}; }

    static inline quat fromAxisAngle(float3 axis, f32 angleRad) noexcept {
        const f32 h = angleRad * 0.5f;
        const f32 s = sin(h);
        return {axis.x * s, axis.y * s, axis.z * s, cos(h)};
    }
    // Euler (pitch=X, yaw=Y, roll=Z) ap dung theo thu tu Z*X*Y? Dung quy uoc YXZ (yaw, pitch, roll) pho bien cho camera/nhan vat.
    static inline quat fromEulerYXZ(f32 pitch, f32 yaw, f32 roll) noexcept;
};

constexpr quat operator*(quat a, quat b) noexcept {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
constexpr quat operator*(quat q, f32 s) noexcept { return {q.x * s, q.y * s, q.z * s, q.w * s}; }
constexpr quat operator+(quat a, quat b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
constexpr quat operator-(quat q) noexcept { return {-q.x, -q.y, -q.z, -q.w}; }
constexpr bool operator==(quat a, quat b) noexcept { return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w; }
constexpr f32 dot(quat a, quat b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
constexpr quat conjugate(quat q) noexcept { return {-q.x, -q.y, -q.z, q.w}; }
inline quat normalize(quat q) noexcept {
    const f32 l = sqrt(dot(q, q));
    return l > kEpsilon ? q * (1.0f / l) : quat::identity();
}
constexpr quat inverse(quat q) noexcept {
    const f32 n = dot(q, q);
    return conjugate(q) * (1.0f / n);
}
// Xoay vector: q * v * q^-1 (q unit).
constexpr float3 rotate(quat q, float3 v) noexcept {
    const float3 u = q.xyz();
    const float3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}
inline quat slerp(quat a, quat b, f32 t) noexcept {
    f32 c = dot(a, b);
    if (c < 0.0f) {
        b = -b;
        c = -c;
    }
    if (c > 0.9995f) {
        return normalize(a + (b + (-a)) * t);
    }
    const f32 theta = acos(c);
    const f32 s = sin(theta);
    const f32 wa = sin((1.0f - t) * theta) / s;
    const f32 wb = sin(t * theta) / s;
    return a * wa + b * wb;
}
inline quat nlerp(quat a, quat b, f32 t) noexcept {
    if (dot(a, b) < 0.0f) {
        b = -b;
    }
    return normalize(a + (b + (-a)) * t);
}

inline quat quat::fromEulerYXZ(f32 pitch, f32 yaw, f32 roll) noexcept {
    const quat qy = fromAxisAngle(float3::unitY(), yaw);
    const quat qx = fromAxisAngle(float3::unitX(), pitch);
    const quat qz = fromAxisAngle(float3::unitZ(), roll);
    return normalize(qy * qx * qz);
}

static_assert(sizeof(quat) == 16);

} // namespace te
