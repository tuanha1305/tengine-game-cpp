#pragma once
// Module net (docs/02 §4.13): client MMO. NetSystem = transport (KCP/UDP chinh, TCP fallback) + Session (X25519 ->
// XChaCha20-Poly1305, ping/clock sync) + hang doi message. Thread net nhan/gui va chay KCP moi 5 ms; main thread goi
// send()/poll() dau tick. Mo phong mang (NetSimConfig) cho dev build. Server dev: server.h. Protocol codegen: protocol.h +
// tools/protocol/protogen.py.
#include <te/core/containers/vector.h>
#include <te/core/types.h>
#include <te/net/session.h>
#include <te/net/transport.h>

#include <atomic>
#include <deque>
#include <mutex>
#include <thread>

namespace te::net {

enum class TransportKind : u8 { Kcp = 0, Tcp };

struct NetConfig {
    TransportKind transport = TransportKind::Kcp;
    bool fallbackTcp = true;        // KCP that bai (UDP bi chan) -> thu TCP cung host:port
    bool useThread = true;          // false: update() tu bom (test/deterministic)
    u32 threadIntervalMs = 5;
    bool simulate = false;          // boc link UDP bang SimulatedLink (chi KCP)
    NetSimConfig sim;
    KcpTransportConfig kcp;
    TcpTransportConfig tcp;
    SessionConfig session;          // serverStaticPublic: ghim khoa server
    u32 maxInbox = 4096;            // message cho main thread; qua -> bo cu nhat + canh bao
};

enum class NetState : u8 { Disconnected = 0, Connecting, Connected, Failed };
TE_API const char* netStateName(NetState s) noexcept;

struct NetStats {
    u64 updates = 0;
    NetState state = NetState::Disconnected;
    TransportKind transport = TransportKind::Kcp;
    u32 rttMs = 0;            // session ping (KCP + TCP)
    u32 kcpRttMs = 0;         // KCP rx_srtt
    i64 serverOffsetMs = 0;
    u64 bytesSent = 0, bytesRecv = 0, packetsSent = 0, packetsRecv = 0;
    u64 messagesSent = 0, messagesRecv = 0;
    u32 rejected = 0;         // goi session tu choi
    u32 retransmits = 0;
    u32 inboxDropped = 0;
    u32 simDropped = 0, simDuplicated = 0;
    u32 connectMs = 0;        // thoi gian tu connect() den Connected
};

struct NetMessage {
    u16 id = 0;
    Vector<u8> payload;
};

class NetSystem {
public:
    NetSystem() = default;
    ~NetSystem();
    TE_NONCOPYABLE(NetSystem);

    TE_API bool init(const NetConfig& cfg);
    TE_API void shutdown();
    // host: IP/ten mien; port UDP (KCP) = TCP. Bat dau ket noi (khong chan); theo doi qua state().
    TE_API bool connect(const char* host, u16 port);
    TE_API void disconnect();
    // Gui message app (id < 0xFF00). Truoc khi Connected: xep hang (toi da 256), gui khi xong handshake.
    TE_API bool send(u16 msgId, Span<const u8> payload);
    TE_API bool poll(NetMessage& out);
    // Main thread moi frame: cap nhat stats; khong co thread -> bom transport/session tai day.
    TE_API void update(f32 dt);
    TE_API NetState state() const noexcept;
    TE_API const NetStats& stats() const noexcept { return m_stats; }
    TE_API u64 serverTimeMs() const noexcept; // nowMs + offset
    bool isInitialized() const noexcept { return m_initialized; }
    static const char* moduleName() noexcept { return "net"; }
    // Chay 1 vong bom (thread net goi; test goi truc tiep khi useThread=false).
    TE_API void pump(u64 nowMs);

private:
    struct Conn; // transport + link + session (thuoc thread net)
    void threadMain();
    bool openTransport(TransportKind kind, u64 nowMs);
    void closeConn();

    NetConfig m_config;
    NetStats m_stats;
    bool m_initialized = false;
    mutable std::mutex m_mutex;        // bao ve m_conn, hang doi, m_stats* dang bom
    Conn* m_conn = nullptr;
    platform::NetAddress m_remote;
    char m_host[256] = {};
    u16 m_port = 0;
    bool m_triedTcp = false;
    u64 m_connectStartMs = 0;
    std::deque<NetMessage> m_outbox, m_inbox;
    std::atomic<u32> m_state{0};
    std::thread m_thread;
    std::atomic<bool> m_threadRun{false};
};

} // namespace te::net
