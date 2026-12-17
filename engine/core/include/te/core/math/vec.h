#pragma once
// float2/3/4: POD, layout chuan (khop GPU). SIMD NEON/SSE se them o lop tren.
#include <te/core/math/math.h>

namespace te {

struct float2 {
    f32 x = 0, y = 0;
    constexpr float2() noexcept = default;
    constexpr float2(f32 x_, f32 y_) noexcept : x(x_), y(y_) {}
    constexpr explicit float2(f32 s) noexcept : x(s), y(s) {}
    constexpr f32& operator[](usize i) noexcept { return (&x)[i]; }
    constexpr f32 operator[](usize i) const noexcept { return (&x)[i]; }
};

struct float3 {
    f32 x = 0, y = 0, z = 0;
    constexpr float3() noexcept = default;
    constexpr float3(f32 x_, f32 y_, f32 z_) noexcept : x(x_), y(y_), z(z_) {}
    constexpr explicit float3(f32 s) noexcept : x(s), y(s), z(s) {}
    constexpr float3(float2 v, f32 z_) noexcept : x(v.x), y(v.y), z(z_) {}
    constexpr f32& operator[](usize i) noexcept { return (&x)[i]; }
    constexpr f32 operator[](usize i) const noexcept { return (&x)[i]; }
    constexpr float2 xy() const noexcept { return {x, y}; }
    constexpr float2 xz() const noexcept { return {x, z}; }

    static constexpr float3 zero() noexcept { return {0, 0, 0}; }
    static constexpr float3 one() noexcept { return {1, 1, 1}; }
    static constexpr float3 unitX() noexcept { return {1, 0, 0}; }
    static constexpr float3 unitY() noexcept { return {0, 1, 0}; }
    static constexpr float3 unitZ() noexcept { return {0, 0, 1}; }
    static constexpr float3 up() noexcept { return {0, 1, 0}; }
    static constexpr float3 forward() noexcept { return {0, 0, -1}; } // glTF/OpenGL: -Z la phia truoc
    static constexpr float3 right() noexcept { return {1, 0, 0}; }
};

struct alignas(16) float4 {
    f32 x = 0, y = 0, z = 0, w = 0;
    constexpr float4() noexcept = default;
    constexpr float4(f32 x_, f32 y_, f32 z_, f32 w_) noexcept : x(x_), y(y_), z(z_), w(w_) {}
    constexpr explicit float4(f32 s) noexcept : x(s), y(s), z(s), w(s) {}
    constexpr float4(float3 v, f32 w_) noexcept : x(v.x), y(v.y), z(v.z), w(w_) {}
    constexpr f32& operator[](usize i) noexcept { return (&x)[i]; }
    constexpr f32 operator[](usize i) const noexcept { return (&x)[i]; }
    constexpr float3 xyz() const noexcept { return {x, y, z}; }
};

// ---- float2 ops ----
constexpr float2 operator+(float2 a, float2 b) noexcept { return {a.x + b.x, a.y + b.y}; }
constexpr float2 operator-(float2 a, float2 b) noexcept { return {a.x - b.x, a.y - b.y}; }
constexpr float2 operator*(float2 a, float2 b) noexcept { return {a.x * b.x, a.y * b.y}; }
constexpr float2 operator*(float2 a, f32 s) noexcept { return {a.x * s, a.y * s}; }
constexpr float2 operator*(f32 s, float2 a) noexcept { return a * s; }
constexpr float2 operator/(float2 a, f32 s) noexcept { return {a.x / s, a.y / s}; }
constexpr float2 operator-(float2 a) noexcept { return {-a.x, -a.y}; }
constexpr float2& operator+=(float2& a, float2 b) noexcept { return a = a + b; }
constexpr float2& operator-=(float2& a, float2 b) noexcept { return a = a - b; }
constexpr float2& operator*=(float2& a, f32 s) noexcept { return a = a * s; }
constexpr bool operator==(float2 a, float2 b) noexcept { return a.x == b.x && a.y == b.y; }
constexpr f32 dot(float2 a, float2 b) noexcept { return a.x * b.x + a.y * b.y; }
constexpr f32 lengthSq(float2 a) noexcept { return dot(a, a); }
inline f32 length(float2 a) noexcept { return sqrt(lengthSq(a)); }
inline float2 normalize(float2 a) noexcept {
    const f32 l = length(a);
    return l > kEpsilon ? a / l : float2(0.0f);
}

// ---- float3 ops ----
constexpr float3 operator+(float3 a, float3 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
constexpr float3 operator-(float3 a, float3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
constexpr float3 operator*(float3 a, float3 b) noexcept { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
constexpr float3 operator/(float3 a, float3 b) noexcept { return {a.x / b.x, a.y / b.y, a.z / b.z}; }
constexpr float3 operator*(float3 a, f32 s) noexcept { return {a.x * s, a.y * s, a.z * s}; }
constexpr float3 operator*(f32 s, float3 a) noexcept { return a * s; }
constexpr float3 operator/(float3 a, f32 s) noexcept { return {a.x / s, a.y / s, a.z / s}; }
constexpr float3 operator-(float3 a) noexcept { return {-a.x, -a.y, -a.z}; }
constexpr float3& operator+=(float3& a, float3 b) noexcept { return a = a + b; }
constexpr float3& operator-=(float3& a, float3 b) noexcept { return a = a - b; }
constexpr float3& operator*=(float3& a, f32 s) noexcept { return a = a * s; }
constexpr float3& operator*=(float3& a, float3 b) noexcept { return a = a * b; }
constexpr bool operator==(float3 a, float3 b) noexcept { return a.x == b.x && a.y == b.y && a.z == b.z; }
constexpr f32 dot(float3 a, float3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
constexpr float3 cross(float3 a, float3 b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
constexpr f32 lengthSq(float3 a) noexcept { return dot(a, a); }
inline f32 length(float3 a) noexcept { return sqrt(lengthSq(a)); }
inline f32 distance(float3 a, float3 b) noexcept { return length(a - b); }
inline float3 normalize(float3 a) noexcept {
    const f32 l = length(a);
    return l > kEpsilon ? a / l : float3(0.0f);
}
constexpr float3 min(float3 a, float3 b) noexcept { return {min(a.x, b.x), min(a.y, b.y), min(a.z, b.z)}; }
constexpr float3 max(float3 a, float3 b) noexcept { return {max(a.x, b.x), max(a.y, b.y), max(a.z, b.z)}; }
inline float3 abs(float3 a) noexcept { return {abs(a.x), abs(a.y), abs(a.z)}; }
constexpr float3 lerp(float3 a, float3 b, f32 t) noexcept { return a + (b - a) * t; }
constexpr f32 minComponent(float3 a) noexcept { return min(a.x, min(a.y, a.z)); }
constexpr f32 maxComponent(float3 a) noexcept { return max(a.x, max(a.y, a.z)); }
inline bool approxEqual(float3 a, float3 b, f32 eps = kEpsilon) noexcept {
    return approxEqual(a.x, b.x, eps) && approxEqual(a.y, b.y, eps) && approxEqual(a.z, b.z, eps);
}

// ---- float4 ops ----
constexpr float4 operator+(float4 a, float4 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
constexpr float4 operator-(float4 a, float4 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; }
constexpr float4 operator*(float4 a, float4 b) noexcept { return {a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w}; }
constexpr float4 operator*(float4 a, f32 s) noexcept { return {a.x * s, a.y * s, a.z * s, a.w * s}; }
constexpr float4 operator*(f32 s, float4 a) noexcept { return a * s; }
constexpr float4 operator/(float4 a, f32 s) noexcept { return {a.x / s, a.y / s, a.z / s, a.w / s}; }
constexpr float4 operator-(float4 a) noexcept { return {-a.x, -a.y, -a.z, -a.w}; }
constexpr float4& operator+=(float4& a, float4 b) noexcept { return a = a + b; }
constexpr float4& operator*=(float4& a, f32 s) noexcept { return a = a * s; }
constexpr bool operator==(float4 a, float4 b) noexcept {
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}
constexpr f32 dot(float4 a, float4 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
constexpr f32 lengthSq(float4 a) noexcept { return dot(a, a); }
inline f32 length(float4 a) noexcept { return sqrt(lengthSq(a)); }
inline float4 normalize(float4 a) noexcept {
    const f32 l = length(a);
    return l > kEpsilon ? a / l : float4(0.0f);
}
constexpr float4 lerp(float4 a, float4 b, f32 t) noexcept { return a + (b - a) * t; }

static_assert(sizeof(float2) == 8 && sizeof(float3) == 12 && sizeof(float4) == 16);

} // namespace te
