#pragma once
// BVH tam giac (world) dung chung cho PVS (cook_pvs) va bake anh sang (cook_light): doan thang bi chan (any-hit) va
// raycast gan nhat co bo loc (alpha test theo uv). Xay theo median tam, la <= 8 tam giac, duyet bang stack.
#include <te/core/math/aabb.h>
#include <te/core/math/vec.h>
#include <te/core/types.h>

#include <algorithm>
#include <cmath>
#include <thread>
#include <utility>
#include <vector>

namespace te::cook {

struct Tri {
    float3 a, b, c;
};

struct RayHit {
    f32 t = 0.0f;      // khoang cach theo huong (don vi cua dir)
    f32 u = 0.0f, v = 0.0f; // barycentric: p = a + u (b - a) + v (c - a)
    u32 tri = ~0u;     // index trong mang tris da build
};

class TriBvh {
public:
    void build(std::vector<Tri>&& tris) {
        m_tris = std::move(tris);
        m_nodes.clear();
        if (m_tris.empty()) {
            return;
        }
        m_order.resize(m_tris.size());
        m_centers.resize(m_tris.size());
        for (usize i = 0; i < m_tris.size(); ++i) {
            m_order[i] = static_cast<u32>(i);
            m_centers[i] = (m_tris[i].a + m_tris[i].b + m_tris[i].c) * (1.0f / 3.0f);
        }
        m_nodes.reserve(m_tris.size() / 4 + 16);
        buildNode(0, static_cast<u32>(m_tris.size()));
        m_centers.clear();
        m_centers.shrink_to_fit();
    }
    bool empty() const noexcept { return m_nodes.empty(); }
    usize triangleCount() const noexcept { return m_tris.size(); }
    const Tri& triangle(u32 i) const noexcept { return m_tris[i]; }
    AABB bounds() const noexcept { return m_nodes.empty() ? AABB{} : m_nodes[0].bounds; }

    // Doan [p, q] co cham tam giac nao khong (t trong (eps, 1 - eps)).
    bool occluded(const float3& p, const float3& q) const {
        return occluded(p, q, [](u32, f32, f32) { return true; });
    }
    // Nhu tren, accept(tri, u, v) = false bo qua diem cham (alpha test).
    template <class Accept>
    bool occluded(const float3& p, const float3& q, Accept&& accept) const {
        if (m_nodes.empty()) {
            return false;
        }
        const float3 d = q - p;
        const float3 inv = invDir(d);
        u32 stack[64];
        u32 sp = 0;
        stack[sp++] = 0;
        while (sp) {
            const BvhNode& n = m_nodes[stack[--sp]];
            if (!segmentHitsBox(p, inv, n.bounds, 1.0f)) {
                continue;
            }
            if (n.count) {
                for (u32 i = 0; i < n.count; ++i) {
                    const u32 ti = m_order[n.first + i];
                    f32 t, u, v;
                    if (intersectTri(p, d, m_tris[ti], t, u, v) && t > 1e-4f && t < 1.0f - 1e-4f && accept(ti, u, v)) {
                        return true;
                    }
                }
            } else {
                stack[sp++] = n.left;
                stack[sp++] = n.right;
            }
        }
        return false;
    }
    // Diem cham gan nhat tren tia o + t d, t trong (tMin, tMax]. accept(tri, u, v) = false bo qua.
    template <class Accept>
    bool raycast(const float3& o, const float3& d, f32 tMin, f32 tMax, RayHit& hit, Accept&& accept) const {
        if (m_nodes.empty()) {
            return false;
        }
        const float3 inv = invDir(d);
        f32 best = tMax;
        bool found = false;
        u32 stack[64];
        u32 sp = 0;
        stack[sp++] = 0;
        while (sp) {
            const BvhNode& n = m_nodes[stack[--sp]];
            if (!segmentHitsBox(o, inv, n.bounds, best)) {
                continue;
            }
            if (n.count) {
                for (u32 i = 0; i < n.count; ++i) {
                    const u32 ti = m_order[n.first + i];
                    f32 t, u, v;
                    if (intersectTri(o, d, m_tris[ti], t, u, v) && t > tMin && t < best && accept(ti, u, v)) {
                        best = t;
                        hit.t = t;
                        hit.u = u;
                        hit.v = v;
                        hit.tri = ti;
                        found = true;
                    }
                }
            } else {
                // con gan hon truoc (stack: day sau duyet truoc)
                const u32 l = n.left, r = n.right;
                const f32 dl = boxEntry(o, inv, m_nodes[l].bounds), dr = boxEntry(o, inv, m_nodes[r].bounds);
                if (dl < dr) {
                    stack[sp++] = r;
                    stack[sp++] = l;
                } else {
                    stack[sp++] = l;
                    stack[sp++] = r;
                }
            }
        }
        return found;
    }
    bool raycast(const float3& o, const float3& d, f32 tMin, f32 tMax, RayHit& hit) const {
        return raycast(o, d, tMin, tMax, hit, [](u32, f32, f32) { return true; });
    }

private:
    struct BvhNode {
        AABB bounds;
        u32 first = 0, count = 0; // la: [first, first+count) trong order
        u32 left = 0, right = 0;  // node trong: con
    };
    static float3 invDir(const float3& d) {
        return float3{1.0f / (d.x != 0.0f ? d.x : 1e-30f), 1.0f / (d.y != 0.0f ? d.y : 1e-30f),
                      1.0f / (d.z != 0.0f ? d.z : 1e-30f)};
    }
    static bool segmentHitsBox(const float3& p, const float3& inv, const AABB& b, f32 tMaxIn) {
        f32 tmin = 0.0f, tmax = tMaxIn;
        const f32 po[3] = {p.x, p.y, p.z}, io[3] = {inv.x, inv.y, inv.z};
        const f32 bmin[3] = {b.min.x, b.min.y, b.min.z}, bmax[3] = {b.max.x, b.max.y, b.max.z};
        for (int k = 0; k < 3; ++k) {
            f32 t0 = (bmin[k] - po[k]) * io[k], t1 = (bmax[k] - po[k]) * io[k];
            if (t0 > t1) std::swap(t0, t1);
            tmin = t0 > tmin ? t0 : tmin;
            tmax = t1 < tmax ? t1 : tmax;
            if (tmin > tmax) return false;
        }
        return true;
    }
    static f32 boxEntry(const float3& p, const float3& inv, const AABB& b) {
        f32 tmin = -3.0e38f;
        const f32 po[3] = {p.x, p.y, p.z}, io[3] = {inv.x, inv.y, inv.z};
        const f32 bmin[3] = {b.min.x, b.min.y, b.min.z}, bmax[3] = {b.max.x, b.max.y, b.max.z};
        for (int k = 0; k < 3; ++k) {
            f32 t0 = (bmin[k] - po[k]) * io[k], t1 = (bmax[k] - po[k]) * io[k];
            if (t0 > t1) std::swap(t0, t1);
            tmin = t0 > tmin ? t0 : tmin;
        }
        return tmin;
    }
    // Moller-Trumbore, 2 mat
    static bool intersectTri(const float3& p, const float3& d, const Tri& t, f32& tt, f32& u, f32& v) {
        const float3 e1 = t.b - t.a, e2 = t.c - t.a;
        const float3 h = cross(d, e2);
        const f32 det = dot(e1, h);
        if (std::fabs(det) < 1e-12f) return false;
        const f32 f = 1.0f / det;
        const float3 s = p - t.a;
        u = f * dot(s, h);
        if (u < 0.0f || u > 1.0f) return false;
        const float3 q = cross(s, e1);
        v = f * dot(d, q);
        if (v < 0.0f || u + v > 1.0f) return false;
        tt = f * dot(e2, q);
        return true;
    }
    u32 buildNode(u32 first, u32 count) {
        const u32 idx = static_cast<u32>(m_nodes.size());
        m_nodes.push_back(BvhNode{});
        AABB bb, cb;
        for (u32 i = 0; i < count; ++i) {
            const Tri& t = m_tris[m_order[first + i]];
            bb.expand(t.a);
            bb.expand(t.b);
            bb.expand(t.c);
            cb.expand(m_centers[m_order[first + i]]);
        }
        m_nodes[idx].bounds = bb;
        if (count <= 8) {
            m_nodes[idx].first = first;
            m_nodes[idx].count = count;
            return idx;
        }
        const float3 ext = cb.size();
        const int axis = ext.x >= ext.y && ext.x >= ext.z ? 0 : (ext.y >= ext.z ? 1 : 2);
        u32* begin = m_order.data() + first;
        u32* mid = begin + count / 2;
        std::nth_element(begin, mid, begin + count, [&](u32 a, u32 b) {
            const float3& ca = m_centers[a];
            const float3& cb2 = m_centers[b];
            return axis == 0 ? ca.x < cb2.x : axis == 1 ? ca.y < cb2.y : ca.z < cb2.z;
        });
        const u32 half = count / 2;
        const u32 l = buildNode(first, half);
        const u32 r = buildNode(first + half, count - half);
        m_nodes[idx].left = l;
        m_nodes[idx].right = r;
        return idx;
    }

    std::vector<Tri> m_tris;
    std::vector<u32> m_order;
    std::vector<float3> m_centers;
    std::vector<BvhNode> m_nodes;
};

// Chay work() dong thoi tren threads luong (0 = so core, khong qua items), thread goi cung tham gia; work tu chia
// viec (atomic counter).
template <class Work>
void parallelRun(u32 threads, usize items, Work&& work) {
    const u32 n = std::max(1u, threads ? threads : std::thread::hardware_concurrency());
    std::vector<std::thread> pool;
    for (u32 t = 1; t < n && static_cast<usize>(t) < items; ++t) pool.emplace_back(work);
    work();
    for (std::thread& t : pool) t.join();
}

} // namespace te::cook
