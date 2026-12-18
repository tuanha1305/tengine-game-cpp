// world: dieu kien hien NPC theo nhiem vu (spawnVisible, chuyen tu lacduong mission-state.js present()).
#include <te/world/npc_spawner.h>

#include <doctest/doctest.h>

using namespace te;
using namespace te::world;
using te::resource::SpawnEntry;

namespace {

struct FakeQuests {
    u32 id = 0;
    QuestInfo info;
    u32 id2 = 0;
    QuestInfo info2;
    static QuestInfo query(void* user, u32 q) {
        const auto* f = static_cast<const FakeQuests*>(user);
        if (q == f->id) return f->info;
        if (q == f->id2) return f->info2;
        return QuestInfo{};
    }
    NpcQuestSource source() const { return NpcQuestSource{NpcQuestMode::Query, &FakeQuests::query, const_cast<FakeQuests*>(this)}; }
};

SpawnEntry entry(u32 start, u8 startMode, u32 end, u8 endMode) {
    SpawnEntry e;
    e.questStart = start;
    e.startMode = startMode;
    e.questEnd = end;
    e.endMode = endMode;
    return e;
}

} // namespace

TEST_CASE("world: spawnVisible - khong dieu kien / che do None, Window, All") {
    const SpawnEntry free = entry(0, 0, 0, 0);
    CHECK(spawnVisible(free, nullptr));
    const SpawnEntry gated = entry(4104411, 1, 4104458, 2);  // Muc Han Thanh (008_SZ)
    const SpawnEntry hub = entry(4111236, 3, 4111241, 2);    // kho NPC nhiem vu: chi hien khi dang lam
    CHECK_FALSE(spawnVisible(gated, nullptr));                // khong nguon = chua nhan gi
    NpcQuestSource none{NpcQuestMode::None};
    CHECK_FALSE(spawnVisible(gated, &none));
    NpcQuestSource window{NpcQuestMode::Window};
    CHECK(spawnVisible(gated, &window));
    CHECK_FALSE(spawnVisible(hub, &window)); // kieu 3: can dang lam quest start
    CHECK(spawnVisible(entry(1003001, 1, 0, 0), &window));
    NpcQuestSource all{NpcQuestMode::All};
    CHECK(spawnVisible(hub, &all));
}

TEST_CASE("world: spawnVisible - kieu vao theo trang thai quest start") {
    FakeQuests f;
    f.id = 100;
    const NpcQuestSource src = f.source();
    // kieu 1: da nop, hoac quest chinh dang lam
    f.info = {QuestStage::None, false};
    CHECK_FALSE(spawnVisible(entry(100, 1, 0, 0), &src));
    f.info = {QuestStage::Accepted, false};
    CHECK_FALSE(spawnVisible(entry(100, 1, 0, 0), &src));
    f.info = {QuestStage::Accepted, true};
    CHECK(spawnVisible(entry(100, 1, 0, 0), &src));
    f.info = {QuestStage::Submitted, false};
    CHECK(spawnVisible(entry(100, 1, 0, 0), &src));
    // kieu 2: da nop, hoac quest chinh xong chua nop
    f.info = {QuestStage::Accepted, true};
    CHECK_FALSE(spawnVisible(entry(100, 2, 0, 0), &src));
    f.info = {QuestStage::Complete, true};
    CHECK(spawnVisible(entry(100, 2, 0, 0), &src));
    // kieu 3: chi khi dang lam / xong chua nop
    f.info = {QuestStage::Submitted, false};
    CHECK_FALSE(spawnVisible(entry(100, 3, 0, 0), &src));
    f.info = {QuestStage::Accepted, false};
    CHECK(spawnVisible(entry(100, 3, 0, 0), &src));
    f.info = {QuestStage::Complete, false};
    CHECK(spawnVisible(entry(100, 3, 0, 0), &src));
    // kieu 4/7
    f.info = {QuestStage::Accepted, false};
    CHECK(spawnVisible(entry(100, 4, 0, 0), &src));
    CHECK_FALSE(spawnVisible(entry(100, 7, 0, 0), &src));
    f.info = {QuestStage::Submitted, false};
    CHECK(spawnVisible(entry(100, 7, 0, 0), &src));
    // kieu 6: da nop hoac xong chua nop (khong can chinh)
    f.info = {QuestStage::Complete, false};
    CHECK(spawnVisible(entry(100, 6, 0, 0), &src));
    f.info = {QuestStage::Accepted, false};
    CHECK_FALSE(spawnVisible(entry(100, 6, 0, 0), &src));
    // kieu la -> an
    f.info = {QuestStage::Submitted, true};
    CHECK_FALSE(spawnVisible(entry(100, 9, 0, 0), &src));
}

TEST_CASE("world: spawnVisible - kieu ra theo quest end") {
    FakeQuests f;
    f.id = 100;
    f.id2 = 200;
    const NpcQuestSource src = f.source();
    f.info = {QuestStage::Submitted, false}; // da qua quest mo
    // end 2: bien mat khi da nop end (hoac chinh & xong)
    f.info2 = {QuestStage::None, false};
    CHECK(spawnVisible(entry(100, 1, 200, 2), &src));
    f.info2 = {QuestStage::Accepted, true};
    CHECK(spawnVisible(entry(100, 1, 200, 2), &src));
    f.info2 = {QuestStage::Complete, true};
    CHECK_FALSE(spawnVisible(entry(100, 1, 200, 2), &src));
    f.info2 = {QuestStage::Submitted, false};
    CHECK_FALSE(spawnVisible(entry(100, 1, 200, 2), &src));
    // end 3: chi con khi dang lam end
    f.info2 = {QuestStage::None, false};
    CHECK_FALSE(spawnVisible(entry(100, 1, 200, 3), &src));
    f.info2 = {QuestStage::Accepted, false};
    CHECK(spawnVisible(entry(100, 1, 200, 3), &src));
    // end 4: bien mat ngay khi nhan end
    CHECK_FALSE(spawnVisible(entry(100, 1, 200, 4), &src));
    f.info2 = {QuestStage::None, false};
    CHECK(spawnVisible(entry(100, 1, 200, 4), &src));
    // vao 5: dang lam end -> bien mat bat ke kieu ra
    f.info2 = {QuestStage::Accepted, false};
    CHECK_FALSE(spawnVisible(entry(100, 5, 200, 7), &src));
    f.info2 = {QuestStage::None, false};
    CHECK(spawnVisible(entry(100, 5, 200, 7), &src));
    // end 8 ~ 7: da nop
    f.info2 = {QuestStage::Submitted, false};
    CHECK_FALSE(spawnVisible(entry(100, 1, 200, 8), &src));
    // kieu ra la -> giu hien
    CHECK(spawnVisible(entry(100, 1, 200, 9), &src));
}
