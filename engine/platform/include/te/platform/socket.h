#pragma once
// Socket mong cho net/ (docs/02 §4.13): UDP + TCP non-blocking, IPv4/IPv6, Windows (Winsock2) va POSIX (Linux/Android/
// Apple). Chi lop nay co #ifdef he dieu hanh; net/ dung qua API nay. Moi ham khong chan (tra 0 = chua co du lieu).
#include <te/core/containers/span.h>
#include <te/core/types.h>

namespace te::platform {

// Dia chi IPv4/IPv6 + cong.
struct NetAddress {
    u8 bytes[16] = {};
    u16 port = 0;
    bool v6 = false;

    // "127.0.0.1", "::1", "localhost" hoac ten mien (getaddrinfo, dong bo). Uu tien IPv4.
    TE_API static bool resolve(const char* host, u16 port, NetAddress& out);
    TE_API static NetAddress loopback(u16 port, bool ipv6 = false);
    TE_API static NetAddress any(u16 port, bool ipv6 = false);
    TE_API void toString(char* out, usize cap) const; // "1.2.3.4:5" / "[::1]:5"
    TE_API bool operator==(const NetAddress& o) const noexcept;
    bool operator!=(const NetAddress& o) const noexcept { return !(*this == o); }
    TE_API u64 hash() const noexcept;
};

// Khoi tao/giai phong stack socket (Windows WSAStartup; noi khac khong lam gi). Dem tham chieu.
TE_API bool netStartup();
TE_API void netCleanup();
// Byte ngau nhien an toan (BCryptGenRandom / getrandom / /dev/urandom). false = khong lay duoc (khong dung cho khoa).
TE_API bool randomBytes(void* dst, usize size);

using SocketHandle = i64;
inline constexpr SocketHandle kInvalidSocket = -1;

class UdpSocket {
public:
    UdpSocket() = default;
    ~UdpSocket() { close(); }
    TE_NONCOPYABLE(UdpSocket);
    UdpSocket(UdpSocket&& o) noexcept : m_sock(o.m_sock) { o.m_sock = kInvalidSocket; }
    UdpSocket& operator=(UdpSocket&& o) noexcept {
        if (this != &o) {
            close();
            m_sock = o.m_sock;
            o.m_sock = kInvalidSocket;
        }
        return *this;
    }

    // Mo + bind (port 0 = he chon). ipv6: socket dual-stack neu he cho.
    TE_API bool open(const NetAddress& bind);
    TE_API void close();
    bool valid() const noexcept { return m_sock != kInvalidSocket; }
    TE_API u16 localPort() const;
    TE_API bool sendTo(const NetAddress& to, const void* data, usize size);
    // >0 so byte; 0 chua co goi; <0 loi socket (goi tiep van duoc voi UDP).
    TE_API isize recvFrom(void* buf, usize cap, NetAddress& from);

private:
    SocketHandle m_sock = kInvalidSocket;
};

class TcpSocket {
public:
    TcpSocket() = default;
    ~TcpSocket() { close(); }
    TE_NONCOPYABLE(TcpSocket);
    TcpSocket(TcpSocket&& o) noexcept : m_sock(o.m_sock), m_connecting(o.m_connecting) { o.m_sock = kInvalidSocket; }
    TcpSocket& operator=(TcpSocket&& o) noexcept {
        if (this != &o) {
            close();
            m_sock = o.m_sock;
            m_connecting = o.m_connecting;
            o.m_sock = kInvalidSocket;
        }
        return *this;
    }

    // Bat dau ket noi (non-blocking). Goi pollConnect() den khi tra khac 0.
    TE_API bool connect(const NetAddress& to);
    // 1 = da noi; 0 = dang cho; -1 = that bai.
    TE_API int pollConnect();
    TE_API void close();
    bool valid() const noexcept { return m_sock != kInvalidSocket; }
    // So byte da gui (co the < size khi buffer day); <0 loi/dong.
    TE_API isize send(const void* data, usize size);
    // >0 so byte; 0 chua co; <0 dong/loi.
    TE_API isize recv(void* buf, usize cap);
    TE_API void setNoDelay(bool on);
    // Dung noi bo (listener accept).
    void adopt(SocketHandle s) noexcept {
        close();
        m_sock = s;
        m_connecting = false;
    }

private:
    SocketHandle m_sock = kInvalidSocket;
    bool m_connecting = false;
};

class TcpListener {
public:
    TcpListener() = default;
    ~TcpListener() { close(); }
    TE_NONCOPYABLE(TcpListener);

    TE_API bool listen(const NetAddress& bind, int backlog = 16);
    TE_API void close();
    bool valid() const noexcept { return m_sock != kInvalidSocket; }
    TE_API u16 localPort() const;
    // true = co ket noi moi (out da adopt, non-blocking, no-delay).
    TE_API bool accept(TcpSocket& out, NetAddress* from = nullptr);

private:
    SocketHandle m_sock = kInvalidSocket;
};

} // namespace te::platform
