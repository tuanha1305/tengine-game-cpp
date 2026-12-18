#include <te/net/net.h>

#include <te/core/assert.h>
#include <te/core/log.h>
#include <te/platform/platform.h>

#include <cstring>

namespace te::net {

const char* netStateName(NetState s) noexcept {
    switch (s) {
    case NetState::Disconnected: return "disconnected";
    case NetState::Connecting: return "connecting";
    case NetState::Connected: return "connected";
    case NetState::Failed: return "failed";
    }
    return "?";
}

struct NetSystem::Conn {
    TransportKind kind = TransportKind::Kcp;
    UdpLink udp;
    SimulatedLink* sim = nullptr;
    ITransport* transport = nullptr;
    Session session;
    bool sessionStarted = false;
    ~Conn() {
        delete transport;
        delete sim;
    }
};

NetSystem::~NetSystem() {
    if (m_initialized) shutdown();
}

bool NetSystem::init(const NetConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_config = cfg;
    m_stats = NetStats{};
    m_initialized = true;
    platform::netStartup();
    if (cfg.useThread) {
        m_threadRun.store(true);
        m_thread = std::thread([this] { threadMain(); });
    }
    TE_LOG_INFO("net", "init: %s%s, thread %d, mo phong %d (tre %u±%u ms, mat %.1f%%)", cfg.transport == TransportKind::Kcp ? "kcp" : "tcp",
                cfg.fallbackTcp && cfg.transport == TransportKind::Kcp ? "+tcp fallback" : "", cfg.useThread ? 1 : 0, cfg.simulate ? 1 : 0,
                cfg.sim.latencyMs, cfg.sim.jitterMs, static_cast<double>(cfg.sim.lossPercent));
    return true;
}

void NetSystem::shutdown() {
    if (!m_initialized) return;
    disconnect();
    if (m_thread.joinable()) {
        m_threadRun.store(false);
        m_thread.join();
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        closeConn();
        m_outbox.clear();
        m_inbox.clear();
    }
    platform::netCleanup();
    m_initialized = false;
    TE_LOG_INFO("net", "shutdown (%llu update, %llu gui, %llu nhan)", static_cast<unsigned long long>(m_stats.updates),
                static_cast<unsigned long long>(m_stats.messagesSent), static_cast<unsigned long long>(m_stats.messagesRecv));
}

void NetSystem::threadMain() {
    platform::setCurrentThreadName("te_net");
    while (m_threadRun.load()) {
        pump(nowMs());
        platform::sleepMs(m_config.threadIntervalMs);
    }
}

void NetSystem::closeConn() {
    if (m_conn) {
        if (m_conn->session.state() == SessionState::Established) {
            m_conn->session.close(0);
            Vector<u8> pkt;
            while (m_conn->session.pollOutgoing(pkt)) m_conn->transport->send(pkt.span());
            m_conn->transport->update(nowMs()); // day DISCONNECT
        }
        m_conn->transport->disconnect();
        delete m_conn;
        m_conn = nullptr;
    }
    m_state.store(static_cast<u32>(NetState::Disconnected));
}

bool NetSystem::openTransport(TransportKind kind, u64 now) {
    Conn* c = new Conn();
    c->kind = kind;
    if (kind == TransportKind::Kcp) {
        if (!c->udp.open(m_remote)) {
            delete c;
            return false;
        }
        IDatagramLink* link = &c->udp;
        if (m_config.simulate) {
            c->sim = new SimulatedLink(c->udp, m_config.sim);
            link = c->sim;
        }
        c->transport = new KcpTransport(*link, m_config.kcp);
    } else {
        c->transport = new TcpTransport(m_remote, m_config.tcp);
    }
    if (!c->transport->connect(now)) {
        delete c;
        return false;
    }
    m_conn = c;
    m_stats.transport = kind;
    m_state.store(static_cast<u32>(NetState::Connecting));
    return true;
}

bool NetSystem::connect(const char* host, u16 port) {
    if (!m_initialized || !host) return false;
    platform::NetAddress addr;
    if (!platform::NetAddress::resolve(host, port, addr)) {
        TE_LOG_ERROR("net", "khong phan giai duoc '%s'", host);
        return false;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    closeConn();
    std::snprintf(m_host, sizeof(m_host), "%s", host);
    m_port = port;
    m_remote = addr;
    m_triedTcp = m_config.transport == TransportKind::Tcp;
    m_connectStartMs = nowMs();
    m_stats.connectMs = 0;
    char s[64];
    addr.toString(s, sizeof(s));
    TE_LOG_INFO("net", "ket noi %s (%s) qua %s", host, s, m_config.transport == TransportKind::Kcp ? "kcp" : "tcp");
    if (!openTransport(m_config.transport, m_connectStartMs)) {
        m_state.store(static_cast<u32>(NetState::Failed));
        return false;
    }
    return true;
}

void NetSystem::disconnect() {
    if (!m_initialized) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    closeConn();
    m_outbox.clear();
}

bool NetSystem::send(u16 msgId, Span<const u8> payload) {
    if (!m_initialized || msgId >= kMsgReservedMin || payload.size() > kMaxMessage - 64) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    const NetState st = static_cast<NetState>(m_state.load());
    if (st == NetState::Disconnected || st == NetState::Failed) return false;
    if (st == NetState::Connecting && m_outbox.size() >= 256) return false;
    NetMessage m;
    m.id = msgId;
    m.payload.resize(payload.size());
    if (!payload.empty()) std::memcpy(m.payload.data(), payload.data(), payload.size());
    m_outbox.push_back(std::move(m));
    return true;
}

bool NetSystem::poll(NetMessage& out) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_inbox.empty()) return false;
    out = std::move(m_inbox.front());
    m_inbox.pop_front();
    return true;
}

NetState NetSystem::state() const noexcept { return static_cast<NetState>(m_state.load()); }

u64 NetSystem::serverTimeMs() const noexcept {
    return static_cast<u64>(static_cast<i64>(nowMs()) + m_stats.serverOffsetMs);
}

void NetSystem::pump(u64 now) {
    std::lock_guard<std::mutex> lock(m_mutex);
    ++m_stats.updates;
    Conn* c = m_conn;
    if (!c) return;
    ITransport& t = *c->transport;
    t.update(now);
    const TransportState ts = t.state();
    if (ts == TransportState::Failed || ts == TransportState::Disconnected) {
        if (ts == TransportState::Failed && c->kind == TransportKind::Kcp && m_config.fallbackTcp && !m_triedTcp) {
            TE_LOG_WARN("net", "kcp that bai -> thu TCP %s:%u", m_host, m_port);
            m_triedTcp = true;
            delete c;
            m_conn = nullptr;
            if (!openTransport(TransportKind::Tcp, now)) m_state.store(static_cast<u32>(NetState::Failed));
            return;
        }
        TE_LOG_INFO("net", "ngat ket noi (%s)", transportStateName(ts));
        delete c;
        m_conn = nullptr;
        m_state.store(static_cast<u32>(ts == TransportState::Failed ? NetState::Failed : NetState::Disconnected));
        m_outbox.clear();
        return;
    }
    if (ts == TransportState::Connected) {
        if (!c->sessionStarted) {
            c->sessionStarted = true;
            c->session.beginClient(m_config.session, now);
        }
        Vector<u8> pkt;
        while (t.recv(pkt)) {
            c->session.onTransportMessage(pkt.span(), now);
        }
        c->session.update(now);
        const SessionState ss = c->session.state();
        if (ss == SessionState::Established) {
            if (m_state.load() != static_cast<u32>(NetState::Connected)) {
                m_state.store(static_cast<u32>(NetState::Connected));
                m_stats.connectMs = static_cast<u32>(now - m_connectStartMs);
                TE_LOG_INFO("net", "da ket noi (%s, %u ms)", c->kind == TransportKind::Kcp ? "kcp" : "tcp", m_stats.connectMs);
            }
            while (!m_outbox.empty()) {
                c->session.sendApp(m_outbox.front().id, m_outbox.front().payload.span());
                m_outbox.pop_front();
            }
            u16 id;
            Vector<u8> payload;
            while (c->session.pollApp(id, payload)) {
                if (m_inbox.size() >= m_config.maxInbox) {
                    m_inbox.pop_front();
                    ++m_stats.inboxDropped;
                }
                NetMessage m;
                m.id = id;
                m.payload = std::move(payload);
                m_inbox.push_back(std::move(m));
            }
        } else if (ss == SessionState::Closed) {
            TE_LOG_INFO("net", "session dong -> ngat");
            t.disconnect();
            delete c;
            m_conn = nullptr;
            m_state.store(static_cast<u32>(NetState::Disconnected));
            m_outbox.clear();
            return;
        }
        while (c->session.pollOutgoing(pkt)) t.send(pkt.span());
        t.update(now); // day ngay goi vua xep
    }
    // stats
    const TransportStats& tst = t.stats();
    const SessionStats& sst = c->session.stats();
    m_stats.bytesSent = tst.bytesSent;
    m_stats.bytesRecv = tst.bytesRecv;
    m_stats.packetsSent = tst.packetsSent;
    m_stats.packetsRecv = tst.packetsRecv;
    m_stats.messagesSent = sst.sent;
    m_stats.messagesRecv = sst.received;
    m_stats.kcpRttMs = tst.rttMs;
    m_stats.retransmits = tst.retransmits;
    m_stats.rttMs = sst.rttMs;
    m_stats.serverOffsetMs = sst.serverOffsetMs;
    m_stats.rejected = sst.rejected;
    if (c->sim) {
        m_stats.simDropped = c->sim->dropped();
        m_stats.simDuplicated = c->sim->duplicated();
    }
    m_stats.state = static_cast<NetState>(m_state.load());
}

void NetSystem::update(f32 dt) {
    TE_UNUSED(dt);
    if (!m_initialized) return;
    if (!m_config.useThread) pump(nowMs());
    else {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stats.state = static_cast<NetState>(m_state.load());
    }
}

} // namespace te::net
