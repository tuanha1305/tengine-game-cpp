#pragma once
// float4x4: column-major (khop glTF/GLSL/SPIR-V). float3x4: affine row-major 3 hang x 4 cot (48 B)
// dung cho transform/bone upload (3 x float4 rows, nhan v nhu M * [x y z 1]).
#include <te/core/math/quat.h>

namespace te {

struct float3x4;

struct alignas(16) float4x4 {
    float4 c[4]; // columns
    constexpr float4x4() noexcept : c{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}} {}
    constexpr float4x4(float4 c0, float4 c1, float4 c2, float4 c3) noexcept : c{c0, c1, c2, c3} {}
    static constexpr float4x4 identity() noexcept { return float4x4(); }
    static constexpr float4x4 zero() noexcept { return {float4(0.0f), float4(0.0f), float4(0.0f), float4(0.0f)}; }

    constexpr float4& operator[](usize col) noexcept { return c[col]; }
    constexpr const float4& operator[](usize col) const noexcept { return c[col]; }
    constexpr f32 at(usize row, usize col) const noexcept { return c[col][row]; }
    constexpr f32& at(usize row, usize col) noexcept { return c[col][row]; }
    constexpr float4 row(usize r) const noexcept { return {c[0][r], c[1][r], c[2][r], c[3][r]}; }
    constexpr const f32* data() const noexcept { return &c[0].x; }

    static constexpr float4x4 translation(float3 t) noexcept {
        float4x4 m;
        m.c[3] = {t.x, t.y, t.z, 1.0f};
        return m;
    }
    static constexpr float4x4 scale(float3 s) noexcept {
        float4x4 m;
        m.c[0].x = s.x;
        m.c[1].y = s.y;
        m.c[2].z = s.z;
        return m;
    }
    static constexpr float4x4 rotation(quat q) noexcept {
        const f32 xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
        const f32 xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
        const f32 wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
        float4x4 m;
        m.c[0] = {1 - 2 * (yy + zz), 2 * (xy + wz), 2 * (xz - wy), 0};
        m.c[1] = {2 * (xy - wz), 1 - 2 * (xx + zz), 2 * (yz + wx), 0};
        m.c[2] = {2 * (xz + wy), 2 * (yz - wx), 1 - 2 * (xx + yy), 0};
        return m;
    }
    // T * R * S
    static constexpr float4x4 trs(float3 t, quat r, float3 s) noexcept {
        float4x4 m = rotation(r);
        m.c[0] *= s.x;
        m.c[1] *= s.y;
        m.c[2] *= s.z;
        m.c[3] = {t.x, t.y, t.z, 1.0f};
        return m;
    }
    // Right-handed, depth [0,1] (Vulkan/Metal), Y up. Vulkan can lat Y qua viewport am hoac nhan ma tran clip.
    static inline float4x4 perspective(f32 fovYRad, f32 aspect, f32 zNear, f32 zFar) noexcept {
        const f32 f = 1.0f / tan(fovYRad * 0.5f);
        float4x4 m = zero();
        m.c[0].x = f / aspect;
        m.c[1].y = f;
        m.c[2].z = zFar / (zNear - zFar);
        m.c[2].w = -1.0f;
        m.c[3].z = (zNear * zFar) / (zNear - zFar);
        return m;
    }
    // Reverse-Z perspective (infinite far) - chinh xac depth tot hon cho the gioi lon.
    static inline float4x4 perspectiveReverseZInfinite(f32 fovYRad, f32 aspect, f32 zNear) noexcept {
        const f32 f = 1.0f / tan(fovYRad * 0.5f);
        float4x4 m = zero();
        m.c[0].x = f / aspect;
        m.c[1].y = f;
        m.c[2].z = 0.0f;
        m.c[2].w = -1.0f;
        m.c[3].z = zNear;
        return m;
    }
    static constexpr float4x4 orthographic(f32 left, f32 right, f32 bottom, f32 top, f32 zNear,
                                           f32 zFar) noexcept {
        float4x4 m;
        m.c[0].x = 2.0f / (right - left);
        m.c[1].y = 2.0f / (top - bottom);
        m.c[2].z = 1.0f / (zNear - zFar);
        m.c[3] = {-(right + left) / (right - left), -(top + bottom) / (top - bottom), zNear / (zNear - zFar), 1.0f};
        return m;
    }
    static inline float4x4 lookAt(float3 eye, float3 target, float3 up) noexcept {
        const float3 f = normalize(target - eye);
        const float3 s = normalize(cross(f, up));
        const float3 u = cross(s, f);
        float4x4 m;
        m.c[0] = {s.x, u.x, -f.x, 0};
        m.c[1] = {s.y, u.y, -f.y, 0};
        m.c[2] = {s.z, u.z, -f.z, 0};
        m.c[3] = {-dot(s, eye), -dot(u, eye), dot(f, eye), 1};
        return m;
    }
};

constexpr float4 operator*(const float4x4& m, float4 v) noexcept {
    return m.c[0] * v.x + m.c[1] * v.y + m.c[2] * v.z + m.c[3] * v.w;
}
constexpr float4x4 operator*(const float4x4& a, const float4x4& b) noexcept {
    return {a * b.c[0], a * b.c[1], a * b.c[2], a * b.c[3]};
}
constexpr float3 transformPoint(const float4x4& m, float3 p) noexcept {
    const float4 r = m * float4(p, 1.0f);
    return r.xyz();
}
constexpr float3 transformVector(const float4x4& m, float3 v) noexcept { return (m * float4(v, 0.0f)).xyz(); }
// Chia w (sau projection).
inline float3 projectPoint(const float4x4& m, float3 p) noexcept {
    const float4 r = m * float4(p, 1.0f);
    const f32 iw = abs(r.w) > kEpsilon ? 1.0f / r.w : 0.0f;
    return {r.x * iw, r.y * iw, r.z * iw};
}
constexpr float4x4 transpose(const float4x4& m) noexcept { return {m.row(0), m.row(1), m.row(2), m.row(3)}; }
TE_API float4x4 inverse(const float4x4& m) noexcept;
// Nghich dao nhanh cho ma tran affine (hang cuoi 0 0 0 1).
TE_API float4x4 inverseAffine(const float4x4& m) noexcept;
inline bool approxEqual(const float4x4& a, const float4x4& b, f32 eps = 1e-5f) noexcept {
    for (usize i = 0; i < 16; ++i) {
        if (!approxEqual(a.data()[i], b.data()[i], eps)) {
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// float3x4 affine: r[0..2] la 3 hang (mỗi hang la 1 float4: a b c d), p' = r * [x y z 1]
// ---------------------------------------------------------------------------
struct alignas(16) float3x4 {
    float4 r[3];
    constexpr float3x4() noexcept : r{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}} {}
    constexpr float3x4(float4 r0, float4 r1, float4 r2) noexcept : r{r0, r1, r2} {}
    static constexpr float3x4 identity() noexcept { return float3x4(); }
    static constexpr float3x4 fromFloat4x4(const float4x4& m) noexcept {
        return {m.row(0), m.row(1), m.row(2)};
    }
    static constexpr float3x4 trs(float3 t, quat rot, float3 s) noexcept {
        return fromFloat4x4(float4x4::trs(t, rot, s));
    }
    constexpr float4x4 toFloat4x4() const noexcept {
        return float4x4{{r[0].x, r[1].x, r[2].x, 0}, {r[0].y, r[1].y, r[2].y, 0}, {r[0].z, r[1].z, r[2].z, 0},
                        {r[0].w, r[1].w, r[2].w, 1}};
    }
    constexpr float3 translation() const noexcept { return {r[0].w, r[1].w, r[2].w}; }
    constexpr float3 column(usize c) const noexcept { return {r[0][c], r[1][c], r[2][c]}; }
};

constexpr float3 transformPoint(const float3x4& m, float3 p) noexcept {
    const float4 v(p, 1.0f);
    return {dot(m.r[0], v), dot(m.r[1], v), dot(m.r[2], v)};
}
constexpr float3 transformVector(const float3x4& m, float3 d) noexcept {
    const float4 v(d, 0.0f);
    return {dot(m.r[0], v), dot(m.r[1], v), dot(m.r[2], v)};
}
// a * b (ap dung b truoc, a sau)
constexpr float3x4 operator*(const float3x4& a, const float3x4& b) noexcept {
    float3x4 m;
    for (usize i = 0; i < 3; ++i) {
        const float4 ar = a.r[i];
        m.r[i] = {ar.x * b.r[0].x + ar.y * b.r[1].x + ar.z * b.r[2].x,
                  ar.x * b.r[0].y + ar.y * b.r[1].y + ar.z * b.r[2].y,
                  ar.x * b.r[0].z + ar.y * b.r[1].z + ar.z * b.r[2].z,
                  ar.x * b.r[0].w + ar.y * b.r[1].w + ar.z * b.r[2].w + ar.w};
    }
    return m;
}
TE_API float3x4 inverse(const float3x4& m) noexcept;
// Ma tran normal cho scale khong deu: transpose(inverse(upper3x3)) tra ve duoi dang float3x4 (w = 0).
TE_API float3x4 normalMatrix(const float3x4& m) noexcept;
// Quaternion tu phan xoay cua ma tran affine (cot duoc chuan hoa truoc; scale am khong ho tro).
TE_API quat quatFromRotation(const float3x4& m) noexcept;

static_assert(sizeof(float4x4) == 64 && sizeof(float3x4) == 48);

} // namespace te
