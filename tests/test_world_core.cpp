// world loi: EnTT registry + transform hierarchy + camera entity + input map (khong can renderer).
#include <doctest/doctest.h>

#include <te/platform/input.h>
#include <te/platform/touch.h>
#include <te/world/input_map.h>
#include <te/world/world.h>

using namespace te;
using namespace te::world;

namespace {

bool near3(const float3& a, const float3& b, f32 eps = 1e-4f) {
    return te::abs(a.x - b.x) < eps && te::abs(a.y - b.y) < eps && te::abs(a.z - b.z) < eps;
}

} // namespace

TEST_CASE("world: hierarchy - world = cha * local, dirty lan xuong con, chi cap nhat cay ban") {
    Registry reg;
    LocalTransform tRoot;
    tRoot.position = float3(10, 0, 0);
    const Entity root = createTransformEntity(reg, "root", tRoot);
    LocalTransform tChild;
    tChild.position = float3(0, 5, 0);
    tChild.rotation = quat::fromAxisAngle(float3::unitY(), radians(90.0f));
    const Entity child = createTransformEntity(reg, "child", tChild, root);
    LocalTransform tLeaf;
    tLeaf.position = float3(1, 0, 0);
    const Entity leaf = createTransformEntity(reg, "leaf", tLeaf, child);
    const Entity other = createTransformEntity(reg, "other", LocalTransform{});
    CHECK(reg.get<Name>(child).c_str() == doctest::String("child"));
    CHECK(reg.get<Hierarchy>(root).childCount == 1);
    CHECK(reg.get<Hierarchy>(child).depth == 1);
    CHECK(reg.get<Hierarchy>(leaf).depth == 2);
    CHECK(childCount(reg, root) == 1);

    TransformStats st = updateTransforms(reg);
    CHECK(st.dirtyRoots == 2); // root + other (child/leaf nam trong cay root)
    CHECK(st.updated == 4);
    CHECK(near3(reg.get<WorldTransform>(child).position(), float3(10, 5, 0)));
    // leaf: xoay 90 do quanh Y -> +X local thanh -Z world
    CHECK(near3(reg.get<WorldTransform>(leaf).position(), float3(10, 5, -1)));
    CHECK(near3(reg.get<WorldTransform>(child).forward(), float3(-1, 0, 0))); // -Z xoay 90 -> -X
    CHECK_FALSE(reg.all_of<TransformDirty>(leaf));

    // doi root -> ca cay cap nhat, other khong
    setLocalPosition(reg, root, float3(20, 0, 0));
    st = updateTransforms(reg);
    CHECK(st.dirtyRoots == 1);
    CHECK(st.updated == 3);
    CHECK(near3(reg.get<WorldTransform>(leaf).position(), float3(20, 5, -1)));
    // chi doi leaf -> 1
    setLocal(reg, leaf, LocalTransform{});
    st = updateTransforms(reg);
    CHECK(st.dirtyRoots == 1);
    CHECK(st.updated == 1);
    CHECK(near3(reg.get<WorldTransform>(leaf).position(), float3(20, 5, 0)));
    // khong gi ban -> 0
    st = updateTransforms(reg);
    CHECK(st.updated == 0);
    TE_UNUSED(other);
}

TEST_CASE("world: setParent - giu world khi doi cha, chong vong, destroyHierarchy go ca cay") {
    Registry reg;
    LocalTransform tA;
    tA.position = float3(0, 0, -10);
    tA.rotation = quat::fromAxisAngle(float3::unitY(), radians(90.0f));
    const Entity a = createTransformEntity(reg, "a", tA);
    LocalTransform tB;
    tB.position = float3(3, 0, 0);
    tB.scale = float3(2, 2, 2);
    const Entity b = createTransformEntity(reg, "b", tB);
    const Entity c = createTransformEntity(reg, "c", LocalTransform{}, b);
    updateTransforms(reg);
    const float3 bWorldBefore = reg.get<WorldTransform>(b).position();

    // b -> con cua a, giu world: local doi, world giu nguyen
    CHECK(setParent(reg, b, a, true));
    updateTransforms(reg);
    CHECK(near3(reg.get<WorldTransform>(b).position(), bWorldBefore, 1e-3f));
    CHECK(near3(reg.get<LocalTransform>(b).scale, float3(2, 2, 2), 1e-3f));
    CHECK(reg.get<Hierarchy>(b).parent == a);
    CHECK(reg.get<Hierarchy>(b).depth == 1);
    CHECK(reg.get<Hierarchy>(c).depth == 2);
    CHECK(isAncestor(reg, a, c));
    // chong vong: a khong the thanh con cua c
    CHECK_FALSE(setParent(reg, a, c, false));
    CHECK_FALSE(setParent(reg, a, a, false));
    // b ve goc khong giu world: local giu nguyen -> world = local
    CHECK(setParent(reg, b, kNullEntity, false));
    updateTransforms(reg);
    CHECK(reg.get<Hierarchy>(a).childCount == 0);
    CHECK(reg.get<Hierarchy>(b).depth == 0);
    CHECK(reg.get<Hierarchy>(c).depth == 1);

    // nhieu con: danh sach anh em dung thu tu them, go con giua
    const Entity k1 = createTransformEntity(reg, "k1", LocalTransform{}, a);
    const Entity k2 = createTransformEntity(reg, "k2", LocalTransform{}, a);
    const Entity k3 = createTransformEntity(reg, "k3", LocalTransform{}, a);
    u32 n = 0;
    Entity order[3] = {};
    forEachChild(reg, a, [&](Entity e) {
        if (n < 3) order[n] = e;
        ++n;
    });
    CHECK(n == 3);
    CHECK(order[0] == k1);
    CHECK(order[1] == k2);
    CHECK(order[2] == k3);
    destroyHierarchy(reg, k2);
    CHECK(childCount(reg, a) == 2);
    CHECK(reg.get<Hierarchy>(k1).nextSibling == k3);
    CHECK(reg.get<Hierarchy>(k3).prevSibling == k1);
    // go ca cay b (b + c)
    const usize before = reg.storage<Entity>().free_list();
    destroyHierarchy(reg, b);
    CHECK(reg.storage<Entity>().free_list() == before - 2);
    CHECK_FALSE(reg.valid(c));
}

TEST_CASE("world: camera entity - lookRotation, OrbitRig, SceneCamera reverse-Z tu WorldTransform") {
    // lookRotation nhin -X: forward cua transform = -X
    const quat q = lookRotation(float3(-1, 0, 0), float3::unitY());
    const float3x4 m = float3x4::trs(float3(0, 0, 0), q, float3(1, 1, 1));
    WorldTransform wt;
    wt.matrix = m;
    CHECK(near3(wt.forward(), float3(-1, 0, 0), 1e-4f));
    CHECK(near3(wt.up(), float3(0, 1, 0), 1e-4f));
    // lookTransform dat eye, nhin target
    wt.matrix = lookTransform(float3(5, 2, 5), float3(5, 2, 0), float3::unitY()).matrix();
    CHECK(near3(wt.position(), float3(5, 2, 5)));
    CHECK(near3(wt.forward(), float3(0, 0, -1), 1e-4f));

    // OrbitRig: pitch 0, yaw 0 -> eye tren +Z cua target, cach distance
    OrbitRig rig;
    rig.target = float3(0, 1, 0);
    rig.yaw = 0.0f;
    rig.pitch = 0.0f;
    rig.distance = 10.0f;
    CHECK(near3(rig.eye(), float3(0, 1, 10), 1e-4f));
    rig.zoom(1.0f); // 10% gan hon
    CHECK(rig.distance == doctest::Approx(9.0f));
    rig.zoom(-200.0f); // kep maxDistance
    CHECK(rig.distance <= rig.maxDistance);
    rig.distance = 10.0f;
    rig.rotate(0.0f, 10.0f); // kep pitch
    CHECK(rig.pitch == doctest::Approx(rig.maxPitch));
    rig.pitch = 0.0f;
    rig.pan(1.0f, 0.0f); // tien theo forwardXZ (nhin -Z khi yaw 0)
    CHECK(near3(rig.target, float3(0, 1, -1), 1e-4f));
    rig.walk = true;
    rig.zoom(2.0f);
    CHECK(rig.target.y == doctest::Approx(2.0f));
    CHECK(rig.distance == doctest::Approx(10.0f));
    WorldTransform rw;
    rw.matrix = rig.transform().matrix();
    CHECK(near3(rw.position(), rig.eye(), 1e-3f));

    // camera entity trong registry
    Registry reg;
    CameraComponent cc;
    cc.fovYRad = radians(60.0f);
    cc.nearZ = 0.25f;
    const Entity cam = createCamera(reg, "cam", cc);
    reg.get<LocalTransform>(cam).position = float3(0, 3, 10);
    markTransformDirty(reg, cam);
    updateTransforms(reg);
    CHECK(primaryCamera(reg) == cam);
    renderer::SceneCamera sc;
    REQUIRE(buildSceneCamera(reg, cam, 16.0f / 9.0f, sc));
    CHECK(near3(sc.position, float3(0, 3, 10)));
    CHECK(sc.tanHalfFovY == doctest::Approx(te::tan(radians(30.0f))));
    // reverse-Z vo han: diem tai near -> depth 1, diem xa -> ~0
    const float4 pNear = sc.proj * (sc.view * float4(0, 3, 10 - 0.25f, 1));
    CHECK(pNear.z / pNear.w == doctest::Approx(1.0f).epsilon(1e-3));
    const float4 pFar = sc.proj * (sc.view * float4(0, 3, 10 - 1000.0f, 1));
    CHECK(pFar.z / pFar.w < 0.001f);
    CHECK_FALSE(buildSceneCamera(reg, kNullEntity, 1.0f, sc));
}

TEST_CASE("world: InputMap - key axis, mouse axis can nut, mouse pressed canh len, touch chuan hoa man hinh") {
    InputMap map;
    enum Action : u32 { MoveX, MoveY, LookX, Fire, Zoom, Tap };
    map.bindKeyAxis(MoveX, platform::KeyCode::A, platform::KeyCode::D);
    map.bindKey(MoveY, platform::KeyCode::W, 1.0f);
    map.bindKey(MoveY, platform::KeyCode::S, -1.0f);
    map.bindMouseAxis(LookX, InputSource::MouseX, 0.01f, 0);
    map.bindMouseButton(Fire, 0);
    map.bindMouseAxis(Zoom, InputSource::MouseWheel, 1.0f, -1);
    map.bindTouch(LookX, InputSource::TouchDragX, 2.0f);
    map.bindTouch(Tap, InputSource::TouchTap, 1.0f);
    CHECK(map.bindingCount() == 8);

    platform::InputState in{};
    in.keyDown[static_cast<u32>(platform::KeyCode::D)] = true;
    in.keyDown[static_cast<u32>(platform::KeyCode::S)] = true;
    in.keyPressed[static_cast<u32>(platform::KeyCode::S)] = true;
    in.mouseDx = 50.0f;
    in.wheel = 2.0f;
    map.update(&in, nullptr, 1280, 720);
    CHECK(map.axis(MoveX) == doctest::Approx(1.0f));
    CHECK(map.axis(MoveY) == doctest::Approx(-1.0f));
    CHECK(map.down(MoveY));
    CHECK(map.pressed(MoveY));
    CHECK(map.axis(LookX) == doctest::Approx(0.0f)); // can nut trai, chua bam
    CHECK(map.axis(Zoom) == doctest::Approx(2.0f));
    CHECK_FALSE(map.down(Fire));

    in.mouseDown[0] = true;
    map.update(&in, nullptr, 1280, 720);
    CHECK(map.axis(LookX) == doctest::Approx(0.5f));
    CHECK(map.down(Fire));
    CHECK(map.pressed(Fire)); // canh len
    map.update(&in, nullptr, 1280, 720);
    CHECK(map.down(Fire));
    CHECK_FALSE(map.pressed(Fire)); // van giu -> khong pressed
    in.keyPressed[static_cast<u32>(platform::KeyCode::S)] = false;
    map.update(&in, nullptr, 1280, 720);
    CHECK_FALSE(map.pressed(MoveY));

    // touch: drag 640 px tren man 1280 -> 0.5 * scale 2 = 1.0; tap -> pressed 1 frame
    platform::TouchGestureFrame tg{};
    tg.fingers = 1;
    tg.dragDx = 640.0f;
    tg.taps = 1;
    map.update(nullptr, &tg, 1280, 720);
    CHECK(map.axis(LookX) == doctest::Approx(1.0f));
    CHECK(map.pressed(Tap));
    CHECK(map.down(Tap));
    tg.taps = 0;
    tg.dragDx = 0.0f;
    map.update(nullptr, &tg, 1280, 720);
    CHECK_FALSE(map.pressed(Tap));
    CHECK(map.axis(LookX) == doctest::Approx(0.0f));
    map.clear();
    CHECK(map.bindingCount() == 0);
}

TEST_CASE("world: WorldSystem khong renderer - entity, camera, update dong bo transform, destroy ca cay") {
    WorldSystem w;
    REQUIRE(w.init(WorldConfig{}));
    LocalTransform t;
    t.position = float3(1, 2, 3);
    const Entity parent = w.createEntity("parent", t);
    const Entity child = w.createEntity("child", LocalTransform{}, parent);
    const Entity cam = w.createCamera("cam");
    CHECK(w.primaryCamera() == cam);
    CHECK(w.addSceneEntity("scene", resource::makeAssetId("scenes/x"), LocalTransform{}) == kNullEntity);
    CHECK(w.spawnNpcs("008_SZ") == 0);
    w.update(0.016f);
    CHECK(w.stats().updates == 1);
    CHECK(w.stats().entities == 3);
    CHECK(w.stats().transformsUpdated == 3);
    CHECK(w.stats().sceneRootsSynced == 0);
    CHECK(near3(w.registry().get<WorldTransform>(child).position(), float3(1, 2, 3)));
    w.destroyEntity(parent);
    w.update(0.016f);
    CHECK(w.stats().entities == 1);
    CHECK_FALSE(w.registry().valid(child));
    w.shutdown();
    CHECK_FALSE(w.isInitialized());
}
