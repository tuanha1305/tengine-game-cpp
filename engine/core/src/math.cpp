#include <te/core/math/mat.h>

namespace te {

float4x4 inverse(const float4x4& m) noexcept {
    // Cramer / cofactor (column-major). Tra ve identity neu suy bien.
    const f32* a = m.data();
    f32 inv[16];
    inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] +
             a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
    inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] -
             a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
    inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] +
             a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
    inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] -
              a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
    inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] -
             a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
    inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] +
             a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
    inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] -
             a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
    inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] +
              a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
    inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] +
             a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
    inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] -
             a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
    inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] +
              a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
    inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] -
              a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
    inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] -
             a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
    inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] +
             a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
    inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] -
              a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
    inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] +
              a[8] * a[1] * a[6] - a[8] * a[2] * a[5];

    f32 det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
    if (abs(det) < 1e-12f) {
        return float4x4::identity();
    }
    det = 1.0f / det;
    float4x4 r;
    f32* out = &r.c[0].x;
    for (usize i = 0; i < 16; ++i) {
        out[i] = inv[i] * det;
    }
    return r;
}

float4x4 inverseAffine(const float4x4& m) noexcept {
    const float3x4 a = float3x4::fromFloat4x4(m);
    return inverse(a).toFloat4x4();
}

float3x4 inverse(const float3x4& m) noexcept {
    // Upper 3x3 (row-major trong r[i].xyz) nghich dao bang cofactor, roi t' = -inv * t.
    const float3 r0 = m.r[0].xyz(), r1 = m.r[1].xyz(), r2 = m.r[2].xyz();
    // Cot cua ma tran = (r0.x, r1.x, r2.x) ...
    const float3 c0{r0.x, r1.x, r2.x}, c1{r0.y, r1.y, r2.y}, c2{r0.z, r1.z, r2.z};
    const float3 x = cross(c1, c2);
    const float3 y = cross(c2, c0);
    const float3 z = cross(c0, c1);
    f32 det = dot(c0, x);
    if (abs(det) < 1e-12f) {
        return float3x4::identity();
    }
    det = 1.0f / det;
    // inverse(M) rows = x, y, z (scaled)
    const float3 ir0 = x * det, ir1 = y * det, ir2 = z * det;
    const float3 t = m.translation();
    return {float4(ir0, -dot(ir0, t)), float4(ir1, -dot(ir1, t)), float4(ir2, -dot(ir2, t))};
}

float3x4 normalMatrix(const float3x4& m) noexcept {
    const float3x4 inv = inverse(m);
    // transpose cua upper 3x3 cua inv: hang i cua ket qua = cot i cua inv
    return {float4(inv.r[0].x, inv.r[1].x, inv.r[2].x, 0.0f), float4(inv.r[0].y, inv.r[1].y, inv.r[2].y, 0.0f),
            float4(inv.r[0].z, inv.r[1].z, inv.r[2].z, 0.0f)};
}

quat quatFromRotation(const float3x4& m) noexcept {
    // cot = truc da scale -> chuan hoa
    float3 c0 = m.column(0), c1 = m.column(1), c2 = m.column(2);
    const f32 l0 = length(c0), l1 = length(c1), l2 = length(c2);
    if (l0 <= kEpsilon || l1 <= kEpsilon || l2 <= kEpsilon) {
        return quat::identity();
    }
    c0 = c0 / l0;
    c1 = c1 / l1;
    c2 = c2 / l2;
    // m[hang][cot]: R00 = c0.x, R01 = c1.x, R02 = c2.x; R10 = c0.y ...
    const f32 r00 = c0.x, r01 = c1.x, r02 = c2.x;
    const f32 r10 = c0.y, r11 = c1.y, r12 = c2.y;
    const f32 r20 = c0.z, r21 = c1.z, r22 = c2.z;
    const f32 trace = r00 + r11 + r22;
    quat q;
    if (trace > 0.0f) {
        const f32 s = sqrt(trace + 1.0f) * 2.0f;
        q = {(r21 - r12) / s, (r02 - r20) / s, (r10 - r01) / s, 0.25f * s};
    } else if (r00 > r11 && r00 > r22) {
        const f32 s = sqrt(1.0f + r00 - r11 - r22) * 2.0f;
        q = {0.25f * s, (r01 + r10) / s, (r02 + r20) / s, (r21 - r12) / s};
    } else if (r11 > r22) {
        const f32 s = sqrt(1.0f + r11 - r00 - r22) * 2.0f;
        q = {(r01 + r10) / s, 0.25f * s, (r12 + r21) / s, (r02 - r20) / s};
    } else {
        const f32 s = sqrt(1.0f + r22 - r00 - r11) * 2.0f;
        q = {(r02 + r20) / s, (r12 + r21) / s, 0.25f * s, (r10 - r01) / s};
    }
    return normalize(q);
}

} // namespace te
