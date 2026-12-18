#pragma once
// Server dev toi gian (docs/02 §4.13, roadmap 70 "server dev toi gian"): nhan ket noi KCP/UDP va TCP tren cung may,
// 1 Session/peer (handshake + ma hoa + ping), phat su kien Connected/Disconnected/Message. Chay trong thread goi update().
// Dung cho test, sample, va lam khung cho server that (framework/ se thay bang server cua team neu co).
#include <te/core/containers/hash_map.h>
#include <te/core/containers/vector.h>
#include <te/net/session.h>
#include <te/net/transport.h>
#include <te/platform/socket.h>

#include <deque>

namespace te::net {

struct ServerConfig {
    u16 port = 0;             // 0 = he chon (test); udpPort()/tcpPort() de biet
    bool kcp = true;
    bool tcp = true;
    bool ipv6 = false;
    SessionConfig session;    // serverStaticSecret: khoa tinh (ghim); encrypt
    KcpConfig kcpConfig;
    u32 maxPeers = 256;
    u32 idleTimeoutMs = 15000; // khong nhan goi -> go peer (session timeout thuong ngan hon)
};

enum class ServerEventType : u8 { Connected = 0, Disconnected, Message };

struct ServerEvent {
    ServerEventType type = ServerEventType::Connected;
    u32 peerId = 0;
    u16 msgId = 0;
    Vector<u8> payload;
};

struct ServerStats {
    u32 peers = 0, kcpPeers = 0, tcpPeers = 0;
    u64 accepted = 0, dropped = 0;
    u64 messagesIn = 0, messagesOut = 0;
    u64 bytesIn = 0, bytesOut = 0;
    u32 rejectedPackets = 0; // sai conv/MAC/khung
};

class NetServer {
public:
    TE_API NetServer();
    TE_API ~NetServer();
    TE_NONCOPYABLE(NetServer);

    TE_API bool listen(const ServerConfig& cfg);
    TE_API void stop();
    bool listening() const noexcept { return m_listening; }
    TE_API u16 udpPort() const;
    TE_API u16 tcpPort() const;

    TE_API void update(u64 nowMs);
    TE_API bool pollEvent(ServerEvent& out);
    TE_API bool send(u32 peerId, u16 msgId, Span<const u8> payload);
    TE_API void broadcast(u16 msgId, Span<const u8> payload);
    TE_API void disconnect(u32 peerId, u8 reason = 0);
    TE_API u32 peerRttMs(u32 peerId) const; // KCP: rx_srtt; TCP: 0
    const ServerStats& stats() const noexcept { return m_stats; }

private:
    struct Peer {
        u32 id = 0;
        bool tcp = false;
        bool alive = true;
        u32 conv = 0;                 // KCP
        platform::NetAddress addr;    // KCP
        KcpPeer kcp;
        platform::TcpSocket sock;     // TCP
        TcpFramer framer;
        Vector<u8> sendBuf;
        Session session;
        u64 lastRecvMs = 0;
        u64 closeAtMs = 0;            // session dong -> go sau khi day DISCONNECT
        NetServer* owner = nullptr;
    };
    static bool kcpOutput(void* user, Span<const u8> packet);
    Peer* findPeer(u32 id);
    Peer* findPeerByConv(u32 conv);
    Peer* findPeerByAddr(const platform::NetAddress& a);
    void pushEvent(ServerEventType t, u32 peerId, u16 msgId = 0, Vector<u8>* payload = nullptr);
    void pumpSession(Peer& p, u64 nowMs); // session outgoing -> transport; app inbox -> events
    void deliver(Peer& p, Span<const u8> message, u64 nowMs);
    void dropPeer(usize index, bool notify);
    void updateKcp(u64 nowMs);
    void updateTcp(u64 nowMs);

    ServerConfig m_cfg;
    bool m_listening = false;
    platform::UdpSocket m_udp;
    platform::TcpListener m_tcp;
    Vector<Peer*> m_peers;
    HashMap<u64, u32> m_addrToPeer; // NetAddress::hash -> peer id
    HashMap<u32, u32> m_convToPeer;
    u32 m_nextPeerId = 1, m_nextConv = kKcpMinConv;
    std::deque<ServerEvent> m_events;
    ServerStats m_stats;
};

} // namespace te::net
