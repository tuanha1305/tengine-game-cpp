#include <te/net/transport.h>

#include <te/core/log.h>

#include <ikcp.h>

#include <algorithm>
#include <cstring>

namespace te::net {

const char* transportStateName(TransportState s) noexcept {
    switch (s) {
    case TransportState::Disconnected: return "disconnected";
    case TransportState::Connecting: return "connecting";
    case TransportState::Connected: return "connected";
    case TransportState::Failed: return "failed";
    }
    return "?";
}

namespace {

void putU32(u8* p, u32 v) {
    p[0] = static_cast<u8>(v);
    p[1] = static_cast<u8>(v >> 8);
    p[2] = static_cast<u8>(v >> 16);
    p[3] = static_cast<u8>(v >> 24);
}
u32 getU32(const u8* p) {
    return static_cast<u32>(p[0]) | (static_cast<u32>(p[1]) << 8) | (static_cast<u32>(p[2]) << 16) | (static_cast<u32>(p[3]) << 24);
}

} // namespace

// --- UdpLink ---

bool UdpLink::open(const platform::NetAddress& remote, const platform::NetAddress* bind) {
    m_remote = remote;
    const platform::NetAddress b = bind ? *bind : platform::NetAddress::any(0, remote.v6);
    return m_sock.open(b);
}

void UdpLink::close() { m_sock.close(); }

bool UdpLink::send(Span<const u8> packet) { return m_sock.sendTo(m_remote, packet.data(), packet.size()); }

isize UdpLink::recv(void* buf, usize cap) {
    for (;;) {
        platform::NetAddress from;
        const isize n = m_sock.recvFrom(buf, cap, from);
        if (n <= 0) return n;
        if (from == m_remote) return n;
        // goi la -> bo, doc tiep
    }
}

// --- LoopbackPipe ---

LoopbackPipe::LoopbackPipe() {
    m_a.m_out = &m_ab;
    m_a.m_in = &m_ba;
    m_b.m_out = &m_ba;
    m_b.m_in = &m_ab;
}

bool LoopbackPipe::End::send(Span<const u8> packet) {
    Vector<u8> copy;
    copy.resize(packet.size());
    if (!packet.empty()) std::memcpy(copy.data(), packet.data(), packet.size());
    std::lock_guard<std::mutex> lock(m_out->mutex);
    m_out->packets.push_back(std::move(copy));
    return true;
}

isize LoopbackPipe::End::recv(void* buf, usize cap) {
    std::lock_guard<std::mutex> lock(m_in->mutex);
    if (m_in->packets.empty()) return 0;
    Vector<u8>& p = m_in->packets.front();
    const usize n = std::min(cap, p.size());
    if (n) std::memcpy(buf, p.data(), n);
    m_in->packets.pop_front();
    return static_cast<isize>(n);
}

// --- SimulatedLink ---

SimulatedLink::SimulatedLink(IDatagramLink& inner, const NetSimConfig& cfg) : m_inner(inner), m_cfg(cfg), m_rng(cfg.seed ? cfg.seed : 1u) {}

u32 SimulatedLink::rand() noexcept {
    u32 x = m_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    m_rng = x;
    return x;
}

bool SimulatedLink::chance(f32 percent) noexcept {
    if (percent <= 0.0f) return false;
    return static_cast<f32>(rand() % 10000u) < percent * 100.0f;
}

bool SimulatedLink::send(Span<const u8> packet) {
    if (chance(m_cfg.lossPercent)) {
        ++m_dropped;
        return true; // mat goi: nguoi gui khong biet
    }
    auto enqueue = [&](u64 extra) {
        Pending p;
        p.dueMs = m_now + m_cfg.latencyMs + extra + (m_cfg.jitterMs ? rand() % (m_cfg.jitterMs + 1) : 0u);
        p.data.resize(packet.size());
        if (!packet.empty()) std::memcpy(p.data.data(), packet.data(), packet.size());
        m_pending.push_back(std::move(p));
    };
    enqueue(0);
    if (chance(m_cfg.dupPercent)) {
        ++m_duplicated;
        enqueue(m_cfg.jitterMs);
    }
    if (m_cfg.latencyMs == 0 && m_cfg.jitterMs == 0) update(m_now); // khong tre -> gui ngay
    return true;
}

isize SimulatedLink::recv(void* buf, usize cap) { return m_inner.recv(buf, cap); }

void SimulatedLink::update(u64 nowMs) {
    m_now = nowMs;
    m_inner.update(nowMs);
    for (usize i = 0; i < m_pending.size();) {
        if (m_pending[i].dueMs <= nowMs) {
            m_inner.send(m_pending[i].data.span());
            m_pending.erase(m_pending.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

// --- KcpPeer ---

KcpPeer::~KcpPeer() { destroy(); }

bool KcpPeer::create(u32 conv, const KcpConfig& cfg, OutputFn output, void* user) {
    destroy();
    m_kcp = ikcp_create(conv, this);
    if (!m_kcp) return false;
    m_conv = conv;
    m_output = output;
    m_user = user;
    ikcp_setoutput(m_kcp, &KcpPeer::outputThunk);
    ikcp_nodelay(m_kcp, cfg.nodelay ? 1 : 0, static_cast<int>(cfg.intervalMs), static_cast<int>(cfg.fastResend),
                 cfg.noCongestionControl ? 1 : 0);
    ikcp_wndsize(m_kcp, static_cast<int>(cfg.sendWindow), static_cast<int>(cfg.recvWindow));
    ikcp_setmtu(m_kcp, static_cast<int>(cfg.mtu));
    m_kcp->rx_minrto = static_cast<int>(cfg.minRtoMs);
    m_kcp->stream = 0; // giu bien message
    return true;
}

void KcpPeer::destroy() {
    if (m_kcp) {
        ikcp_release(m_kcp);
        m_kcp = nullptr;
    }
    m_conv = 0;
}

int KcpPeer::outputThunk(const char* buf, int len, IKCPCB* kcp, void* user) {
    TE_UNUSED(kcp);
    KcpPeer* self = static_cast<KcpPeer*>(user);
    if (!self || !self->m_output || len <= 0) return 0;
    const bool ok = self->m_output(self->m_user, Span<const u8>(reinterpret_cast<const u8*>(buf), static_cast<usize>(len)));
    return ok ? len : -1;
}

bool KcpPeer::send(Span<const u8> message) {
    if (!m_kcp || message.empty() || message.size() > kMaxMessage) return false;
    return ikcp_send(m_kcp, reinterpret_cast<const char*>(message.data()), static_cast<int>(message.size())) >= 0;
}

bool KcpPeer::input(Span<const u8> packet) {
    if (!m_kcp) return false;
    return ikcp_input(m_kcp, reinterpret_cast<const char*>(packet.data()), static_cast<long>(packet.size())) >= 0;
}

bool KcpPeer::recv(Vector<u8>& out) {
    if (!m_kcp) return false;
    const int size = ikcp_peeksize(m_kcp);
    if (size <= 0) return false;
    out.resize(static_cast<usize>(size));
    const int n = ikcp_recv(m_kcp, reinterpret_cast<char*>(out.data()), size);
    if (n < 0) {
        out.clear();
        return false;
    }
    out.resize(static_cast<usize>(n));
    return true;
}

void KcpPeer::update(u64 nowMs) {
    if (m_kcp) ikcp_update(m_kcp, static_cast<IUINT32>(nowMs));
}

u32 KcpPeer::rttMs() const noexcept { return m_kcp && m_kcp->rx_srtt > 0 ? static_cast<u32>(m_kcp->rx_srtt) : 0; }
u32 KcpPeer::waitSend() const noexcept { return m_kcp ? static_cast<u32>(ikcp_waitsnd(m_kcp)) : 0; }
u32 KcpPeer::retransmits() const noexcept { return m_kcp ? static_cast<u32>(m_kcp->xmit) : 0; }

// --- KcpTransport ---

KcpTransport::KcpTransport(IDatagramLink& link, const KcpTransportConfig& cfg) : m_link(link), m_cfg(cfg) {}
KcpTransport::~KcpTransport() { disconnect(); }

bool KcpTransport::outputThunk(void* user, Span<const u8> packet) {
    KcpTransport* self = static_cast<KcpTransport*>(user);
    self->m_stats.bytesSent += packet.size();
    ++self->m_stats.packetsSent;
    return self->m_link.send(packet);
}

void KcpTransport::sendControl(u32 magic, u32 conv) {
    u8 pkt[12];
    putU32(pkt, magic);
    putU32(pkt + 4, conv);
    putU32(pkt + 8, m_clientNonce);
    m_link.send(Span<const u8>(pkt, sizeof(pkt)));
    m_stats.bytesSent += sizeof(pkt);
    ++m_stats.packetsSent;
}

bool KcpTransport::connect(u64 now) {
    disconnect();
    m_state = TransportState::Connecting;
    m_connectStartMs = now;
    m_lastRecvMs = now;
    m_lastHelloMs = 0;
    m_clientNonce = static_cast<u32>(now * 2654435761ull) | 1u;
    m_stats = TransportStats{};
    update(now);
    return true;
}

void KcpTransport::disconnect() {
    if (m_peer.valid() && m_state == TransportState::Connected) {
        for (int i = 0; i < 3; ++i) sendControl(kKcpMagicBye, m_peer.conv());
    }
    m_peer.destroy();
    m_pendingSend.clear();
    m_state = TransportState::Disconnected;
}

bool KcpTransport::send(Span<const u8> message) {
    if (message.empty() || message.size() > kMaxMessage) return false;
    if (m_state == TransportState::Connected) {
        if (!m_peer.send(message)) return false;
        ++m_stats.messagesSent;
        return true;
    }
    if (m_state == TransportState::Connecting) {
        Vector<u8> copy;
        copy.resize(message.size());
        std::memcpy(copy.data(), message.data(), message.size());
        m_pendingSend.push_back(std::move(copy));
        return true;
    }
    return false;
}

bool KcpTransport::recv(Vector<u8>& out) {
    if (m_state != TransportState::Connected) return false;
    if (!m_peer.recv(out)) return false;
    ++m_stats.messagesRecv;
    return true;
}

void KcpTransport::update(u64 now) {
    if (m_state == TransportState::Disconnected || m_state == TransportState::Failed) return;
    m_link.update(now);
    // nhan
    u8 buf[kMaxDatagram + 64];
    for (;;) {
        const isize n = m_link.recv(buf, sizeof(buf));
        if (n <= 0) break;
        m_stats.bytesRecv += static_cast<u64>(n);
        ++m_stats.packetsRecv;
        m_lastRecvMs = now;
        const usize size = static_cast<usize>(n);
        if (size >= 12 && getU32(buf) == kKcpMagicAccept) {
            if (m_state == TransportState::Connecting && getU32(buf + 8) == m_clientNonce) {
                const u32 conv = getU32(buf + 4);
                if (conv >= kKcpMinConv && m_peer.create(conv, m_cfg.kcp, &KcpTransport::outputThunk, this)) {
                    m_state = TransportState::Connected;
                    TE_LOG_INFO("net", "kcp: ket noi conv %u sau %llu ms", conv, static_cast<unsigned long long>(now - m_connectStartMs));
                    for (Vector<u8>& m : m_pendingSend) {
                        if (m_peer.send(m.span())) ++m_stats.messagesSent;
                    }
                    m_pendingSend.clear();
                }
            }
            continue;
        }
        if (size >= 8 && getU32(buf) == kKcpMagicBye) {
            if (m_state == TransportState::Connected && getU32(buf + 4) == m_peer.conv()) {
                TE_LOG_INFO("net", "kcp: server ngat (bye)");
                m_peer.destroy();
                m_state = TransportState::Disconnected;
                return;
            }
            continue;
        }
        if (m_state == TransportState::Connected && size >= 24 && getU32(buf) == m_peer.conv()) {
            m_peer.input(Span<const u8>(buf, size));
        }
    }
    if (m_state == TransportState::Connecting) {
        if (now - m_connectStartMs >= m_cfg.connectTimeoutMs) {
            TE_LOG_WARN("net", "kcp: het han ket noi (%u ms)", m_cfg.connectTimeoutMs);
            m_state = TransportState::Failed;
            m_pendingSend.clear();
            return;
        }
        if (m_lastHelloMs == 0 || now - m_lastHelloMs >= m_cfg.helloIntervalMs) {
            m_lastHelloMs = now;
            sendControl(kKcpMagicHello, kProtocolVersion);
        }
        return;
    }
    if (m_state == TransportState::Connected) {
        if (now - m_lastRecvMs >= m_cfg.idleTimeoutMs) {
            TE_LOG_WARN("net", "kcp: mat ket noi (khong nhan goi %u ms)", m_cfg.idleTimeoutMs);
            m_peer.destroy();
            m_state = TransportState::Disconnected;
            return;
        }
        m_peer.update(now);
        m_stats.rttMs = m_peer.rttMs();
        m_stats.retransmits = m_peer.retransmits();
    }
}

// --- TcpFramer ---

void TcpFramer::frame(Span<const u8> message, Vector<u8>& outBytes) {
    const u16 len = static_cast<u16>(message.size());
    outBytes.pushBack(static_cast<u8>(len));
    outBytes.pushBack(static_cast<u8>(len >> 8));
    const usize at = outBytes.size();
    outBytes.resize(at + message.size());
    if (!message.empty()) std::memcpy(outBytes.data() + at, message.data(), message.size());
}

bool TcpFramer::push(Span<const u8> bytes, std::deque<Vector<u8>>& out) {
    const usize at = recvBuf.size();
    recvBuf.resize(at + bytes.size());
    if (!bytes.empty()) std::memcpy(recvBuf.data() + at, bytes.data(), bytes.size());
    usize pos = 0;
    while (recvBuf.size() - pos >= 2) {
        const usize len = static_cast<usize>(recvBuf[pos]) | (static_cast<usize>(recvBuf[pos + 1]) << 8);
        if (len == 0 || len > kMaxMessage) {
            recvBuf.clear();
            return false;
        }
        if (recvBuf.size() - pos - 2 < len) break;
        Vector<u8> msg;
        msg.resize(len);
        std::memcpy(msg.data(), recvBuf.data() + pos + 2, len);
        out.push_back(std::move(msg));
        pos += 2 + len;
    }
    if (pos > 0) {
        const usize rest = recvBuf.size() - pos;
        if (rest) std::memmove(recvBuf.data(), recvBuf.data() + pos, rest);
        recvBuf.resize(rest);
    }
    return true;
}

// --- TcpTransport ---

TcpTransport::TcpTransport(const platform::NetAddress& remote, const TcpTransportConfig& cfg) : m_remote(remote), m_cfg(cfg) {}
TcpTransport::~TcpTransport() { disconnect(); }

bool TcpTransport::connect(u64 now) {
    disconnect();
    m_stats = TransportStats{};
    if (!m_sock.connect(m_remote)) {
        m_state = TransportState::Failed;
        return false;
    }
    m_state = TransportState::Connecting;
    m_connectStartMs = now;
    m_lastRecvMs = now;
    return true;
}

void TcpTransport::disconnect() {
    m_sock.close();
    m_sendBuf.clear();
    m_recvBuf.clear();
    m_inbox.clear();
    m_state = TransportState::Disconnected;
}

bool TcpTransport::send(Span<const u8> message) {
    if (message.empty() || message.size() > kMaxMessage) return false;
    if (m_state != TransportState::Connected && m_state != TransportState::Connecting) return false;
    TcpFramer::frame(message, m_sendBuf);
    ++m_stats.messagesSent;
    return true;
}

bool TcpTransport::recv(Vector<u8>& out) {
    if (m_inbox.empty()) return false;
    out = std::move(m_inbox.front());
    m_inbox.pop_front();
    ++m_stats.messagesRecv;
    return true;
}

void TcpTransport::update(u64 now) {
    if (m_state == TransportState::Connecting) {
        const int r = m_sock.pollConnect();
        if (r < 0 || now - m_connectStartMs >= m_cfg.connectTimeoutMs) {
            TE_LOG_WARN("net", "tcp: ket noi that bai/het han");
            m_sock.close();
            m_state = TransportState::Failed;
            return;
        }
        if (r == 0) return;
        m_state = TransportState::Connected;
        m_lastRecvMs = now;
        TE_LOG_INFO("net", "tcp: ket noi sau %llu ms", static_cast<unsigned long long>(now - m_connectStartMs));
    }
    if (m_state != TransportState::Connected) return;
    // gui
    while (!m_sendBuf.empty()) {
        const isize n = m_sock.send(m_sendBuf.data(), m_sendBuf.size());
        if (n < 0) {
            TE_LOG_WARN("net", "tcp: gui loi -> ngat");
            disconnect();
            return;
        }
        if (n == 0) break;
        m_stats.bytesSent += static_cast<u64>(n);
        ++m_stats.packetsSent;
        const usize rest = m_sendBuf.size() - static_cast<usize>(n);
        if (rest) std::memmove(m_sendBuf.data(), m_sendBuf.data() + n, rest);
        m_sendBuf.resize(rest);
    }
    // nhan
    u8 buf[8192];
    TcpFramer framer;
    framer.recvBuf = std::move(m_recvBuf);
    for (;;) {
        const isize n = m_sock.recv(buf, sizeof(buf));
        if (n < 0) {
            TE_LOG_INFO("net", "tcp: server dong ket noi");
            disconnect();
            return;
        }
        if (n == 0) break;
        m_stats.bytesRecv += static_cast<u64>(n);
        ++m_stats.packetsRecv;
        m_lastRecvMs = now;
        if (!framer.push(Span<const u8>(buf, static_cast<usize>(n)), m_inbox)) {
            TE_LOG_WARN("net", "tcp: khung hong -> ngat");
            disconnect();
            return;
        }
    }
    m_recvBuf = std::move(framer.recvBuf);
    if (now - m_lastRecvMs >= m_cfg.idleTimeoutMs) {
        TE_LOG_WARN("net", "tcp: mat ket noi (khong nhan byte %u ms)", m_cfg.idleTimeoutMs);
        disconnect();
    }
}

} // namespace te::net
