#include <te/physics/character_controller.h>

#include <te/core/math/math.h>

namespace te::physics {

float3 closestPointOnTriangle(float3 p, float3 a, float3 b, float3 c) noexcept {
    const float3 ab = b - a, ac = c - a, ap = p - a;
    const f32 d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) return a;
    const float3 bp = p - b;
    const f32 d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) return b;
    const f32 vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        const f32 v = d1 / (d1 - d3);
        return a + ab * v;
    }
    const float3 cp = p - c;
    const f32 d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) return c;
    const f32 vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        const f32 w = d2 / (d2 - d6);
        return a + ac * w;
    }
    const f32 va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        const f32 w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return b + (c - b) * w;
    }
    const f32 denom = 1.0f / (va + vb + vc);
    const f32 v = vb * denom, w = vc * denom;
    return a + ab * v + ac * w;
}

namespace {

// Diem gan nhat giua 2 doan (Ericson 5.1.9).
f32 closestSegmentSegment(float3 p1, float3 q1, float3 p2, float3 q2, float3& c1, float3& c2) noexcept {
    const float3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const f32 a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
    f32 s, t;
    const f32 eps = 1e-8f;
    if (a <= eps && e <= eps) {
        c1 = p1;
        c2 = p2;
        return dot(c1 - c2, c1 - c2);
    }
    if (a <= eps) {
        s = 0.0f;
        t = clamp(f / e, 0.0f, 1.0f);
    } else {
        const f32 c = dot(d1, r);
        if (e <= eps) {
            t = 0.0f;
            s = clamp(-c / a, 0.0f, 1.0f);
        } else {
            const f32 b = dot(d1, d2);
            const f32 denom = a * e - b * b;
            s = denom != 0.0f ? clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = clamp(-c / a, 0.0f, 1.0f);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = clamp((b - c) / a, 0.0f, 1.0f);
            }
        }
    }
    c1 = p1 + d1 * s;
    c2 = p2 + d2 * t;
    return dot(c1 - c2, c1 - c2);
}

} // namespace

f32 closestSegmentTriangle(float3 p0, float3 p1, float3 a, float3 b, float3 c, float3& onSeg, float3& onTri) noexcept {
    // 1. doan xuyen mat phang trong tam giac -> khoang cach 0
    const float3 n = cross(b - a, c - a);
    const f32 d0 = dot(p0 - a, n), d1 = dot(p1 - a, n);
    if ((d0 <= 0.0f && d1 >= 0.0f) || (d0 >= 0.0f && d1 <= 0.0f)) {
        const f32 denom = d0 - d1;
        if (te::abs(denom) > 1e-12f) {
            const f32 t = d0 / denom;
            const float3 x = p0 + (p1 - p0) * t;
            const float3 cp = closestPointOnTriangle(x, a, b, c);
            if (dot(cp - x, cp - x) < 1e-10f) {
                onSeg = x;
                onTri = cp;
                return 0.0f;
            }
        }
    }
    // 2. min cua: dau mut doan -> tam giac, doan -> 3 canh
    f32 best = 3.4e38f;
    const float3 ends[2] = {p0, p1};
    for (const float3& e : ends) {
        const float3 cp = closestPointOnTriangle(e, a, b, c);
        const f32 d = dot(cp - e, cp - e);
        if (d < best) {
            best = d;
            onSeg = e;
            onTri = cp;
        }
    }
    const float3 ea[3] = {a, b, c}, eb[3] = {b, c, a};
    for (int i = 0; i < 3; ++i) {
        float3 c1, c2;
        const f32 d = closestSegmentSegment(p0, p1, ea[i], eb[i], c1, c2);
        if (d < best) {
            best = d;
            onSeg = c1;
            onTri = c2;
        }
    }
    return best;
}

bool snapToGround(const CollisionMesh& world, float3& position, f32 maxUp, f32 maxDown, float3* normal, u32 layerMask) {
    RayHit hit;
    const float3 origin = position + float3(0.0f, maxUp, 0.0f);
    if (!world.raycast(origin, float3(0.0f, -1.0f, 0.0f), maxUp + maxDown, hit, layerMask)) return false;
    position.y = hit.point.y;
    if (normal) *normal = hit.normal;
    return true;
}

MoveResult moveCapsule(const CollisionMesh& world, const CapsuleParams& cap, float3 position, float3 delta, f32 snapDown) {
    MoveResult r;
    float3 pos = position + delta;
    const f32 lift = min(cap.stepHeight, max(0.0f, cap.height - 2.0f * cap.radius)); // phan duoi khong day ngang
    const f32 r2 = cap.radius * cap.radius;
    constexpr u32 kMaxTris = 256;
    Triangle tris[kMaxTris];
    for (u32 iter = 0; iter < 4; ++iter) {
        const float3 p0 = pos + float3(0.0f, lift + cap.radius, 0.0f);
        const float3 p1 = pos + float3(0.0f, max(lift + cap.radius, cap.height - cap.radius), 0.0f);
        AABB box;
        box.expand(p0);
        box.expand(p1);
        const float3 pad(cap.radius + cap.skin, cap.radius + cap.skin, cap.radius + cap.skin);
        box.min -= pad;
        box.max += pad;
        const u32 n = world.queryTriangles(box, tris, kMaxTris);
        float3 push(0.0f, 0.0f, 0.0f);
        u32 pushes = 0;
        for (u32 i = 0; i < n; ++i) {
            float3 onSeg, onTri;
            const f32 d2 = closestSegmentTriangle(p0, p1, tris[i].a, tris[i].b, tris[i].c, onSeg, onTri);
            if (d2 >= r2) continue;
            float3 dir = onSeg - onTri;
            const f32 d = te::sqrt(d2);
            if (d > 1e-5f) {
                dir = dir * (1.0f / d);
            } else { // doan cat tam giac: day theo phap tuyen huong ve phia capsule
                dir = normalize(cross(tris[i].b - tris[i].a, tris[i].c - tris[i].a));
                if (dot(dir, pos + float3(0.0f, cap.height * 0.5f, 0.0f) - onTri) < 0.0f) dir = dir * -1.0f;
            }
            push += dir * (cap.radius - d + cap.skin);
            ++pushes;
        }
        if (pushes == 0) break;
        pos += push * (1.0f / static_cast<f32>(pushes));
        r.pushes += pushes;
    }
    // bam nen: tia tu (lift + skin + 5 cm) tren chan (lay cao do cu neu dang roi -> khong xuyen san khi dt lon) xuong toi
    // snapDown duoi chan moi
    RayHit hit;
    const f32 up = lift + cap.skin + 0.05f;
    const f32 topY = max(pos.y, position.y) + up;
    const float3 origin(pos.x, topY, pos.z);
    const f32 cosSlope = te::cos(radians(cap.maxSlopeDeg));
    if (world.raycast(origin, float3(0.0f, -1.0f, 0.0f), topY - pos.y + max(snapDown, 0.0f), hit)) {
        if (hit.normal.y >= cosSlope) {
            pos.y = hit.point.y;
            r.grounded = true;
            r.groundNormal = hit.normal;
            r.groundLayers = hit.layers;
        } else if (hit.point.y >= pos.y) { // doc dung duoi chan: khong lun xuong, van khong tinh la nen
            pos.y = hit.point.y;
        }
    }
    r.position = pos;
    return r;
}

} // namespace te::physics
