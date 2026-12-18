#include <te/net/session.h>

#include <te/core/log.h>
#include <te/net/protocol.h>
#include <te/net/transport.h>
#include <te/platform/socket.h>

#include <monocypher.h>

#include <cstring>

namespace te::net {

namespace {
constexpr u8 kTypeHello = 1, kTypeWelcome = 2, kTypeData = 3;
constexpr u8 kHelloFlagWantStatic = 1;
constexpr usize kMacBytes = 16;
constexpr usize kDataHeader = 1 + 4; // type + counter

void makeNonce(u64 counter, u8 out[24]) {
    std::memset(out, 0, 24);
    for (int i = 0; i < 8; ++i) out[i] = static_cast<u8>(counter >> (8 * i));
}
} // namespace

const char* sessionStateName(SessionState s) noexcept {
    switch (s) {
    case SessionState::Idle: return "idle";
    case SessionState::Handshaking: return "handshaking";
    case SessionState::Established: return "established";
    case SessionState::Closed: return "closed";
    }
    return "?";
}

Session::Session() = default;
Session::~Session() { reset(); }

void Session::publicKeyFromSecret(const u8 secret[32], u8 outPublic[32]) { crypto_x25519_public_key(outPublic, secret); }
bool Session::generateSecret(u8 outSecret[32]) { return platform::randomBytes(outSecret, 32); }

void Session::reset() {
    crypto_wipe(m_ephSecret, sizeof(m_ephSecret));
    crypto_wipe(m_sendKey, sizeof(m_sendKey));
    crypto_wipe(m_recvKey, sizeof(m_recvKey));
    m_state = SessionState::Idle;
    m_stats = SessionStats{};
    m_sendCounter = m_recvCounter = 0;
    m_outgoing.clear();
    m_inbox.clear();
}

bool Session::beginClient(const SessionConfig& cfg, u64 nowMs) {
    reset();
    m_cfg = cfg;
    m_server = false;
    if (!generateSecret(m_ephSecret)) {
        TE_LOG_ERROR("net", "session: khong lay duoc byte ngau nhien");
        return false;
    }
    crypto_x25519_public_key(m_ephPublic, m_ephSecret);
    m_state = SessionState::Handshaking;
    m_startMs = m_lastRecvMs = nowMs;
    m_lastPingMs = 0;
    Vector<u8> pkt;
    ByteWriter w(pkt);
    w.u8_(kTypeHello);
    w.u16_(kProtocolVersion);
    w.bytesRaw(m_ephPublic, 32);
    w.u8_(cfg.serverStaticPublic ? kHelloFlagWantStatic : 0);
    queueOut(pkt.span());
    return true;
}

bool Session::beginServer(const SessionConfig& cfg, u64 nowMs) {
    reset();
    m_cfg = cfg;
    m_server = true;
    if (!generateSecret(m_ephSecret) || !platform::randomBytes(m_token, sizeof(m_token))) {
        TE_LOG_ERROR("net", "session: khong lay duoc byte ngau nhien");
        return false;
    }
    crypto_x25519_public_key(m_ephPublic, m_ephSecret);
    m_state = SessionState::Handshaking;
    m_startMs = m_lastRecvMs = nowMs;
    return true;
}

void Session::close(u8 reason) {
    if (m_state == SessionState::Established) {
        const u8 r = reason;
        encryptSend(kMsgDisconnect, Span<const u8>(&r, 1));
    }
    m_state = SessionState::Closed;
}

void Session::queueOut(Span<const u8> packet) {
    Vector<u8> copy;
    copy.resize(packet.size());
    if (!packet.empty()) std::memcpy(copy.data(), packet.data(), packet.size());
    m_stats.bytesSent += packet.size();
    m_outgoing.push_back(std::move(copy));
}

void Session::deriveKeys(const u8 peerEphPub[32], const u8* staticTerm) {
    u8 shared[32];
    crypto_x25519(shared, m_ephSecret, peerEphPub);
    u8 material[64 + 3];
    usize n = 0;
    std::memcpy(material, shared, 32);
    n = 32;
    if (staticTerm) {
        std::memcpy(material + n, staticTerm, 32);
        n += 32;
    }
    u8 c2s[32], s2c[32];
    std::memcpy(material + n, "c2s", 3);
    crypto_blake2b(c2s, 32, material, n + 3);
    std::memcpy(material + n, "s2c", 3);
    crypto_blake2b(s2c, 32, material, n + 3);
    if (m_server) {
        std::memcpy(m_sendKey, s2c, 32);
        std::memcpy(m_recvKey, c2s, 32);
    } else {
        std::memcpy(m_sendKey, c2s, 32);
        std::memcpy(m_recvKey, s2c, 32);
    }
    crypto_wipe(shared, 32);
    crypto_wipe(material, sizeof(material));
    crypto_wipe(m_ephSecret, 32); // forward secrecy: khong can nua
}

bool Session::encryptSend(u16 msgId, Span<const u8> payload) {
    if (m_state != SessionState::Established) return false;
    const u64 counter = m_sendCounter++;
    Vector<u8>& pkt = m_scratch;
    pkt.clear();
    pkt.pushBack(kTypeData);
    for (int i = 0; i < 4; ++i) pkt.pushBack(static_cast<u8>(counter >> (8 * i)));
    // plaintext = [u16 id][payload]
    const usize plainSize = 2 + payload.size();
    Vector<u8> plain;
    plain.resize(plainSize);
    plain[0] = static_cast<u8>(msgId);
    plain[1] = static_cast<u8>(msgId >> 8);
    if (!payload.empty()) std::memcpy(plain.data() + 2, payload.data(), payload.size());
    const usize at = pkt.size();
    if (m_cfg.encrypt) {
        pkt.resize(at + plainSize + kMacBytes);
        u8 nonce[24];
        makeNonce(counter, nonce);
        crypto_aead_lock(pkt.data() + at, pkt.data() + at + plainSize, m_sendKey, nonce, pkt.data(), kDataHeader, plain.data(), plainSize);
    } else {
        pkt.resize(at + plainSize);
        std::memcpy(pkt.data() + at, plain.data(), plainSize);
    }
    queueOut(pkt.span());
    return true;
}

bool Session::sendApp(u16 msgId, Span<const u8> payload) {
    if (msgId >= kMsgReservedMin) return false;
    if (!encryptSend(msgId, payload)) return false;
    ++m_stats.sent;
    return true;
}

bool Session::pollApp(u16& msgId, Vector<u8>& payload) {
    if (m_inbox.empty()) return false;
    msgId = m_inbox.front().id;
    payload = std::move(m_inbox.front().payload);
    m_inbox.pop_front();
    return true;
}

bool Session::pollOutgoing(Vector<u8>& packet) {
    if (m_outgoing.empty()) return false;
    packet = std::move(m_outgoing.front());
    m_outgoing.pop_front();
    return true;
}

bool Session::onTransportMessage(Span<const u8> packet, u64 nowMs) {
    if (packet.empty() || m_state == SessionState::Closed || m_state == SessionState::Idle) {
        ++m_stats.rejected;
        return false;
    }
    m_stats.bytesRecv += packet.size();
    const u8 type = packet[0];
    if (type == kTypeHello) {
        if (!m_server || m_state != SessionState::Handshaking || packet.size() < 1 + 2 + 32 + 1) {
            ++m_stats.rejected;
            return false;
        }
        ByteReader r(Span<const u8>(packet.data() + 1, packet.size() - 1));
        const u16 version = r.u16_();
        u8 peerPub[32];
        r.bytesRaw(peerPub, 32);
        const u8 flags = r.u8_();
        if (!r.ok() || version != kProtocolVersion) {
            TE_LOG_WARN("net", "session: HELLO phien ban %u != %u", version, kProtocolVersion);
            ++m_stats.rejected;
            return false;
        }
        u8 staticTerm[32];
        const u8* st = nullptr;
        if (flags & kHelloFlagWantStatic) {
            if (!m_cfg.serverStaticSecret) {
                TE_LOG_WARN("net", "session: client ghim khoa server nhung server khong co khoa tinh");
                ++m_stats.rejected;
                return false;
            }
            crypto_x25519(staticTerm, m_cfg.serverStaticSecret, peerPub);
            st = staticTerm;
        }
        Vector<u8> pkt;
        ByteWriter w(pkt);
        w.u8_(kTypeWelcome);
        w.bytesRaw(m_ephPublic, 32);
        w.bytesRaw(m_token, 16);
        queueOut(pkt.span());
        deriveKeys(peerPub, st);
        crypto_wipe(staticTerm, 32);
        m_state = SessionState::Established;
        m_lastRecvMs = nowMs;
        return true;
    }
    if (type == kTypeWelcome) {
        if (m_server || m_state != SessionState::Handshaking || packet.size() < 1 + 32 + 16) {
            ++m_stats.rejected;
            return false;
        }
        u8 peerPub[32];
        std::memcpy(peerPub, packet.data() + 1, 32);
        std::memcpy(m_token, packet.data() + 33, 16);
        u8 staticTerm[32];
        const u8* st = nullptr;
        if (m_cfg.serverStaticPublic) {
            crypto_x25519(staticTerm, m_ephSecret, m_cfg.serverStaticPublic);
            st = staticTerm;
        }
        deriveKeys(peerPub, st);
        crypto_wipe(staticTerm, 32);
        m_state = SessionState::Established;
        m_lastRecvMs = nowMs;
        m_lastPingMs = 0; // ping ngay
        return true;
    }
    if (type == kTypeData) {
        return handleData(packet, nowMs);
    }
    ++m_stats.rejected;
    return false;
}

bool Session::handleData(Span<const u8> packet, u64 nowMs) {
    if (m_state != SessionState::Established || packet.size() < kDataHeader + 2 + (m_cfg.encrypt ? kMacBytes : 0)) {
        ++m_stats.rejected;
        return false;
    }
    u32 counter32 = 0;
    for (int i = 0; i < 4; ++i) counter32 |= static_cast<u32>(packet[1 + static_cast<usize>(i)]) << (8 * i);
    // counter 64-bit khoi phuc tu 32 bit thap (transport co thu tu: counter tang dan, cho phep nhay <= 2^31)
    const u64 expected = m_recvCounter;
    u64 counter = (expected & ~0xFFFFFFFFull) | counter32;
    if (counter + 0x80000000ull < expected) counter += 0x100000000ull;
    if (counter < expected) { // lap lai / cu
        ++m_stats.rejected;
        return false;
    }
    const usize bodySize = packet.size() - kDataHeader - (m_cfg.encrypt ? kMacBytes : 0);
    Vector<u8>& plain = m_scratch;
    plain.resize(bodySize);
    if (m_cfg.encrypt) {
        u8 nonce[24];
        makeNonce(counter, nonce);
        if (crypto_aead_unlock(plain.data(), packet.data() + kDataHeader + bodySize, m_recvKey, nonce, packet.data(), kDataHeader,
                               packet.data() + kDataHeader, bodySize) != 0) {
            ++m_stats.rejected;
            return false;
        }
    } else {
        std::memcpy(plain.data(), packet.data() + kDataHeader, bodySize);
    }
    m_recvCounter = counter + 1;
    m_lastRecvMs = nowMs;
    const u16 id = static_cast<u16>(plain[0] | (plain[1] << 8));
    const Span<const u8> payload(plain.data() + 2, bodySize - 2);
    if (id >= kMsgReservedMin) {
        handleControl(id, payload, nowMs);
        return true;
    }
    AppMsg m;
    m.id = id;
    m.payload.resize(payload.size());
    if (!payload.empty()) std::memcpy(m.payload.data(), payload.data(), payload.size());
    m_inbox.push_back(std::move(m));
    ++m_stats.received;
    return true;
}

void Session::handleControl(u16 msgId, Span<const u8> payload, u64 nowMs) {
    ByteReader r(payload);
    if (msgId == kMsgPing && m_server) {
        const u64 clientTime = r.u64_();
        if (!r.ok()) return;
        Vector<u8> pong;
        ByteWriter w(pong);
        w.u64_(clientTime);
        w.u64_(nowMs);
        encryptSend(kMsgPong, pong.span());
        ++m_stats.pings;
    } else if (msgId == kMsgPong && !m_server) {
        const u64 clientTime = r.u64_();
        const u64 serverTime = r.u64_();
        if (!r.ok() || clientTime > nowMs) return;
        const u64 rtt = nowMs - clientTime;
        m_stats.rttMs = m_stats.rttMs ? (m_stats.rttMs * 7 + static_cast<u32>(rtt)) / 8 : static_cast<u32>(rtt);
        m_stats.serverOffsetMs = static_cast<i64>(serverTime + rtt / 2) - static_cast<i64>(nowMs);
        ++m_stats.pings;
    } else if (msgId == kMsgDisconnect) {
        const u8 reason = r.u8_();
        TE_LOG_INFO("net", "session: %s ngat (ly do %u)", m_server ? "client" : "server", reason);
        m_state = SessionState::Closed;
    }
}

void Session::update(u64 nowMs) {
    if (m_state == SessionState::Handshaking) {
        if (nowMs - m_startMs >= m_cfg.handshakeTimeoutMs) {
            TE_LOG_WARN("net", "session: het han handshake");
            m_state = SessionState::Closed;
        }
        return;
    }
    if (m_state != SessionState::Established) return;
    if (nowMs - m_lastRecvMs >= m_cfg.timeoutMs) {
        TE_LOG_WARN("net", "session: het han (%u ms khong nhan goi)", m_cfg.timeoutMs);
        m_state = SessionState::Closed;
        return;
    }
    if (!m_server && m_cfg.heartbeatMs && (m_lastPingMs == 0 || nowMs - m_lastPingMs >= m_cfg.heartbeatMs)) {
        m_lastPingMs = nowMs;
        Vector<u8> ping;
        ByteWriter w(ping);
        w.u64_(nowMs);
        encryptSend(kMsgPing, ping.span());
    }
}

} // namespace te::net
