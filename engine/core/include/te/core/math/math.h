#pragma once
#include <te/core/types.h>

#include <cmath>

namespace te {

inline constexpr f32 kPi = 3.14159265358979323846f;
inline constexpr f32 kTwoPi = 6.28318530717958647692f;
inline constexpr f32 kHalfPi = 1.57079632679489661923f;
inline constexpr f32 kDegToRad = kPi / 180.0f;
inline constexpr f32 kRadToDeg = 180.0f / kPi;
inline constexpr f32 kEpsilon = 1e-6f;

template <typename T>
constexpr T min(T a, T b) noexcept {
    return a < b ? a : b;
}
template <typename T>
constexpr T max(T a, T b) noexcept {
    return a > b ? a : b;
}
template <typename T>
constexpr T clamp(T v, T lo, T hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}
constexpr f32 saturate(f32 v) noexcept { return clamp(v, 0.0f, 1.0f); }
constexpr f32 lerp(f32 a, f32 b, f32 t) noexcept { return a + (b - a) * t; }
constexpr f32 radians(f32 deg) noexcept { return deg * kDegToRad; }
constexpr f32 degrees(f32 rad) noexcept { return rad * kRadToDeg; }
constexpr f32 sqr(f32 v) noexcept { return v * v; }
constexpr f32 sign(f32 v) noexcept { return v < 0.0f ? -1.0f : 1.0f; }
constexpr bool approxEqual(f32 a, f32 b, f32 eps = kEpsilon) noexcept {
    const f32 d = a - b;
    return (d < 0.0f ? -d : d) <= eps;
}

inline f32 sqrt(f32 v) noexcept { return std::sqrt(v); }
inline f32 rsqrt(f32 v) noexcept { return 1.0f / std::sqrt(v); }
inline f32 abs(f32 v) noexcept { return std::fabs(v); }
inline f32 floor(f32 v) noexcept { return std::floor(v); }
inline f32 ceil(f32 v) noexcept { return std::ceil(v); }
inline f32 round(f32 v) noexcept { return std::round(v); }
inline f32 sin(f32 v) noexcept { return std::sin(v); }
inline f32 cos(f32 v) noexcept { return std::cos(v); }
inline f32 tan(f32 v) noexcept { return std::tan(v); }
inline f32 acos(f32 v) noexcept { return std::acos(clamp(v, -1.0f, 1.0f)); }
inline f32 atan2(f32 y, f32 x) noexcept { return std::atan2(y, x); }

} // namespace te
