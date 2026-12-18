#include <te/net/server.h>

#include <te/core/log.h>

#include <cstring>

namespace te::net {

namespace {
u32 getU32(const u8* p) {
    return static_cast<u32>(p[0]) | (static_cast<u32>(p[1]) << 8) | (static_cast<u32>(p[2]) << 16) | (static_cast<u32>(p[3]) << 24);
}
void putU32(u8* p, u32 v) {
    p[0] = static_cast<u8>(v);
    p[1] = static_cast<u8>(v >> 8);
    p[2] = static_cast<u8>(v >> 16);
    p[3] = static_cast<u8>(v >> 24);
}
} // namespace

NetServer::NetServer() = default;
NetServer::~NetServer() { stop(); }

bool NetServer::listen(const ServerConfig& cfg) {
    stop();
    m_cfg = cfg;
    m_stats = ServerStats{};
    bool any = false;
    if (cfg.kcp) {
        if (m_udp.open(platform::NetAddress::any(cfg.port, cfg.ipv6))) any = true;
        else TE_LOG_ERROR("net", "server: khong mo duoc UDP cong %u", cfg.port);
    }
    if (cfg.tcp) {
        if (m_tcp.listen(platform::NetAddress::any(cfg.port, cfg.ipv6))) any = true;
        else TE_LOG_ERROR("net", "server: khong mo duoc TCP cong %u", cfg.port);
    }
    if (!any) return false;
    m_listening = true;
    TE_LOG_INFO("net", "server: lang nghe udp %u / tcp %u, ma hoa %d, khoa tinh %d", udpPort(), tcpPort(), cfg.session.encrypt ? 1 : 0,
                cfg.session.serverStaticSecret ? 1 : 0);
    return true;
}

void NetServer::stop() {
    if (!m_listening) return;
    for (usize i = m_peers.size(); i-- > 0;) {
        Peer& p = *m_peers[i];
        if (p.session.state() == SessionState::Established) {
            p.session.close(0);
            pumpSession(p, nowMs());
        }
        if (!p.tcp) {
            u8 bye[8];
            putU32(bye, kKcpMagicBye);
            putU32(bye + 4, p.conv);
            m_udp.sendTo(p.addr, bye, sizeof(bye));
        } else {
            while (!p.sendBuf.empty()) { // co gang day not
                const isize n = p.sock.send(p.sendBuf.data(), p.sendBuf.size());
                if (n <= 0) break;
                const usize rest = p.sendBuf.size() - static_cast<usize>(n);
                if (rest) std::memmove(p.sendBuf.data(), p.sendBuf.data() + n, rest);
                p.sendBuf.resize(rest);
            }
        }
        dropPeer(i, false);
    }
    m_udp.close();
    m_tcp.close();
    m_events.clear();
    m_addrToPeer.clear();
    m_convToPeer.clear();
    m_listening = false;
}

u16 NetServer::udpPort() const { return m_udp.localPort(); }
u16 NetServer::tcpPort() const { return m_tcp.localPort(); }

NetServer::Peer* NetServer::findPeer(u32 id) {
    for (Peer* p : m_peers)
        if (p->id == id) return p;
    return nullptr;
}
NetServer::Peer* NetServer::findPeerByConv(u32 conv) {
    const u32* id = m_convToPeer.find(conv);
    return id ? findPeer(*id) : nullptr;
}
NetServer::Peer* NetServer::findPeerByAddr(const platform::NetAddress& a) {
    const u32* id = m_addrToPeer.find(a.hash());
    Peer* p = id ? findPeer(*id) : nullptr;
    return p && p->addr == a ? p : nullptr;
}

void NetServer::pushEvent(ServerEventType t, u32 peerId, u16 msgId, Vector<u8>* payload) {
    ServerEvent e;
    e.type = t;
    e.peerId = peerId;
    e.msgId = msgId;
    if (payload) e.payload = std::move(*payload);
    m_events.push_back(std::move(e));
}

bool NetServer::pollEvent(ServerEvent& out) {
    if (m_events.empty()) return false;
    out = std::move(m_events.front());
    m_events.pop_front();
    return true;
}

bool NetServer::kcpOutput(void* user, Span<const u8> packet) {
    Peer* p = static_cast<Peer*>(user);
    p->owner->m_stats.bytesOut += packet.size();
    return p->owner->m_udp.sendTo(p->addr, packet.data(), packet.size());
}

void NetServer::deliver(Peer& p, Span<const u8> message, u64 now) {
    p.lastRecvMs = now;
    if (!p.session.onTransportMessage(message, now)) {
        ++m_stats.rejectedPackets;
    }
}

void NetServer::pumpSession(Peer& p, u64 now) {
    Vector<u8> pkt;
    while (p.session.pollOutgoing(pkt)) {
        if (p.tcp) TcpFramer::frame(pkt.span(), p.sendBuf);
        else p.kcp.send(pkt.span());
    }
    u16 id;
    Vector<u8> payload;
    while (p.session.pollApp(id, payload)) {
        ++m_stats.messagesIn;
        pushEvent(ServerEventType::Message, p.id, id, &payload);
    }
    TE_UNUSED(now);
}

void NetServer::dropPeer(usize index, bool notify) {
    Peer* p = m_peers[index];
    if (notify) {
        pushEvent(ServerEventType::Disconnected, p->id);
        ++m_stats.dropped;
    }
    if (!p->tcp) {
        m_convToPeer.erase(p->conv);
        m_addrToPeer.erase(p->addr.hash());
    }
    m_peers.erase(index);
    delete p;
}

void NetServer::updateKcp(u64 now) {
    if (!m_udp.valid()) return;
    u8 buf[kMaxDatagram + 64];
    for (;;) {
        platform::NetAddress from;
        const isize n = m_udp.recvFrom(buf, sizeof(buf), from);
        if (n <= 0) break;
        const usize size = static_cast<usize>(n);
        m_stats.bytesIn += size;
        if (size >= 12 && getU32(buf) == kKcpMagicHello) {
            const u32 nonce = getU32(buf + 8);
            Peer* p = findPeerByAddr(from);
            if (!p) {
                if (static_cast<u32>(m_peers.size()) >= m_cfg.maxPeers) continue;
                p = new Peer();
                p->owner = this;
                p->id = m_nextPeerId++;
                p->tcp = false;
                p->addr = from;
                p->conv = m_nextConv++;
                p->lastRecvMs = now;
                if (!p->kcp.create(p->conv, m_cfg.kcpConfig, &NetServer::kcpOutput, p) || !p->session.beginServer(m_cfg.session, now)) {
                    delete p;
                    continue;
                }
                m_peers.pushBack(p);
                m_convToPeer.insert(p->conv, p->id);
                m_addrToPeer.insert(from.hash(), p->id);
                ++m_stats.accepted;
                char s[64];
                from.toString(s, sizeof(s));
                TE_LOG_INFO("net", "server: peer %u kcp conv %u tu %s", p->id, p->conv, s);
                pushEvent(ServerEventType::Connected, p->id);
            }
            u8 accept[12];
            putU32(accept, kKcpMagicAccept);
            putU32(accept + 4, p->conv);
            putU32(accept + 8, nonce);
            m_udp.sendTo(from, accept, sizeof(accept));
            m_stats.bytesOut += sizeof(accept);
            p->lastRecvMs = now;
            continue;
        }
        if (size >= 8 && getU32(buf) == kKcpMagicBye) {
            Peer* p = findPeerByConv(getU32(buf + 4));
            if (p && p->addr == from) p->alive = false;
            continue;
        }
        if (size >= 24) {
            Peer* p = findPeerByConv(getU32(buf));
            if (!p || p->addr != from) {
                ++m_stats.rejectedPackets;
                continue;
            }
            p->lastRecvMs = now;
            p->kcp.input(Span<const u8>(buf, size));
        }
    }
    Vector<u8> msg;
    for (Peer* p : m_peers) {
        if (p->tcp || !p->alive) continue;
        p->kcp.update(now);
        while (p->kcp.recv(msg)) deliver(*p, msg.span(), now);
    }
}

void NetServer::updateTcp(u64 now) {
    if (!m_tcp.valid()) return;
    for (;;) {
        platform::TcpSocket s;
        platform::NetAddress from;
        if (!m_tcp.accept(s, &from)) break;
        if (static_cast<u32>(m_peers.size()) >= m_cfg.maxPeers) continue; // s dong khi ra scope
        Peer* p = new Peer();
        p->owner = this;
        p->id = m_nextPeerId++;
        p->tcp = true;
        p->addr = from;
        p->sock = std::move(s);
        p->lastRecvMs = now;
        if (!p->session.beginServer(m_cfg.session, now)) {
            delete p;
            continue;
        }
        m_peers.pushBack(p);
        ++m_stats.accepted;
        char str[64];
        from.toString(str, sizeof(str));
        TE_LOG_INFO("net", "server: peer %u tcp tu %s", p->id, str);
        pushEvent(ServerEventType::Connected, p->id);
    }
    u8 buf[8192];
    std::deque<Vector<u8>> msgs;
    for (Peer* p : m_peers) {
        if (!p->tcp || !p->alive) continue;
        for (;;) {
            const isize n = p->sock.recv(buf, sizeof(buf));
            if (n < 0) {
                TE_LOG_INFO("net", "server: peer %u tcp dong (recv loi/het)", p->id);
                p->alive = false;
                break;
            }
            if (n == 0) break;
            m_stats.bytesIn += static_cast<u64>(n);
            if (!p->framer.push(Span<const u8>(buf, static_cast<usize>(n)), msgs)) {
                ++m_stats.rejectedPackets;
                TE_LOG_WARN("net", "server: peer %u tcp khung sai -> go", p->id);
                p->alive = false;
                break;
            }
            while (!msgs.empty()) {
                deliver(*p, msgs.front().span(), now);
                msgs.pop_front();
            }
        }
    }
}

void NetServer::update(u64 now) {
    if (!m_listening) return;
    updateKcp(now);
    updateTcp(now);
    for (Peer* p : m_peers) {
        if (!p->alive) continue;
        p->session.update(now);
        pumpSession(*p, now);
        if (p->tcp) {
            while (!p->sendBuf.empty()) {
                const isize n = p->sock.send(p->sendBuf.data(), p->sendBuf.size());
                if (n < 0) {
                    TE_LOG_INFO("net", "server: peer %u tcp dong (send loi)", p->id);
                    p->alive = false;
                    break;
                }
                if (n == 0) break;
                m_stats.bytesOut += static_cast<u64>(n);
                const usize rest = p->sendBuf.size() - static_cast<usize>(n);
                if (rest) std::memmove(p->sendBuf.data(), p->sendBuf.data() + n, rest);
                p->sendBuf.resize(rest);
            }
        }
        if (p->session.state() == SessionState::Closed) {
            // cho KCP/TCP day not DISCONNECT (300 ms) roi moi go
            if (!p->closeAtMs) {
                p->closeAtMs = now + 300;
                TE_LOG_INFO("net", "server: peer %u session dong (timeout/DISCONNECT) -> go sau 300 ms", p->id);
            } else if (now >= p->closeAtMs) {
                p->alive = false;
            }
        }
        if (now - p->lastRecvMs >= m_cfg.idleTimeoutMs) {
            TE_LOG_INFO("net", "server: peer %u idle %u ms -> go", p->id, m_cfg.idleTimeoutMs);
            p->alive = false;
        }
    }
    for (usize i = m_peers.size(); i-- > 0;) {
        if (!m_peers[i]->alive) dropPeer(i, true);
    }
    m_stats.peers = static_cast<u32>(m_peers.size());
    m_stats.kcpPeers = m_stats.tcpPeers = 0;
    for (Peer* p : m_peers) (p->tcp ? m_stats.tcpPeers : m_stats.kcpPeers)++;
}

bool NetServer::send(u32 peerId, u16 msgId, Span<const u8> payload) {
    Peer* p = findPeer(peerId);
    if (!p || !p->alive || !p->session.sendApp(msgId, payload)) return false;
    ++m_stats.messagesOut;
    pumpSession(*p, 0);
    return true;
}

void NetServer::broadcast(u16 msgId, Span<const u8> payload) {
    for (Peer* p : m_peers) {
        if (p->alive && p->session.sendApp(msgId, payload)) {
            ++m_stats.messagesOut;
            pumpSession(*p, 0);
        }
    }
}

void NetServer::disconnect(u32 peerId, u8 reason) {
    Peer* p = findPeer(peerId);
    if (!p) return;
    p->session.close(reason);
    pumpSession(*p, 0); // DISCONNECT vao KCP/TCP; update() se day di roi go peer sau 300 ms
}

u32 NetServer::peerRttMs(u32 peerId) const {
    for (Peer* p : m_peers)
        if (p->id == peerId) return p->tcp ? 0u : p->kcp.rttMs();
    return 0;
}

} // namespace te::net
