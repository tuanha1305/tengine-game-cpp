#pragma once
// Replication client (docs/02 §4.13, roadmap 70): entity theo net id, bo dem snapshot 100-200 ms -> noi suy giua 2 mau
// (ngoai suy toi da `maxExtrapolationMs` khi thieu goi), du doan nhan vat minh + doi chieu (reconciliation) theo
// `ackInputTick` cua server, AOI enter/leave qua S2C_EntitySpawn / S2C_Snapshot.removed. Khong phu thuoc world/: app
// (IReplicationListener) tao/huy/di chuyen entity that; framework chi giu trang thai mang + noi suy.
#include <te/core/containers/hash_map.h>
#include <te/core/containers/vector.h>
#include <te/core/math/all.h>

#include <game/protocol/gen/protocol.h>

namespace te::framework {

struct ReplicationConfig {
    u32 tickHz = 20;               // tick server (S2C_Snapshot.tick)
    u32 interpBufferMs = 150;      // render tre sau server bay nhieu
    u32 maxExtrapolationMs = 200;  // thieu snapshot -> ngoai suy theo van toc toi da bay nhieu, roi dung
    f32 correctionThreshold = 0.5f; // m: lech du doan vs server -> onOwnCorrection
    f32 snapThreshold = 4.0f;       // m: lech lon -> snap (khong lam muot)
    u32 maxInputHistory = 128;      // input chua duoc ack giu lai de doi chieu
};

struct EntitySample {
    u32 tick = 0;
    float3 pos{0, 0, 0};
    f32 yaw = 0.0f;
    u16 anim = 0;
    u8 flags = 0;
    i32 hp = 0;
};

struct ReplicatedEntity {
    static constexpr u32 kSamples = 8;
    static constexpr usize kNameMax = 32;

    u32 netId = 0;
    u8 kind = 0;          // proto::EntityKind
    u32 templateId = 0;
    char name[kNameMax] = {};
    i32 hpMax = 0;
    bool own = false;
    u32 entity = ~0u;     // app dat (vd entt handle); framework khong dung
    void* user = nullptr; // app dat

    // Trang thai hien thi (sau update()): noi suy/ngoai suy; own = trang thai server moi nhat (app tu du doan)
    float3 pos{0, 0, 0};
    f32 yaw = 0.0f;
    f32 speed = 0.0f;     // m/s uoc tu 2 mau (Locomotion idle/walk/run)
    u16 anim = 0;
    u8 flags = 0;
    i32 hp = 0;
    bool extrapolating = false;
    u32 latestTick = 0;   // tick mau moi nhat
    u64 latestMs = 0;     // luc nhan mau moi nhat (local)

    EntitySample samples[kSamples]; // ring: cu nhat tai head
    u32 sampleCount = 0;
    u32 sampleHead = 0;
    const EntitySample& sampleAt(u32 i) const noexcept { return samples[(sampleHead + i) % kSamples]; }
    const EntitySample* latest() const noexcept { return sampleCount ? &sampleAt(sampleCount - 1) : nullptr; }
    void pushSample(const EntitySample& s) noexcept;
};

class IReplicationListener {
public:
    virtual ~IReplicationListener() = default;
    // Entity vao AOI (hoac chinh minh). App tao entity that, dat e.entity/e.user. spawn.pos/yaw = vi tri ban dau.
    virtual void onSpawn(ReplicatedEntity& e, const proto::EntitySpawn& spawn) = 0;
    // Roi AOI / bi huy / reset. App huy entity that; e khong con hop le sau khi tra ve.
    virtual void onDespawn(ReplicatedEntity& e) = 0;
    // Moi update(): trang thai noi suy moi (pos/yaw/speed/anim/hp). Own: moi snapshot (hp/anim; pos la cua server).
    virtual void onState(ReplicatedEntity& e) = 0;
    // Du doan lech server > correctionThreshold: app dich nhan vat minh them `delta` (snap = dat thang, khong muot).
    virtual void onOwnCorrection(ReplicatedEntity& own, float3 delta, bool snap) {
        TE_UNUSED(own);
        TE_UNUSED(delta);
        TE_UNUSED(snap);
    }
    virtual void onHpChanged(ReplicatedEntity& e, i32 oldHp) {
        TE_UNUSED(e);
        TE_UNUSED(oldHp);
    }
};

struct ReplicationStats {
    u32 entities = 0;
    u64 snapshots = 0, spawnMessages = 0, spawns = 0, despawns = 0, statesApplied = 0;
    u64 staleSamples = 0;       // mau tick <= mau da co (den tre/trung) -> bo
    u64 unknownStates = 0;      // state cho net id chua spawn
    u32 corrections = 0, snaps = 0;
    f32 lastCorrectionM = 0.0f;
    u64 extrapolations = 0;     // lan update phai ngoai suy (it nhat 1 entity)
    u64 holds = 0;              // qua maxExtrapolation -> dung
    u32 inputsPending = 0;
    u32 latestTick = 0;
    f32 renderTick = 0.0f;      // tick dang hien thi (debug)
    f32 tickOffsetMs = 0.0f;    // uoc: (tick * tickMs) - localMs
};

class ReplicationClient {
public:
    TE_API ReplicationClient();
    TE_API ~ReplicationClient();
    TE_NONCOPYABLE(ReplicationClient);

    TE_API void init(const ReplicationConfig& cfg, IReplicationListener* listener);
    // Huy het entity (goi onDespawn tung cai neu notify), quen input + dong ho. Dung khi doi zone/ket noi lai.
    TE_API void reset(bool notify = true);
    void setOwnNetId(u32 id) noexcept { m_ownNetId = id; }
    u32 ownNetId() const noexcept { return m_ownNetId; }

    TE_API void onSpawn(const proto::S2C_EntitySpawn& msg, u64 nowMs);
    TE_API void onSnapshot(const proto::S2C_Snapshot& msg, u64 nowMs);
    // Du doan: ket qua di chuyen cuc bo tai input `tick` (sau khi gui C2S_MoveInput cung tick).
    TE_API void recordInput(u32 tick, float3 predictedPos, f32 yaw, u8 flags);
    // Moi frame: noi suy -> onState cho entity khong phai minh.
    TE_API void update(u64 nowMs);

    TE_API ReplicatedEntity* find(u32 netId) noexcept;
    TE_API const ReplicatedEntity* find(u32 netId) const noexcept;
    ReplicatedEntity* own() noexcept { return m_ownNetId ? find(m_ownNetId) : nullptr; }
    template <typename F>
    void forEach(F&& fn) {
        m_entities.forEach([&](const u32&, ReplicatedEntity*& e) { fn(*e); });
    }
    u32 count() const noexcept { return m_entities.size(); }
    u32 latestTick() const noexcept { return m_latestTick; }
    TE_API f32 renderTick(u64 nowMs) const noexcept; // tick (le) dang hien thi
    const ReplicationStats& stats() const noexcept { return m_stats; }
    const ReplicationConfig& config() const noexcept { return m_cfg; }

private:
    struct InputRecord {
        u32 tick = 0;
        float3 pos{0, 0, 0};
        f32 yaw = 0.0f;
        u8 flags = 0;
    };
    f32 tickMs() const noexcept { return 1000.0f / static_cast<f32>(m_cfg.tickHz ? m_cfg.tickHz : 20u); }
    ReplicatedEntity& spawnEntity(const proto::EntitySpawn& s, u32 tick, u64 nowMs);
    void despawnEntity(u32 netId);
    void applyState(ReplicatedEntity& e, const proto::EntityState& s, u32 tick, u64 nowMs);
    void reconcile(ReplicatedEntity& own, const proto::EntityState& s, u32 ackInputTick);
    void observeTick(u32 tick, u64 nowMs);
    void interpolate(ReplicatedEntity& e, f32 renderTick, u64 nowMs);

    ReplicationConfig m_cfg;
    IReplicationListener* m_listener = nullptr;
    HashMap<u32, ReplicatedEntity*> m_entities; // con tro on dinh (app giu qua onSpawn..onDespawn)
    Vector<InputRecord> m_inputs;
    u32 m_ownNetId = 0;
    u32 m_latestTick = 0;
    bool m_clockValid = false;
    f64 m_tickOffsetMs = 0.0; // tick * tickMs - nowMs
    ReplicationStats m_stats;
};

// Goc lech ngan nhat a -> b trong [-pi, pi].
TE_API f32 wrapAngle(f32 a) noexcept;
TE_API f32 lerpAngle(f32 a, f32 b, f32 t) noexcept;

} // namespace te::framework
