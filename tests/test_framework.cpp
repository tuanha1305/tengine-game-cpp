// framework: SpatialGrid (so voi vet can), BLAKE2b, ReplicationClient (noi suy/ngoai suy/AOI/doi chieu), patch flow
// (manifest, tai theo khuc, resume .part, hash sai, xoa file cu), DevServer + MmoClient qua UDP localhost (login -> zone ->
// spawn bot -> snapshot -> correction -> AOI ra/vao -> chat -> skill -> ngat), ket noi lai that bai.
#include <te/framework/combat.h>
#include <te/framework/dev_server.h>
#include <te/framework/mmo_client.h>
#include <te/framework/patch.h>
#include <te/framework/placements.h>
#include <te/framework/remote.h>
#include <te/framework/replication.h>
#include <te/net/crypto.h>
#include <te/net/net.h>
#include <te/platform/platform.h>
#include <te/script/script.h>
#include <te/world/spatial_grid.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace te;
using namespace te::framework;

namespace {

u32 xs(u32& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}
f32 frand(u32& s, f32 lo, f32 hi) { return lo + (hi - lo) * static_cast<f32>(xs(s) & 0xFFFF) / 65535.0f; }

std::vector<u32> sorted(const Vector<u32>& v) {
    std::vector<u32> r(v.begin(), v.end());
    std::sort(r.begin(), r.end());
    return r;
}

struct RecListener final : IReplicationListener {
    u32 spawns = 0, despawns = 0, states = 0, corrections = 0, snaps = 0, hpChanges = 0;
    u32 lastSpawnNetId = 0, lastDespawnNetId = 0;
    bool ownSpawned = false;
    float3 lastPos{0, 0, 0};
    f32 lastSpeed = 0.0f;
    float3 lastDelta{0, 0, 0};
    bool lastExtrapolating = false;
    void onSpawn(ReplicatedEntity& e, const proto::EntitySpawn&) override {
        ++spawns;
        lastSpawnNetId = e.netId;
        if (e.own) ownSpawned = true;
        e.entity = e.netId * 10;
    }
    void onDespawn(ReplicatedEntity& e) override {
        ++despawns;
        lastDespawnNetId = e.netId;
    }
    void onState(ReplicatedEntity& e) override {
        if (e.own) return;
        ++states;
        lastPos = e.pos;
        lastSpeed = e.speed;
        lastExtrapolating = e.extrapolating;
    }
    void onOwnCorrection(ReplicatedEntity&, float3 delta, bool snap) override {
        ++corrections;
        if (snap) ++snaps;
        lastDelta = delta;
    }
    void onHpChanged(ReplicatedEntity&, i32) override { ++hpChanges; }
};

struct MmoListener final : IMmoClientListener {
    u32 stageChanges = 0, chats = 0, skills = 0, zoneReady = 0;
    std::string lastFrom, lastText;
    proto::S2C_SkillResult lastSkill;
    proto::S2C_ZoneReady zone;
    void onStage(MmoStage, MmoStage) override { ++stageChanges; }
    void onZoneReady(const proto::S2C_ZoneReady& z) override {
        ++zoneReady;
        zone = z;
    }
    void onChat(const proto::S2C_Chat& c) override {
        ++chats;
        lastFrom = c.from.c_str();
        lastText = c.text.c_str();
    }
    void onSkillResult(const proto::S2C_SkillResult& r) override {
        ++skills;
        lastSkill.result = r.result;
        lastSkill.casterNetId = r.casterNetId;
        lastSkill.hitNetIds.clear();
        lastSkill.damage.clear();
        for (u32 id : r.hitNetIds) lastSkill.hitNetIds.pushBack(id);
        for (i32 d : r.damage) lastSkill.damage.pushBack(d);
    }
};

// Bom server + client (khong thread) toi khi dieu kien dung hoac het thoi gian thuc.
template <class F>
bool pumpUntil(DevServer& server, net::NetSystem& net, MmoClient& mmo, u32 maxMs, F&& cond) {
    const u64 start = net::nowMs();
    u64 last = start;
    while (net::nowMs() - start < maxMs) {
        const u64 now = net::nowMs();
        server.update(now);
        net.pump(now);
        mmo.update(static_cast<f32>(now - last) * 0.001f);
        last = now;
        if (cond()) return true;
        platform::sleepMs(2);
    }
    return cond();
}

void writeRandomFile(const char* path, usize size, u32 seed) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    Vector<u8> b;
    b.resize(size);
    for (usize i = 0; i < size; ++i) b[i] = static_cast<u8>(xs(seed));
    REQUIRE(platform::writeFile(path, b.span()));
}

void writeText(const char* path, const char* text) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    REQUIRE(platform::writeFile(path, Span<const u8>(reinterpret_cast<const u8*>(text), std::strlen(text))));
}

bool sameFile(const char* a, const char* b) {
    Vector<u8> x, y;
    if (!platform::readFile(a, x) || !platform::readFile(b, y)) return false;
    return x.size() == y.size() && (x.empty() || std::memcmp(x.data(), y.data(), x.size()) == 0);
}

} // namespace

TEST_CASE("framework: SpatialGrid khop vet can (radius/box/nearest), update/remove") {
    world::SpatialGrid grid(10.0f);
    u32 seed = 7;
    struct P {
        u32 id;
        float3 pos;
    };
    std::vector<P> pts;
    for (u32 i = 1; i <= 600; ++i) {
        const float3 p(frand(seed, -150.0f, 150.0f), frand(seed, -5.0f, 5.0f), frand(seed, -150.0f, 150.0f));
        pts.push_back({i, p});
        CHECK(grid.insert(i, p));
    }
    CHECK(grid.size() == 600);
    CHECK_FALSE(grid.insert(5, pts[4].pos)); // da co
    Vector<u32> out;
    for (int k = 0; k < 20; ++k) {
        const float3 c(frand(seed, -160.0f, 160.0f), 0.0f, frand(seed, -160.0f, 160.0f));
        const f32 r = frand(seed, 1.0f, 80.0f);
        grid.queryRadius(c, r, out);
        std::vector<u32> brute;
        for (const P& p : pts) {
            if (lengthSq(p.pos - c) <= r * r) brute.push_back(p.id);
        }
        CHECK(sorted(out) == brute);
    }
    // box
    grid.queryBox(float3(-20.0f, -10.0f, -20.0f), float3(20.0f, 10.0f, 20.0f), out);
    std::vector<u32> brute;
    for (const P& p : pts) {
        if (p.pos.x >= -20.0f && p.pos.x <= 20.0f && p.pos.z >= -20.0f && p.pos.z <= 20.0f) brute.push_back(p.id);
    }
    CHECK(sorted(out) == brute);
    // XZ: bo qua y
    grid.queryRadiusXZ(float3(0.0f, 500.0f, 0.0f), 30.0f, out);
    brute.clear();
    for (const P& p : pts) {
        if (p.pos.x * p.pos.x + p.pos.z * p.pos.z <= 900.0f) brute.push_back(p.id);
    }
    CHECK(sorted(out) == brute);
    grid.queryRadius(float3(0.0f, 500.0f, 0.0f), 30.0f, out);
    CHECK(out.empty());
    // vung rat lon -> duyet toan bo
    grid.queryRadius(float3(0, 0, 0), 10000.0f, out);
    CHECK(out.size() == 600);
    // update: di chuyen id 1 sang cell khac
    CHECK(grid.update(1, float3(1000.0f, 0.0f, 1000.0f)));
    grid.queryRadius(float3(1000.0f, 0.0f, 1000.0f), 1.0f, out);
    REQUIRE(out.size() == 1);
    CHECK(out[0] == 1);
    float3 got;
    CHECK(grid.position(1, got));
    CHECK(got.x == doctest::Approx(1000.0f));
    // nearest
    u32 nid = 0;
    CHECK(grid.nearest(float3(1001.0f, 0.0f, 1000.0f), 5.0f, nid));
    CHECK(nid == 1);
    CHECK_FALSE(grid.nearest(float3(1001.0f, 0.0f, 1000.0f), 5.0f, nid, 1)); // loai tru chinh no
    // remove
    CHECK(grid.remove(1));
    CHECK_FALSE(grid.remove(1));
    CHECK_FALSE(grid.contains(1));
    CHECK(grid.size() == 599);
    grid.queryRadius(float3(1000.0f, 0.0f, 1000.0f), 1.0f, out);
    CHECK(out.empty());
    CHECK_FALSE(grid.update(1, float3(0, 0, 0))); // chua co -> them
    CHECK(grid.size() == 600);
    grid.clear();
    CHECK(grid.size() == 0);
    CHECK(grid.cellCount() == 0);
}

TEST_CASE("framework: BLAKE2b-256 vector chuan + hex") {
    u8 h[32];
    net::blake2b32(Span<const u8>(), h);
    char hex[65];
    net::toHex(Span<const u8>(h, 32), hex);
    CHECK(std::strcmp(hex, "0e5751c026e543b2e8ab2eb06099daa1d1e5df47778f7787faab45cdf12fe3a8") == 0);
    const char* abc = "abc";
    net::blake2b32(Span<const u8>(reinterpret_cast<const u8*>(abc), 3), h);
    net::toHex(Span<const u8>(h, 32), hex);
    CHECK(std::strcmp(hex, "bddd813c634239723171ef3fee98579b94964e3bb1cb3e427262c8c068d52319") == 0);
    // tang dan = 1 lan
    net::Blake2b inc;
    inc.update("a", 1);
    inc.update("bc", 2);
    u8 h2[32];
    inc.finish(h2);
    CHECK(std::memcmp(h, h2, 32) == 0);
    u8 back[32];
    CHECK(net::fromHex(hex, back, 32));
    CHECK(std::memcmp(back, h, 32) == 0);
    CHECK_FALSE(net::fromHex("zz", back, 1));
}

TEST_CASE("framework: ReplicationClient noi suy 2 mau, ngoai suy <= 200 ms roi dung, removed -> despawn") {
    RecListener l;
    ReplicationClient rep;
    ReplicationConfig cfg;
    cfg.tickHz = 20;
    cfg.interpBufferMs = 100; // 2 tick
    cfg.maxExtrapolationMs = 200;
    rep.init(cfg, &l);
    // server: entity 7 di chuyen 1 m/tick theo x; goi den dung gio (tick * 50 ms)
    proto::S2C_EntitySpawn sp;
    sp.tick = 10;
    proto::EntitySpawn& e = sp.entities.emplaceBack();
    e.netId = 7;
    e.kind = 1;
    e.name.set("bot");
    e.pos = {10.0f, 0.0f, 0.0f};
    e.hp = e.hpMax = 100;
    rep.onSpawn(sp, 500);
    CHECK(l.spawns == 1);
    CHECK(rep.count() == 1);
    REQUIRE(rep.find(7));
    CHECK(rep.find(7)->entity == 70);
    for (u32 t = 11; t <= 15; ++t) {
        proto::S2C_Snapshot s;
        s.tick = t;
        proto::EntityState& st = s.entities.emplaceBack();
        st.netId = 7;
        st.pos = {static_cast<f32>(t), 0.0f, 0.0f};
        st.yaw = 0.1f * static_cast<f32>(t);
        st.anim = 1;
        st.hp = 100;
        rep.onSnapshot(s, static_cast<u64>(t) * 50);
    }
    CHECK(rep.latestTick() == 15);
    CHECK(rep.stats().tickOffsetMs == doctest::Approx(0.0f).epsilon(0.01));
    // now = 750 -> render tick = (750 - 100) / 50 = 13 -> x = 13
    rep.update(750);
    CHECK(l.states == 1);
    CHECK(l.lastPos.x == doctest::Approx(13.0f).epsilon(0.01));
    CHECK(l.lastSpeed == doctest::Approx(20.0f).epsilon(0.05)); // 1 m / 50 ms
    CHECK_FALSE(l.lastExtrapolating);
    rep.update(775); // 13,5
    CHECK(l.lastPos.x == doctest::Approx(13.5f).epsilon(0.01));
    // khong co goi moi: now = 1000 -> render tick 18 > 15 -> ngoai suy 3 tick (150 ms <= 200)
    rep.update(1000);
    CHECK(l.lastExtrapolating);
    CHECK(l.lastPos.x == doctest::Approx(18.0f).epsilon(0.01));
    // now = 1200 -> render tick 22 -> qua 200 ms -> dung tai 15 + 4 = 19
    rep.update(1200);
    CHECK_FALSE(l.lastExtrapolating);
    CHECK(l.lastPos.x == doctest::Approx(19.0f).epsilon(0.01));
    CHECK(l.lastSpeed == 0.0f);
    CHECK(rep.stats().holds >= 1);
    // mau cu (tick 12) den tre -> bo
    {
        proto::S2C_Snapshot s;
        s.tick = 12;
        proto::EntityState& st = s.entities.emplaceBack();
        st.netId = 7;
        st.pos = {0.0f, 0.0f, 0.0f};
        rep.onSnapshot(s, 1200);
        CHECK(rep.stats().staleSamples == 1);
        CHECK(rep.find(7)->latestTick == 15);
    }
    // state cho id la -> dem, khong crash; removed -> despawn
    {
        proto::S2C_Snapshot s;
        s.tick = 30;
        proto::EntityState& st = s.entities.emplaceBack();
        st.netId = 99;
        s.removed.pushBack(7);
        rep.onSnapshot(s, 1500);
        CHECK(rep.stats().unknownStates == 1);
        CHECK(l.despawns == 1);
        CHECK(l.lastDespawnNetId == 7);
        CHECK(rep.count() == 0);
    }
    // reset co thong bao
    rep.onSpawn(sp, 2000);
    rep.reset(true);
    CHECK(l.despawns == 2);
    CHECK(rep.count() == 0);
}

TEST_CASE("framework: ReplicationClient doi chieu du doan (ackInputTick), nguong correction/snap, hp") {
    RecListener l;
    ReplicationClient rep;
    ReplicationConfig cfg;
    cfg.correctionThreshold = 0.5f;
    cfg.snapThreshold = 4.0f;
    rep.init(cfg, &l);
    rep.setOwnNetId(1);
    proto::S2C_EntitySpawn sp;
    sp.tick = 1;
    proto::EntitySpawn& e = sp.entities.emplaceBack();
    e.netId = 1;
    e.name.set("me");
    e.hp = e.hpMax = 100;
    rep.onSpawn(sp, 0);
    CHECK(l.ownSpawned);
    REQUIRE(rep.own());
    for (u32 t = 1; t <= 5; ++t) rep.recordInput(t, float3(static_cast<f32>(t), 0, 0), 0.0f, 0);
    CHECK(rep.stats().inputsPending == 5);
    auto snapshotOwn = [&](u32 tick, u32 ack, f32 x, i32 hp) {
        proto::S2C_Snapshot s;
        s.tick = tick;
        s.ackInputTick = ack;
        proto::EntityState& st = s.entities.emplaceBack();
        st.netId = 1;
        st.pos = {x, 0.0f, 0.0f};
        st.hp = hp;
        rep.onSnapshot(s, static_cast<u64>(tick) * 50);
    };
    snapshotOwn(2, 3, 3.0f, 100); // khop du doan tick 3 -> khong correction, xoa input <= 3
    CHECK(l.corrections == 0);
    CHECK(rep.stats().inputsPending == 2);
    snapshotOwn(3, 5, 6.0f, 90); // lech 1 m -> correction (khong snap); hp 100 -> 90
    CHECK(l.corrections == 1);
    CHECK(l.snaps == 0);
    CHECK(l.lastDelta.x == doctest::Approx(1.0f));
    CHECK(l.hpChanges == 1);
    CHECK(rep.own()->hp == 90);
    CHECK(rep.stats().inputsPending == 0);
    // input moi chua ack, server tra ack cu hon (khong co record khop) -> khong correction
    rep.recordInput(6, float3(7.0f, 0, 0), 0.0f, 0);
    rep.recordInput(7, float3(8.0f, 0, 0), 0.0f, 0);
    snapshotOwn(4, 5, 6.0f, 90);
    CHECK(l.corrections == 1);
    CHECK(rep.stats().inputsPending == 2);
    // lech 10 m -> snap; input sau (tick 7) duoc dich theo delta
    snapshotOwn(5, 6, 17.0f, 90);
    CHECK(l.corrections == 2);
    CHECK(l.snaps == 1);
    CHECK(l.lastDelta.x == doctest::Approx(10.0f));
    snapshotOwn(6, 7, 18.0f, 90); // 8 + 10 = 18 -> khop, khong them correction
    CHECK(l.corrections == 2);
    CHECK(rep.stats().inputsPending == 0);
    // lich su input bi gioi han
    ReplicationConfig small;
    small.maxInputHistory = 4;
    RecListener l2;
    ReplicationClient rep2;
    rep2.init(small, &l2);
    for (u32 t = 1; t <= 10; ++t) rep2.recordInput(t, float3(0, 0, 0), 0.0f, 0);
    CHECK(rep2.stats().inputsPending == 4);
}

TEST_CASE("framework: patch manifest + PatchJob tai theo khuc, cap nhat, resume .part, hash sai, xoa file cu") {
    char src[512], dst[512], p[600];
    std::snprintf(src, sizeof(src), "%s/patch_test/src", TE_TEST_BINARY_DIR);
    std::snprintf(dst, sizeof(dst), "%s/patch_test/local", TE_TEST_BINARY_DIR);
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path(src).parent_path(), ec);
    std::snprintf(p, sizeof(p), "%s/a.bin", src);
    writeRandomFile(p, 300 * 1024 + 123, 11);
    std::snprintf(p, sizeof(p), "%s/sub/b.txt", src);
    writeText(p, "xin chao\n");
    std::snprintf(p, sizeof(p), "%s/c.bin", src);
    writeRandomFile(p, 4096, 12);

    PatchManifest m1;
    REQUIRE(buildPatchManifest(src, 1, m1));
    REQUIRE(m1.files.size() == 3);
    CHECK(std::strcmp(m1.files[0].path, "a.bin") == 0);
    CHECK(std::strcmp(m1.files[1].path, "c.bin") == 0);
    CHECK(std::strcmp(m1.files[2].path, "sub/b.txt") == 0);
    CHECK(m1.totalBytes() == 300 * 1024 + 123 + 9 + 4096);
    Vector<u8> text;
    m1.write(text);
    PatchManifest back;
    REQUIRE(back.parse(text.span()));
    CHECK(back.version == 1);
    REQUIRE(back.files.size() == 3);
    CHECK(std::memcmp(back.files[0].hash, m1.files[0].hash, 32) == 0);
    CHECK(back.find("sub/b.txt") != nullptr);
    CHECK(back.find("nope") == nullptr);
    const char* badText = "tepatch 1 3\n00 12 x\n";
    CHECK_FALSE(back.parse(Span<const u8>(reinterpret_cast<const u8*>(badText), std::strlen(badText))));
    std::snprintf(p, sizeof(p), "%s/%s", src, PatchJob::kManifestName);
    REQUIRE(platform::writeFile(p, text.span()));

    // 1) cai moi: 3 file, khuc 64 KB -> a.bin 5 khuc
    FilePatchSource source(src);
    PatchJob job;
    REQUIRE(job.begin(source, dst, 64 * 1024));
    CHECK(job.progress().state == PatchState::FetchingManifest);
    CHECK(job.step() == PatchState::Downloading);
    CHECK(job.progress().filesTotal == 3);
    CHECK(job.progress().bytesTotal == m1.totalBytes());
    REQUIRE(job.runToCompletion());
    CHECK(job.progress().state == PatchState::Done);
    CHECK(job.progress().filesDone == 3);
    CHECK(job.progress().bytesDone == m1.totalBytes());
    CHECK(job.progress().retries == 0);
    CHECK(source.fetchCalls() >= 5 + 1 + 1);
    char a1[600], a2[600];
    std::snprintf(a1, sizeof(a1), "%s/a.bin", src);
    std::snprintf(a2, sizeof(a2), "%s/a.bin", dst);
    CHECK(sameFile(a1, a2));
    std::snprintf(a1, sizeof(a1), "%s/sub/b.txt", src);
    std::snprintf(a2, sizeof(a2), "%s/sub/b.txt", dst);
    CHECK(sameFile(a1, a2));
    std::snprintf(p, sizeof(p), "%s/%s", dst, PatchJob::kManifestName);
    CHECK(platform::fileExists(p));

    // 2) chay lai: da moi nhat
    PatchJob job2;
    REQUIRE(job2.begin(source, dst));
    REQUIRE(job2.runToCompletion());
    CHECK(job2.progress().state == PatchState::UpToDate);
    CHECK(job2.progress().localVersion == 1);

    // 3) v2: b.txt doi, c.bin bi xoa, a.bin giu -> 1 tai, 1 giu, 1 xoa
    std::snprintf(p, sizeof(p), "%s/sub/b.txt", src);
    writeText(p, "xin chao phien ban 2\n");
    std::snprintf(p, sizeof(p), "%s/c.bin", src);
    std::remove(p);
    PatchManifest m2;
    REQUIRE(buildPatchManifest(src, 2, m2));
    REQUIRE(m2.files.size() == 2);
    PatchPlan plan;
    computePatchPlan(m1, m2, plan);
    CHECK(plan.download.size() == 1);
    CHECK(plan.remove.size() == 1);
    CHECK(plan.unchanged == 1);
    m2.write(text);
    std::snprintf(p, sizeof(p), "%s/%s", src, PatchJob::kManifestName);
    REQUIRE(platform::writeFile(p, text.span()));
    PatchJob job3;
    REQUIRE(job3.begin(source, dst));
    REQUIRE(job3.runToCompletion());
    CHECK(job3.progress().state == PatchState::Done);
    CHECK(job3.progress().filesDone == 1);
    CHECK(job3.progress().removed == 1);
    std::snprintf(p, sizeof(p), "%s/c.bin", dst);
    CHECK_FALSE(platform::fileExists(p));
    std::snprintf(a1, sizeof(a1), "%s/sub/b.txt", src);
    std::snprintf(a2, sizeof(a2), "%s/sub/b.txt", dst);
    CHECK(sameFile(a1, a2));

    // 4) resume: xoa a.bin cuc bo + manifest cuc bo khong co a.bin, de lai a.bin.part = 100 KB dau dung
    {
        Vector<u8> full;
        std::snprintf(p, sizeof(p), "%s/a.bin", src);
        REQUIRE(platform::readFile(p, full));
        std::snprintf(p, sizeof(p), "%s/a.bin.part", dst);
        REQUIRE(platform::writeFile(p, Span<const u8>(full.data(), 100 * 1024)));
        std::snprintf(p, sizeof(p), "%s/a.bin", dst);
        std::remove(p);
        PatchManifest localNoA;
        localNoA.version = 2;
        localNoA.files.pushBack(*m2.find("sub/b.txt"));
        localNoA.write(text);
        std::snprintf(p, sizeof(p), "%s/%s", dst, PatchJob::kManifestName);
        REQUIRE(platform::writeFile(p, text.span()));
        FilePatchSource src2(src);
        PatchJob job4;
        REQUIRE(job4.begin(src2, dst, 64 * 1024));
        REQUIRE(job4.runToCompletion());
        CHECK(job4.progress().state == PatchState::Done);
        CHECK(job4.progress().resumedBytesKb == 100);
        CHECK(job4.progress().filesDone == 1);
        CHECK(src2.fetchCalls() == 4); // 200 KB + 123 B con lai = 4 khuc 64 KB (3 day + 1 le); manifest khong tinh
        std::snprintf(a1, sizeof(a1), "%s/a.bin", src);
        std::snprintf(a2, sizeof(a2), "%s/a.bin", dst);
        CHECK(sameFile(a1, a2));
        std::snprintf(p, sizeof(p), "%s/a.bin.part", dst);
        CHECK_FALSE(platform::fileExists(p));
    }

    // 5) nguon hong (noi dung khac, cung kich thuoc) -> hash sai 2 lan -> Failed, khong ghi de file tot
    {
        std::snprintf(p, sizeof(p), "%s/a.bin", src);
        writeRandomFile(p, 300 * 1024 + 123, 99);
        std::snprintf(p, sizeof(p), "%s/%s", dst, PatchJob::kManifestName);
        PatchManifest localNoA;
        localNoA.version = 2;
        localNoA.files.pushBack(*m2.find("sub/b.txt"));
        localNoA.write(text);
        REQUIRE(platform::writeFile(p, text.span()));
        PatchJob job5;
        REQUIRE(job5.begin(source, dst, 64 * 1024));
        CHECK_FALSE(job5.runToCompletion());
        CHECK(job5.progress().state == PatchState::Failed);
        CHECK(job5.progress().hashFailures == 2);
        CHECK(job5.progress().retries == 1);
        CHECK(std::strstr(job5.progress().error, "hash sai") != nullptr);
        std::snprintf(a2, sizeof(a2), "%s/a.bin", dst);
        CHECK(platform::fileExists(a2)); // ban cu (dung) van con
    }
    std::filesystem::remove_all(std::filesystem::path(src).parent_path(), ec);
}

TEST_CASE("framework: DevServer + MmoClient UDP localhost: login -> zone -> bot -> noi suy -> correction -> AOI -> chat/skill -> ngat") {
    DevServer server;
    DevServerConfig sc;
    sc.port = 0;
    sc.tcp = false;
    sc.bots = 5;
    sc.botRadius = 20.0f;
    sc.botIdleSec = 0.1f;
    sc.botSpeed = 3.0f;
    sc.aoiRadius = 50.0f;
    sc.spawnSpread = 1.0f;
    sc.tickHz = 20;
    sc.seed = 3;
    REQUIRE(server.start(sc));
    REQUIRE(server.udpPort() != 0);
    CHECK(server.entityCount() == 5);

    net::NetSystem net;
    net::NetConfig nc;
    nc.useThread = false;
    nc.fallbackTcp = false;
    nc.session.heartbeatMs = 100;
    REQUIRE(net.init(nc));
    RecListener rl;
    MmoListener ml;
    MmoClient mmo;
    MmoClientConfig mc;
    mc.host = "127.0.0.1";
    mc.port = server.udpPort();
    mc.account = "tester";
    mc.replication.interpBufferMs = 100;
    mc.reconnectAttempts = 0;
    mc.loginTimeoutMs = 10000; // may CI dang tai (build song song) tung lam login > 5 s
    REQUIRE(mmo.init(net, mc, &rl, &ml));
    REQUIRE(mmo.connect());
    CHECK(mmo.stage() == MmoStage::Connecting);
    REQUIRE(pumpUntil(server, net, mmo, 10000, [&] { return mmo.inZone(); }));
    CHECK(ml.zoneReady == 1);
    CHECK(ml.zone.zoneId == 1);
    CHECK(mmo.ownNetId() == ml.zone.ownNetId);
    CHECK(mmo.characterId() != 0);
    CHECK(server.stats().players == 1);
    CHECK(mmo.stats().zoneMs < 3000);
    // spawn: 5 bot + minh
    REQUIRE(pumpUntil(server, net, mmo, 6000, [&] { return mmo.replication().count() == 6; }));
    CHECK(rl.spawns == 6);
    CHECK(rl.ownSpawned);
    REQUIRE(mmo.replication().own());
    CHECK(mmo.replication().own()->entity == mmo.ownNetId() * 10);
    // noi suy: bot di chuyen -> onState duoc goi va vi tri doi
    const u32 statesBefore = rl.states;
    float3 firstPos{0, 0, 0};
    bool haveFirst = false;
    u32 someBot = 0;
    mmo.replication().forEach([&](ReplicatedEntity& e) {
        if (!e.own && !someBot) someBot = e.netId;
    });
    REQUIRE(someBot != 0);
    pumpUntil(server, net, mmo, 150, [&] { return false; });
    firstPos = mmo.replication().find(someBot)->pos;
    haveFirst = true;
    pumpUntil(server, net, mmo, 600, [&] { return false; });
    CHECK(rl.states > statesBefore + 20);
    CHECK(mmo.replication().stats().snapshots >= 10);
    const float3 later = mmo.replication().find(someBot)->pos;
    CHECK((haveFirst && distance(firstPos, later) > 0.2f));
    // MoveInput hop le: 0,1 m/tick -> khong correction
    const float3 own0 = mmo.replication().own()->pos;
    for (int i = 0; i < 5; ++i) {
        const float3 p = own0 + float3(0.1f * static_cast<f32>(i + 1), 0, 0);
        CHECK(mmo.sendMoveInput(p, 0.0f, 0));
        pumpUntil(server, net, mmo, 55, [&] { return false; });
    }
    CHECK(rl.corrections == 0);
    CHECK(server.stats().inputs == 5);
    CHECK(server.stats().clampedInputs == 0);
    // MoveInput dich chuyen 100 m trong 1 tick -> server kep -> correction snap
    const float3 far = own0 + float3(100.0f, 0.0f, 0.0f);
    CHECK(mmo.sendMoveInput(far, 0.0f, 0));
    REQUIRE(pumpUntil(server, net, mmo, 2000, [&] { return rl.corrections >= 1; }));
    CHECK(rl.snaps >= 1);
    CHECK(server.stats().clampedInputs == 1);
    CHECK(rl.lastDelta.x < -50.0f);
    // AOI: day bot ra xa 1000 m -> despawn; keo ve -> spawn lai
    REQUIRE(server.teleport(someBot, float3(1000.0f, 0.0f, 1000.0f)));
    REQUIRE(pumpUntil(server, net, mmo, 2000, [&] { return mmo.replication().count() == 5; }));
    CHECK(rl.despawns == 1);
    CHECK(rl.lastDespawnNetId == someBot);
    const DevEntity* ownSrv = server.findEntity(mmo.ownNetId());
    REQUIRE(ownSrv);
    REQUIRE(server.teleport(someBot, ownSrv->pos + float3(3.0f, 0.0f, 0.0f)));
    REQUIRE(pumpUntil(server, net, mmo, 2000, [&] { return mmo.replication().count() == 6; }));
    CHECK(rl.spawns == 7);
    CHECK(server.stats().aoiLeave >= 1);
    // chat kenh 0 -> ve chinh minh (trong AOI cua minh)
    CHECK(mmo.sendChat(0, "hello"));
    REQUIRE(pumpUntil(server, net, mmo, 2000, [&] { return ml.chats >= 1; }));
    CHECK(ml.lastFrom == "tester");
    CHECK(ml.lastText == "hello");
    // skill vao bot gan (3 m) -> trung, damage 10 + 2 % 7 = 12, hp doi
    const i32 hpBefore = mmo.replication().find(someBot)->hp;
    CHECK(mmo.sendCastSkill(2, someBot, float3(0, 0, 0)));
    REQUIRE(pumpUntil(server, net, mmo, 2000, [&] { return ml.skills >= 1; }));
    CHECK(ml.lastSkill.result == 0);
    CHECK(ml.lastSkill.casterNetId == mmo.ownNetId());
    REQUIRE(ml.lastSkill.damage.size() == 1);
    CHECK(ml.lastSkill.damage[0] == 12);
    REQUIRE(pumpUntil(server, net, mmo, 2000, [&] { return mmo.replication().find(someBot)->hp == hpBefore - 12; }));
    CHECK(rl.hpChanges >= 1);
    // skill ngoai tam -> result 1
    REQUIRE(server.teleport(someBot, ownSrv->pos + float3(40.0f, 0.0f, 0.0f)));
    pumpUntil(server, net, mmo, 120, [&] { return false; });
    CHECK(mmo.sendCastSkill(1, someBot, float3(0, 0, 0)));
    REQUIRE(pumpUntil(server, net, mmo, 2000, [&] { return ml.skills >= 2; }));
    CHECK(ml.lastSkill.result == 1);
    // thong ke
    CHECK(mmo.stats().snapshots > 20);
    CHECK(mmo.stats().inputsSent == 6);
    CHECK(server.stats().lastTickMs < 50.0f);
    // ngat: client ve Idle, entity bi huy (despawn), server go peer + entity
    mmo.disconnect();
    CHECK(mmo.stage() == MmoStage::Idle);
    CHECK(mmo.replication().count() == 0);
    CHECK(rl.despawns == 1 + 6);
    REQUIRE(pumpUntil(server, net, mmo, 3000, [&] { return server.stats().peers == 0; }));
    CHECK(server.stats().players == 0);
    CHECK(server.entityCount() == 5);
    mmo.shutdown();
    net.shutdown();
    server.stop();
}

TEST_CASE("framework: MmoClient ket noi lai khi server mat, het luot -> Failed; login bi tu choi") {
    DevServer server;
    DevServerConfig sc;
    sc.port = 0;
    sc.tcp = false;
    REQUIRE(server.start(sc));
    const u16 port = server.udpPort();

    net::NetSystem net;
    net::NetConfig nc;
    nc.useThread = false;
    nc.fallbackTcp = false;
    nc.session.heartbeatMs = 50;
    nc.session.timeoutMs = 400;
    nc.kcp.connectTimeoutMs = 300;
    REQUIRE(net.init(nc));
    RecListener rl;
    MmoListener ml;
    MmoClient mmo;
    MmoClientConfig mc;
    mc.port = port;
    mc.reconnectAttempts = 1;
    mc.reconnectBackoffMs = 100;
    REQUIRE(mmo.init(net, mc, &rl, &ml));
    REQUIRE(mmo.connect());
    REQUIRE(pumpUntil(server, net, mmo, 4000, [&] { return mmo.inZone(); }));
    REQUIRE(pumpUntil(server, net, mmo, 2000, [&] { return mmo.replication().count() == 1; }));
    server.stop(); // server bien mat -> session timeout -> Reconnecting -> connect that bai -> Failed
    REQUIRE(pumpUntil(server, net, mmo, 6000, [&] { return mmo.stage() == MmoStage::Failed; }));
    CHECK(mmo.stats().reconnects == 1);
    CHECK(mmo.stats().attempts == 2);
    CHECK(rl.despawns == 1);
    CHECK(mmo.lastError()[0] != '\0');
    // login bi tu choi: client version 0 < min 1
    DevServer s2;
    REQUIRE(s2.start(sc));
    MmoClientConfig mc2;
    mc2.port = s2.udpPort();
    mc2.clientVersion = 0;
    mc2.reconnectAttempts = 0;
    REQUIRE(mmo.init(net, mc2, &rl, &ml));
    REQUIRE(mmo.connect());
    REQUIRE(pumpUntil(s2, net, mmo, 4000, [&] { return mmo.stage() == MmoStage::Failed; }));
    CHECK(std::strstr(mmo.lastError(), "login tu choi") != nullptr);
    CHECK(s2.stats().rejectedLogins == 1);
    mmo.shutdown();
    net.shutdown();
    s2.stop();
}

namespace {

struct CombatRec final : ICombatListener {
    u32 targets = 0, casts = 0, rejects = 0, hits = 0;
    u32 lastTarget = 0, lastCastSkill = 0, lastHitTarget = 0, lastHitSkill = 0;
    i32 lastDamage = 0;
    CastReject lastReject = CastReject::None;
    void onTargetChanged(u32 netId) override {
        ++targets;
        lastTarget = netId;
    }
    void onCastStart(const SkillDef& s, u32, float3) override {
        ++casts;
        lastCastSkill = s.id;
    }
    void onCastRejected(u32, CastReject why) override {
        ++rejects;
        lastReject = why;
    }
    void onHit(u32, u32 target, i32 damage, u32 skillId) override {
        ++hits;
        lastHitTarget = target;
        lastDamage = damage;
        lastHitSkill = skillId;
    }
};

// IMmoClientListener chuyen S2C_SkillResult sang CombatClient (nhu viewer lam).
struct CombatMmoListener final : IMmoClientListener {
    CombatClient* combat = nullptr;
    void onSkillResult(const proto::S2C_SkillResult& r) override {
        if (combat) combat->onSkillResult(r, net::nowMs());
    }
};

} // namespace

TEST_CASE("framework: CombatClient + DevServer: target gan nhat, cast -> hit 11, cooldown cuc bo, ngoai tam, cooldown server") {
    SkillTable table;
    SkillTable::defaults(table);
    REQUIRE(table.find(1));
    REQUIRE(table.find(3));
    CHECK(table.find(3)->range == doctest::Approx(12.0f));

    DevServer server;
    DevServerConfig sc;
    sc.port = 0;
    sc.tcp = false;
    sc.bots = 4;
    sc.botRadius = 10.0f;
    sc.botSpeed = 0.0f; // bot dung yen de do khoang cach on dinh
    sc.botIdleSec = 100.0f;
    sc.spawnSpread = 0.5f;
    sc.skills = &table;
    sc.seed = 11;
    REQUIRE(server.start(sc));

    net::NetSystem net;
    net::NetConfig nc;
    nc.useThread = false;
    nc.fallbackTcp = false;
    REQUIRE(net.init(nc));
    RecListener rl;
    CombatMmoListener ml;
    MmoClient mmo;
    MmoClientConfig mc;
    mc.host = "127.0.0.1";
    mc.port = server.udpPort();
    mc.account = "fighter";
    mc.reconnectAttempts = 0;
    REQUIRE(mmo.init(net, mc, &rl, &ml));
    CombatRec cr;
    CombatClient combat;
    combat.init(mmo, table, &cr);
    ml.combat = &combat;
    CHECK(combat.isInitialized());
    CHECK(combat.skills().skills.size() == 3);
    // chua vao zone -> NotInZone, dem rejectedLocal
    CHECK(combat.cast(1, net::nowMs()) == CastReject::NotInZone);
    CHECK(cr.lastReject == CastReject::NotInZone);
    CHECK(combat.stats().rejectedLocal == 1);

    REQUIRE(mmo.connect());
    REQUIRE(pumpUntil(server, net, mmo, 4000, [&] { return mmo.replication().count() == 5; }));
    const float3 ownPos = mmo.replication().own()->pos;
    // target: cycleTarget lan dau = bot gan nhat
    u32 nearest = 0;
    f32 bestD = 1e9f;
    mmo.replication().forEach([&](ReplicatedEntity& e) {
        if (e.own) return;
        const f32 d = distance(e.pos, ownPos);
        if (d < bestD) {
            bestD = d;
            nearest = e.netId;
        }
    });
    REQUIRE(nearest != 0);
    CHECK(combat.nearestTarget(ownPos, 40.0f) == nearest);
    CHECK(combat.cycleTarget(ownPos, 40.0f) == nearest);
    CHECK(combat.target() == nearest);
    CHECK(cr.targets == 1);
    CHECK(cr.lastTarget == nearest);
    // cycle tiep -> bot khac (4 bot); vong 4 lan ve bot dau
    const u32 second = combat.cycleTarget(ownPos, 40.0f);
    CHECK(second != nearest);
    combat.cycleTarget(ownPos, 40.0f);
    combat.cycleTarget(ownPos, 40.0f);
    CHECK(combat.cycleTarget(ownPos, 40.0f) == nearest);
    // ngoai tam cycle (0,5 m) -> bo muc tieu
    CHECK(combat.cycleTarget(ownPos, 0.0f) == 0);
    CHECK(combat.target() == 0);
    combat.setTarget(nearest);
    // dua muc tieu ve 3 m truoc mat de chac trong tam
    REQUIRE(server.teleport(nearest, server.findEntity(mmo.ownNetId())->pos + float3(3.0f, 0.0f, 0.0f)));
    pumpUntil(server, net, mmo, 250, [&] { return distance(mmo.replication().find(nearest)->pos, ownPos) < 4.0f; });
    // cast 1 -> server tra hit, damage 10 + 1 % 7 = 11
    u64 now = net::nowMs();
    CHECK(combat.cast(1, now) == CastReject::None);
    CHECK(cr.casts == 1);
    CHECK(cr.lastCastSkill == 1);
    CHECK(combat.cooldownLeftMs(1, now) == 1000);
    CHECK(combat.cooldownLeftMs(1, now + 400) == 600);
    CHECK(combat.cooldownLeftMs(2, now) == 0);
    CHECK(combat.stats().pending == 1);
    REQUIRE(pumpUntil(server, net, mmo, 2000, [&] { return cr.hits >= 1; }));
    CHECK(cr.lastHitTarget == nearest);
    CHECK(cr.lastDamage == 11);
    CHECK(cr.lastHitSkill == 1);
    CHECK(combat.stats().hits == 1);
    CHECK(combat.stats().damageDealt == 11);
    CHECK(combat.stats().pending == 0);
    CHECK(combat.stats().lastResultMs < 1500);
    // cooldown cuc bo -> tu choi ngay, khong gui
    const u32 castsBefore = combat.stats().casts;
    CHECK(combat.cast(1, net::nowMs()) == CastReject::Cooldown);
    CHECK(combat.stats().casts == castsBefore);
    CHECK(cr.lastReject == CastReject::Cooldown);
    // skill 2 (castMs 300): dang cast -> skill khac bi Casting
    now = net::nowMs();
    CHECK(combat.cast(2, now) == CastReject::None);
    CHECK(combat.casting(now + 100));
    CHECK_FALSE(combat.casting(now + 400));
    CHECK(combat.cast(3, now + 100) == CastReject::Casting);
    REQUIRE(pumpUntil(server, net, mmo, 2000, [&] { return cr.hits >= 2; }));
    CHECK(cr.lastDamage == 12);
    REQUIRE(pumpUntil(server, net, mmo, 1000, [&] { return !combat.casting(net::nowMs()); })); // het 300 ms niem
    // ngoai tam: muc tieu 13 m -> skill 3 (tam 12) bi OutOfRange cuc bo
    REQUIRE(server.teleport(nearest, server.findEntity(mmo.ownNetId())->pos + float3(13.0f, 0.0f, 0.0f)));
    REQUIRE(pumpUntil(server, net, mmo, 2000, [&] { return distance(mmo.replication().find(nearest)->pos, ownPos) > 12.5f; }));
    CHECK(combat.cast(3, net::nowMs()) == CastReject::OutOfRange);
    CHECK(cr.lastReject == CastReject::OutOfRange);
    // khong target -> NoTarget
    combat.clearTarget();
    CHECK(combat.cast(3, net::nowMs()) == CastReject::NoTarget);
    combat.setTarget(nearest);
    // cooldown server: gui tho 2 lan skill 3 lien tiep (bo qua kiem tra cuc bo) -> lan 2 result 2 -> ServerCooldown
    REQUIRE(server.teleport(nearest, server.findEntity(mmo.ownNetId())->pos + float3(3.0f, 0.0f, 0.0f)));
    pumpUntil(server, net, mmo, 250, [&] { return false; });
    const u32 rejServerBefore = combat.stats().rejectedServer;
    CHECK(mmo.sendCastSkill(3, nearest, float3(0, 0, 0)));
    CHECK(mmo.sendCastSkill(3, nearest, float3(0, 0, 0)));
    REQUIRE(pumpUntil(server, net, mmo, 2000, [&] { return combat.stats().rejectedServer > rejServerBefore; }));
    CHECK(cr.lastReject == CastReject::ServerCooldown);
    CHECK(server.stats().skillsRejected >= 1);
    CHECK(cr.hits == 3);
    // muc tieu bien mat (AOI) -> update bo target
    REQUIRE(server.teleport(nearest, float3(1000.0f, 0.0f, 1000.0f)));
    REQUIRE(pumpUntil(server, net, mmo, 2000, [&] {
        combat.update(net::nowMs());
        return combat.target() == 0;
    }));
    CHECK(std::strcmp(castRejectName(CastReject::ServerCooldown), "server: cooldown") == 0);
    combat.shutdown();
    CHECK_FALSE(combat.isInitialized());
    mmo.disconnect();
    mmo.shutdown();
    net.shutdown();
    server.stop();
}

TEST_CASE("framework: glue Luau te.net / te.combat (khong ket noi): define, skills, cast tu choi, state Idle") {
    MmoClient mmo;
    CombatClient combat;
    SkillTable table; // rong -> define tu Luau
    // CombatClient can MmoClient de init; khong connect -> state Idle
    net::NetSystem net;
    net::NetConfig nc;
    nc.useThread = false;
    REQUIRE(net.init(nc));
    MmoClientConfig mc;
    mc.host = "127.0.0.1";
    mc.port = 1;
    mc.autoConnect = false;
    REQUIRE(mmo.init(net, mc, nullptr, nullptr));
    combat.init(mmo, table, nullptr);
    LuauNetContext ctx{&mmo, &combat};

    script::ScriptSystem sys;
    script::ScriptConfig cfg;
    cfg.registerExtra = registerLuauNetExtra;
    cfg.registerExtraUser = &ctx;
    REQUIRE(sys.init(cfg));
    combat.attachScript(&sys);
    const script::ModuleHandle m = sys.runSource("combat_glue", R"(
        assert(te.net and te.combat, "thieu te.net/te.combat")
        assert(te.net.state() == "Idle", "state " .. tostring(te.net.state()))
        assert(te.net.ownId() == 0)
        assert(te.net.rtt() == 0)
        assert(#te.net.entities() == 0)
        assert(te.net.position(5) == nil)
        assert(te.net.chat("x", 0) == false)
        local n = te.combat.define({
            { id = 7, name = "Thu", cooldownMs = 500, range = 9, castMs = 100, baseDamage = 3, vfxCast = "vfx/a", vfxHit = "vfx/b" },
            { id = 8, name = "Hai" },
        })
        assert(n == 2, "define " .. tostring(n))
        local sk = te.combat.skills()
        assert(#sk == 2, "skills " .. #sk)
        local s7 = te.combat.skill(7)
        assert(s7 and s7.name == "Thu" and s7.range == 9 and s7.cooldownMs == 500 and s7.vfxHit == "vfx/b", "skill 7")
        local s8 = te.combat.skill(8)
        assert(s8.cooldownMs == 1000 and s8.range == 15, "mac dinh")
        assert(te.combat.skill(9) == nil)
        rejected = 0
        te.on("combat:reject", function(id, why) rejected += 1; lastWhy = why end)
        local ok, why = te.combat.cast(9)
        assert(ok == false and why == "chua vao zone", tostring(why))
        assert(te.combat.target() == 0)
        te.combat.setTarget(3)
        assert(te.combat.target() == 3)
        assert(te.combat.cycleTarget(40) == 0)
        assert(te.combat.cooldown(7) == 0)
        got = nil
        te.on("net:chat", function(from, text, ch) got = from .. "|" .. text .. "|" .. tostring(ch) end)
        function checkReject() assert(rejected >= 1, "hook reject " .. tostring(rejected)) end
        function checkGot() assert(got == "anh|hello|2", tostring(got)) end
    )");
    REQUIRE(m.isValid());
    CHECK(sys.stats().errors == 0);
    // bang ky nang phia C++ da doi theo define
    CHECK(combat.skills().skills.size() == 2);
    REQUIRE(combat.skills().find(7));
    CHECK(std::strcmp(combat.skills().find(7)->vfxCast, "vfx/a") == 0);
    CHECK(combat.skills().find(7)->baseDamage == 3);
    // hook combat:reject tu C++ -> Luau
    CHECK(combat.cast(7, net::nowMs()) == CastReject::NotInZone);
    CHECK(sys.callFunction(m, "checkReject")); // module co env rieng -> kiem tra trong chinh module
    // emitArgs: chuoi + so sang Luau
    const script::ScriptArg args[3] = {script::ScriptArg::string("anh"), script::ScriptArg::string("hello"), script::ScriptArg::num(2)};
    CHECK(sys.emitArgs("net:chat", Span<const script::ScriptArg>(args, 3)) == 1);
    CHECK(sys.callFunction(m, "checkGot"));
    CHECK(sys.stats().errors == 0);
    combat.shutdown();
    sys.shutdown();
    mmo.shutdown();
    net.shutdown();
}

TEST_CASE("framework: placements parse/write round-trip, dong hong bo qua") {
    const char* text = "# binh luan\nteplace 1 008_SZ\nscenes/npc_10yingwei -66.5 50 52.25 1.5708 1.2 linh_1\nscenes/tree 1 2 3\nhong\n"
                       "scenes/rock 4 5 6 0 0.5\n";
    PlacementTable t;
    REQUIRE(t.parse(Span<const u8>(reinterpret_cast<const u8*>(text), std::strlen(text))));
    CHECK(std::strcmp(t.zone, "008_SZ") == 0);
    REQUIRE(t.items.size() == 3);
    CHECK(t.skipped == 1);
    CHECK(std::strcmp(t.items[0].scene, "scenes/npc_10yingwei") == 0);
    CHECK(std::strcmp(t.items[0].name, "linh_1") == 0);
    CHECK(t.items[0].pos.y == doctest::Approx(50.0f));
    CHECK(t.items[0].yaw == doctest::Approx(1.5708f));
    CHECK(t.items[0].scale == doctest::Approx(1.2f));
    CHECK(t.items[0].sceneId() == resource::makeAssetId("scenes/npc_10yingwei"));
    CHECK(t.items[1].yaw == 0.0f);
    CHECK(t.items[1].scale == 1.0f);
    CHECK(t.items[1].name[0] == '\0');
    CHECK(t.items[2].scale == doctest::Approx(0.5f));
    Vector<u8> out;
    t.write(out);
    PlacementTable t2;
    REQUIRE(t2.parse(out.span()));
    CHECK(t2.items.size() == 3);
    CHECK(t2.skipped == 0);
    CHECK(std::strcmp(t2.zone, "008_SZ") == 0);
    CHECK(t2.items[0].pos.x == doctest::Approx(-66.5f));
    CHECK(std::strcmp(t2.items[0].name, "linh_1") == 0);
    // header sai -> false
    PlacementTable bad;
    const char* badText = "placements 2\n";
    CHECK_FALSE(bad.parse(Span<const u8>(reinterpret_cast<const u8*>(badText), std::strlen(badText))));
    // file
    char path[512];
    std::snprintf(path, sizeof(path), "%s/te_test_placements.txt", TE_TEST_BINARY_DIR);
    REQUIRE(t.save(path));
    PlacementTable t3;
    REQUIRE(t3.load(path));
    CHECK(t3.items.size() == 3);
    std::remove(path);
}

TEST_CASE("framework: remote editor <-> thiet bi qua TCP localhost: hello/stat/log, cvar/goto/script, ok/err, mat ket noi") {
    RemoteCommand rc;
    Vector<u8> frame;
    remoteFrame("script demo.luau", Span<const u8>(reinterpret_cast<const u8*>("return 1"), 8), frame);
    CHECK(frame.size() == 2 + 16 + 1 + 8);
    CHECK(remoteParse(Span<const u8>(frame.data() + 2, frame.size() - 2), rc));
    CHECK(std::strcmp(rc.cmd, "script") == 0);
    CHECK(std::strcmp(rc.args, "demo.luau") == 0);
    CHECK(rc.payload.size() == 8);
    CHECK(remoteParse(Span<const u8>(reinterpret_cast<const u8*>("ping"), 4), rc));
    CHECK(std::strcmp(rc.cmd, "ping") == 0);
    CHECK(rc.args[0] == '\0');
    CHECK_FALSE(remoteParse(Span<const u8>(), rc));

    RemoteServer server;
    REQUIRE(server.start(0));
    REQUIRE(server.port() != 0);
    struct LogRec {
        u32 lines = 0;
        std::string last;
    } lr;
    server.setLogSink([](void* u, u32, const char* line) {
        auto* r = static_cast<LogRec*>(u);
        ++r->lines;
        r->last = line;
    }, &lr);
    RemoteClient client;
    REQUIRE(client.connect("127.0.0.1", server.port(), "redmi", "android", 200));
    CHECK(client.enabled());
    auto pumpBoth = [&](u32 maxMs, auto&& cond) {
        const u64 start = net::nowMs();
        while (net::nowMs() - start < maxMs) {
            const u64 now = net::nowMs();
            client.update(now);
            server.update(now);
            if (cond()) return true;
            platform::sleepMs(2);
        }
        return cond();
    };
    REQUIRE(pumpBoth(3000, [&] { return client.connected() && server.peerCount() == 1 && std::strcmp(server.peer(0)->name, "redmi") == 0; }));
    CHECK(std::strcmp(server.peer(0)->platform, "android") == 0);
    CHECK(client.reconnects() == 1);
    const u32 peerId = server.peer(0)->id;
    // stat + log tu thiet bi
    CHECK(client.sendStat("ms=16.7 fps=60 ent=85"));
    CHECK(client.sendLog("WARN", "nhiet do cao"));
    REQUIRE(pumpBoth(2000, [&] { return server.peer(0)->stats >= 1 && server.peer(0)->logs >= 1; }));
    CHECK(std::strcmp(server.peer(0)->lastStat, "ms=16.7 fps=60 ent=85") == 0);
    CHECK(lr.lines == 1);
    CHECK(lr.last == "WARN nhiet do cao");
    // lenh tu editor: cvar / goto / script (payload) / ping; thiet bi tra ok / err
    CHECK(server.send(peerId, "cvar r.renderScale 0.75"));
    CHECK(server.send(peerId, "goto 1 2 3"));
    const char* src = "te.log('xin chao')";
    CHECK(server.send(peerId, "script hello.luau", Span<const u8>(reinterpret_cast<const u8*>(src), std::strlen(src))));
    CHECK(server.broadcast("ping") == 1);
    u32 got = 0;
    std::string cmds;
    REQUIRE(pumpBoth(2000, [&] {
        RemoteCommand c;
        while (client.poll(c)) {
            ++got;
            cmds += c.cmd;
            cmds += ';';
            if (std::strcmp(c.cmd, "cvar") == 0) {
                CHECK(std::strcmp(c.args, "r.renderScale 0.75") == 0);
                client.sendOk("cvar");
            } else if (std::strcmp(c.cmd, "goto") == 0) {
                CHECK(std::strcmp(c.args, "1 2 3") == 0);
                client.sendErr("goto", "khong co nguoi choi");
            } else if (std::strcmp(c.cmd, "script") == 0) {
                CHECK(std::strcmp(c.args, "hello.luau") == 0);
                CHECK(c.payload.size() == std::strlen(src));
                CHECK(std::memcmp(c.payload.data(), src, c.payload.size()) == 0);
                client.sendOk("script");
            }
        }
        return got >= 4;
    }));
    CHECK(cmds == "cvar;goto;script;ping;");
    CHECK(client.commandsReceived() == 4);
    REQUIRE(pumpBoth(2000, [&] { return server.peer(0)->acks >= 2 && server.peer(0)->errors >= 1; }));
    CHECK(std::strcmp(server.peer(0)->lastLog, "goto khong co nguoi choi") == 0);
    CHECK(server.framesIn() >= 6); // hello + stat + log + ok cvar + err goto + ok script
    CHECK(server.framesOut() == 4);
    // payload qua lon -> tu choi
    Vector<u8> big;
    big.resize(kRemoteMaxPayload + 1);
    CHECK_FALSE(server.send(peerId, "script big", big.span()));
    // server dung -> client ve Waiting, server bat lai -> client tu noi lai
    server.stop();
    CHECK(server.peerCount() == 0);
    REQUIRE(pumpBoth(2000, [&] { return !client.connected(); }));
    CHECK(client.enabled());
    const u16 oldPort = 0;
    TE_UNUSED(oldPort);
    client.disconnect();
    CHECK_FALSE(client.enabled());
    // lenh toi peer khong ton tai
    CHECK_FALSE(server.send(99, "ping"));
}

TEST_CASE("framework: DevServer pho ban: doi zone -> instance rieng + boss, AOI tach zone, boss can, giet boss -> chat he thong, ve thanh") {
    DevServer server;
    DevServerConfig sc;
    sc.port = 0;
    sc.tcp = false;
    sc.bots = 3;
    sc.botRadius = 5.0f;
    sc.aoiRadius = 50.0f;
    sc.spawnSpread = 1.0f;
    sc.tickHz = 20;
    sc.seed = 5;
    sc.dungeonZoneId = 2;
    sc.dungeonSpawnPos = float3(500.0f, 0.0f, 500.0f);
    sc.bossHp = 30;
    sc.bossOffset = 2.0f; // trong tam can (3 m) -> boss can ngay
    sc.bossAttackSec = 0.2f;
    sc.bossDamage = 5;
    REQUIRE(server.start(sc));
    CHECK(server.entityCount() == 3);

    net::NetSystem net;
    net::NetConfig nc;
    nc.useThread = false;
    nc.fallbackTcp = false;
    nc.session.heartbeatMs = 100;
    REQUIRE(net.init(nc));
    RecListener rl;
    MmoListener ml;
    MmoClient mmo;
    MmoClientConfig mc;
    mc.host = "127.0.0.1";
    mc.port = server.udpPort();
    mc.account = "dungeon";
    mc.reconnectAttempts = 0;
    REQUIRE(mmo.init(net, mc, &rl, &ml));
    REQUIRE(mmo.connect());
    REQUIRE(pumpUntil(server, net, mmo, 4000, [&] { return mmo.inZone(); }));
    CHECK(ml.zone.zoneId == 1);
    CHECK(mmo.zoneId() == 1);
    REQUIRE(pumpUntil(server, net, mmo, 3000, [&] { return mmo.replication().count() == 4; })); // 3 bot + minh

    // vao pho ban: ZoneReady zone 2 tai diem spawn pho ban, replication reset (despawn 4) roi spawn minh + boss
    REQUIRE(mmo.enterZone(2));
    CHECK(mmo.stage() == MmoStage::EnteringZone);
    REQUIRE(pumpUntil(server, net, mmo, 3000, [&] { return mmo.inZone() && ml.zoneReady == 2; }));
    CHECK(ml.zone.zoneId == 2);
    CHECK(mmo.zoneId() == 2);
    CHECK(ml.zone.spawnPos.x == doctest::Approx(500.0f));
    CHECK(ml.zone.spawnPos.z == doctest::Approx(500.0f));
    CHECK(server.stats().dungeons == 1);
    CHECK(server.stats().zoneChanges == 1);
    REQUIRE(pumpUntil(server, net, mmo, 3000, [&] { return mmo.replication().count() == 2; }));
    CHECK(rl.despawns >= 4);
    const ReplicatedEntity* boss = nullptr;
    mmo.replication().forEach([&](ReplicatedEntity& e) {
        if (!e.own) boss = &e;
    });
    REQUIRE(boss != nullptr);
    CHECK(boss->kind == static_cast<u8>(proto::EntityKind::Boss));
    CHECK(boss->templateId == 2);
    CHECK(boss->hpMax == 30);
    CHECK(std::strcmp(boss->name, "Động Quật Long") == 0);
    const u32 bossId = boss->netId;
    // bot thanh khong vao AOI pho ban du grid chung (zone khac)
    pumpUntil(server, net, mmo, 300, [&] { return false; });
    CHECK(mmo.replication().count() == 2);
    // boss can: hp minh giam, S2C_SkillResult caster = boss
    REQUIRE(pumpUntil(server, net, mmo, 3000, [&] { return mmo.replication().own() && mmo.replication().own()->hp < 100; }));
    CHECK(server.stats().bossHits >= 1);
    CHECK(ml.skills >= 1);
    CHECK(ml.lastSkill.casterNetId == bossId);
    // danh boss (3 ky nang mac dinh luan phien de khong vuong cooldown): 30 hp -> 3 don
    for (int i = 0; i < 12 && server.stats().bossKills == 0; ++i) {
        mmo.sendCastSkill(static_cast<u32>(i % 3) + 1u, bossId, float3(0, 0, 0));
        pumpUntil(server, net, mmo, 350, [&] { return server.stats().bossKills == 1; });
    }
    CHECK(server.stats().bossKills == 1);
    REQUIRE(pumpUntil(server, net, mmo, 2000, [&] { return ml.chats >= 1 && mmo.replication().count() == 1; }));
    CHECK(ml.lastFrom == "Hệ thống");
    CHECK(ml.lastText.find("Phó bản hoàn thành") != std::string::npos);
    CHECK(server.stats().dungeons == 1); // instance con mo (da pha) den khi ve thanh
    // ve thanh: zone 1, instance huy, bot spawn lai
    REQUIRE(mmo.enterZone(1));
    REQUIRE(pumpUntil(server, net, mmo, 3000, [&] { return mmo.inZone() && ml.zoneReady == 3; }));
    CHECK(ml.zone.zoneId == 1);
    CHECK(server.stats().dungeons == 0);
    REQUIRE(pumpUntil(server, net, mmo, 3000, [&] { return mmo.replication().count() == 4; }));
    CHECK(mmo.replication().own()->hp == 100);
    // vao lai: boss moi
    REQUIRE(mmo.enterZone(2));
    REQUIRE(pumpUntil(server, net, mmo, 3000, [&] { return mmo.inZone() && ml.zoneReady == 4; }));
    REQUIRE(pumpUntil(server, net, mmo, 3000, [&] { return mmo.replication().count() == 2; }));
    CHECK(server.stats().dungeons == 1);
    CHECK(server.entityCount() == 5); // 3 bot + minh + boss
    // ngat trong pho ban: instance + boss huy
    mmo.disconnect();
    REQUIRE(pumpUntil(server, net, mmo, 3000, [&] { return server.stats().peers == 0; }));
    CHECK(server.stats().dungeons == 0);
    CHECK(server.entityCount() == 3);
    mmo.shutdown();
    net.shutdown();
    server.stop();
}
