#include <te/framework/mmo_client.h>

#include <te/core/log.h>

#include <cstdio>
#include <cstring>

namespace te::framework {

const char* mmoStageName(MmoStage s) noexcept {
    switch (s) {
    case MmoStage::Idle: return "Idle";
    case MmoStage::Connecting: return "Connecting";
    case MmoStage::LoggingIn: return "LoggingIn";
    case MmoStage::EnteringZone: return "EnteringZone";
    case MmoStage::InZone: return "InZone";
    case MmoStage::Reconnecting: return "Reconnecting";
    case MmoStage::Failed: return "Failed";
    }
    return "?";
}

MmoClient::~MmoClient() { shutdown(); }

bool MmoClient::init(net::NetSystem& net, const MmoClientConfig& cfg, IReplicationListener* replication,
                     IMmoClientListener* listener) {
    shutdown();
    if (!net.isInitialized()) {
        TE_LOG_ERROR("framework", "MmoClient: NetSystem chua init");
        return false;
    }
    m_net = &net;
    m_cfg = cfg;
    m_listener = listener;
    m_rep.init(cfg.replication, replication);
    m_stats = MmoClientStats{};
    m_error[0] = '\0';
    m_characterId = cfg.characterId;
    m_inputTick = 0;
    m_stage = MmoStage::Idle;
    m_initialized = true;
    return true;
}

void MmoClient::shutdown() {
    if (!m_initialized) return;
    disconnect();
    m_rep.reset(true);
    m_net = nullptr;
    m_listener = nullptr;
    m_initialized = false;
}

void MmoClient::setStage(MmoStage s) {
    if (s == m_stage) return;
    const MmoStage from = m_stage;
    m_stage = s;
    m_stats.stage = s;
    m_stageStartMs = net::nowMs();
    TE_LOG_INFO("framework", "mmo: %s -> %s", mmoStageName(from), mmoStageName(s));
    if (m_listener) m_listener->onStage(from, s);
}

void MmoClient::fail(const char* why) {
    std::snprintf(m_error, sizeof(m_error), "%s", why ? why : "?");
    TE_LOG_WARN("framework", "mmo: that bai: %s", m_error);
    if (m_net) m_net->disconnect();
    m_rep.reset(true);
    setStage(MmoStage::Failed);
}

bool MmoClient::startConnect() {
    if (!m_net->connect(m_cfg.host, m_cfg.port)) {
        fail("khong phan giai duoc host");
        return false;
    }
    ++m_stats.attempts;
    m_connectStartMs = net::nowMs();
    m_inputTick = 0;
    setStage(MmoStage::Connecting);
    return true;
}

bool MmoClient::connect() {
    if (!m_initialized) return false;
    if (m_stage != MmoStage::Idle && m_stage != MmoStage::Failed) return false;
    m_reconnectLeft = m_cfg.reconnectAttempts;
    m_backoffMs = m_cfg.reconnectBackoffMs;
    m_error[0] = '\0';
    return startConnect();
}

void MmoClient::disconnect() {
    if (!m_initialized) return;
    if (m_net && m_stage != MmoStage::Idle && m_stage != MmoStage::Failed) m_net->disconnect();
    m_rep.reset(true);
    setStage(MmoStage::Idle);
}

void MmoClient::beginReconnect(const char* why) {
    m_rep.reset(true);
    if (m_reconnectLeft == 0) {
        fail(why);
        return;
    }
    --m_reconnectLeft;
    ++m_stats.reconnects;
    m_net->disconnect();
    m_reconnectAtMs = net::nowMs() + m_backoffMs;
    TE_LOG_WARN("framework", "mmo: %s -> ket noi lai sau %u ms (con %u lan)", why, m_backoffMs, m_reconnectLeft);
    m_backoffMs = m_backoffMs * 2 > 8000 ? 8000 : m_backoffMs * 2;
    setStage(MmoStage::Reconnecting);
}

void MmoClient::sendLogin() {
    proto::C2S_Login m;
    m.account.set(m_cfg.account);
    m.token.set(m_cfg.token);
    m.clientVersion = m_cfg.clientVersion;
    Vector<u8> body;
    net::ByteWriter w(body);
    m.write(w);
    m_net->send(proto::C2S_Login::kId, body.span());
    ++m_stats.messagesOut;
    setStage(MmoStage::LoggingIn);
}

void MmoClient::sendEnterZone() {
    proto::C2S_EnterZone m;
    m.zoneId = m_cfg.zoneId;
    m.characterId = m_characterId;
    Vector<u8> body;
    net::ByteWriter w(body);
    m.write(w);
    m_net->send(proto::C2S_EnterZone::kId, body.span());
    ++m_stats.messagesOut;
    setStage(MmoStage::EnteringZone);
}

bool MmoClient::enterZone(u32 zoneId) {
    if (m_stage != MmoStage::InZone || !m_net) return false;
    m_cfg.zoneId = zoneId;
    m_stageStartMs = net::nowMs();
    sendEnterZone();
    return true;
}

void MmoClient::handleMessage(const net::NetMessage& m, u64 nowMs) {
    ++m_stats.messagesIn;
    switch (m.id) {
    case proto::S2C_LoginResult::kId: {
        proto::S2C_LoginResult r;
        if (!net::decodeMessage(m.payload.span(), r)) {
            ++m_stats.decodeErrors;
            return;
        }
        if (m_listener) m_listener->onLoginResult(r);
        if (m_stage != MmoStage::LoggingIn) return;
        m_stats.loginMs = static_cast<u32>(nowMs - m_connectStartMs);
        if (r.result != 0) {
            char buf[160];
            std::snprintf(buf, sizeof(buf), "login tu choi (%u): %s", r.result, r.message.c_str());
            fail(buf);
            return;
        }
        if (m_cfg.characterId == 0) m_characterId = r.characterId;
        sendEnterZone();
        return;
    }
    case proto::S2C_ZoneReady::kId: {
        proto::S2C_ZoneReady z;
        if (!net::decodeMessage(m.payload.span(), z)) {
            ++m_stats.decodeErrors;
            return;
        }
        m_stats.zoneMs = static_cast<u32>(nowMs - m_connectStartMs);
        m_rep.reset(true);
        m_rep.setOwnNetId(z.ownNetId);
        m_zoneId = z.zoneId;
        setStage(MmoStage::InZone);
        if (m_listener) m_listener->onZoneReady(z);
        return;
    }
    case proto::S2C_EntitySpawn::kId: {
        proto::S2C_EntitySpawn s;
        if (!net::decodeMessage(m.payload.span(), s)) {
            ++m_stats.decodeErrors;
            return;
        }
        if (m_stage == MmoStage::InZone) m_rep.onSpawn(s, nowMs);
        return;
    }
    case proto::S2C_Snapshot::kId: {
        proto::S2C_Snapshot s;
        if (!net::decodeMessage(m.payload.span(), s)) {
            ++m_stats.decodeErrors;
            return;
        }
        ++m_stats.snapshots;
        if (m_stage == MmoStage::InZone) m_rep.onSnapshot(s, nowMs);
        return;
    }
    case proto::S2C_Chat::kId: {
        proto::S2C_Chat c;
        if (!net::decodeMessage(m.payload.span(), c)) {
            ++m_stats.decodeErrors;
            return;
        }
        if (m_listener) m_listener->onChat(c);
        return;
    }
    case proto::S2C_SkillResult::kId: {
        proto::S2C_SkillResult r;
        if (!net::decodeMessage(m.payload.span(), r)) {
            ++m_stats.decodeErrors;
            return;
        }
        if (m_listener) m_listener->onSkillResult(r);
        return;
    }
    default:
        ++m_stats.unknownMessages;
        if (m_listener) m_listener->onMessage(m.id, m.payload.span());
        return;
    }
}

void MmoClient::update(f32 dt) {
    TE_UNUSED(dt);
    if (!m_initialized || m_stage == MmoStage::Idle || m_stage == MmoStage::Failed) return;
    const u64 now = net::nowMs();
    const net::NetState ns = m_net->state();
    m_stats.rttMs = m_net->stats().rttMs;

    if (m_stage == MmoStage::Reconnecting) {
        if (now >= m_reconnectAtMs) startConnect();
        return;
    }
    if (m_stage == MmoStage::Connecting) {
        if (ns == net::NetState::Connected) {
            m_stats.connectMs = static_cast<u32>(now - m_connectStartMs);
            sendLogin();
        } else if (ns == net::NetState::Failed || ns == net::NetState::Disconnected) {
            beginReconnect("khong ket noi duoc");
            return;
        }
    } else if (ns != net::NetState::Connected) {
        beginReconnect("mat ket noi");
        return;
    }

    net::NetMessage m;
    while (m_net->poll(m)) handleMessage(m, now);
    if (m_stage == MmoStage::Failed || m_stage == MmoStage::Reconnecting) return;

    if ((m_stage == MmoStage::LoggingIn || m_stage == MmoStage::EnteringZone) &&
        // sendLogin or handleMessage may have advanced the stage after the frame timestamp.
        now >= m_stageStartMs && now - m_stageStartMs > m_cfg.loginTimeoutMs) {
        fail(m_stage == MmoStage::LoggingIn ? "login timeout" : "enter zone timeout");
        return;
    }
    if (m_stage == MmoStage::InZone) m_rep.update(now);
}

bool MmoClient::send(u16 msgId, Span<const u8> payload) {
    if (!m_initialized || !m_net || m_net->state() != net::NetState::Connected) return false;
    if (!m_net->send(msgId, payload)) return false;
    ++m_stats.messagesOut;
    return true;
}

bool MmoClient::sendMoveInput(float3 pos, f32 yaw, u8 flags) {
    if (m_stage != MmoStage::InZone) return false;
    proto::C2S_MoveInput m;
    m.tick = ++m_inputTick;
    m.pos = {pos.x, pos.y, pos.z};
    m.yaw = yaw;
    m.flags = flags;
    Vector<u8> body;
    net::ByteWriter w(body);
    m.write(w);
    if (!send(proto::C2S_MoveInput::kId, body.span())) return false;
    m_rep.recordInput(m.tick, pos, yaw, flags);
    ++m_stats.inputsSent;
    return true;
}

bool MmoClient::sendChat(u8 channel, const char* text) {
    if (m_stage != MmoStage::InZone) return false;
    proto::C2S_Chat m;
    m.channel = channel;
    m.text.set(text);
    Vector<u8> body;
    net::ByteWriter w(body);
    m.write(w);
    return send(proto::C2S_Chat::kId, body.span());
}

bool MmoClient::sendCastSkill(u32 skillId, u32 targetNetId, float3 aim) {
    if (m_stage != MmoStage::InZone) return false;
    proto::C2S_CastSkill m;
    m.tick = m_inputTick;
    m.skillId = skillId;
    m.targetNetId = targetNetId;
    m.aim = {aim.x, aim.y, aim.z};
    Vector<u8> body;
    net::ByteWriter w(body);
    m.write(w);
    return send(proto::C2S_CastSkill::kId, body.span());
}

// --- MmoClientGame ---

bool MmoClientGame::onInit(Engine& engine) {
    TE_LOG_INFO("framework", "MmoClientGame init (server %s:%u, account '%s')", m_config.host, m_config.port,
                m_config.account);
    if (!m_client.init(engine.net(), m_config, this, this)) return false;
    if (m_config.autoConnect) m_client.connect();
    return true;
}
void MmoClientGame::onShutdown(Engine&) {
    m_client.shutdown();
    TE_LOG_INFO("framework", "MmoClientGame shutdown, %llu tick", static_cast<unsigned long long>(m_fixedTicks));
}
void MmoClientGame::onFixedUpdate(Engine&, f32) { ++m_fixedTicks; }
void MmoClientGame::onUpdate(Engine&, f32 dt, f32) { m_client.update(dt); } // Engine da goi net.update truoc
void MmoClientGame::onExtract(Engine&) {}
void MmoClientGame::onLowMemory(Engine&, MemoryPressure level) {
    TE_LOG_WARN("framework", "memory pressure level %d", static_cast<int>(level));
}
void MmoClientGame::onAppEvent(Engine&, AppEvent event) {
    TE_LOG_INFO("framework", "app event %d", static_cast<int>(event));
}
void MmoClientGame::onSpawn(ReplicatedEntity& e, const proto::EntitySpawn&) {
    TE_LOG_DEBUG("framework", "spawn net %u '%s' kind %u%s", e.netId, e.name, e.kind, e.own ? " (minh)" : "");
}
void MmoClientGame::onDespawn(ReplicatedEntity& e) { TE_LOG_DEBUG("framework", "despawn net %u", e.netId); }
void MmoClientGame::onState(ReplicatedEntity&) {}
void MmoClientGame::onStage(MmoStage, MmoStage to) {
    if (to == MmoStage::Failed) TE_LOG_WARN("framework", "mmo that bai: %s", m_client.lastError());
}

} // namespace te::framework
