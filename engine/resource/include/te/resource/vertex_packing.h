#pragma once
// Ma hoa/giai ma vertex nen (dung chung cooker, test, renderer debug). Khong phu thuoc RHI.
#include <te/core/math/vec.h>
#include <te/core/types.h>

#include <cmath>
#include <cstring>

namespace te::resource {

inline i16 packSnorm16(f32 v) noexcept {
    v = v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v);
    return static_cast<i16>(std::lround(v * 32767.0f));
}
inline f32 unpackSnorm16(i16 v) noexcept {
    const f32 f = static_cast<f32>(v) / 32767.0f;
    return f < -1.0f ? -1.0f : f;
}
inline u8 packUnorm8(f32 v) noexcept {
    v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
    return static_cast<u8>(std::lround(v * 255.0f));
}

// IEEE half (round-to-nearest-even), du cho UV/mau; khong xu ly NaN dac biet.
inline u16 packHalf(f32 f) noexcept {
    u32 x;
    std::memcpy(&x, &f, 4);
    const u32 sign = (x >> 16) & 0x8000u;
    i32 exp = static_cast<i32>((x >> 23) & 0xFFu) - 127 + 15;
    u32 mant = x & 0x7FFFFFu;
    if (exp <= 0) {
        if (exp < -10) {
            return static_cast<u16>(sign);
        }
        mant |= 0x800000u;
        const u32 shift = static_cast<u32>(14 - exp);
        u32 half = mant >> shift;
        const u32 rem = mant & ((1u << shift) - 1u);
        const u32 halfway = 1u << (shift - 1);
        if (rem > halfway || (rem == halfway && (half & 1u))) {
            ++half;
        }
        return static_cast<u16>(sign | half);
    }
    if (exp >= 31) {
        return static_cast<u16>(sign | 0x7C00u); // inf
    }
    u32 half = sign | (static_cast<u32>(exp) << 10) | (mant >> 13);
    const u32 rem = mant & 0x1FFFu;
    if (rem > 0x1000u || (rem == 0x1000u && (half & 1u))) {
        ++half;
    }
    return static_cast<u16>(half);
}
inline f32 unpackHalf(u16 h) noexcept {
    const u32 sign = (static_cast<u32>(h) & 0x8000u) << 16;
    u32 exp = (h >> 10) & 0x1Fu;
    u32 mant = h & 0x3FFu;
    u32 x;
    if (exp == 0) {
        if (mant == 0) {
            x = sign;
        } else {
            exp = 127 - 15 + 1;
            while ((mant & 0x400u) == 0) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x3FFu;
            x = sign | (exp << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        x = sign | 0x7F800000u | (mant << 13);
    } else {
        x = sign | ((exp + 127 - 15) << 23) | (mant << 13);
    }
    f32 f;
    std::memcpy(&f, &x, 4);
    return f;
}

// Octahedral encoding normal don vi -> 2 snorm16 (Cigolle et al. 2014).
inline void packOctNormal(float3 n, i16& outX, i16& outY) noexcept {
    const f32 l1 = std::fabs(n.x) + std::fabs(n.y) + std::fabs(n.z);
    if (l1 <= 0.0f) {
        outX = outY = 0;
        return;
    }
    f32 px = n.x / l1, py = n.y / l1;
    if (n.z < 0.0f) {
        const f32 ox = (1.0f - std::fabs(py)) * (px >= 0.0f ? 1.0f : -1.0f);
        const f32 oy = (1.0f - std::fabs(px)) * (py >= 0.0f ? 1.0f : -1.0f);
        px = ox;
        py = oy;
    }
    outX = packSnorm16(px);
    outY = packSnorm16(py);
}
inline float3 unpackOctNormal(i16 x, i16 y) noexcept {
    const f32 fx = unpackSnorm16(x), fy = unpackSnorm16(y);
    float3 n{fx, fy, 1.0f - std::fabs(fx) - std::fabs(fy)};
    const f32 t = n.z < 0.0f ? -n.z : 0.0f;
    n.x += n.x >= 0.0f ? -t : t;
    n.y += n.y >= 0.0f ? -t : t;
    const f32 len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    return len > 0.0f ? float3{n.x / len, n.y / len, n.z / len} : float3{0, 0, 1};
}

} // namespace te::resource
