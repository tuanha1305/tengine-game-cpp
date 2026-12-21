#include <doctest/doctest.h>
#include <te/animation/controller.h>
#include <te/resource/resource.h>
#include "skin_fixture.h"

#ifdef TE_TEST_ACTOR_PAK
TEST_CASE("character: cooked assembly, motion markers and corrupted record rejection") {
    using namespace te;
    using namespace te::resource;
    ResourceSystem res;
    REQUIRE(res.init({}));
    REQUIRE(res.mountPak(TE_TEST_BINARY_DIR "/cooked_test/actor/actor.pak") >= 0);
    Vector<u8> blob;
    REQUIRE(res.loadBlob("characters/test_actor", blob, AssetType::Character));
    character::Definition d;
    REQUIRE(character::Definition::decode(blob.span(), d));
    CHECK(res.hasAsset(d.driver));
    const auto* weapon = d.find(fnv1a64("test_blade"));
    REQUIRE(weapon != nullptr);
    CHECK(weapon->part.socket == fnv1a64("Bone.001"));
    CHECK(res.hasAsset(weapon->part.scene));
    auto& attack = d.graph.motions[static_cast<u32>(character::State::Attack)];
    CHECK(attack.maskRoot == fnv1a64("Bone"));
    REQUIRE(attack.markerCount == 2);
    CHECK(attack.markers[0].cue == character::Cue::Sound);
    CHECK(attack.markers[1].phase == doctest::Approx(0.625));
    attack.markerCount = 255;
    std::memcpy(blob.data(), &d, sizeof(d));
    CHECK_FALSE(character::Definition::decode(blob.span(), d));
    res.shutdown();
}
#endif

using namespace te;
using namespace te::animation;
using namespace te::resource;

TEST_CASE("controller: two point locomotion on a rig without a walk cycle") {
    Graph graph;
    graph.motions[0].clip = 1;
    graph.motions[2].clip = 2;
    graph.motions[3].clip = 3;
    Controller c;
    const auto p = c.tick(graph, 0.01f, graph.runSpeed * 0.5f);
    CHECK(p.base == 1);
    CHECK(p.next == 2);
    CHECK(p.mix == doctest::Approx(0.5));
    CHECK(p.prefetch[3] == 3);
}

TEST_CASE("controller: gait phase, cue boundaries, interruptions and death") {
    Graph graph;
    for (u32 i = 0; i < kStates; ++i) graph.motions[i].clip = i + 1;
    Motion& walk = graph.motions[static_cast<u32>(State::Walk)];
    walk.markerCount = 2;
    walk.markers[1].phase = 0.5f;
    Controller c;
    int events = 0;
    auto count = [](void* p, State, const Marker&) { ++*static_cast<int*>(p); };
    CHECK(c.tick(graph, 0, 0).base == 1);
    const PosePlan p = c.tick(graph, 0.5f, 1.5f, count, &events);
    CHECK(p.mix == 1);
    CHECK(p.next == 2);
    CHECK(events == 1);
    CHECK(c.state() == State::Walk);
    c.tick(graph, 1.5f, 1.5f, count, &events);
    CHECK(events == 4);
    CHECK(c.tick(graph, 0, 3.25f).mix == doctest::Approx(0.5));
    CHECK_FALSE(c.play(graph, State::Run));
    CHECK(c.play(graph, State::Attack));
    CHECK_FALSE(c.play(graph, State::Skill));
    CHECK(c.play(graph, State::Skill, true));
    c.playbackRate = 2;
    CHECK(c.tick(graph, 0.25f, 5).actionPhase == doctest::Approx(0.5));
    CHECK(c.play(graph, State::Hit));
    CHECK(c.tick(graph, 0.5f, 5).action == 0);
    CHECK(c.state() == State::Run);
    CHECK(c.play(graph, State::Death));
    CHECK(c.tick(graph, 5, 5).actionPhase == 1);
    CHECK_FALSE(c.play(graph, State::Attack, true));
    c.reset();
    CHECK(c.state() == State::Idle);
}

TEST_CASE("controller: subtree mask and weighted additive layer") {
    auto blob = skinfix::makeSkeletonBlob();
    const auto skel = SkeletonView::parse(blob.span());
    u8 mask[2]{};
    REQUIRE_FALSE(subtreeMask(skel, fnv1a64("missing"), mask));
    REQUIRE(subtreeMask(skel, fnv1a64("child"), mask));
    JointPose pose[2], layer[2], ref[2];
    pose[1].translation.x = 4;
    layer[0].translation.x = 6;
    layer[1].translation.x = 3;
    ref[1].translation.x = 1;
    applyLayer(pose, layer, ref, mask, 0.5f, true);
    CHECK(pose[0].translation.x == 0);
    CHECK(pose[1].translation.x == 5);
    applyLayer(pose, layer, {}, mask, 1, false);
    CHECK(pose[1].translation.x == 3);
}

TEST_CASE("controller: compact translation and loop-aware root displacement") {
    auto blob = skinfix::makeClipBlob();
    auto* h = reinterpret_cast<AnimationHeader*>(blob.data());
    auto* t = reinterpret_cast<AnimationTrack*>(blob.data() + h->tracksOffset);
    t->flags = AnimTrack_Translation;
    t->translationOffset = t->rotationOffset;
    h->frameCount = 2;
    h->frameRate = 1;
    const f32 xyz[6] = {1,0,0, 3,0,0};
    std::memcpy(blob.data() + t->translationOffset, xyz, sizeof(xyz));
    const auto clip = AnimationView::parse(blob.span());
    REQUIRE(clip.valid());
    const u16 map[1] = {0};
    CHECK(rootDelta(clip, map, 0, 0.75f, 2.25f, true).x == doctest::Approx(3));
    CHECK(rootDelta(clip, map, 0, 0.75f, 2.25f, false).x == doctest::Approx(0.5));
    CHECK(rootDelta(clip, map, 0, 0.25f, -0.25f, true).x == doctest::Approx(-1));
    h->frameCount = 100;
    CHECK_FALSE(AnimationView::parse(blob.span()).valid());
    t->flags |= AnimTrack_ConstantTranslation;
    const auto compact = AnimationView::parse(blob.span());
    REQUIRE(compact.valid());
    CHECK(compact.translation(*t, 99).x == 1);
    CHECK(rootDelta(compact, map, 0, 0, 1, false).x == 0);
}
