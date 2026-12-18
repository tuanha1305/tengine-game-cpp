// Device remote: TCP + khung TcpFramer, payload text. Xem remote.h.
#include <te/framework/remote.h>

#include <te/core/log.h>
#include <te/net/transport.h>

#include <cstdio>
#include <cstring>

namespace te::framework {

namespace {

constexpr u64 kPeerTimeoutMs = 15000;
constexpr usize kRecvChunk = 8192;

void copyStr(char* dst, usize cap, const char* src, usize n) {
    if (n >= cap) n = cap - 1;
    std::memcpy(dst, src, n);
    dst[n] = '\0';
}

void dropFront(Vector<u8>& v, usize n) {
    if (n >= v.size()) {
        v.clear();
        return;
    }
    std::memmove(v.data(), v.data() + n, v.size() - n);
    v.resize(v.size() - n);
}

// Gui het sendBuf co the; false = socket dong/loi.
bool pump(platform::TcpSocket& sock, Vector<u8>& sendBuf) {
    while (!sendBuf.empty()) {
        const isize n = sock.send(sendBuf.data(), sendBuf.size());
        if (n < 0) return false;
        if (n == 0) break;
        dropFront(sendBuf, static_cast<usize>(n));
    }
    return true;
}

// Nhan va tach khung; false = dong/loi/khung hong.
bool drain(platform::TcpSocket& sock, net::TcpFramer& framer, std::deque<Vector<u8>>& inbox) {
    u8 buf[kRecvChunk];
    for (int i = 0; i < 16; ++i) {
        const isize n = sock.recv(buf, sizeof(buf));
        if (n < 0) return false;
        if (n == 0) return true;
        if (!framer.push(Span<const u8>(buf, static_cast<usize>(n)), inbox)) return false;
        if (static_cast<usize>(n) < sizeof(buf)) return true;
    }
    return true;
}

} // namespace

void remoteFrame(const char* head, Span<const u8> payload, Vector<u8>& out) {
    Vector<u8> msg;
    const usize hl = std::strlen(head);
    msg.resize(hl + (payload.empty() ? 0 : 1 + payload.size()));
    std::memcpy(msg.data(), head, hl);
    if (!payload.empty()) {
        msg[hl] = '\n';
        std::memcpy(msg.data() + hl + 1, payload.data(), payload.size());
    }
    net::TcpFramer::frame(msg.span(), out);
}

bool remoteParse(Span<const u8> frame, RemoteCommand& out) {
    out = RemoteCommand{};
    if (frame.empty()) return false;
    const char* s = reinterpret_cast<const char*>(frame.data());
    usize lineEnd = 0;
    while (lineEnd < frame.size() && s[lineEnd] != '\n') ++lineEnd;
    usize sp = 0;
    while (sp < lineEnd && s[sp] != ' ') ++sp;
    if (sp == 0) return false;
    copyStr(out.cmd, sizeof(out.cmd), s, sp);
    usize a = sp;
    while (a < lineEnd && s[a] == ' ') ++a;
    copyStr(out.args, sizeof(out.args), s + a, lineEnd - a);
    if (lineEnd + 1 < frame.size()) out.payload = frame.subspan(lineEnd + 1, frame.size() - lineEnd - 1);
    return true;
}

// ---------------------------------------------------------------------------
// RemoteClient
// ---------------------------------------------------------------------------
RemoteClient::~RemoteClient() { disconnect(); }

bool RemoteClient::connect(const char* host, u16 port, const char* name, const char* platformName, u32 reconnectMs) {
    disconnect();
    if (!platform::netStartup()) return false;
    if (!platform::NetAddress::resolve(host, port, m_addr)) {
        TE_LOG_WARN("remote", "khong phan giai duoc %s:%u", host, port);
        return false;
    }
    copyStr(m_name, sizeof(m_name), name ? name : "device", name ? std::strlen(name) : 6);
    copyStr(m_platform, sizeof(m_platform), platformName ? platformName : "?", platformName ? std::strlen(platformName) : 1);
    m_reconnectMs = reconnectMs ? reconnectMs : 3000;
    m_resolved = true;
    m_state = State::Waiting;
    m_retryAtMs = 0; // noi ngay o update dau
    return true;
}

void RemoteClient::disconnect() {
    m_sock.close();
    m_sendBuf.clear();
    m_recvBuf.clear();
    m_inbox.clear();
    m_state = State::Idle;
}

void RemoteClient::fail(u64 nowMs) {
    m_sock.close();
    m_sendBuf.clear();
    m_recvBuf.clear();
    m_state = State::Waiting;
    m_retryAtMs = nowMs + m_reconnectMs;
}

void RemoteClient::update(u64 nowMs) {
    switch (m_state) {
    case State::Idle: return;
    case State::Waiting:
        if (nowMs < m_retryAtMs) return;
        if (!m_sock.connect(m_addr)) {
            m_retryAtMs = nowMs + m_reconnectMs;
            return;
        }
        m_state = State::Connecting;
        m_retryAtMs = nowMs + 5000; // timeout connect
        [[fallthrough]];
    case State::Connecting: {
        const int r = m_sock.pollConnect();
        if (r == 0) {
            if (nowMs >= m_retryAtMs) fail(nowMs);
            return;
        }
        if (r < 0) {
            fail(nowMs);
            return;
        }
        m_sock.setNoDelay(true);
        m_state = State::Connected;
        ++m_reconnects;
        char hello[160];
        std::snprintf(hello, sizeof(hello), "hello %s %s 1", m_name, m_platform);
        sendRaw(hello);
        TE_LOG_INFO("remote", "da noi editor (%s)", m_name);
        return;
    }
    case State::Connected: {
        net::TcpFramer framer;
        framer.recvBuf.append(m_recvBuf.span());
        m_recvBuf.clear();
        const bool ok = drain(m_sock, framer, m_inbox) && pump(m_sock, m_sendBuf);
        m_recvBuf.append(framer.recvBuf.span());
        if (!ok) {
            TE_LOG_INFO("remote", "mat ket noi editor, thu lai sau %u ms", m_reconnectMs);
            fail(nowMs);
        }
        return;
    }
    }
}

bool RemoteClient::poll(RemoteCommand& out) {
    while (!m_inbox.empty()) {
        m_current = std::move(m_inbox.front());
        m_inbox.pop_front();
        if (remoteParse(m_current.span(), out)) {
            ++m_commands;
            return true;
        }
    }
    return false;
}

bool RemoteClient::sendFrame(Span<const u8> bytes) {
    if (m_state != State::Connected) return false;
    if (m_sendBuf.size() + bytes.size() > 4u * 1024u * 1024u) return false; // editor khong doc -> bo
    m_sendBuf.append(bytes);
    return pump(m_sock, m_sendBuf);
}

bool RemoteClient::sendRaw(const char* head, Span<const u8> payload) {
    if (payload.size() + std::strlen(head) + 1 > kRemoteMaxPayload) return false;
    Vector<u8> f;
    remoteFrame(head, payload, f);
    return sendFrame(f.span());
}

bool RemoteClient::sendStat(const char* text) {
    char line[512];
    std::snprintf(line, sizeof(line), "stat %s", text);
    return sendRaw(line);
}

bool RemoteClient::sendLog(const char* level, const char* text) {
    char line[512];
    std::snprintf(line, sizeof(line), "log %s %s", level, text);
    return sendRaw(line);
}

bool RemoteClient::sendOk(const char* cmd) {
    char line[128];
    std::snprintf(line, sizeof(line), "ok %s", cmd);
    return sendRaw(line);
}

bool RemoteClient::sendErr(const char* cmd, const char* why) {
    char line[320];
    std::snprintf(line, sizeof(line), "err %s %s", cmd, why);
    return sendRaw(line);
}

// ---------------------------------------------------------------------------
// RemoteServer
// ---------------------------------------------------------------------------
RemoteServer::~RemoteServer() { stop(); }

bool RemoteServer::start(u16 port, bool ipv6) {
    stop();
    if (!platform::netStartup()) return false;
    if (!m_listener.listen(platform::NetAddress::any(port, ipv6))) {
        TE_LOG_WARN("remote", "khong mo duoc cong TCP %u", port);
        return false;
    }
    TE_LOG_INFO("remote", "editor lang nghe thiet bi o cong %u", m_listener.localPort());
    return true;
}

void RemoteServer::stop() {
    for (Peer* p : m_peers) delete p;
    m_peers.clear();
    m_listener.close();
}

u16 RemoteServer::port() const { return m_listener.valid() ? m_listener.localPort() : 0; }

const RemotePeerInfo* RemoteServer::peer(u32 index) const noexcept { return index < m_peers.size() ? &m_peers[index]->info : nullptr; }

const RemotePeerInfo* RemoteServer::findPeer(u32 id) const noexcept {
    for (Peer* p : m_peers) {
        if (p->info.id == id) return &p->info;
    }
    return nullptr;
}

void RemoteServer::update(u64 nowMs) {
    if (!m_listener.valid()) return;
    for (int i = 0; i < 8; ++i) {
        platform::TcpSocket s;
        platform::NetAddress from;
        if (!m_listener.accept(s, &from)) break;
        Peer* p = new Peer();
        p->sock = std::move(s);
        p->info.id = m_nextId++;
        p->info.connectedMs = p->info.lastSeenMs = nowMs;
        from.toString(p->info.address, sizeof(p->info.address));
        std::snprintf(p->info.name, sizeof(p->info.name), "peer%u", p->info.id);
        m_peers.pushBack(p);
        TE_LOG_INFO("remote", "thiet bi noi tu %s (#%u)", p->info.address, p->info.id);
    }
    for (usize i = 0; i < m_peers.size();) {
        Peer& p = *m_peers[i];
        net::TcpFramer framer;
        framer.recvBuf.append(p.recvBuf.span());
        p.recvBuf.clear();
        bool ok = drain(p.sock, framer, p.inbox) && pump(p.sock, p.sendBuf);
        p.recvBuf.append(framer.recvBuf.span());
        while (ok && !p.inbox.empty()) {
            Vector<u8> f = std::move(p.inbox.front());
            p.inbox.pop_front();
            ++m_framesIn;
            p.info.lastSeenMs = nowMs;
            handle(p, f.span(), nowMs);
        }
        if (ok && nowMs - p.info.lastSeenMs > kPeerTimeoutMs) ok = false;
        if (!ok) {
            TE_LOG_INFO("remote", "thiet bi #%u (%s) roi", p.info.id, p.info.name);
            delete m_peers[i];
            m_peers.erase(i);
        } else {
            ++i;
        }
    }
}

void RemoteServer::handle(Peer& p, Span<const u8> frame, u64 nowMs) {
    RemoteCommand c;
    if (!remoteParse(frame, c)) return;
    TE_UNUSED(nowMs);
    if (std::strcmp(c.cmd, "hello") == 0) {
        // "hello <ten> <nen tang> <phien ban>"
        char name[48] = {}, plat[32] = {};
        if (std::sscanf(c.args, "%47s %31s", name, plat) >= 1) {
            copyStr(p.info.name, sizeof(p.info.name), name, std::strlen(name));
            copyStr(p.info.platform, sizeof(p.info.platform), plat, std::strlen(plat));
        }
        TE_LOG_INFO("remote", "thiet bi #%u: '%s' (%s)", p.info.id, p.info.name, p.info.platform);
    } else if (std::strcmp(c.cmd, "stat") == 0) {
        copyStr(p.info.lastStat, sizeof(p.info.lastStat), c.args, std::strlen(c.args));
        if (++p.info.stats == 1) TE_LOG_INFO("remote", "thiet bi #%u stat dau tien: %s", p.info.id, p.info.lastStat);
    } else if (std::strcmp(c.cmd, "log") == 0) {
        copyStr(p.info.lastLog, sizeof(p.info.lastLog), c.args, std::strlen(c.args));
        ++p.info.logs;
        if (m_logFn) m_logFn(m_logUser, p.info.id, c.args);
    } else if (std::strcmp(c.cmd, "ok") == 0) {
        ++p.info.acks;
    } else if (std::strcmp(c.cmd, "err") == 0) {
        ++p.info.errors;
        copyStr(p.info.lastLog, sizeof(p.info.lastLog), c.args, std::strlen(c.args));
        if (m_logFn) m_logFn(m_logUser, p.info.id, c.args);
    } else if (std::strcmp(c.cmd, "shot") == 0) {
        unsigned w = 0, h = 0;
        if (std::sscanf(c.args, "%u %u", &w, &h) == 2 && c.payload.size() == static_cast<usize>(w) * h * 4u) {
            p.shot.clear();
            p.shot.append(c.payload);
            p.shotW = w;
            p.shotH = h;
        }
    }
}

bool RemoteServer::sendTo(Peer& p, const char* head, Span<const u8> payload) {
    if (payload.size() + std::strlen(head) + 1 > kRemoteMaxPayload) return false;
    Vector<u8> f;
    remoteFrame(head, payload, f);
    p.sendBuf.append(f.span());
    ++m_framesOut;
    return pump(p.sock, p.sendBuf);
}

bool RemoteServer::send(u32 peerId, const char* head, Span<const u8> payload) {
    for (Peer* p : m_peers) {
        if (p->info.id == peerId) return sendTo(*p, head, payload);
    }
    return false;
}

u32 RemoteServer::broadcast(const char* head, Span<const u8> payload) {
    u32 n = 0;
    for (Peer* p : m_peers) n += sendTo(*p, head, payload) ? 1u : 0u;
    return n;
}

bool RemoteServer::lastShot(u32 peerId, u32& w, u32& h, Span<const u8>& rgba) const noexcept {
    for (Peer* p : m_peers) {
        if (p->info.id == peerId && p->shotW) {
            w = p->shotW;
            h = p->shotH;
            rgba = p->shot.span();
            return true;
        }
    }
    w = h = 0;
    return false;
}

} // namespace te::framework
