// net: protocol writer/reader + codegen (C++ va Luau), khung TCP, link mo phong, KCP peer qua loopback co mat goi, session
// (handshake, ma hoa, tu choi goi sua, ping), server dev + NetSystem qua UDP/TCP localhost, fallback TCP.
#include <te/net/net.h>
#include <te/net/protocol.h>
#include <te/net/server.h>
#include <te/net/session.h>
#include <te/net/transport.h>
#include <te/platform/platform.h>
#include <te/script/script.h>

#include <game/protocol/gen/protocol.h>

#include <doctest/doctest.h>

#include <cstdio>
#include <cstring>
#include <string>

using namespace te;
using namespace te::net;

namespace {

std::string hexOf(Span<const u8> b) {
    std::string s;
    char tmp[4];
    for (usize i = 0; i < b.size(); ++i) {
        std::snprintf(tmp, sizeof(tmp), "%02x", b[i]);
        s += tmp;
    }
    return s;
}

// Bom client (khong thread) + server den khi dieu kien dung hoac het thoi gian thuc.
template <class F>
bool pumpUntil(NetSystem& client, NetServer& server, u32 maxMs, F&& cond) {
    const u64 start = nowMs();
    while (nowMs() - start < maxMs) {
        const u64 now = nowMs();
        server.update(now);
        client.pump(now);
        if (cond()) return true;
        platform::sleepMs(2);
    }
    return cond();
}

} // namespace

TEST_CASE("net: ByteWriter/ByteReader + protocol codegen C++") {
    proto::S2C_Snapshot snap;
    snap.tick = 1234;
    snap.ackInputTick = 1200;
    proto::EntityState& e = snap.entities.emplaceBack();
    e.netId = 7;
    e.pos = {1.5f, -2.0f, 300.25f};
    e.yaw = 0.5f;
    e.anim = 3;
    e.flags = static_cast<u8>(proto::MoveFlags::Running);
    e.hp = -5;
    snap.removed.pushBack(9);
    snap.removed.pushBack(10);
    Vector<u8> bytes;
    encodeMessage(snap, bytes);
    CHECK(bytes.size() == 2 + 4 + 4 + 2 + (4 + 12 + 4 + 2 + 1 + 4) + 2 + 8);
    ByteReader r(bytes.span());
    CHECK(r.u16_() == proto::S2C_Snapshot::kId);
    proto::S2C_Snapshot back;
    REQUIRE(back.read(r));
    CHECK(r.atEnd());
    CHECK(back.tick == 1234);
    REQUIRE(back.entities.size() == 1);
    CHECK(back.entities[0].pos.z == doctest::Approx(300.25f));
    CHECK(back.entities[0].hp == -5);
    REQUIRE(back.removed.size() == 2);
    CHECK(back.removed[1] == 10);
    CHECK(std::strcmp(proto::messageName(0x0210), "S2C_Snapshot") == 0);
    CHECK(proto::messageName(0x7777) == nullptr);
    CHECK(std::strcmp(proto::MoveFlagsName(proto::MoveFlags::Mounted), "Mounted") == 0);

    // cat ngan -> read that bai, khong doc qua bien
    for (usize cut = 2; cut < bytes.size(); cut += 5) {
        ByteReader rc(Span<const u8>(bytes.data() + 2, cut - 2));
        proto::S2C_Snapshot t;
        CHECK_FALSE(t.read(rc));
    }
    // mang count lon hon du lieu -> loi
    u8 bad[4] = {0xFF, 0xFF, 0, 0};
    ByteReader rb(Span<const u8>(bad, 4));
    CHECK(rb.count_() == 0);
    CHECK_FALSE(rb.ok());

    // string
    proto::C2S_Chat chat;
    chat.channel = 2;
    chat.text.set("xin chao tiên hiệp");
    Vector<u8> cb;
    encodeMessage(chat, cb);
    proto::C2S_Chat chat2;
    CHECK(decodeMessage(Span<const u8>(cb.data() + 2, cb.size() - 2), chat2));
    CHECK(chat2.text == "xin chao tiên hiệp");
    CHECK(chat2.text.length() == std::strlen("xin chao tiên hiệp"));
}

TEST_CASE("net: protocol codegen Luau (buffer) khop byte voi C++") {
    Vector<u8> src;
    char path[512];
    std::snprintf(path, sizeof(path), "%s/game/protocol/gen/protocol.luau", TE_TEST_SOURCE_DIR);
    REQUIRE(platform::readFile(path, src));
    std::string lua(reinterpret_cast<const char*>(src.data()), src.size());
    const usize ret = lua.rfind("return P");
    REQUIRE(ret != std::string::npos);
    lua.erase(ret);
    // C++ encode mau de so sanh
    proto::C2S_MoveInput mv;
    mv.tick = 42;
    mv.pos = {1.0f, 2.5f, -3.0f};
    mv.yaw = 0.25f;
    mv.flags = 3;
    Vector<u8> mvBytes;
    encodeMessage(mv, mvBytes);
    const std::string mvHex = hexOf(mvBytes.span());
    lua += R"(
local function hex(b)
    local s = {}
    for i = 0, buffer.len(b) - 1 do s[#s + 1] = string.format("%02x", buffer.readu8(b, i)) end
    return table.concat(s)
end
function roundtrip()
    local snap = { tick = 1234, ackInputTick = 1200,
        entities = { { netId = 7, pos = { x = 1.5, y = -2, z = 300.25 }, yaw = 0.5, anim = 3, flags = 1, hp = -5 } },
        removed = { 9, 10 } }
    local b = P.encodeMessage(P.S2C_Snapshot, snap)
    assert(buffer.len(b) == 2 + 4 + 4 + 2 + 27 + 2 + 8, "size " .. buffer.len(b))
    local name, t = P.decodeMessage(b)
    assert(name == "S2C_Snapshot", name)
    assert(t.tick == 1234 and t.ackInputTick == 1200)
    assert(#t.entities == 1 and t.entities[1].netId == 7 and t.entities[1].hp == -5)
    assert(math.abs(t.entities[1].pos.z - 300.25) < 1e-6)
    assert(t.removed[2] == 10)
    local login = P.C2S_Login.encode({ account = "anh", token = "tiên hiệp", clientVersion = 7 })
    local l = P.C2S_Login.decode(login)
    assert(l.account == "anh" and l.token == "tiên hiệp" and l.clientVersion == 7)
    local big = P.C2S_EnterZone.encode({ zoneId = 8, characterId = 2^40 + 5 })
    assert(P.C2S_EnterZone.decode(big).characterId == 2^40 + 5)
    assert(P.nameOf(0x0110) == "C2S_MoveInput" and P.nameOf(0x7777) == nil)
    assert(P.MoveFlags.Mounted == 4 and P.MoveFlagsName[2] == "Jumping")
end
function crossCheck()
    local b = P.encodeMessage(P.C2S_MoveInput, { tick = 42, pos = { x = 1, y = 2.5, z = -3 }, yaw = 0.25, flags = 3 })
    local h = hex(b)
    assert(h == ")" + mvHex + R"(", h)
end
)";
    script::ScriptSystem sys;
    REQUIRE(sys.init(script::ScriptConfig{}));
    const script::ModuleHandle m = sys.runSource("proto_test", lua.c_str(), lua.size());
    REQUIRE(m.isValid());
    CHECK(sys.callFunction(m, "roundtrip"));
    CHECK(sys.callFunction(m, "crossCheck"));
    if (sys.lastError()[0]) MESSAGE(sys.lastError());
    sys.shutdown();
}

TEST_CASE("net: TcpFramer tach khung, loi khung") {
    Vector<u8> stream;
    const u8 a[3] = {1, 2, 3}, b[1] = {9};
    TcpFramer::frame(Span<const u8>(a, 3), stream);
    TcpFramer::frame(Span<const u8>(b, 1), stream);
    CHECK(stream.size() == 2 + 3 + 2 + 1);
    TcpFramer f;
    std::deque<Vector<u8>> out;
    // dua tung byte mot
    for (usize i = 0; i < stream.size(); ++i) CHECK(f.push(Span<const u8>(stream.data() + i, 1), out));
    REQUIRE(out.size() == 2);
    CHECK(out[0].size() == 3);
    CHECK(out[1][0] == 9);
    CHECK(f.recvBuf.empty());
    const u8 zero[2] = {0, 0};
    CHECK_FALSE(f.push(Span<const u8>(zero, 2), out)); // len 0 = hong
}

TEST_CASE("net: SimulatedLink tre/mat/trung theo seed") {
    LoopbackPipe pipe;
    NetSimConfig cfg;
    cfg.latencyMs = 50;
    cfg.jitterMs = 0;
    cfg.lossPercent = 50.0f;
    cfg.dupPercent = 0.0f;
    cfg.seed = 7;
    SimulatedLink sim(pipe.a(), cfg);
    sim.update(1000);
    u8 pkt[4] = {1, 2, 3, 4};
    for (int i = 0; i < 200; ++i) sim.send(Span<const u8>(pkt, 4));
    CHECK(sim.dropped() > 60);
    CHECK(sim.dropped() < 140);
    u8 buf[16];
    CHECK(pipe.b().recv(buf, sizeof(buf)) == 0); // chua den han
    sim.update(1049);
    CHECK(pipe.b().recv(buf, sizeof(buf)) == 0);
    sim.update(1050);
    u32 got = 0;
    while (pipe.b().recv(buf, sizeof(buf)) > 0) ++got;
    CHECK(got == 200 - sim.dropped());
    CHECK(sim.pending() == 0);
}

TEST_CASE("net: KcpPeer qua loopback mat 20% + jitter: du message, dung thu tu") {
    LoopbackPipe pipe;
    NetSimConfig cfg;
    cfg.latencyMs = 20;
    cfg.jitterMs = 15;
    cfg.lossPercent = 20.0f;
    cfg.dupPercent = 5.0f;
    cfg.seed = 3;
    SimulatedLink simA(pipe.a(), cfg);
    cfg.seed = 11;
    SimulatedLink simB(pipe.b(), cfg);
    struct Side {
        IDatagramLink* link;
        KcpPeer peer;
        static bool out(void* u, Span<const u8> p) { return static_cast<Side*>(u)->link->send(p); }
        void pump(u64 now) {
            link->update(now);
            u8 buf[2048];
            isize n;
            while ((n = link->recv(buf, sizeof(buf))) > 0) peer.input(Span<const u8>(buf, static_cast<usize>(n)));
            peer.update(now);
        }
    };
    Side a{&simA, {}}, b{&simB, {}};
    KcpConfig kc;
    REQUIRE(a.peer.create(0x100, kc, &Side::out, &a));
    REQUIRE(b.peer.create(0x100, kc, &Side::out, &b));
    constexpr u32 kCount = 300;
    u32 sent = 0, received = 0;
    u64 now = 10000;
    Vector<u8> msg;
    for (int step = 0; step < 4000 && received < kCount; ++step) {
        now += 10;
        if (sent < kCount && step % 2 == 0) {
            u8 payload[1500];
            const usize size = 1 + (sent % 1400); // co message > MTU -> phan manh
            for (usize i = 0; i < size; ++i) payload[i] = static_cast<u8>(sent + i);
            REQUIRE(a.peer.send(Span<const u8>(payload, size)));
            ++sent;
        }
        a.pump(now);
        b.pump(now);
        while (b.peer.recv(msg)) {
            REQUIRE(msg.size() == 1 + (received % 1400));
            CHECK(msg[0] == static_cast<u8>(received));
            ++received;
        }
    }
    CHECK(received == kCount);
    CHECK(simA.dropped() > 0);
    CHECK(a.peer.retransmits() > 0);
    CHECK(a.peer.rttMs() > 0);
}

TEST_CASE("net: Session handshake + ma hoa + tu choi goi sua + ping/clock") {
    u8 serverSecret[32], serverPublic[32];
    REQUIRE(Session::generateSecret(serverSecret));
    Session::publicKeyFromSecret(serverSecret, serverPublic);
    SessionConfig cc, sc;
    cc.serverStaticPublic = serverPublic;
    cc.heartbeatMs = 100;
    sc.serverStaticSecret = serverSecret;
    Session client, server;
    u64 now = 5000;
    REQUIRE(client.beginClient(cc, now));
    REQUIRE(server.beginServer(sc, now));
    auto relay = [&](Session& from, Session& to, bool tamper, u64 at = 0) {
        Vector<u8> pkt;
        u32 n = 0;
        while (from.pollOutgoing(pkt)) {
            if (tamper && pkt.size() > 6) pkt[6] ^= 0x55;
            to.onTransportMessage(pkt.span(), at ? at : now);
            ++n;
        }
        return n;
    };
    CHECK(relay(client, server, false) == 1); // HELLO
    CHECK(server.state() == SessionState::Established);
    CHECK(relay(server, client, false) == 1); // WELCOME
    CHECK(client.state() == SessionState::Established);
    CHECK(std::memcmp(client.sessionToken(), server.sessionToken(), 16) == 0);

    const u8 payload[5] = {1, 2, 3, 4, 5};
    REQUIRE(client.sendApp(0x0110, Span<const u8>(payload, 5)));
    CHECK_FALSE(client.sendApp(kMsgPing, {})); // id danh rieng
    Vector<u8> raw;
    REQUIRE(client.pollOutgoing(raw));
    CHECK(raw.size() == 1 + 4 + 2 + 5 + 16);
    CHECK(std::memcmp(raw.data() + 5, payload, 5) != 0); // da ma hoa
    // sua 1 byte -> tu choi
    Vector<u8> bad;
    bad.resize(raw.size());
    std::memcpy(bad.data(), raw.data(), raw.size());
    bad[8] ^= 1;
    CHECK_FALSE(server.onTransportMessage(bad.span(), now));
    CHECK(server.stats().rejected == 1);
    CHECK(server.onTransportMessage(raw.span(), now));
    CHECK_FALSE(server.onTransportMessage(raw.span(), now)); // lap lai -> counter cu
    u16 id;
    Vector<u8> got;
    REQUIRE(server.pollApp(id, got));
    CHECK(id == 0x0110);
    CHECK(got.size() == 5);
    CHECK(got[4] == 5);
    CHECK_FALSE(server.pollApp(id, got));

    // ping: client gui luc now; server (dong ho lech +700 ms) nhan ngay -> pong serverTime = now + 700; client nhan sau 40 ms
    // -> rtt 40, offset = (now + 700) + 20 - (now + 40) = 680
    client.update(now);
    REQUIRE(relay(client, server, false, now + 700) == 1);
    now += 40;
    relay(server, client, false);
    CHECK(client.stats().pings == 1);
    CHECK(client.stats().rttMs == 40);
    CHECK(client.stats().serverOffsetMs == 680);
    CHECK(client.serverTimeMs(now) == now + 680);

    // server dong -> client nhan DISCONNECT -> Closed
    server.close(3);
    relay(server, client, false);
    CHECK(client.state() == SessionState::Closed);

    // client ghim khoa server sai -> khoa khac -> goi dau bi tu choi
    u8 wrongPub[32];
    for (int i = 0; i < 32; ++i) wrongPub[i] = static_cast<u8>(i);
    Session c2, s2;
    SessionConfig cc2 = cc;
    cc2.serverStaticPublic = wrongPub;
    REQUIRE(c2.beginClient(cc2, now));
    REQUIRE(s2.beginServer(sc, now));
    Vector<u8> p;
    while (c2.pollOutgoing(p)) s2.onTransportMessage(p.span(), now);
    while (s2.pollOutgoing(p)) c2.onTransportMessage(p.span(), now);
    CHECK(c2.state() == SessionState::Established);
    c2.sendApp(1, Span<const u8>(payload, 5));
    REQUIRE(c2.pollOutgoing(p));
    CHECK_FALSE(s2.onTransportMessage(p.span(), now));
}

TEST_CASE("net: NetServer + NetSystem qua UDP/KCP localhost: echo 50 message, ping, ngat") {
    NetServer server;
    ServerConfig sc;
    sc.port = 0;
    sc.tcp = false;
    REQUIRE(server.listen(sc));
    REQUIRE(server.udpPort() != 0);

    NetSystem client;
    NetConfig cc;
    cc.useThread = false;
    cc.fallbackTcp = false;
    cc.session.heartbeatMs = 50;
    REQUIRE(client.init(cc));
    REQUIRE(client.connect("127.0.0.1", server.udpPort()));
    REQUIRE(pumpUntil(client, server, 3000, [&] { return client.state() == NetState::Connected; }));
    CHECK(client.stats().connectMs < 1500);
    CHECK(server.stats().peers == 1);
    ServerEvent ev;
    REQUIRE(server.pollEvent(ev));
    CHECK(ev.type == ServerEventType::Connected);
    const u32 peer = ev.peerId;

    constexpr u32 kCount = 50;
    for (u32 i = 0; i < kCount; ++i) {
        proto::C2S_MoveInput mv;
        mv.tick = i;
        mv.pos = {static_cast<f32>(i), 0, 0};
        Vector<u8> body;
        ByteWriter w(body);
        mv.write(w);
        REQUIRE(client.send(proto::C2S_MoveInput::kId, body.span()));
    }
    u32 echoed = 0, received = 0;
    REQUIRE(pumpUntil(client, server, 3000, [&] {
        while (server.pollEvent(ev)) {
            if (ev.type == ServerEventType::Message) {
                CHECK(ev.msgId == proto::C2S_MoveInput::kId);
                server.send(ev.peerId, proto::S2C_Snapshot::kId, ev.payload.span()); // echo payload voi id khac
                ++echoed;
            }
        }
        NetMessage m;
        while (client.poll(m)) {
            CHECK(m.id == proto::S2C_Snapshot::kId);
            proto::C2S_MoveInput mv;
            CHECK(decodeMessage(m.payload.span(), mv));
            CHECK(mv.tick == received);
            ++received;
        }
        return received == kCount;
    }));
    CHECK(echoed == kCount);
    CHECK(client.stats().messagesSent == kCount);
    CHECK(client.stats().messagesRecv == kCount);
    // ping -> rtt/offset co
    pumpUntil(client, server, 1000, [&] { return client.stats().rttMs > 0 || client.stats().updates > 100000; });
    const NetStats st = client.stats();
    MESSAGE("kcp localhost: connect ", st.connectMs, " ms, rtt ", st.rttMs, " ms, kcp rtt ", st.kcpRttMs, " ms, ", st.packetsSent, " goi gui");
    CHECK(st.rejected == 0);
    // server ngat -> client Disconnected
    server.disconnect(peer, 2);
    CHECK(pumpUntil(client, server, 2000, [&] { return client.state() == NetState::Disconnected; }));
    CHECK(pumpUntil(client, server, 2000, [&] { return server.stats().peers == 0; }));
    client.shutdown();
    server.stop();
}

TEST_CASE("net: KCP qua mo phong 60 ms ± 20, mat 10%: van du message dung thu tu") {
    NetServer server;
    ServerConfig sc;
    sc.tcp = false;
    REQUIRE(server.listen(sc));
    NetSystem client;
    NetConfig cc;
    cc.useThread = false;
    cc.fallbackTcp = false;
    cc.simulate = true;
    cc.sim.latencyMs = 60;
    cc.sim.jitterMs = 20;
    cc.sim.lossPercent = 10.0f;
    cc.sim.seed = 5;
    REQUIRE(client.init(cc));
    REQUIRE(client.connect("127.0.0.1", server.udpPort()));
    REQUIRE(pumpUntil(client, server, 5000, [&] { return client.state() == NetState::Connected; }));
    constexpr u32 kCount = 100;
    for (u32 i = 0; i < kCount; ++i) {
        const u8 b[2] = {static_cast<u8>(i), static_cast<u8>(i >> 8)};
        REQUIRE(client.send(1, Span<const u8>(b, 2)));
    }
    u32 received = 0;
    ServerEvent ev;
    REQUIRE(pumpUntil(client, server, 8000, [&] {
        while (server.pollEvent(ev)) {
            if (ev.type == ServerEventType::Message) {
                CHECK(ev.payload.size() == 2);
                CHECK((ev.payload[0] | (ev.payload[1] << 8)) == static_cast<int>(received));
                ++received;
            }
        }
        return received == kCount;
    }));
    CHECK(client.stats().simDropped > 0);
    MESSAGE("mo phong: rtt ", client.stats().rttMs, " ms, kcp rtt ", client.stats().kcpRttMs, " ms, mat ", client.stats().simDropped,
            " goi, retransmit ", client.stats().retransmits);
    client.shutdown();
    server.stop();
}

TEST_CASE("net: TCP transport + fallback khi UDP khong co") {
    NetServer server;
    ServerConfig sc;
    sc.kcp = false; // chi TCP
    REQUIRE(server.listen(sc));
    REQUIRE(server.tcpPort() != 0);
    NetSystem client;
    NetConfig cc;
    cc.useThread = false;
    cc.transport = TransportKind::Kcp;
    cc.fallbackTcp = true;
    cc.kcp.connectTimeoutMs = 300;
    cc.session.heartbeatMs = 50;
    REQUIRE(client.init(cc));
    // UDP toi cong TCP -> khong ai tra loi -> het han 300 ms -> fallback TCP cung cong
    REQUIRE(client.connect("127.0.0.1", server.tcpPort()));
    REQUIRE(pumpUntil(client, server, 4000, [&] { return client.state() == NetState::Connected; }));
    CHECK(client.stats().transport == TransportKind::Tcp);
    CHECK(client.stats().connectMs >= 300);
    ServerEvent ev;
    REQUIRE(pumpUntil(client, server, 1000, [&] { return server.pollEvent(ev) && ev.type == ServerEventType::Connected; }));
    // message lon hon 1 khung UDP (30 KB) qua TCP + echo
    Vector<u8> big;
    big.resize(30000);
    for (usize i = 0; i < big.size(); ++i) big[i] = static_cast<u8>(i * 7);
    REQUIRE(client.send(2, big.span()));
    bool got = false;
    REQUIRE(pumpUntil(client, server, 3000, [&] {
        while (server.pollEvent(ev)) {
            if (ev.type == ServerEventType::Message) {
                CHECK(ev.payload.size() == 30000);
                server.send(ev.peerId, 3, ev.payload.span());
            }
        }
        NetMessage m;
        while (client.poll(m)) {
            CHECK(m.id == 3);
            CHECK(m.payload.size() == 30000);
            CHECK(m.payload[29999] == static_cast<u8>(29999 * 7));
            got = true;
        }
        return got;
    }));
    pumpUntil(client, server, 1000, [&] { return client.stats().rttMs > 0; });
    MESSAGE("tcp localhost: rtt ", client.stats().rttMs, " ms");
    // client ngat -> server mat peer
    client.disconnect();
    CHECK(pumpUntil(client, server, 2000, [&] { return server.stats().peers == 0; }));
    client.shutdown();
    server.stop();
}

TEST_CASE("net: NetSystem thread + ket noi that bai (khong server)") {
    NetSystem client;
    NetConfig cc;
    cc.useThread = true;
    cc.fallbackTcp = true;
    cc.kcp.connectTimeoutMs = 200;
    cc.tcp.connectTimeoutMs = 500;
    REQUIRE(client.init(cc));
    platform::UdpSocket hold; // chiem 1 cong UDP de chac khong co server o do
    REQUIRE(hold.open(platform::NetAddress::loopback(0)));
    REQUIRE(client.connect("127.0.0.1", hold.localPort()));
    const u64 start = nowMs();
    while (client.state() != NetState::Failed && client.state() != NetState::Disconnected && nowMs() - start < 4000) {
        client.update(0.016f);
        platform::sleepMs(10);
    }
    CHECK(client.state() == NetState::Failed);
    CHECK(client.stats().updates > 0); // thread net co chay; so vong phu thuoc may (runner macOS CI tung chi 9 vong truoc khi TCP bi tu choi ngay)
    client.shutdown();
}
