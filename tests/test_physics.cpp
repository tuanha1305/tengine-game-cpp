// physics: collision BVH 2 muc (build + ray + truy van hop), capsule controller (day ra tuong, buoc bac, bam nen),
// navmesh Detour (asset cook tu fixture ground.glb neu ctest da cook; khong co thi bo qua phan do).
#include <doctest/doctest.h>

#include <te/physics/character_controller.h>
#include <te/physics/collision_mesh.h>
#include <te/physics/navmesh.h>
#include <te/platform/platform.h>
#include <te/resource/resource.h>

#include <cstdio>
#include <cstring>

using namespace te;
using namespace te::physics;

namespace {

// Hop don vi [-0.5, 0.5]^3: 8 dinh, 12 tam giac (phap tuyen ra ngoai).
void unitBox(Vector<float3>& pos, Vector<u32>& idx) {
    const f32 h = 0.5f;
    const float3 v[8] = {{-h, -h, -h}, {h, -h, -h}, {h, h, -h}, {-h, h, -h}, {-h, -h, h}, {h, -h, h}, {h, h, h}, {-h, h, h}};
    for (const float3& p : v) pos.pushBack(p);
    const u32 faces[36] = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 3, 7, 6, 3, 6, 2, 0, 4, 7, 0, 7, 3, 1, 2, 6, 1, 6, 5};
    for (u32 i : faces) idx.pushBack(i);
}

// Tam phang 2 tam giac tren mat XZ tai y = 0, canh size.
void quad(Vector<float3>& pos, Vector<u32>& idx, f32 size) {
    const f32 h = size * 0.5f;
    pos.pushBack(float3(-h, 0, -h));
    pos.pushBack(float3(h, 0, -h));
    pos.pushBack(float3(h, 0, h));
    pos.pushBack(float3(-h, 0, h));
    const u32 f[6] = {0, 2, 1, 0, 3, 2};
    for (u32 i : f) idx.pushBack(i);
}

struct World {
    Vector<float3> quadPos, boxPos;
    Vector<u32> quadIdx, boxIdx;
    CollisionMesh mesh;
    CollisionBuildStats stats;
    // dat 40 m (terrain) + hop 2x2x2 tai (5, 1, 0) (tuong) + bac 0.3 m tai (-5, 0.15, 0) kich thuoc 4x0.3x4
    bool build() {
        unitBox(boxPos, boxIdx);
        quad(quadPos, quadIdx, 40.0f);
        CollisionBuildShape shapes[2] = {{quadPos.span(), quadIdx.span()}, {boxPos.span(), boxIdx.span()}};
        CollisionBuildInstance inst[3];
        inst[0].shape = 0;
        inst[0].world = float3x4::identity();
        inst[0].layers = resource::CollisionLayer_Static | resource::CollisionLayer_Terrain;
        inst[1].shape = 1;
        inst[1].world = float3x4::trs(float3(5, 1, 0), quat::identity(), float3(2, 2, 2));
        inst[2].shape = 1;
        inst[2].world = float3x4::trs(float3(-5, 0.15f, 0), quat::identity(), float3(4, 0.3f, 4));
        Vector<u8> blob;
        if (!buildCollisionMesh(Span<const CollisionBuildShape>(shapes, 2), Span<const CollisionBuildInstance>(inst, 3), blob,
                                &stats)) {
            return false;
        }
        return mesh.load(static_cast<Vector<u8>&&>(blob));
    }
};

bool near3(const float3& a, const float3& b, f32 eps = 1e-3f) {
    return te::abs(a.x - b.x) < eps && te::abs(a.y - b.y) < eps && te::abs(a.z - b.z) < eps;
}

} // namespace

TEST_CASE("physics: collision mesh - build 2 muc, ray xuong dat/hop, truy van hop, layer") {
    World w;
    REQUIRE(w.build());
    CHECK(w.stats.shapes == 2);
    CHECK(w.stats.instances == 3);
    CHECK(w.stats.triangles == 14);
    CHECK(w.mesh.instanceCount() == 3);
    CHECK(w.mesh.bounds().min.x == doctest::Approx(-20.0f));
    CHECK(w.mesh.bounds().max.y == doctest::Approx(2.0f));
    RayHit hit;
    // tia xuong dat
    REQUIRE(w.mesh.raycast(float3(0, 10, 0), float3(0, -1, 0), 100.0f, hit));
    CHECK(hit.t == doctest::Approx(10.0f));
    CHECK(near3(hit.point, float3(0, 0, 0)));
    CHECK(hit.normal.y == doctest::Approx(1.0f));
    CHECK((hit.layers & resource::CollisionLayer_Terrain) != 0);
    // tia xuong noc hop (y = 2), dir khong don vi: t theo don vi dir
    REQUIRE(w.mesh.raycast(float3(5, 10, 0), float3(0, -2, 0), 100.0f, hit));
    CHECK(hit.t == doctest::Approx(4.0f));
    CHECK(hit.point.y == doctest::Approx(2.0f));
    CHECK(hit.instance == 1);
    // tia ngang vao mat hop x = 4
    REQUIRE(w.mesh.raycast(float3(0, 1, 0), float3(1, 0, 0), 100.0f, hit));
    CHECK(hit.point.x == doctest::Approx(4.0f));
    CHECK(hit.normal.x == doctest::Approx(-1.0f));
    // maxT ngan -> khong trung; layer mask bo terrain -> tia xuong o goc khong trung
    CHECK_FALSE(w.mesh.raycast(float3(0, 10, 0), float3(0, -1, 0), 5.0f, hit));
    CHECK(w.mesh.raycast(float3(0, 10, 0), float3(0, -1, 0), 100.0f, hit, resource::CollisionLayer_Terrain));
    CHECK_FALSE(w.mesh.raycast(float3(0, 10, 0), float3(0, -1, 0), 100.0f, hit, 0x100u)); // layer khong ai co
    CHECK_FALSE(w.mesh.raycast(float3(5, 10, 0), float3(0, -1, 0), 100.0f, hit, 0x100u));
    // truy van hop quanh hop: 12 tam giac hop + 2 tam giac dat
    Triangle tris[64];
    const u32 n = w.mesh.queryTriangles(AABB(float3(3, -1, -2), float3(7, 3, 2)), tris, 64);
    CHECK(n == 14);
    u32 boxTris = 0;
    for (u32 i = 0; i < n; ++i) boxTris += tris[i].instance == 1 ? 1u : 0u;
    CHECK(boxTris == 12);
    // tam giac 0 cua instance 1 nam trong [4, 6] x [0, 2]
    const Triangle t0 = w.mesh.triangle(1, 0);
    CHECK(t0.a.x >= 3.999f);
    CHECK(t0.a.x <= 6.001f);
    // hop nho: khong trung gi
    CHECK(w.mesh.queryTriangles(AABB(float3(0, 5, 0), float3(1, 6, 1)), tris, 64) == 0);
    // blob hong
    CollisionMesh bad;
    const u8 junk[32] = {};
    CHECK_FALSE(bad.load(Span<const u8>(junk, 32)));
}

TEST_CASE("physics: capsule controller - di tren dat, chan boi tuong, buoc len bac, roi khi het nen") {
    World w;
    REQUIRE(w.build());
    CapsuleParams cap;
    // dung tren dat, khong di: bam nen y = 0
    MoveResult r = moveCapsule(w.mesh, cap, float3(0, 0.2f, 0), float3(0, 0, 0));
    CHECK(r.grounded);
    CHECK(r.position.y == doctest::Approx(0.0f));
    // di ve +X toi tuong x = 4: dung lai o 4 - radius - skin
    float3 p(0, 0, 0);
    for (int i = 0; i < 60; ++i) {
        r = moveCapsule(w.mesh, cap, p, float3(0.1f, 0, 0));
        p = r.position;
    }
    CHECK(p.x <= 4.0f - cap.radius + 1e-3f);
    CHECK(p.x >= 4.0f - cap.radius - cap.skin - 0.05f);
    CHECK(r.grounded);
    CHECK(p.y == doctest::Approx(0.0f));
    CHECK(r.pushes > 0);
    // buoc len bac 0.3 m tai x in [-7, -3]: di ve -X
    p = float3(-2, 0, 0);
    for (int i = 0; i < 30; ++i) {
        r = moveCapsule(w.mesh, cap, p, float3(-0.1f, 0, 0));
        p = r.position;
    }
    CHECK(p.x == doctest::Approx(-5.0f).epsilon(0.01));
    CHECK(p.y == doctest::Approx(0.3f).epsilon(0.01));
    CHECK(r.grounded);
    // ra khoi dat (x > 20): khong con nen
    r = moveCapsule(w.mesh, cap, float3(25, 0, 0), float3(0, 0, 0));
    CHECK_FALSE(r.grounded);
    // roi 80 m trong 1 buoc (dt lon) qua dat y = 0: khong xuyen, dung tren dat
    r = moveCapsule(w.mesh, cap, float3(0, 30, 0), float3(0, -80, 0), 0.0f);
    CHECK(r.grounded);
    CHECK(r.position.y == doctest::Approx(0.0f));
    // bac cao 2 m (hop tai x = 5): khong buoc len, bi chan
    r = moveCapsule(w.mesh, cap, float3(3.0f, 0, 0), float3(1.0f, 0, 0));
    CHECK(r.position.x < 4.0f);
    CHECK(r.position.y == doctest::Approx(0.0f));
    // snapToGround
    float3 g(5, 10, 0);
    float3 nrm;
    REQUIRE(snapToGround(w.mesh, g, 1.0f, 20.0f, &nrm));
    CHECK(g.y == doctest::Approx(2.0f));
    CHECK(nrm.y == doctest::Approx(1.0f));
    // closestSegmentTriangle: doan tren tam giac
    float3 onSeg, onTri;
    const f32 d2 = closestSegmentTriangle(float3(0, 1, 0), float3(0, 2, 0), float3(-1, 0, -1), float3(1, 0, -1), float3(0, 0, 1),
                                          onSeg, onTri);
    CHECK(d2 == doctest::Approx(1.0f));
    CHECK(near3(onTri, float3(0, 0, 0)));
    // doan xuyen tam giac -> 0
    CHECK(closestSegmentTriangle(float3(0, -1, 0), float3(0, 1, 0), float3(-1, 0, -1), float3(1, 0, -1), float3(0, 0, 1), onSeg,
                                 onTri) == doctest::Approx(0.0f));
}

TEST_CASE("physics: navmesh Detour - asset cook tu ground.glb (ctest te_cooker_ground_spawns): nearest, path, raycast") {
    // pak do ctest cook truoc (FIXTURES); chay te_tests tay thi co the chua co -> bo qua
    char path[512];
    std::snprintf(path, sizeof(path), "%s/cooked_test/ground_spawns/ground.pak", TE_TEST_BINARY_DIR);
    if (!platform::fileExists(path)) {
        MESSAGE("bo qua: chua co ", path, " (chay ctest te_cooker_ground_spawns truoc)");
        return;
    }
    resource::ResourceSystem res;
    resource::ResourceConfig rc;
    REQUIRE(res.init(rc));
    REQUIRE(res.mountPak(path) >= 0);
    Vector<u8> blob;
    REQUIRE(res.loadBlob(resource::makeAssetId("navmesh/ground"), blob, resource::AssetType::NavMesh));
    nav::NavMesh nm;
    REQUIRE(nm.load(blob.span()));
    CHECK(nm.stats().polys > 0);
    CHECK(nm.agentRadius() == doctest::Approx(0.4f));
    // dat 40x40 tai y = 0; san 10x10 y = 1 tai x in [5, 15], z in [0, 10] (dao rieng: cao hon maxClimb); mai y = 5 tai
    // x, z in [-15, -5] (duoi mai van di duoc)
    float3 p;
    REQUIRE(nm.nearestPoint(float3(15, 0.5f, 15), float3(2, 4, 2), p));
    CHECK(te::abs(p.y) <= 0.25f); // Recast: cao do theo o 0.2 m
    // duong di tren dat tu (-15, 0, -15) -> (15, 0, 15): co diem, diem cuoi ~ dich
    float3 pts[32];
    const u32 n = nm.findPath(float3(-15, 0, -15), float3(15, 0, 15), pts, 32);
    REQUIRE(n >= 1);
    CHECK(near3(pts[n - 1], float3(15, 0, 15), 0.5f));
    // dich ngoai dat (x = 40, cach ria 20 m): tim poly gan nhat rong hon -> diem cuoi o ria (x ~ 19.6)
    const u32 n2 = nm.findPath(float3(0, 0, 0), float3(40, 0, 0), pts, 32);
    REQUIRE(n2 >= 1);
    if (n2 >= 1) {
        CHECK(pts[n2 - 1].x > 18.0f);
        CHECK(pts[n2 - 1].x < 20.5f);
    }
    // qua xa (x = 400): khong co duong
    CHECK(nm.findPath(float3(0, 0, 0), float3(400, 0, 0), pts, 32) == 0);
    // raycast toi ngoai ria -> cham o ria (x ~ 19.6); trong dat -> khong cham; vao san y = 1 -> cham o canh san x ~ 4.6
    float3 hit;
    CHECK(nm.raycast(float3(-10, 0, 15), float3(100, 0, 15), hit));
    CHECK(hit.x > 18.0f);
    CHECK_FALSE(nm.raycast(float3(-10, 0, 15), float3(-5, 0, 18), hit));
    CHECK(nm.raycast(float3(0, 0, 5), float3(10, 0, 5), hit));
    CHECK(hit.x < 5.0f);
    CHECK(hit.x > 3.5f);
    // collision cua zone: tia xuong san y = 1
    REQUIRE(res.loadBlob(resource::makeAssetId("collision/ground"), blob, resource::AssetType::Collision));
    CollisionMesh cm;
    REQUIRE(cm.load(blob.span()));
    RayHit rh;
    REQUIRE(cm.raycast(float3(10, 3, 5), float3(0, -1, 0), 10.0f, rh));
    CHECK(rh.point.y == doctest::Approx(1.0f).epsilon(0.01));
    REQUIRE(cm.raycast(float3(-10, 3, -10), float3(0, -1, 0), 10.0f, rh)); // duoi mai: dat y = 0
    CHECK(rh.point.y == doctest::Approx(0.0f));
    res.shutdown();
}
