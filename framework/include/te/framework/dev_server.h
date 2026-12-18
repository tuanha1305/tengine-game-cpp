#pragma once
// Server dev toi gian (roadmap 70 "server dev toi gian"): tren net::NetServer, xu ly protocol tengine.tep server-authoritative:
// Login (moi account deu dang nhap duoc) -> EnterZone (spawn Player) -> MoveInput (kep toc do, bam nen neu co WorldSystem) ->
// AOI theo SpatialGrid (S2C_EntitySpawn khi vao, S2C_Snapshot.removed khi ra, hysteresis) -> S2C_Snapshot moi tick (toan bo
// trang thai entity trong AOI, ackInputTick de client doi chieu). Bot lang thang de test tai. CastSkill/Chat don gian de
// combat loop (roadmap 71) co server tra loi. Chay trong thread goi update(); 1 zone, khong luu tru.
#include <te/core/containers/hash_map.h>
#include <te/core/containers/vector.h>
#include <te/core/math/all.h>
#include <te/framework/combat.h>
#include <te/net/server.h>
#include <te/world/spatial_grid.h>

#include <game/protocol/gen/protocol.h>

namespace te::world {
class WorldSystem;
}

namespace te::framework {

struct DevServerConfig {
    u16 port = 7777;          // 0 = he chon (test)
    bool kcp = true;
    bool tcp = true;
    bool ipv6 = false;
    net::SessionConfig session;
    u32 maxPeers = 256;
    u32 tickHz = 20;
    u32 zoneId = 1;
    f32 aoiRadius = 100.0f;      // vao AOI
    f32 aoiLeaveFactor = 1.1f;   // ra AOI khi > radius * factor (hysteresis)
    u32 bots = 0;
    f32 botSpeed = 2.5f;
    f32 botRadius = 30.0f;       // bot lang thang trong ban kinh nay quanh spawnPos
    f32 botIdleSec = 2.0f;
    u32 botTemplateId = 1;
    float3 spawnPos{0, 0, 0};
    f32 spawnSpread = 4.0f;      // nguoi choi spawn ngau nhien trong ban kinh nay
    f32 spawnYaw = 0.0f;
    f32 playerMaxSpeed = 6.0f;   // m/s; MoveInput vuot (x1,25) -> kep -> client correction
    i32 hpMax = 100;
    const SkillTable* skills = nullptr; // null/rong -> SkillTable::defaults (tam, cooldown, baseDamage; damage = baseDamage + id % 7)
    f32 skillRange = 15.0f;      // ky nang khong co trong bang: tam nay, damage skillDamage
    i32 skillDamage = 10;
    u16 minClientVersion = 1;
    u32 maxSpawnPerMessage = 64;
    u32 seed = 1;
    const world::WorldSystem* world = nullptr; // pickGround (collision zone) cho y cua bot/nguoi choi; null = giu y
    // Pho ban (roadmap 74): C2S_EnterZone(dungeonZoneId) khi dang trong zone -> instance rieng cho peer (boss + nguoi choi),
    // AOI tach theo (zone, instance); C2S_EnterZone(zoneId) = ve thanh (huy instance). dungeonZoneId = 0 tat.
    u32 dungeonZoneId = 2;
    float3 dungeonSpawnPos{0, 0, 0};
    f32 dungeonSpawnYaw = 0.0f;
    u32 bossTemplateId = 2;           // client: template 2 -> prefab boss (boss_dongkulong)
    const char* bossName = "Động Quật Long";
    i32 bossHp = 400;
    f32 bossOffset = 10.0f;           // boss dung cach diem spawn pho ban (m), phia truoc
    f32 bossAggroRadius = 18.0f;      // nguoi choi trong tam -> boss duoi
    f32 bossAttackRange = 3.0f;
    f32 bossSpeed = 2.5f;
    f32 bossAttackSec = 2.0f;         // moi lan can
    i32 bossDamage = 8;
    const world::WorldSystem* dungeonWorld = nullptr; // collision zone pho ban (bam y); null = giu y spawn
};

struct DevEntity {
    u32 netId = 0;
    u8 kind = 0;        // proto::EntityKind
    u32 templateId = 0;
    char name[32] = {};
    float3 pos{0, 0, 0};
    f32 yaw = 0.0f;
    u16 anim = 0;       // 0 idle, 1 walk, 2 run
    u8 flags = 0;
    i32 hp = 0, hpMax = 0;
    u32 peerId = 0;     // 0 = bot/NPC
    u32 zoneId = 0, instanceId = 0; // instanceId = peerId chu pho ban (0 = zone chung)
    // bot
    float3 target{0, 0, 0};
    f32 idleLeft = 0.0f;
    f32 speed = 0.0f;
    f32 attackLeft = 0.0f; // boss: dem nguoc lan can
    u32 kills = 0, deaths = 0;
    // cooldown server: skill id -> het han (toi da 8 ky nang theo doi)
    u32 cdSkill[8] = {};
    u64 cdUntilMs[8] = {};
};

struct DevServerStats {
    u32 peers = 0, players = 0, bots = 0, entities = 0;
    u64 ticks = 0, snapshotsSent = 0, spawnMessages = 0, inputs = 0, skills = 0, chats = 0;
    u64 aoiEnter = 0, aoiLeave = 0;
    u32 clampedInputs = 0, rejectedLogins = 0, decodeErrors = 0;
    u32 skillsRejected = 0; // ngoai tam / cooldown
    u32 dungeons = 0;       // pho ban dang mo
    u64 zoneChanges = 0, bossKills = 0, bossHits = 0;
    f32 lastTickMs = 0.0f, maxTickMs = 0.0f;
    u64 bytesIn = 0, bytesOut = 0; // tu NetServer
};

class DevServer {
public:
    TE_API DevServer();
    TE_API ~DevServer();
    TE_NONCOPYABLE(DevServer);

    TE_API bool start(const DevServerConfig& cfg);
    TE_API void stop();
    bool running() const noexcept { return m_running; }
    TE_API u16 udpPort() const;
    TE_API u16 tcpPort() const;

    // Goi deu (moi 5-10 ms): bom NetServer, xu ly message, chay tick khi den han.
    TE_API void update(u64 nowMs);
    // Chay 1 tick ngay (test).
    TE_API void tickNow(u64 nowMs);

    const DevServerStats& stats() const noexcept { return m_stats; }
    u32 tick() const noexcept { return m_tick; }
    TE_API const DevEntity* findEntity(u32 netId) const noexcept;
    TE_API DevEntity* findEntity(u32 netId) noexcept;
    TE_API u32 netIdOfPeer(u32 peerId) const noexcept;
    u32 entityCount() const noexcept { return m_entities.size(); }
    template <typename F>
    void forEachEntity(F&& fn) const {
        m_entities.forEach([&](const u32&, DevEntity* const& e) { fn(*e); });
    }
    // Dat vi tri entity (test AOI).
    TE_API bool teleport(u32 netId, float3 pos);
    const world::SpatialGrid& grid() const noexcept { return m_grid; }
    const DevServerConfig& config() const noexcept { return m_cfg; }

private:
    struct Peer {
        u32 peerId = 0;
        bool loggedIn = false;
        u64 characterId = 0;
        u32 netId = 0;
        u32 lastInputTick = 0;
        u64 lastInputMs = 0;
        char account[32] = {};
        u32 zoneId = 0, instanceId = 0;
        bool dungeonCleared = false;
        HashMap<u32, u8> interest; // net id dang trong AOI
    };
    void handleEvent(const net::ServerEvent& ev, u64 nowMs);
    void onLogin(Peer& p, Span<const u8> payload);
    void onEnterZone(Peer& p, Span<const u8> payload);
    void onMoveInput(Peer& p, Span<const u8> payload, u64 nowMs);
    void onCastSkill(Peer& p, Span<const u8> payload, u64 nowMs);
    void onChat(Peer& p, Span<const u8> payload);
    void removePeer(u32 peerId);
    void runTick(u64 nowMs);
    void updateBots(f32 dt);
    void updateBoss(DevEntity& boss, f32 dt);
    void enterDungeon(Peer& p);
    void leaveDungeon(Peer& p, bool toTown);
    void onBossKilled(DevEntity& boss, Peer* killer);
    void sendInterest(Peer& p);
    DevEntity& createEntity(u8 kind, u32 templateId, const char* name, float3 pos, f32 yaw, u32 peerId);
    void destroyEntity(u32 netId);
    void respawn(DevEntity& e);
    float3 snapGround(float3 p, u32 zoneId = 0) const;
    float3 randomAround(float3 c, f32 radius, u32 zoneId = 0);
    u32 rng() noexcept;
    f32 rng01() noexcept { return static_cast<f32>(rng() & 0xFFFFFF) / 16777216.0f; }
    template <class Msg>
    void sendTo(u32 peerId, const Msg& m);
    template <class Msg>
    void sendToInterested(u32 netId, const Msg& m);
    Peer* findPeer(u32 peerId) noexcept;

    net::NetServer m_server;
    DevServerConfig m_cfg;
    SkillTable m_skills;
    HashMap<u32, Peer*> m_peers;
    HashMap<u32, DevEntity*> m_entities;
    world::SpatialGrid m_grid{16.0f};
    Vector<u32> m_query;
    Vector<u32> m_scratch;
    Vector<u8> m_buf;
    u32 m_nextNetId = 1;
    u32 m_tick = 0;
    u64 m_nextTickMs = 0;
    u32 m_rng = 1;
    DevServerStats m_stats;
    bool m_running = false;
};

} // namespace te::framework
