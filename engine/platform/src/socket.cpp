// Socket UDP/TCP non-blocking (Winsock2 / BSD). Lop duy nhat ngoai platform_* duoc #ifdef he dieu hanh.
#include <te/platform/socket.h>

#include <te/core/hash.h>
#include <te/core/log.h>

#include <cstdio>
#include <cstring>

#if defined(TE_PLATFORM_WINDOWS)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <mstcpip.h>
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#if defined(TE_PLATFORM_LINUX)
#include <sys/random.h> // Android: getrandom can API 28 > minSdk 26 -> dung /dev/urandom
#endif
#endif

namespace te::platform {

namespace {

#if defined(TE_PLATFORM_WINDOWS)
using NativeSocket = SOCKET;
constexpr NativeSocket kNativeInvalid = INVALID_SOCKET;
using SockLen = int;
using BufLen = int; // do dai buffer send/recv theo API he
int lastError() { return WSAGetLastError(); }
bool wouldBlock(int e) { return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
bool connRefusedUdp(int e) { return e == WSAECONNRESET; } // UDP: ICMP port unreachable cua goi truoc
void closeNative(NativeSocket s) { closesocket(s); }
bool setNonBlocking(NativeSocket s) {
    u_long on = 1;
    return ioctlsocket(s, static_cast<long>(FIONBIO), &on) == 0;
}
#else
using NativeSocket = int;
constexpr NativeSocket kNativeInvalid = -1;
using SockLen = socklen_t;
using BufLen = size_t;
int lastError() { return errno; }
bool wouldBlock(int e) { return e == EWOULDBLOCK || e == EAGAIN || e == EINPROGRESS; }
bool connRefusedUdp(int e) { return e == ECONNREFUSED; }
void closeNative(NativeSocket s) { ::close(s); }
bool setNonBlocking(NativeSocket s) {
    const int flags = fcntl(s, F_GETFL, 0);
    return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}
#endif

NativeSocket toNative(SocketHandle h) { return static_cast<NativeSocket>(h); }
SocketHandle fromNative(NativeSocket s) { return static_cast<SocketHandle>(s); }

// NetAddress -> sockaddr_storage
SockLen toSockaddr(const NetAddress& a, sockaddr_storage& out) {
    std::memset(&out, 0, sizeof(out));
    if (a.v6) {
        sockaddr_in6* s6 = reinterpret_cast<sockaddr_in6*>(&out);
        s6->sin6_family = AF_INET6;
        s6->sin6_port = htons(a.port);
        std::memcpy(&s6->sin6_addr, a.bytes, 16);
        return static_cast<SockLen>(sizeof(sockaddr_in6));
    }
    sockaddr_in* s4 = reinterpret_cast<sockaddr_in*>(&out);
    s4->sin_family = AF_INET;
    s4->sin_port = htons(a.port);
    std::memcpy(&s4->sin_addr, a.bytes, 4);
    return static_cast<SockLen>(sizeof(sockaddr_in));
}

bool fromSockaddr(const sockaddr_storage& in, NetAddress& out) {
    out = NetAddress{};
    if (in.ss_family == AF_INET) {
        const sockaddr_in* s4 = reinterpret_cast<const sockaddr_in*>(&in);
        out.port = ntohs(s4->sin_port);
        std::memcpy(out.bytes, &s4->sin_addr, 4);
        return true;
    }
    if (in.ss_family == AF_INET6) {
        const sockaddr_in6* s6 = reinterpret_cast<const sockaddr_in6*>(&in);
        out.v6 = true;
        out.port = ntohs(s6->sin6_port);
        std::memcpy(out.bytes, &s6->sin6_addr, 16);
        // v4-mapped (::ffff:a.b.c.d) -> IPv4 de so sanh dia chi thong nhat
        static const u8 kMapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
        if (std::memcmp(out.bytes, kMapped, 12) == 0) {
            u8 v4[4];
            std::memcpy(v4, out.bytes + 12, 4);
            std::memset(out.bytes, 0, 16);
            std::memcpy(out.bytes, v4, 4);
            out.v6 = false;
        }
        return true;
    }
    return false;
}

NativeSocket openNative(bool v6, int type, int proto) {
    const NativeSocket s = ::socket(v6 ? AF_INET6 : AF_INET, type, proto);
    if (s == kNativeInvalid) return s;
    if (v6) {
        int off = 0; // dual-stack neu he cho
        setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&off), sizeof(off));
    }
    if (!setNonBlocking(s)) {
        closeNative(s);
        return kNativeInvalid;
    }
    return s;
}

u16 localPortOf(SocketHandle h) {
    sockaddr_storage ss;
    SockLen len = static_cast<SockLen>(sizeof(ss));
    if (getsockname(toNative(h), reinterpret_cast<sockaddr*>(&ss), &len) != 0) return 0;
    NetAddress a;
    return fromSockaddr(ss, a) ? a.port : 0;
}

int g_startupRefs = 0;

} // namespace

// --- NetAddress ---

bool NetAddress::resolve(const char* host, u16 port, NetAddress& out) {
    if (!host || !*host) return false;
    netStartup();
    {
        // IP dang so: khong can DNS (Android thieu quyen INTERNET van parse duoc, va nhanh hon)
        in_addr a4{};
        if (inet_pton(AF_INET, host, &a4) == 1) {
            out = NetAddress{};
            std::memcpy(out.bytes, &a4, 4);
            out.v6 = false;
            out.port = port;
            netCleanup();
            return true;
        }
        in6_addr a6{};
        if (inet_pton(AF_INET6, host, &a6) == 1) {
            out = NetAddress{};
            std::memcpy(out.bytes, &a6, 16);
            out.v6 = true;
            out.port = port;
            netCleanup();
            return true;
        }
    }
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* res = nullptr;
    const int gai = getaddrinfo(host, nullptr, &hints, &res);
    if (gai != 0 || !res) {
        TE_LOG_WARN("net", "getaddrinfo('%s') loi %d", host, gai);
        netCleanup();
        return false;
    }
    bool ok = false;
    // uu tien IPv4
    for (int pass = 0; pass < 2 && !ok; ++pass) {
        for (addrinfo* ai = res; ai; ai = ai->ai_next) {
            if ((pass == 0 && ai->ai_family != AF_INET) || (pass == 1 && ai->ai_family != AF_INET6)) continue;
            sockaddr_storage ss{};
            std::memcpy(&ss, ai->ai_addr, static_cast<usize>(ai->ai_addrlen) < sizeof(ss) ? ai->ai_addrlen : sizeof(ss));
            if (fromSockaddr(ss, out)) {
                out.port = port;
                ok = true;
                break;
            }
        }
    }
    freeaddrinfo(res);
    netCleanup();
    return ok;
}

NetAddress NetAddress::loopback(u16 port, bool ipv6) {
    NetAddress a;
    a.port = port;
    a.v6 = ipv6;
    if (ipv6) a.bytes[15] = 1;
    else {
        a.bytes[0] = 127;
        a.bytes[3] = 1;
    }
    return a;
}

NetAddress NetAddress::any(u16 port, bool ipv6) {
    NetAddress a;
    a.port = port;
    a.v6 = ipv6;
    return a;
}

void NetAddress::toString(char* out, usize cap) const {
    if (!out || cap == 0) return;
    char ip[64] = "?";
    if (v6) {
        sockaddr_in6 s6{};
        std::memcpy(&s6.sin6_addr, bytes, 16);
        inet_ntop(AF_INET6, &s6.sin6_addr, ip, sizeof(ip));
        std::snprintf(out, cap, "[%s]:%u", ip, port);
    } else {
        std::snprintf(out, cap, "%u.%u.%u.%u:%u", bytes[0], bytes[1], bytes[2], bytes[3], port);
    }
}

bool NetAddress::operator==(const NetAddress& o) const noexcept {
    return v6 == o.v6 && port == o.port && std::memcmp(bytes, o.bytes, v6 ? 16 : 4) == 0;
}

u64 NetAddress::hash() const noexcept {
    u64 h = hashBytes(bytes, v6 ? 16 : 4);
    return hashCombine(h, (static_cast<u64>(port) << 1) | (v6 ? 1u : 0u));
}

// --- startup / random ---

bool netStartup() {
#if defined(TE_PLATFORM_WINDOWS)
    if (g_startupRefs == 0) {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            TE_LOG_ERROR("platform", "WSAStartup that bai");
            return false;
        }
    }
#endif
    ++g_startupRefs;
    return true;
}

void netCleanup() {
    if (g_startupRefs <= 0) return;
    --g_startupRefs;
#if defined(TE_PLATFORM_WINDOWS)
    if (g_startupRefs == 0) WSACleanup();
#endif
}

bool randomBytes(void* dst, usize size) {
    if (!dst || size == 0) return true;
#if defined(TE_PLATFORM_WINDOWS)
    return BCryptGenRandom(nullptr, static_cast<PUCHAR>(dst), static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    u8* p = static_cast<u8*>(dst);
    usize got = 0;
#if defined(TE_PLATFORM_LINUX)
    while (got < size) {
        const ssize_t n = getrandom(p + got, size - got, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        got += static_cast<usize>(n);
    }
    if (got == size) return true;
#endif
    FILE* f = std::fopen("/dev/urandom", "rb");
    if (!f) return false;
    const usize n = std::fread(p + got, 1, size - got, f);
    std::fclose(f);
    return got + n == size;
#endif
}

// --- UdpSocket ---

bool UdpSocket::open(const NetAddress& bind) {
    close();
    netStartup();
    const NativeSocket s = openNative(bind.v6, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kNativeInvalid) {
        netCleanup();
        return false;
    }
    sockaddr_storage ss;
    const SockLen len = toSockaddr(bind, ss);
    if (::bind(s, reinterpret_cast<const sockaddr*>(&ss), len) != 0) {
        TE_LOG_WARN("platform", "udp bind cong %u that bai (loi %d)", bind.port, lastError());
        closeNative(s);
        netCleanup();
        return false;
    }
#if defined(TE_PLATFORM_WINDOWS)
    // Windows bao WSAECONNRESET tren recvfrom khi goi truoc bi ICMP unreachable -> tat
    DWORD bytes = 0;
    BOOL off = FALSE;
    WSAIoctl(s, SIO_UDP_CONNRESET, &off, sizeof(off), nullptr, 0, &bytes, nullptr, nullptr);
#endif
    m_sock = fromNative(s);
    return true;
}

void UdpSocket::close() {
    if (m_sock == kInvalidSocket) return;
    closeNative(toNative(m_sock));
    m_sock = kInvalidSocket;
    netCleanup();
}

u16 UdpSocket::localPort() const { return valid() ? localPortOf(m_sock) : 0; }

bool UdpSocket::sendTo(const NetAddress& to, const void* data, usize size) {
    if (!valid()) return false;
    sockaddr_storage ss;
    const SockLen len = toSockaddr(to, ss);
    const auto n = ::sendto(toNative(m_sock), static_cast<const char*>(data), static_cast<BufLen>(size), 0,
                            reinterpret_cast<const sockaddr*>(&ss), len);
    return n >= 0 && static_cast<usize>(n) == size;
}

isize UdpSocket::recvFrom(void* buf, usize cap, NetAddress& from) {
    if (!valid()) return -1;
    sockaddr_storage ss;
    SockLen len = static_cast<SockLen>(sizeof(ss));
    const auto n = ::recvfrom(toNative(m_sock), static_cast<char*>(buf), static_cast<BufLen>(cap), 0,
                              reinterpret_cast<sockaddr*>(&ss), &len);
    if (n < 0) {
        const int e = lastError();
        if (wouldBlock(e) || connRefusedUdp(e)) return 0;
        return -1;
    }
    fromSockaddr(ss, from);
    return static_cast<isize>(n);
}

// --- TcpSocket ---

bool TcpSocket::connect(const NetAddress& to) {
    close();
    netStartup();
    const NativeSocket s = openNative(to.v6, SOCK_STREAM, IPPROTO_TCP);
    if (s == kNativeInvalid) {
        netCleanup();
        return false;
    }
    sockaddr_storage ss;
    const SockLen len = toSockaddr(to, ss);
    const int r = ::connect(s, reinterpret_cast<const sockaddr*>(&ss), len);
    if (r != 0 && !wouldBlock(lastError())) {
        closeNative(s);
        netCleanup();
        return false;
    }
    m_sock = fromNative(s);
    m_connecting = r != 0;
    setNoDelay(true);
    return true;
}

int TcpSocket::pollConnect() {
    if (!valid()) return -1;
    if (!m_connecting) return 1;
    fd_set wr, ex;
    FD_ZERO(&wr);
    FD_ZERO(&ex);
    const NativeSocket s = toNative(m_sock);
    FD_SET(s, &wr);
    FD_SET(s, &ex);
    timeval tv{0, 0};
    const int r = ::select(static_cast<int>(s) + 1, nullptr, &wr, &ex, &tv);
    if (r < 0) return -1;
    if (r == 0) return 0;
    int err = 0;
    SockLen len = static_cast<SockLen>(sizeof(err));
    getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&err), &len);
    if (err != 0 || FD_ISSET(s, &ex)) return -1;
    m_connecting = false;
    return 1;
}

void TcpSocket::close() {
    if (m_sock == kInvalidSocket) return;
    closeNative(toNative(m_sock));
    m_sock = kInvalidSocket;
    m_connecting = false;
    netCleanup();
}

isize TcpSocket::send(const void* data, usize size) {
    if (!valid()) return -1;
    const auto n = ::send(toNative(m_sock), static_cast<const char*>(data), static_cast<BufLen>(size), 0);
    if (n < 0) return wouldBlock(lastError()) ? 0 : -1;
    return static_cast<isize>(n);
}

isize TcpSocket::recv(void* buf, usize cap) {
    if (!valid()) return -1;
    const auto n = ::recv(toNative(m_sock), static_cast<char*>(buf), static_cast<BufLen>(cap), 0);
    if (n == 0) return -1; // peer dong
    if (n < 0) return wouldBlock(lastError()) ? 0 : -1;
    return static_cast<isize>(n);
}

void TcpSocket::setNoDelay(bool on) {
    if (!valid()) return;
    int v = on ? 1 : 0;
    setsockopt(toNative(m_sock), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&v), sizeof(v));
}

// --- TcpListener ---

bool TcpListener::listen(const NetAddress& bind, int backlog) {
    close();
    netStartup();
    const NativeSocket s = openNative(bind.v6, SOCK_STREAM, IPPROTO_TCP);
    if (s == kNativeInvalid) {
        netCleanup();
        return false;
    }
#if !defined(TE_PLATFORM_WINDOWS)
    int reuse = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
#endif
    sockaddr_storage ss;
    const SockLen len = toSockaddr(bind, ss);
    if (::bind(s, reinterpret_cast<const sockaddr*>(&ss), len) != 0 || ::listen(s, backlog) != 0) {
        TE_LOG_WARN("platform", "tcp listen cong %u that bai (loi %d)", bind.port, lastError());
        closeNative(s);
        netCleanup();
        return false;
    }
    m_sock = fromNative(s);
    return true;
}

void TcpListener::close() {
    if (m_sock == kInvalidSocket) return;
    closeNative(toNative(m_sock));
    m_sock = kInvalidSocket;
    netCleanup();
}

u16 TcpListener::localPort() const { return valid() ? localPortOf(m_sock) : 0; }

bool TcpListener::accept(TcpSocket& out, NetAddress* from) {
    if (!valid()) return false;
    sockaddr_storage ss;
    SockLen len = static_cast<SockLen>(sizeof(ss));
    const NativeSocket c = ::accept(toNative(m_sock), reinterpret_cast<sockaddr*>(&ss), &len);
    if (c == kNativeInvalid) return false;
    if (!setNonBlocking(c)) {
        closeNative(c);
        return false;
    }
    netStartup(); // socket moi giu 1 ref (TcpSocket::close se tra)
    out.adopt(fromNative(c));
    out.setNoDelay(true);
    if (from) fromSockaddr(ss, *from);
    return true;
}

} // namespace te::platform
