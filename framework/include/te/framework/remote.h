#pragma once
// Device remote (editor <-> thiet bi, roadmap 64): kenh TCP rieng, khung [len u16][payload] (net::TcpFramer), payload
// la dong text ASCII de doc log duoc: lenh = "<ten> <doi so...>" + tuy chon "\n<du lieu>" (script).
//   Thiet bi -> editor: "hello <ten> <nen tang> <phien ban>", "stat <k=v ...>", "log <muc> <dong>", "ok <lenh>", "err <lenh> <ly do>"
//   Editor -> thiet bi: "cvar <ten> <gia tri>", "goto <x> <y> <z>", "script <ten>\n<nguon Luau>", "reload", "ping",
//                        "screenshot" (thiet bi tra "shot <w> <h>\n<RGBA8 1/4 do phan giai>" neu app ho tro)
// App (viewer) la nguoi thuc thi: RemoteClient chi noi/nhan/queue lenh; RemoteServer chi nhan hello/stat/log + gui lenh.
// Android: setprop debug.tengine.remote <ip:cong> (adb reverse tcp:7790 tcp:7790 + 127.0.0.1:7790 khi firewall chan).
#include <te/core/containers/vector.h>
#include <te/core/types.h>
#include <te/platform/socket.h>

#include <deque>

namespace te::framework {

inline constexpr u16 kRemoteDefaultPort = 7790;
inline constexpr usize kRemoteMaxPayload = 60 * 1024; // = net::kMaxMessage (script lon hon -> cat/tu choi)

struct RemoteCommand {
    char cmd[16] = {};
    char args[256] = {};
    Span<const u8> payload; // phan sau '\n' dau tien (script) - chi hop le toi lan poll tiep theo
};

// Phia thiet bi / app.
class RemoteClient {
public:
    RemoteClient() = default;
    TE_API ~RemoteClient();
    TE_NONCOPYABLE(RemoteClient);

    // Bat dau noi (non-blocking); mat ket noi -> tu noi lai moi reconnectMs. name: ten hien tren editor.
    TE_API bool connect(const char* host, u16 port, const char* name, const char* platformName, u32 reconnectMs = 3000);
    TE_API void disconnect();
    TE_API void update(u64 nowMs); // poll connect/recv/send
    bool connected() const noexcept { return m_state == State::Connected; }
    bool enabled() const noexcept { return m_state != State::Idle; }
    TE_API bool poll(RemoteCommand& out); // lay lenh ke tiep (payload tro vao bo dem noi bo)
    TE_API bool sendStat(const char* text);
    TE_API bool sendLog(const char* level, const char* text);
    TE_API bool sendOk(const char* cmd);
    TE_API bool sendErr(const char* cmd, const char* why);
    TE_API bool sendRaw(const char* head, Span<const u8> payload = {}); // "head\n<payload>"
    u32 reconnects() const noexcept { return m_reconnects; }
    u32 commandsReceived() const noexcept { return m_commands; }

private:
    enum class State : u8 { Idle, Connecting, Connected, Waiting };
    bool sendFrame(Span<const u8> bytes);
    void flush();
    void fail(u64 nowMs);

    State m_state = State::Idle;
    platform::NetAddress m_addr;
    platform::TcpSocket m_sock;
    char m_name[48] = {};
    char m_platform[32] = {};
    u32 m_reconnectMs = 3000;
    u64 m_retryAtMs = 0;
    u32 m_reconnects = 0, m_commands = 0;
    Vector<u8> m_sendBuf, m_recvBuf, m_current;
    std::deque<Vector<u8>> m_inbox;
    bool m_resolved = false;
};

struct RemotePeerInfo {
    u32 id = 0;
    char name[48] = {};
    char platform[32] = {};
    char address[64] = {};
    char lastStat[256] = {};
    char lastLog[256] = {};
    u64 connectedMs = 0, lastSeenMs = 0;
    u32 stats = 0, logs = 0, acks = 0, errors = 0;
};

// Phia editor.
class RemoteServer {
public:
    RemoteServer() = default;
    TE_API ~RemoteServer();
    TE_NONCOPYABLE(RemoteServer);

    TE_API bool start(u16 port = kRemoteDefaultPort, bool ipv6 = false);
    TE_API void stop();
    bool running() const noexcept { return m_listener.valid(); }
    TE_API u16 port() const;
    TE_API void update(u64 nowMs); // accept + recv (timeout 15 s khong goi -> go)
    u32 peerCount() const noexcept { return static_cast<u32>(m_peers.size()); }
    TE_API const RemotePeerInfo* peer(u32 index) const noexcept;
    TE_API const RemotePeerInfo* findPeer(u32 id) const noexcept;
    // Gui lenh: "cvar r.msaa 2", "goto 1 2 3", "reload", "ping"; script = head "script <ten>" + payload nguon.
    TE_API bool send(u32 peerId, const char* head, Span<const u8> payload = {});
    TE_API u32 broadcast(const char* head, Span<const u8> payload = {});
    // Dong log/stat moi nhat cua moi peer duoc giu trong RemotePeerInfo; log day du qua callback (tuy chon).
    using LogFn = void (*)(void* user, u32 peerId, const char* line);
    void setLogSink(LogFn fn, void* user) noexcept {
        m_logFn = fn;
        m_logUser = user;
    }
    u32 framesIn() const noexcept { return m_framesIn; }
    u32 framesOut() const noexcept { return m_framesOut; }
    // Tra loi "shot" moi nhat (RGBA8) cua peer: w/h = 0 neu chua co.
    TE_API bool lastShot(u32 peerId, u32& w, u32& h, Span<const u8>& rgba) const noexcept;

private:
    struct Peer {
        RemotePeerInfo info;
        platform::TcpSocket sock;
        Vector<u8> recvBuf, sendBuf, shot;
        u32 shotW = 0, shotH = 0;
        std::deque<Vector<u8>> inbox;
    };
    void handle(Peer& p, Span<const u8> frame, u64 nowMs);
    bool sendTo(Peer& p, const char* head, Span<const u8> payload);

    platform::TcpListener m_listener;
    Vector<Peer*> m_peers;
    u32 m_nextId = 1;
    u32 m_framesIn = 0, m_framesOut = 0;
    LogFn m_logFn = nullptr;
    void* m_logUser = nullptr;
};

// Dong goi/parse khung dung chung (test): "head\npayload" -> frame bytes.
TE_API void remoteFrame(const char* head, Span<const u8> payload, Vector<u8>& out);
TE_API bool remoteParse(Span<const u8> frame, RemoteCommand& out); // cmd = tu dau, args = phan con lai dong dau

} // namespace te::framework
