#include <doctest/doctest.h>
#include <te/animation/skeleton.h>
#include <te/resource/asset_views.h>

#include "skin_fixture.h"

using namespace te;
using namespace te::resource;
using namespace te::animation;

TEST_CASE("animation: SkeletonView/AnimationView parse + tu choi blob sai") {
    Vector<u8> sk = skinfix::makeSkeletonBlob();
    const SkeletonView sv = SkeletonView::parse(sk.span());
    REQUIRE(sv.valid());
    CHECK(sv.jointCount() == 2);
    CHECK(sv.joints()[1].parent == 0);
    CHECK(std::strcmp(sv.jointName(sv.joints()[1]), "child") == 0);
    CHECK(sv.inverseBind()[1].r[1].w == doctest::Approx(-1.0f));
    // con truoc cha -> hong
    {
        Vector<u8> bad = skinfix::makeSkeletonBlob();
        auto* j = reinterpret_cast<SkeletonJoint*>(bad.data() + sv.header->jointsOffset);
        j[0].parent = 1;
        CHECK_FALSE(SkeletonView::parse(bad.span()).valid());
    }
    Vector<u8> cl = skinfix::makeClipBlob();
    const AnimationView av = AnimationView::parse(cl.span());
    REQUIRE(av.valid());
    CHECK(av.header->frameCount == 3);
    CHECK(av.tracks().size() == 1);
    CHECK(std::strcmp(av.name(), "spin") == 0);
    CHECK(std::strcmp(av.trackName(av.tracks()[0]), "root") == 0);
    {
        Vector<u8> bad = skinfix::makeClipBlob();
        auto* t = reinterpret_cast<AnimationTrack*>(bad.data() + av.header->tracksOffset);
        t[0].rotationOffset = static_cast<u32>(bad.size()); // tran blob
        CHECK_FALSE(AnimationView::parse(bad.span()).valid());
    }
}

TEST_CASE("animation: bind pose -> model/palette identity; clip xoay goc keo joint con") {
    Vector<u8> sk = skinfix::makeSkeletonBlob();
    Vector<u8> cl = skinfix::makeClipBlob();
    const SkeletonView skel = SkeletonView::parse(sk.span());
    const AnimationView clip = AnimationView::parse(cl.span());
    REQUIRE(skel.valid());
    REQUIRE(clip.valid());
    JointPose pose[2];
    float3x4 model[2], palette[2];
    bindPose(skel, Span<JointPose>(pose, 2));
    computeModel(skel, Span<const JointPose>(pose, 2), Span<float3x4>(model, 2));
    CHECK(approxEqual(model[1].translation(), float3(0, 1, 0)));
    computePalette(skel, float3x4::identity(), Span<const float3x4>(model, 2), Span<float3x4>(palette, 2));
    CHECK(approxEqual(transformPoint(palette[1], float3(0.3f, 1.0f, 0.0f)), float3(0.3f, 1.0f, 0.0f), 1e-5f));

    Vector<u16> map;
    buildTrackMap(clip, skel, map);
    REQUIRE(map.size() == 1);
    CHECK(map[0] == 0);

    // t = 1 s -> frame 2: goc xoay 90 do quanh Z -> joint con (0,1,0) -> (-1,0,0)
    sampleClip(clip, map.span(), wrapTime(1.0f, clip.header->duration, false), Span<JointPose>(pose, 2));
    computeModel(skel, Span<const JointPose>(pose, 2), Span<float3x4>(model, 2));
    CHECK(approxEqual(model[1].translation(), float3(-1, 0, 0), 1e-3f));
    computePalette(skel, float3x4::identity(), Span<const float3x4>(model, 2), Span<float3x4>(palette, 2));
    // dinh bind (0,1,0) (tai joint con) -> (-1,0,0); dinh (0,2,0) -> (-2,0,0)
    CHECK(approxEqual(transformPoint(palette[1], float3(0, 1, 0)), float3(-1, 0, 0), 1e-3f));
    CHECK(approxEqual(transformPoint(palette[1], float3(0, 2, 0)), float3(-2, 0, 0), 1e-3f));
    // t = 0.25 s -> giua frame 0 va 1 (22.5 do)
    bindPose(skel, Span<JointPose>(pose, 2));
    sampleClip(clip, map.span(), 0.25f, Span<JointPose>(pose, 2));
    computeModel(skel, Span<const JointPose>(pose, 2), Span<float3x4>(model, 2));
    const f32 a = radians(22.5f);
    CHECK(approxEqual(model[1].translation(), float3(-te::sin(a), te::cos(a), 0), 2e-3f));
    // world instance dich (10,0,0) -> palette gom world
    computePalette(skel, float3x4::trs(float3(10, 0, 0), quat::identity(), float3(1, 1, 1)),
                   Span<const float3x4>(model, 2), Span<float3x4>(palette, 2));
    CHECK(approxEqual(transformPoint(palette[1], float3(0, 1, 0)), float3(10.0f - te::sin(a), te::cos(a), 0), 2e-3f));
    // bounds joint: 2 goc + ban kinh
    const AABB b = jointBounds(float3x4::identity(), Span<const float3x4>(model, 2), 0.5f);
    CHECK(b.min.x == doctest::Approx(-te::sin(a) - 0.5f).epsilon(0.01));
    CHECK(b.max.y == doctest::Approx(te::cos(a) + 0.5f).epsilon(0.01));
}

TEST_CASE("animation: wrapTime, blendPose, track khong khop joint") {
    CHECK(wrapTime(1.25f, 1.0f, true) == doctest::Approx(0.25f));
    CHECK(wrapTime(-0.25f, 1.0f, true) == doctest::Approx(0.75f));
    CHECK(wrapTime(1.25f, 1.0f, false) == doctest::Approx(1.0f));
    CHECK(wrapTime(5.0f, 0.0f, true) == doctest::Approx(0.0f));
    JointPose a, b, out;
    a.translation = float3(0, 0, 0);
    b.translation = float3(2, 0, 0);
    b.rotation = quat::fromAxisAngle(float3(0, 0, 1), radians(90.0f));
    blendPose(Span<const JointPose>(&a, 1), Span<const JointPose>(&b, 1), 0.5f, Span<JointPose>(&out, 1));
    CHECK(out.translation.x == doctest::Approx(1.0f));
    CHECK(approxEqual(rotate(out.rotation, float3(1, 0, 0)), float3(te::cos(radians(45.0f)), te::sin(radians(45.0f)), 0), 1e-3f));
    // clip co track khong co trong skeleton -> bo qua
    Vector<u8> sk = skinfix::makeSkeletonBlob();
    Vector<u8> cl = skinfix::makeClipBlob();
    auto* t = reinterpret_cast<AnimationTrack*>(cl.data() + AnimationView::parse(cl.span()).header->tracksOffset);
    t[0].jointNameHash = fnv1a64("khong_co");
    const SkeletonView skel = SkeletonView::parse(sk.span());
    const AnimationView clip = AnimationView::parse(cl.span());
    Vector<u16> map;
    buildTrackMap(clip, skel, map);
    REQUIRE(map.size() == 1);
    CHECK(map[0] == kSkeletonNoParent);
    JointPose pose[2];
    bindPose(skel, Span<JointPose>(pose, 2));
    sampleClip(clip, map.span(), 1.0f, Span<JointPose>(pose, 2));
    CHECK(pose[0].rotation == quat::identity());
}

TEST_CASE("resource: SpawnTableView parse + tu choi blob sai") {
    SpawnHeader h;
    h.header.type = static_cast<u16>(AssetType::SpawnTable);
    h.count = 2;
    h.entriesOffset = alignUp(static_cast<u32>(sizeof(SpawnHeader)), 16u);
    h.stringsOffset = h.entriesOffset + 2 * static_cast<u32>(sizeof(SpawnEntry));
    const char strings[] = "\0" "008_SZ\0" "Lu Khang\0";
    h.stringsSize = sizeof(strings);
    h.zoneNameOffset = 1;
    h.header.size = alignUp(h.stringsOffset + h.stringsSize, 16u);
    Vector<u8> b;
    b.resize(h.header.size);
    std::memset(b.data(), 0, b.size());
    std::memcpy(b.data(), &h, sizeof(h));
    SpawnEntry e[2];
    e[0].position = float3(-210, 3.5f, 84);
    e[0].yaw = radians(75.0f);
    e[0].scene = makeAssetId("scenes/npc_a");
    e[0].clip = makeAssetId("animations/npc_a/idle");
    e[0].nameOffset = 8;
    e[0].uid = 10000730;
    e[0].flags = SpawnFlag_Grounded;
    e[1].scene = makeAssetId("scenes/npc_b");
    e[1].flags = SpawnFlag_Static;
    e[1].questStart = 4104411;
    e[1].startMode = 1;
    e[1].questEnd = 4104458;
    e[1].endMode = 2;
    std::memcpy(b.data() + h.entriesOffset, e, sizeof(e));
    std::memcpy(b.data() + h.stringsOffset, strings, sizeof(strings));
    const SpawnTableView v = SpawnTableView::parse(b.span());
    REQUIRE(v.valid());
    CHECK(v.entries().size() == 2);
    CHECK(std::strcmp(v.zoneName(), "008_SZ") == 0);
    CHECK(std::strcmp(v.name(v.entries()[0]), "Lu Khang") == 0);
    CHECK(v.name(v.entries()[1])[0] == '\0');
    CHECK(v.entries()[0].uid == 10000730u);
    CHECK((v.entries()[1].flags & SpawnFlag_Static) != 0u);
    CHECK(v.entries()[0].questStart == 0u);
    CHECK(v.entries()[1].questStart == 4104411u);
    CHECK(v.entries()[1].startMode == 1);
    CHECK(v.entries()[1].questEnd == 4104458u);
    CHECK(v.entries()[1].endMode == 2);
    auto copyOf = [&]() {
        Vector<u8> c;
        c.resize(b.size());
        std::memcpy(c.data(), b.data(), b.size());
        return c;
    };
    {
        Vector<u8> bad = copyOf();
        reinterpret_cast<SpawnEntry*>(bad.data() + h.entriesOffset)[1].nameOffset = h.stringsSize; // ngoai string table
        CHECK_FALSE(SpawnTableView::parse(bad.span()).valid());
    }
    {
        Vector<u8> bad = copyOf();
        reinterpret_cast<SpawnHeader*>(bad.data())->count = 1000; // tran blob
        CHECK_FALSE(SpawnTableView::parse(bad.span()).valid());
    }
    CHECK(std::strcmp(assetTypeName(AssetType::SpawnTable), "spawn_table") == 0);
}
