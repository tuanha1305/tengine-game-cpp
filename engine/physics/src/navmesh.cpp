#include <te/physics/navmesh.h>

#include <te/core/log.h>
#include <te/resource/asset_views.h>

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

#include <cstring>

namespace te::nav {

namespace {
constexpr int kMaxPolys = 256;
constexpr int kMaxNodes = 2048;
} // namespace

NavMesh::~NavMesh() { clear(); }

void NavMesh::clear() {
    if (m_query) dtFreeNavMeshQuery(m_query);
    if (m_mesh) dtFreeNavMesh(m_mesh);
    m_query = nullptr;
    m_mesh = nullptr;
    m_data.clear();
    m_stats = NavMeshStats{};
    m_bounds = AABB();
}

bool NavMesh::load(Span<const u8> blob) {
    clear();
    const resource::NavMeshView v = resource::NavMeshView::parse(blob);
    if (!v.valid()) {
        TE_LOG_ERROR("nav", "navmesh: blob hong (%zu byte)", blob.size());
        return false;
    }
    const Span<const u8> data = v.data();
    m_data.resize(data.size());
    std::memcpy(m_data.data(), data.data(), data.size());
    m_mesh = dtAllocNavMesh();
    m_query = dtAllocNavMeshQuery();
    if (!m_mesh || !m_query) {
        clear();
        return false;
    }
    dtStatus st = m_mesh->init(m_data.data(), static_cast<int>(m_data.size()), 0);
    if (dtStatusFailed(st)) {
        TE_LOG_ERROR("nav", "navmesh: dtNavMesh::init that bai (0x%x)", st);
        clear();
        return false;
    }
    st = m_query->init(m_mesh, kMaxNodes);
    if (dtStatusFailed(st)) {
        TE_LOG_ERROR("nav", "navmesh: dtNavMeshQuery::init that bai (0x%x)", st);
        clear();
        return false;
    }
    m_stats.polys = v.header->polyCount;
    m_stats.vertices = v.header->vertexCount;
    m_stats.bytes = m_data.size();
    m_bounds = AABB(v.header->boundsMin, v.header->boundsMax);
    m_agentRadius = v.header->agentRadius;
    return true;
}

bool NavMesh::nearestPoint(float3 p, float3 ext, float3& out) const {
    if (!m_query) return false;
    dtQueryFilter filter;
    dtPolyRef ref = 0;
    float pt[3] = {0, 0, 0};
    const float c[3] = {p.x, p.y, p.z}, e[3] = {ext.x, ext.y, ext.z};
    if (dtStatusFailed(m_query->findNearestPoly(c, e, &filter, &ref, pt)) || ref == 0) return false;
    out = float3(pt[0], pt[1], pt[2]);
    return true;
}

u32 NavMesh::findPath(float3 start, float3 end, float3* out, u32 maxOut, float3 ext) const {
    if (!m_query || maxOut == 0) return 0;
    dtQueryFilter filter;
    const float s[3] = {start.x, start.y, start.z}, t[3] = {end.x, end.y, end.z}, e[3] = {ext.x, ext.y, ext.z};
    dtPolyRef sRef = 0, eRef = 0;
    float sPt[3], ePt[3];
    if (dtStatusFailed(m_query->findNearestPoly(s, e, &filter, &sRef, sPt)) || sRef == 0) return 0;
    if (dtStatusFailed(m_query->findNearestPoly(t, e, &filter, &eRef, ePt)) || eRef == 0) {
        // dich ngoai navmesh (click ra ngoai ria): tim rong hon 16 lan, di toi diem gan nhat
        const float e2[3] = {ext.x * 16.0f, ext.y * 16.0f, ext.z * 16.0f};
        if (dtStatusFailed(m_query->findNearestPoly(t, e2, &filter, &eRef, ePt)) || eRef == 0) return 0;
    }
    dtPolyRef polys[kMaxPolys];
    int npolys = 0;
    const dtStatus st = m_query->findPath(sRef, eRef, sPt, ePt, &filter, polys, &npolys, kMaxPolys);
    if (dtStatusFailed(st) || npolys == 0) return 0;
    float endPt[3] = {ePt[0], ePt[1], ePt[2]};
    if (polys[npolys - 1] != eRef) { // duong di mot phan: ket thuc o diem gan nhat tren poly cuoi
        m_query->closestPointOnPoly(polys[npolys - 1], ePt, endPt, nullptr);
    }
    Vector<float> straight{systemAllocator(), MemTag::Physics};
    straight.resize(static_cast<usize>(maxOut + 1) * 3);
    int nstraight = 0;
    const dtStatus ss = m_query->findStraightPath(sPt, endPt, polys, npolys, straight.data(), nullptr, nullptr, &nstraight,
                                                  static_cast<int>(maxOut + 1), DT_STRAIGHTPATH_AREA_CROSSINGS);
    if (dtStatusFailed(ss) || nstraight <= 0) return 0;
    // bo diem dau (= start)
    u32 n = 0;
    for (int i = 1; i < nstraight && n < maxOut; ++i) {
        const usize k = static_cast<usize>(i) * 3;
        out[n++] = float3(straight[k], straight[k + 1], straight[k + 2]);
    }
    if (n == 0 && nstraight == 1) { // start == end tren cung poly
        out[n++] = float3(endPt[0], endPt[1], endPt[2]);
    }
    return n;
}

bool NavMesh::raycast(float3 start, float3 end, float3& hit) const {
    if (!m_query) return false;
    dtQueryFilter filter;
    const float s[3] = {start.x, start.y, start.z}, t[3] = {end.x, end.y, end.z}, e[3] = {1.0f, 2.0f, 1.0f};
    dtPolyRef sRef = 0;
    float sPt[3];
    if (dtStatusFailed(m_query->findNearestPoly(s, e, &filter, &sRef, sPt)) || sRef == 0) return false;
    dtRaycastHit rh;
    std::memset(&rh, 0, sizeof(rh));
    if (dtStatusFailed(m_query->raycast(sRef, sPt, t, &filter, 0, &rh, 0))) return false;
    if (rh.t >= 1.0f) return false;
    hit = start + (end - start) * rh.t;
    return true;
}

} // namespace te::nav
