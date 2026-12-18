#include <te/physics/collision_mesh.h>

#include <te/core/log.h>

#include <algorithm>
#include <cstring>

namespace te::physics {

using namespace resource;

namespace {

// ---------------------------------------------------------------------------
// Dung BVH median split: node trong co 2 con ke nhau (left, left + 1).
// ---------------------------------------------------------------------------
struct BvhBuilder {
    Vector<CollisionBvhNode> nodes{systemAllocator(), MemTag::Physics};
    Vector<u32> order{systemAllocator(), MemTag::Physics};
    Span<const AABB> boxes;
    Span<const float3> centers;
    u32 leafMax = 8;

    void build(Span<const AABB> b, Span<const float3> c, u32 leaf) {
        boxes = b;
        centers = c;
        leafMax = leaf;
        nodes.clear();
        order.resize(b.size());
        for (usize i = 0; i < b.size(); ++i) order[i] = static_cast<u32>(i);
        if (b.empty()) return;
        nodes.reserve(b.size() / 2 + 8);
        nodes.pushBack(CollisionBvhNode{});
        buildNode(0, 0, static_cast<u32>(b.size()));
    }
    void buildNode(u32 idx, u32 first, u32 count) {
        AABB bb, cb;
        for (u32 i = 0; i < count; ++i) {
            bb.expand(boxes[order[first + i]]);
            cb.expand(centers[order[first + i]]);
        }
        nodes[idx].min = bb.min;
        nodes[idx].max = bb.max;
        if (count <= leafMax) {
            nodes[idx].left = first;
            nodes[idx].count = count;
            return;
        }
        const float3 ext = cb.size();
        const int axis = ext.x >= ext.y && ext.x >= ext.z ? 0 : (ext.y >= ext.z ? 1 : 2);
        u32* begin = order.data() + first;
        u32* mid = begin + count / 2;
        std::nth_element(begin, mid, begin + count, [&](u32 a, u32 b) {
            return axis == 0 ? centers[a].x < centers[b].x
                   : axis == 1 ? centers[a].y < centers[b].y
                               : centers[a].z < centers[b].z;
        });
        const u32 half = count / 2;
        const u32 l = static_cast<u32>(nodes.size());
        nodes.pushBack(CollisionBvhNode{});
        nodes.pushBack(CollisionBvhNode{});
        nodes[idx].left = l;
        nodes[idx].count = 0;
        buildNode(l, first, half);
        buildNode(l + 1, first + half, count - half);
    }
};

inline u32 alignUp(u32 v, u32 a) { return (v + a - 1) / a * a; }

inline bool rayBox(const float3& o, const float3& inv, f32 tmax0, const float3& bmin, const float3& bmax) {
    f32 tmin = 0.0f, tmax = tmax0;
    const f32 po[3] = {o.x, o.y, o.z}, io[3] = {inv.x, inv.y, inv.z};
    const f32 mn[3] = {bmin.x, bmin.y, bmin.z}, mx[3] = {bmax.x, bmax.y, bmax.z};
    for (int k = 0; k < 3; ++k) {
        f32 t0 = (mn[k] - po[k]) * io[k], t1 = (mx[k] - po[k]) * io[k];
        if (t0 > t1) std::swap(t0, t1);
        tmin = t0 > tmin ? t0 : tmin;
        tmax = t1 < tmax ? t1 : tmax;
        if (tmin > tmax) return false;
    }
    return true;
}

inline float3 invDir(const float3& d) {
    return {1.0f / (d.x != 0.0f ? d.x : 1e-30f), 1.0f / (d.y != 0.0f ? d.y : 1e-30f), 1.0f / (d.z != 0.0f ? d.z : 1e-30f)};
}

// Moller-Trumbore 2 mat; t trong (eps, tMax).
inline bool rayTri(const float3& o, const float3& d, const float3& a, const float3& b, const float3& c, f32 tMax, f32& t) {
    const float3 e1 = b - a, e2 = c - a;
    const float3 h = cross(d, e2);
    const f32 det = dot(e1, h);
    if (te::abs(det) < 1e-12f) return false;
    const f32 f = 1.0f / det;
    const float3 s = o - a;
    const f32 u = f * dot(s, h);
    if (u < 0.0f || u > 1.0f) return false;
    const float3 q = cross(s, e1);
    const f32 v = f * dot(d, q);
    if (v < 0.0f || u + v > 1.0f) return false;
    const f32 tt = f * dot(e2, q);
    if (tt <= 1e-6f || tt >= tMax) return false;
    t = tt;
    return true;
}

inline bool boxOverlap(const float3& amin, const float3& amax, const AABB& b) {
    return amin.x <= b.max.x && amax.x >= b.min.x && amin.y <= b.max.y && amax.y >= b.min.y && amin.z <= b.max.z &&
           amax.z >= b.min.z;
}

} // namespace

bool buildCollisionMesh(Span<const CollisionBuildShape> shapes, Span<const CollisionBuildInstance> instances, Vector<u8>& out,
                        CollisionBuildStats* stats) {
    Vector<CollisionShape> outShapes{systemAllocator(), MemTag::Physics};
    Vector<CollisionVertex> verts{systemAllocator(), MemTag::Physics};
    Vector<u32> indices{systemAllocator(), MemTag::Physics};
    Vector<CollisionBvhNode> nodes{systemAllocator(), MemTag::Physics};
    Vector<u32> shapeRemap{systemAllocator(), MemTag::Physics}; // shape vao -> shape ra (~0 bo)
    Vector<AABB> boxes{systemAllocator(), MemTag::Physics};
    Vector<float3> centers{systemAllocator(), MemTag::Physics};
    Vector<AABB> localBounds{systemAllocator(), MemTag::Physics};
    CollisionBuildStats st;
    BvhBuilder bvh;
    shapeRemap.resize(shapes.size());
    for (usize si = 0; si < shapes.size(); ++si) {
        const CollisionBuildShape& in = shapes[si];
        const u32 triCount = static_cast<u32>(in.indices.size() / 3);
        shapeRemap[si] = ~0u;
        if (triCount == 0 || in.positions.empty()) {
            ++st.shapesSkipped;
            continue;
        }
        AABB lb;
        for (usize i = 0; i < in.positions.size(); ++i) lb.expand(in.positions[i]);
        const float3 size = lb.size();
        const float3 scale{size.x > 0.0f ? 32767.0f / size.x : 0.0f, size.y > 0.0f ? 32767.0f / size.y : 0.0f,
                           size.z > 0.0f ? 32767.0f / size.z : 0.0f};
        CollisionShape sh;
        sh.boundsMin = lb.min;
        sh.boundsMax = lb.max;
        sh.vertexOffset = static_cast<u32>(verts.size());
        sh.vertexCount = static_cast<u32>(in.positions.size());
        for (usize i = 0; i < in.positions.size(); ++i) {
            const float3 q = (in.positions[i] - lb.min) * scale;
            CollisionVertex v;
            v.x = static_cast<i16>(clamp(q.x + 0.5f, 0.0f, 32767.0f));
            v.y = static_cast<i16>(clamp(q.y + 0.5f, 0.0f, 32767.0f));
            v.z = static_cast<i16>(clamp(q.z + 0.5f, 0.0f, 32767.0f));
            verts.pushBack(v);
        }
        // BVH theo tam giac goc (truoc luong tu) + ghi index theo thu tu BVH de la = dai lien tiep
        boxes.resize(triCount);
        centers.resize(triCount);
        u32 valid = 0;
        for (u32 t = 0; t < triCount; ++t) {
            const u32 i0 = in.indices[t * 3], i1 = in.indices[t * 3 + 1], i2 = in.indices[t * 3 + 2];
            if (i0 >= sh.vertexCount || i1 >= sh.vertexCount || i2 >= sh.vertexCount) {
                boxes[t] = AABB(lb.min, lb.min); // index hong: hop rong tai goc shape, index ghi 0 (tam giac suy bien)
                centers[t] = lb.min;
                continue;
            }
            AABB tb;
            tb.expand(in.positions[i0]);
            tb.expand(in.positions[i1]);
            tb.expand(in.positions[i2]);
            boxes[t] = tb;
            centers[t] = tb.center();
            ++valid;
        }
        if (valid == 0) {
            verts.resize(sh.vertexOffset);
            ++st.shapesSkipped;
            continue;
        }
        bvh.build(boxes.span(), centers.span(), 8);
        sh.indexOffset = static_cast<u32>(indices.size());
        sh.triangleCount = triCount;
        for (u32 k = 0; k < triCount; ++k) {
            const u32 t = bvh.order[k];
            const u32 i0 = in.indices[t * 3], i1 = in.indices[t * 3 + 1], i2 = in.indices[t * 3 + 2];
            const bool ok = i0 < sh.vertexCount && i1 < sh.vertexCount && i2 < sh.vertexCount;
            indices.pushBack(ok ? i0 : 0);
            indices.pushBack(ok ? i1 : 0);
            indices.pushBack(ok ? i2 : 0);
        }
        sh.nodeOffset = static_cast<u32>(nodes.size());
        sh.nodeCount = static_cast<u32>(bvh.nodes.size());
        for (usize k = 0; k < bvh.nodes.size(); ++k) {
            CollisionBvhNode n = bvh.nodes[k];
            if (n.count == 0) n.left += sh.nodeOffset; // con theo index toan cuc
            nodes.pushBack(n);
        }
        shapeRemap[si] = static_cast<u32>(outShapes.size());
        outShapes.pushBack(sh);
        localBounds.pushBack(lb);
        st.triangles += valid;
    }
    Vector<CollisionInstance> outInst{systemAllocator(), MemTag::Physics};
    boxes.clear();
    centers.clear();
    AABB all;
    for (usize i = 0; i < instances.size(); ++i) {
        const CollisionBuildInstance& in = instances[i];
        if (in.shape >= shapes.size() || shapeRemap[in.shape] == ~0u) continue;
        CollisionInstance ci;
        ci.world = in.world;
        ci.inverse = inverse(in.world);
        ci.shape = shapeRemap[in.shape];
        ci.layers = in.layers;
        const AABB wb = transform(in.world, localBounds[ci.shape]);
        ci.boundsMin = wb.min;
        ci.boundsMax = wb.max;
        outInst.pushBack(ci);
        boxes.pushBack(wb);
        centers.pushBack(wb.center());
        all.expand(wb);
    }
    if (outInst.empty()) {
        if (stats) *stats = st;
        return false;
    }
    bvh.build(boxes.span(), centers.span(), 4);
    CollisionHeader h;
    h.header.type = static_cast<u16>(AssetType::Collision);
    h.boundsMin = all.min;
    h.boundsMax = all.max;
    h.shapeCount = static_cast<u32>(outShapes.size());
    h.instanceCount = static_cast<u32>(outInst.size());
    h.vertexCount = static_cast<u32>(verts.size());
    h.indexCount = static_cast<u32>(indices.size());
    h.nodeCount = static_cast<u32>(nodes.size());
    h.topNodeCount = static_cast<u32>(bvh.nodes.size());
    h.triangleCount = st.triangles;
    u32 off = sizeof(CollisionHeader);
    h.shapesOffset = off;
    off = alignUp(off + h.shapeCount * static_cast<u32>(sizeof(CollisionShape)), 16);
    h.instancesOffset = off;
    off = alignUp(off + h.instanceCount * static_cast<u32>(sizeof(CollisionInstance)), 16);
    h.verticesOffset = off;
    off = alignUp(off + h.vertexCount * static_cast<u32>(sizeof(CollisionVertex)), 16);
    h.indicesOffset = off;
    off = alignUp(off + h.indexCount * 4u, 16);
    h.nodesOffset = off;
    off = alignUp(off + h.nodeCount * static_cast<u32>(sizeof(CollisionBvhNode)), 16);
    h.topNodesOffset = off;
    off = alignUp(off + h.topNodeCount * static_cast<u32>(sizeof(CollisionBvhNode)), 16);
    h.instanceOrderOffset = off;
    off = alignUp(off + h.instanceCount * 4u, 16);
    h.header.size = off;
    out.clear();
    out.resize(off, 0);
    std::memcpy(out.data(), &h, sizeof(h));
    std::memcpy(out.data() + h.shapesOffset, outShapes.data(), outShapes.size() * sizeof(CollisionShape));
    std::memcpy(out.data() + h.instancesOffset, outInst.data(), outInst.size() * sizeof(CollisionInstance));
    std::memcpy(out.data() + h.verticesOffset, verts.data(), verts.size() * sizeof(CollisionVertex));
    std::memcpy(out.data() + h.indicesOffset, indices.data(), indices.size() * 4);
    std::memcpy(out.data() + h.nodesOffset, nodes.data(), nodes.size() * sizeof(CollisionBvhNode));
    std::memcpy(out.data() + h.topNodesOffset, bvh.nodes.data(), bvh.nodes.size() * sizeof(CollisionBvhNode));
    std::memcpy(out.data() + h.instanceOrderOffset, bvh.order.data(), bvh.order.size() * 4);
    st.shapes = h.shapeCount;
    st.instances = h.instanceCount;
    st.nodes = h.nodeCount;
    st.topNodes = h.topNodeCount;
    st.bytes = off;
    if (stats) *stats = st;
    return true;
}

// ---------------------------------------------------------------------------
// CollisionMesh
// ---------------------------------------------------------------------------
bool CollisionMesh::load(Span<const u8> blob) {
    Vector<u8> copy{systemAllocator(), MemTag::Physics};
    copy.resize(blob.size());
    if (!blob.empty()) std::memcpy(copy.data(), blob.data(), blob.size());
    return load(static_cast<Vector<u8>&&>(copy));
}

bool CollisionMesh::load(Vector<u8>&& blob) {
    clear();
    const CollisionView v = CollisionView::parse(blob.span());
    if (!v.valid()) {
        TE_LOG_ERROR("physics", "collision: blob hong (%zu byte)", blob.size());
        return false;
    }
    m_blob = static_cast<Vector<u8>&&>(blob);
    m_view = CollisionView::parse(m_blob.span());
    return true;
}

void CollisionMesh::clear() {
    m_blob.clear();
    m_view = CollisionView{};
}

float3 CollisionMesh::vertex(const CollisionShape& s, u32 i) const noexcept {
    const CollisionVertex& q = m_view.vertices()[s.vertexOffset + i];
    const float3 size = s.boundsMax - s.boundsMin;
    return s.boundsMin +
           float3(static_cast<f32>(q.x) * size.x, static_cast<f32>(q.y) * size.y, static_cast<f32>(q.z) * size.z) *
               (1.0f / 32767.0f);
}

Triangle CollisionMesh::triangle(u32 instance, u32 tri) const {
    Triangle t;
    if (!m_view.valid() || instance >= m_view.header->instanceCount) return t;
    const CollisionInstance& in = m_view.instances()[instance];
    const CollisionShape& s = m_view.shapes()[in.shape];
    if (tri >= s.triangleCount) return t;
    const u32* idx = m_view.indices().data() + s.indexOffset + tri * 3;
    t.a = transformPoint(in.world, vertex(s, idx[0]));
    t.b = transformPoint(in.world, vertex(s, idx[1]));
    t.c = transformPoint(in.world, vertex(s, idx[2]));
    t.layers = in.layers;
    t.instance = instance;
    return t;
}

bool CollisionMesh::raycast(float3 origin, float3 dir, f32 maxT, RayHit& hit, u32 layerMask) const {
    if (!m_view.valid() || maxT <= 0.0f) return false;
    const Span<const CollisionBvhNode> top = m_view.topNodes();
    const Span<const CollisionBvhNode> nodes = m_view.nodes();
    const Span<const u32> order = m_view.instanceOrder();
    const Span<const CollisionInstance> inst = m_view.instances();
    const Span<const CollisionShape> shapes = m_view.shapes();
    const Span<const u32> indices = m_view.indices();
    const float3 inv = invDir(dir);
    f32 best = maxT;
    u32 bestInst = ~0u, bestTri = ~0u;
    u32 stack[64];
    u32 sp = 0;
    stack[sp++] = 0;
    while (sp) {
        const CollisionBvhNode& n = top[stack[--sp]];
        if (!rayBox(origin, inv, best, n.min, n.max)) continue;
        if (n.count == 0) {
            stack[sp++] = n.left;
            stack[sp++] = n.left + 1;
            continue;
        }
        for (u32 k = 0; k < n.count; ++k) {
            const u32 ii = order[n.left + k];
            const CollisionInstance& in = inst[ii];
            if (!(in.layers & layerMask)) continue;
            if (!rayBox(origin, inv, best, in.boundsMin, in.boundsMax)) continue;
            const CollisionShape& s = shapes[in.shape];
            const float3 lo = transformPoint(in.inverse, origin);
            const float3 ld = transformVector(in.inverse, dir);
            const float3 linv = invDir(ld);
            u32 st2[64];
            u32 sp2 = 0;
            st2[sp2++] = s.nodeOffset;
            while (sp2) {
                const CollisionBvhNode& m = nodes[st2[--sp2]];
                if (!rayBox(lo, linv, best, m.min, m.max)) continue;
                if (m.count == 0) {
                    st2[sp2++] = m.left;
                    st2[sp2++] = m.left + 1;
                    continue;
                }
                for (u32 t = 0; t < m.count; ++t) {
                    const u32 tri = m.left + t;
                    const u32* idx = indices.data() + s.indexOffset + tri * 3;
                    f32 tt;
                    if (rayTri(lo, ld, vertex(s, idx[0]), vertex(s, idx[1]), vertex(s, idx[2]), best, tt)) {
                        best = tt;
                        bestInst = ii;
                        bestTri = tri;
                    }
                }
            }
        }
    }
    if (bestInst == ~0u) return false;
    const Triangle tw = triangle(bestInst, bestTri);
    float3 nrm = normalize(cross(tw.b - tw.a, tw.c - tw.a));
    if (dot(nrm, dir) > 0.0f) nrm = nrm * -1.0f;
    hit.t = best;
    hit.point = origin + dir * best;
    hit.normal = nrm;
    hit.instance = bestInst;
    hit.layers = tw.layers;
    return true;
}

u32 CollisionMesh::queryTriangles(const AABB& box, Triangle* out, u32 maxOut, u32 layerMask) const {
    if (!m_view.valid() || maxOut == 0) return 0;
    const Span<const CollisionBvhNode> top = m_view.topNodes();
    const Span<const CollisionBvhNode> nodes = m_view.nodes();
    const Span<const u32> order = m_view.instanceOrder();
    const Span<const CollisionInstance> inst = m_view.instances();
    const Span<const CollisionShape> shapes = m_view.shapes();
    const Span<const u32> indices = m_view.indices();
    u32 count = 0;
    u32 stack[64];
    u32 sp = 0;
    stack[sp++] = 0;
    while (sp && count < maxOut) {
        const CollisionBvhNode& n = top[stack[--sp]];
        if (!boxOverlap(n.min, n.max, box)) continue;
        if (n.count == 0) {
            stack[sp++] = n.left;
            stack[sp++] = n.left + 1;
            continue;
        }
        for (u32 k = 0; k < n.count && count < maxOut; ++k) {
            const u32 ii = order[n.left + k];
            const CollisionInstance& in = inst[ii];
            if (!(in.layers & layerMask) || !boxOverlap(in.boundsMin, in.boundsMax, box)) continue;
            const CollisionShape& s = shapes[in.shape];
            const AABB lbox = transform(in.inverse, box); // hop truy van trong khong gian shape (bao quanh)
            u32 st2[64];
            u32 sp2 = 0;
            st2[sp2++] = s.nodeOffset;
            while (sp2 && count < maxOut) {
                const CollisionBvhNode& m = nodes[st2[--sp2]];
                if (!boxOverlap(m.min, m.max, lbox)) continue;
                if (m.count == 0) {
                    st2[sp2++] = m.left;
                    st2[sp2++] = m.left + 1;
                    continue;
                }
                for (u32 t = 0; t < m.count && count < maxOut; ++t) {
                    const u32 tri = m.left + t;
                    const u32* idx = indices.data() + s.indexOffset + tri * 3;
                    Triangle tw;
                    tw.a = transformPoint(in.world, vertex(s, idx[0]));
                    tw.b = transformPoint(in.world, vertex(s, idx[1]));
                    tw.c = transformPoint(in.world, vertex(s, idx[2]));
                    AABB tb;
                    tb.expand(tw.a);
                    tb.expand(tw.b);
                    tb.expand(tw.c);
                    if (!tb.intersects(box)) continue;
                    tw.layers = in.layers;
                    tw.instance = ii;
                    out[count++] = tw;
                }
            }
        }
    }
    return count;
}

} // namespace te::physics
