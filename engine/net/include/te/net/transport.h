#pragma once
// Transport cua net/ (docs/02 §4.13). 2 lop:
//   - IDatagramLink: goi tin khong tin cay (UDP toi 1 dia chi, loopback trong bo nho, SimulatedLink boc link khac de mo
//     phong latency/jitter/mat/trung goi).
//   - ITransport: kenh message tin cay, co thu tu: KcpTransport (KCP tren IDatagramLink) va TcpTransport (khung u16 len).
// Moi API khong chan; goi update(nowMs) deu (thread net hoac moi frame).
#include <te/core/containers/span.h>
#include <te/core/containers/vector.h>
#include <te/core/time.h>
#include <te/core/types.h>
#include <te/platform/socket.h>

#include <deque>
#include <mutex>

struct IKCPCB;

namespace te::net {

inline u64 nowMs() noexcept { return nowNs() / 1000000ull; }

inline constexpr usize kMaxDatagram = 1400;         // goi UDP toi da (duoi MTU 1500 - header)
inline constexpr usize kMaxMessage = 60 * 1024;     // message tin cay toi da (KCP phan manh; TCP khung u16)
inline constexpr u16 kProtocolVersion = 1;

enum class TransportState : u8 { Disconnected = 0, Connecting, Connected, Failed };
TE_API const char* transportStateName(TransportState s) noexcept;

struct TransportStats {
    u64 bytesSent = 0, bytesRecv = 0;       // byte tren day (ca header KCP/khung)
    u64 packetsSent = 0, packetsRecv = 0;   // goi datagram (KCP) / lan send-recv (TCP)
    u64 messagesSent = 0, messagesRecv = 0; // message tin cay
    u32 rttMs = 0;                          // KCP: rx_srtt; TCP: 0 (session do bang ping)
    u32 retransmits = 0;                    // KCP: xmit tich luy (uoc luong)
};

// --- Datagram ---

class IDatagramLink {
public:
    virtual ~IDatagramLink() = default;
    virtual bool send(Span<const u8> packet) = 0;
    // >0 so byte; 0 chua co; <0 loi link.
    virtual isize recv(void* buf, usize cap) = 0;
    virtual void update(u64 nowMs) { TE_UNUSED(nowMs); }
};

// UDP noi toi 1 dia chi (bo goi tu dia chi khac).
class UdpLink final : public IDatagramLink {
public:
    // bind = nullptr: cong he chon, cung ho dia chi voi remote.
    TE_API bool open(const platform::NetAddress& remote, const platform::NetAddress* bind = nullptr);
    TE_API void close();
    bool valid() const noexcept { return m_sock.valid(); }
    u16 localPort() const { return m_sock.localPort(); }
    const platform::NetAddress& remote() const noexcept { return m_remote; }
    TE_API bool send(Span<const u8> packet) override;
    TE_API isize recv(void* buf, usize cap) override;

private:
    platform::UdpSocket m_sock;
    platform::NetAddress m_remote;
};

// Cap link loopback trong bo nho (thread-safe): a().send -> b().recv va nguoc lai. Dung cho test/simulator.
class LoopbackPipe {
public:
    class End final : public IDatagramLink {
    public:
        bool send(Span<const u8> packet) override;
        isize recv(void* buf, usize cap) override;

    private:
        friend class LoopbackPipe;
        struct Queue {
            std::mutex mutex;
            std::deque<Vector<u8>> packets;
        };
        Queue* m_out = nullptr;
        Queue* m_in = nullptr;
    };
    TE_API LoopbackPipe();
    End& a() noexcept { return m_a; }
    End& b() noexcept { return m_b; }

private:
    End::Queue m_ab, m_ba;
    End m_a, m_b;
};

// Mo phong mang (dev build): boc 1 link, tre goi gui latency ± jitter, mat lossPercent, trung dupPercent (goi trung den
// sau 1 jitter nua), goi tre nhieu hon den sau -> tu nhien co dao thu tu. RNG xorshift theo seed de lap lai duoc.
struct NetSimConfig {
    u32 latencyMs = 0;
    u32 jitterMs = 0;
    f32 lossPercent = 0.0f;
    f32 dupPercent = 0.0f;
    u32 seed = 1;
};

class SimulatedLink final : public IDatagramLink {
public:
    TE_API SimulatedLink(IDatagramLink& inner, const NetSimConfig& cfg);
    void setConfig(const NetSimConfig& cfg) noexcept { m_cfg = cfg; }
    const NetSimConfig& config() const noexcept { return m_cfg; }
    TE_API bool send(Span<const u8> packet) override;
    TE_API isize recv(void* buf, usize cap) override;
    TE_API void update(u64 nowMs) override; // day goi den han xuong inner
    u32 dropped() const noexcept { return m_dropped; }
    u32 duplicated() const noexcept { return m_duplicated; }
    u32 pending() const noexcept { return static_cast<u32>(m_pending.size()); }

private:
    u32 rand() noexcept;
    bool chance(f32 percent) noexcept;
    struct Pending {
        u64 dueMs;
        Vector<u8> data;
    };
    IDatagramLink& m_inner;
    NetSimConfig m_cfg;
    std::deque<Pending> m_pending; // khong sap: update() quet het, gui goi den han
    u64 m_now = 0;
    u32 m_rng = 1;
    u32 m_dropped = 0, m_duplicated = 0;
};

// --- Message (tin cay, co thu tu) ---

class ITransport {
public:
    virtual ~ITransport() = default;
    virtual bool connect(u64 nowMs) = 0;
    virtual void disconnect() = 0;
    virtual bool send(Span<const u8> message) = 0;
    virtual bool recv(Vector<u8>& out) = 0; // false = chua co
    virtual void update(u64 nowMs) = 0;
    virtual TransportState state() const noexcept = 0;
    virtual const TransportStats& stats() const noexcept = 0;
};

// KCP peer dung chung client/server: boc ikcpcb, output -> callback.
struct KcpConfig {
    bool nodelay = true;
    u32 intervalMs = 10;
    u32 fastResend = 2;
    bool noCongestionControl = true;
    u32 sendWindow = 128, recvWindow = 128;
    u32 mtu = 1200;
    u32 minRtoMs = 30;
};

class KcpPeer {
public:
    using OutputFn = bool (*)(void* user, Span<const u8> packet);
    TE_API KcpPeer() = default;
    TE_API ~KcpPeer();
    TE_NONCOPYABLE(KcpPeer);
    TE_API bool create(u32 conv, const KcpConfig& cfg, OutputFn output, void* user);
    TE_API void destroy();
    bool valid() const noexcept { return m_kcp != nullptr; }
    u32 conv() const noexcept { return m_conv; }
    TE_API bool send(Span<const u8> message);      // message nguyen ven (KCP tu phan manh)
    TE_API bool input(Span<const u8> packet);       // goi tu day
    TE_API bool recv(Vector<u8>& out);              // 1 message
    TE_API void update(u64 nowMs);
    TE_API u32 rttMs() const noexcept;
    TE_API u32 waitSend() const noexcept;           // goi dang cho gui (backpressure)
    TE_API u32 retransmits() const noexcept;

private:
    static int outputThunk(const char* buf, int len, IKCPCB* kcp, void* user);
    IKCPCB* m_kcp = nullptr;
    u32 m_conv = 0;
    OutputFn m_output = nullptr;
    void* m_user = nullptr;
    Vector<u8> m_scratch;
};

// Goi handshake KCP (khong qua KCP): client gui HELLO toi khi nhan ACCEPT(conv); BYE khi ngat.
inline constexpr u32 kKcpMagicHello = 0x53484554u;  // 'TEHS'
inline constexpr u32 kKcpMagicAccept = 0x41484554u; // 'TEHA'
inline constexpr u32 kKcpMagicBye = 0x42484554u;    // 'TEHB'
inline constexpr u32 kKcpMinConv = 0x100;           // conv < 0x100 va cac magic khong bao gio cap

struct KcpTransportConfig {
    KcpConfig kcp;
    u32 helloIntervalMs = 200;
    u32 connectTimeoutMs = 5000;
    u32 idleTimeoutMs = 15000; // khong nhan goi nao -> Disconnected (session ping giu song)
};

class KcpTransport final : public ITransport {
public:
    TE_API KcpTransport(IDatagramLink& link, const KcpTransportConfig& cfg = {});
    TE_API ~KcpTransport() override;
    TE_API bool connect(u64 nowMs) override;
    TE_API void disconnect() override;
    TE_API bool send(Span<const u8> message) override;
    TE_API bool recv(Vector<u8>& out) override;
    TE_API void update(u64 nowMs) override;
    TransportState state() const noexcept override { return m_state; }
    const TransportStats& stats() const noexcept override { return m_stats; }
    u32 conv() const noexcept { return m_peer.conv(); }

private:
    static bool outputThunk(void* user, Span<const u8> packet);
    void sendControl(u32 magic, u32 conv);
    IDatagramLink& m_link;
    KcpTransportConfig m_cfg;
    KcpPeer m_peer;
    TransportState m_state = TransportState::Disconnected;
    TransportStats m_stats;
    u64 m_connectStartMs = 0, m_lastHelloMs = 0, m_lastRecvMs = 0;
    u32 m_clientNonce = 0;
    std::deque<Vector<u8>> m_pendingSend; // gui truoc khi co conv
};

// TCP: khung [u16 len LE][payload]. Fallback khi UDP bi chan.
struct TcpTransportConfig {
    u32 connectTimeoutMs = 5000;
    u32 idleTimeoutMs = 15000;
};

class TcpTransport final : public ITransport {
public:
    TE_API TcpTransport(const platform::NetAddress& remote, const TcpTransportConfig& cfg = {});
    TE_API ~TcpTransport() override;
    TE_API bool connect(u64 nowMs) override;
    TE_API void disconnect() override;
    TE_API bool send(Span<const u8> message) override;
    TE_API bool recv(Vector<u8>& out) override;
    TE_API void update(u64 nowMs) override;
    TransportState state() const noexcept override { return m_state; }
    const TransportStats& stats() const noexcept override { return m_stats; }

private:
    platform::NetAddress m_remote;
    TcpTransportConfig m_cfg;
    platform::TcpSocket m_sock;
    TransportState m_state = TransportState::Disconnected;
    TransportStats m_stats;
    u64 m_connectStartMs = 0, m_lastRecvMs = 0;
    Vector<u8> m_sendBuf; // byte chua gui het
    Vector<u8> m_recvBuf; // byte chua du khung
    std::deque<Vector<u8>> m_inbox;
};

// Khung TCP dung chung client/server: tach message tu dong byte.
struct TcpFramer {
    Vector<u8> recvBuf;
    // Them byte moi; tra ve so message tach duoc vao out. false = khung hong (len = 0 hoac > kMaxMessage).
    TE_API bool push(Span<const u8> bytes, std::deque<Vector<u8>>& out);
    TE_API static void frame(Span<const u8> message, Vector<u8>& outBytes); // noi [len][payload] vao outBytes
};

} // namespace te::net
