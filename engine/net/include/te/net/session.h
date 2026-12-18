#pragma once
// Session (docs/02 §4.13): handshake X25519 -> khoa XChaCha20-Poly1305 moi chieu, heartbeat (RTT + lech dong ho server),
// tach message app [u16 id][payload]. Khong phu thuoc transport: feed message vao onTransportMessage, lay goi can gui bang
// pollOutgoing. Dung cho ca client (beginClient) va server (beginServer, 1 Session/peer).
//
// Goi: [u8 type] ... type 1 HELLO (client): [u16 version][32 ephPub][u8 flags]; type 2 WELCOME (server): [32 ephPub]
// [16 token]; type 3 DATA: [u32 counter][cipher][16 mac], AD = type|counter, nonce = counter (LE 8 byte) + 16 byte 0.
// Khoa: shared = X25519(eph, eph) [|| X25519(eph_client, static_server) neu client ghim khoa server]; k_c2s/k_s2c =
// BLAKE2b-32(shared || "c2s"/"s2c"). Monocypher, tuong thich libsodium crypto_aead_xchacha20poly1305_ietf.
#include <te/core/containers/span.h>
#include <te/core/containers/vector.h>
#include <te/core/types.h>

#include <deque>

namespace te::net {

inline constexpr u16 kMsgPing = 0xFFF0;       // [u64 clientTimeMs]
inline constexpr u16 kMsgPong = 0xFFF1;       // [u64 clientTimeMs][u64 serverTimeMs]
inline constexpr u16 kMsgDisconnect = 0xFFF2; // [u8 reason]
inline constexpr u16 kMsgReservedMin = 0xFF00; // id >= 0xFF00 danh cho session

enum class SessionState : u8 { Idle = 0, Handshaking, Established, Closed };
TE_API const char* sessionStateName(SessionState s) noexcept;

struct SessionConfig {
    u32 heartbeatMs = 2000;       // client gui ping
    u32 timeoutMs = 10000;        // khong nhan goi hop le -> Closed
    u32 handshakeTimeoutMs = 5000;
    const u8* serverStaticPublic = nullptr; // client: ghim khoa cong khai server (32 byte) -> chong MITM; nullptr = chi ephemeral
    const u8* serverStaticSecret = nullptr; // server: khoa bi mat tinh (32 byte); nullptr = khong ho tro ghim
    bool encrypt = true;          // false: DATA khong ma hoa (debug; van co counter)
};

struct SessionStats {
    u64 sent = 0, received = 0;   // message app
    u64 bytesSent = 0, bytesRecv = 0;
    u32 rejected = 0;             // goi sai MAC/counter/dinh dang
    u32 pings = 0;
    u32 rttMs = 0;
    i64 serverOffsetMs = 0;       // serverTime - localTime (client)
};

class Session {
public:
    TE_API Session();
    TE_API ~Session();
    TE_NONCOPYABLE(Session);

    TE_API bool beginClient(const SessionConfig& cfg, u64 nowMs);
    TE_API bool beginServer(const SessionConfig& cfg, u64 nowMs);
    TE_API void close(u8 reason = 0); // gui DISCONNECT (neu dang Established) roi Closed
    TE_API void reset();

    // Goi tu transport (1 message tin cay). false = goi bi tu choi (da dem rejected).
    TE_API bool onTransportMessage(Span<const u8> packet, u64 nowMs);
    TE_API void update(u64 nowMs);
    TE_API bool sendApp(u16 msgId, Span<const u8> payload);
    TE_API bool pollApp(u16& msgId, Vector<u8>& payload);
    TE_API bool pollOutgoing(Vector<u8>& packet);

    SessionState state() const noexcept { return m_state; }
    const SessionStats& stats() const noexcept { return m_stats; }
    bool isServer() const noexcept { return m_server; }
    const u8* sessionToken() const noexcept { return m_token; }
    // Thoi gian server uoc luong (client): nowMs + offset.
    u64 serverTimeMs(u64 nowMs) const noexcept { return static_cast<u64>(static_cast<i64>(nowMs) + m_stats.serverOffsetMs); }
    // Khoa cong khai tinh tu khoa bi mat (server tao 1 lan, client ghim).
    TE_API static void publicKeyFromSecret(const u8 secret[32], u8 outPublic[32]);
    TE_API static bool generateSecret(u8 outSecret[32]);

private:
    void deriveKeys(const u8 peerEphPub[32], const u8* staticTerm);
    bool encryptSend(u16 msgId, Span<const u8> payload);
    bool handleData(Span<const u8> packet, u64 nowMs);
    void handleControl(u16 msgId, Span<const u8> payload, u64 nowMs);
    void queueOut(Span<const u8> packet);

    SessionConfig m_cfg;
    SessionState m_state = SessionState::Idle;
    SessionStats m_stats;
    bool m_server = false;
    u8 m_ephSecret[32] = {}, m_ephPublic[32] = {};
    u8 m_sendKey[32] = {}, m_recvKey[32] = {};
    u8 m_token[16] = {};
    u64 m_sendCounter = 0, m_recvCounter = 0;
    u64 m_startMs = 0, m_lastRecvMs = 0, m_lastPingMs = 0;
    std::deque<Vector<u8>> m_outgoing;
    struct AppMsg {
        u16 id;
        Vector<u8> payload;
    };
    std::deque<AppMsg> m_inbox;
    Vector<u8> m_scratch;
};

} // namespace te::net
