#pragma once
// Game Framework: MMO client stack (docs/02 §4.13, roadmap 70). MmoClient = luong dang nhap tren NetSystem
// (connect -> C2S_Login -> C2S_EnterZone -> trong zone) + ReplicationClient (spawn/snapshot/du doan) + gui input/chat/skill
// + ket noi lai (backoff). MmoClientGame = IGame dung MmoClient voi engine.net(); game cu the ke thua va override
// IReplicationListener de tao entity that.
#include <te/framework/replication.h>
#include <te/net/net.h>
#include <te/runtime/engine.h>

namespace te::framework {

enum class MmoStage : u8 { Idle = 0, Connecting, LoggingIn, EnteringZone, InZone, Reconnecting, Failed };
TE_API const char* mmoStageName(MmoStage s) noexcept;

struct MmoClientConfig {
    const char* host = "127.0.0.1";
    u16 port = 7777;
    const char* account = "dev";
    const char* token = "";
    u16 clientVersion = 1;
    u32 zoneId = 1;
    u64 characterId = 0;          // 0 = lay tu S2C_LoginResult
    ReplicationConfig replication;
    u32 loginTimeoutMs = 5000;    // cho S2C_LoginResult / S2C_ZoneReady
    u32 reconnectAttempts = 3;    // mat ket noi trong zone -> thu lai bay nhieu lan (0 = khong)
    u32 reconnectBackoffMs = 1000; // nhan doi moi lan, tran 8 s
    bool autoConnect = false;     // MmoClientGame: connect ngay trong onInit
};

class IMmoClientListener {
public:
    virtual ~IMmoClientListener() = default;
    virtual void onStage(MmoStage from, MmoStage to) {
        TE_UNUSED(from);
        TE_UNUSED(to);
    }
    virtual void onLoginResult(const proto::S2C_LoginResult& r) { TE_UNUSED(r); }
    virtual void onZoneReady(const proto::S2C_ZoneReady& z) { TE_UNUSED(z); }
    virtual void onChat(const proto::S2C_Chat& c) { TE_UNUSED(c); }
    virtual void onSkillResult(const proto::S2C_SkillResult& r) { TE_UNUSED(r); }
    // Message id khong thuoc framework (game tu dinh nghia).
    virtual void onMessage(u16 id, Span<const u8> payload) {
        TE_UNUSED(id);
        TE_UNUSED(payload);
    }
};

struct MmoClientStats {
    MmoStage stage = MmoStage::Idle;
    u32 attempts = 0;          // lan connect (ca reconnect)
    u32 reconnects = 0;
    u32 connectMs = 0;         // connect() -> NetState::Connected
    u32 loginMs = 0;           // connect() -> S2C_LoginResult
    u32 zoneMs = 0;            // connect() -> S2C_ZoneReady
    u32 rttMs = 0;             // tu NetSystem
    u64 messagesIn = 0, messagesOut = 0;
    u64 snapshots = 0, inputsSent = 0;
    u32 unknownMessages = 0;
    u32 decodeErrors = 0;
};

class MmoClient {
public:
    MmoClient() = default;
    TE_API ~MmoClient();
    TE_NONCOPYABLE(MmoClient);

    // net da init (chu so huu goi net.update moi frame). replication bat buoc neu muon entity; listener tuy chon.
    TE_API bool init(net::NetSystem& net, const MmoClientConfig& cfg, IReplicationListener* replication,
                     IMmoClientListener* listener = nullptr);
    TE_API void shutdown();
    TE_API bool connect();
    TE_API void disconnect();
    // Moi frame sau net.update(): poll message, chay cac buoc, noi suy replication.
    TE_API void update(f32 dt);

    // Trong zone: ++tick, gui C2S_MoveInput va ghi du doan (ReplicationClient::recordInput). false = chua trong zone.
    TE_API bool sendMoveInput(float3 predictedPos, f32 yaw, u8 flags);
    TE_API bool sendChat(u8 channel, const char* text);
    TE_API bool sendCastSkill(u32 skillId, u32 targetNetId, float3 aim);
    TE_API bool send(u16 msgId, Span<const u8> payload); // message game tu dinh nghia
    // Doi zone khi dang trong zone (pho ban / ve thanh, roadmap 74): gui C2S_EnterZone(zoneId) -> EnteringZone ->
    // S2C_ZoneReady (replication reset: despawn het, spawn lai). false = chua trong zone.
    TE_API bool enterZone(u32 zoneId);
    u32 zoneId() const noexcept { return m_zoneId; }

    MmoStage stage() const noexcept { return m_stage; }
    bool inZone() const noexcept { return m_stage == MmoStage::InZone; }
    u32 ownNetId() const noexcept { return m_rep.ownNetId(); }
    u64 characterId() const noexcept { return m_characterId; }
    u32 inputTick() const noexcept { return m_inputTick; }
    u64 serverTimeMs() const noexcept { return m_net ? m_net->serverTimeMs() : 0; }
    ReplicationClient& replication() noexcept { return m_rep; }
    const ReplicationClient& replication() const noexcept { return m_rep; }
    const MmoClientStats& stats() const noexcept { return m_stats; }
    const char* lastError() const noexcept { return m_error; }
    const MmoClientConfig& config() const noexcept { return m_cfg; }

private:
    void setStage(MmoStage s);
    void fail(const char* why);
    bool startConnect();
    void sendLogin();
    void sendEnterZone();
    void handleMessage(const net::NetMessage& m, u64 nowMs);
    void beginReconnect(const char* why);

    net::NetSystem* m_net = nullptr;
    MmoClientConfig m_cfg;
    IMmoClientListener* m_listener = nullptr;
    u32 m_zoneId = 0; // zone server bao trong S2C_ZoneReady
    ReplicationClient m_rep;
    MmoStage m_stage = MmoStage::Idle;
    MmoClientStats m_stats;
    char m_error[128] = {};
    u64 m_characterId = 0;
    u32 m_inputTick = 0;
    u64 m_connectStartMs = 0;
    u64 m_stageStartMs = 0;
    u64 m_reconnectAtMs = 0;
    u32 m_reconnectLeft = 0;
    u32 m_backoffMs = 0;
    bool m_initialized = false;
};

// IGame co san lop MMO: ket noi engine.net() theo MmoClientConfig. Game ke thua override onSpawn/onDespawn/onState de
// tao entity that; mac dinh chi dem va log.
class MmoClientGame : public IGame, public IReplicationListener, public IMmoClientListener {
public:
    explicit MmoClientGame(const MmoClientConfig& cfg) : m_config(cfg) {}
    bool onInit(Engine& engine) override;
    void onShutdown(Engine& engine) override;
    void onFixedUpdate(Engine& engine, f32 dt) override;
    void onUpdate(Engine& engine, f32 dt, f32 alpha) override;
    void onExtract(Engine& engine) override;
    void onLowMemory(Engine& engine, MemoryPressure level) override;
    void onAppEvent(Engine& engine, AppEvent event) override;

    // IReplicationListener mac dinh: khong tao entity
    void onSpawn(ReplicatedEntity& e, const proto::EntitySpawn& spawn) override;
    void onDespawn(ReplicatedEntity& e) override;
    void onState(ReplicatedEntity& e) override;
    void onStage(MmoStage from, MmoStage to) override;

    const MmoClientConfig& config() const { return m_config; }
    MmoClient& client() { return m_client; }

protected:
    MmoClientConfig m_config;
    MmoClient m_client;
    u64 m_fixedTicks = 0;
};

} // namespace te::framework
