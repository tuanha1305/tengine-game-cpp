// Sample 04: echo qua net/ (docs/02 §4.13). Mac dinh chay server dev + client cung process tren localhost (KCP, co the mo
// phong mang), gui C2S_MoveInput 30 Hz trong N giay, server echo S2C_Snapshot, in bang do. --mode server/client de chay
// 2 may (vd Redmi -> PC): PC `sample_04_net_echo --mode server --port 7777`, client `--mode client --host <ip> --port 7777`.
#include <te/core/log.h>
#include <te/net/net.h>
#include <te/net/server.h>
#include <te/platform/platform.h>

#include <game/protocol/gen/protocol.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace te;
using namespace te::net;

namespace {
void usage() {
    std::puts("sample_04_net_echo [--mode both|server|client] [--host H] [--port P] [--tcp] [--seconds S] [--hz N]\n"
              "                   [--latency ms] [--jitter ms] [--loss %] [--dup %] [--no-encrypt]");
}
} // namespace

int main(int argc, char** argv) {
    setLogLevel(LogLevel::Info);
    const char* mode = "both";
    const char* host = "127.0.0.1";
    u16 port = 0;
    bool tcp = false, encrypt = true;
    f32 seconds = 3.0f;
    u32 hz = 30;
    NetSimConfig sim;
    for (int i = 1; i < argc; ++i) {
        auto next = [&](const char*& dst) { dst = i + 1 < argc ? argv[++i] : ""; };
        const char* v = "";
        if (!std::strcmp(argv[i], "--mode")) next(mode);
        else if (!std::strcmp(argv[i], "--host")) next(host);
        else if (!std::strcmp(argv[i], "--port")) { next(v); port = static_cast<u16>(std::atoi(v)); }
        else if (!std::strcmp(argv[i], "--tcp")) tcp = true;
        else if (!std::strcmp(argv[i], "--no-encrypt")) encrypt = false;
        else if (!std::strcmp(argv[i], "--seconds")) { next(v); seconds = static_cast<f32>(std::atof(v)); }
        else if (!std::strcmp(argv[i], "--hz")) { next(v); hz = static_cast<u32>(std::atoi(v)); }
        else if (!std::strcmp(argv[i], "--latency")) { next(v); sim.latencyMs = static_cast<u32>(std::atoi(v)); }
        else if (!std::strcmp(argv[i], "--jitter")) { next(v); sim.jitterMs = static_cast<u32>(std::atoi(v)); }
        else if (!std::strcmp(argv[i], "--loss")) { next(v); sim.lossPercent = static_cast<f32>(std::atof(v)); }
        else if (!std::strcmp(argv[i], "--dup")) { next(v); sim.dupPercent = static_cast<f32>(std::atof(v)); }
        else { usage(); return 1; }
    }
    const bool runServer = !std::strcmp(mode, "both") || !std::strcmp(mode, "server");
    const bool runClient = !std::strcmp(mode, "both") || !std::strcmp(mode, "client");

    NetServer server;
    if (runServer) {
        ServerConfig sc;
        sc.port = port;
        sc.session.encrypt = encrypt;
        if (!server.listen(sc)) return 1;
        port = tcp ? server.tcpPort() : server.udpPort();
    }
    NetSystem client;
    if (runClient) {
        NetConfig cc;
        cc.transport = tcp ? TransportKind::Tcp : TransportKind::Kcp;
        cc.simulate = sim.latencyMs || sim.jitterMs || sim.lossPercent > 0 || sim.dupPercent > 0;
        cc.sim = sim;
        cc.session.encrypt = encrypt;
        cc.session.heartbeatMs = 500;
        if (!client.init(cc) || !client.connect(host, port)) return 1;
    }
    const u64 start = nowMs();
    u64 nextSend = start;
    u32 sent = 0, recv = 0, echoed = 0, outOfOrder = 0, lastTick = 0;
    u64 rttSum = 0;
    const u64 endMs = start + static_cast<u64>(seconds * 1000.0f) + (runClient ? 500u : 0u);
    while (nowMs() < endMs || (runServer && !runClient)) {
        const u64 now = nowMs();
        if (runServer) {
            server.update(now);
            ServerEvent ev;
            while (server.pollEvent(ev)) {
                if (ev.type == ServerEventType::Message) {
                    server.send(ev.peerId, proto::S2C_Snapshot::kId, ev.payload.span());
                    ++echoed;
                } else if (ev.type == ServerEventType::Connected) {
                    TE_LOG_INFO("sample", "server: peer %u vao", ev.peerId);
                } else {
                    TE_LOG_INFO("sample", "server: peer %u ra", ev.peerId);
                }
            }
        }
        if (runClient) {
            client.update(0.016f);
            if (client.state() == NetState::Connected && now >= nextSend && now < start + static_cast<u64>(seconds * 1000.0f)) {
                nextSend = now + 1000 / (hz ? hz : 30);
                proto::C2S_MoveInput mv;
                mv.tick = ++sent;
                mv.pos = {static_cast<f32>(now - start), 0, 0};
                Vector<u8> body;
                ByteWriter w(body);
                w.u64_(now); // dau payload: thoi diem gui (do RTT app)
                mv.write(w);
                client.send(proto::C2S_MoveInput::kId, body.span());
            }
            NetMessage m;
            while (client.poll(m)) {
                ByteReader r(m.payload.span());
                const u64 sentAt = r.u64_();
                proto::C2S_MoveInput mv;
                if (mv.read(r)) {
                    if (mv.tick < lastTick) ++outOfOrder;
                    lastTick = mv.tick;
                    rttSum += nowMs() - sentAt;
                    ++recv;
                }
            }
            if (client.state() == NetState::Failed) {
                TE_LOG_ERROR("sample", "ket noi that bai");
                break;
            }
        }
        platform::sleepMs(1);
    }
    if (runClient) {
        const NetStats st = client.stats();
        std::printf("\n| chi so | gia tri |\n|---|---|\n");
        std::printf("| transport | %s%s |\n", st.transport == TransportKind::Kcp ? "kcp" : "tcp", encrypt ? " + xchacha20" : "");
        if (sim.latencyMs || sim.lossPercent > 0)
            std::printf("| mo phong | %u±%u ms, mat %.1f%%, trung %.1f%% (bo %u, trung %u goi) |\n", sim.latencyMs, sim.jitterMs,
                        static_cast<double>(sim.lossPercent), static_cast<double>(sim.dupPercent), st.simDropped, st.simDuplicated);
        std::printf("| ket noi | %u ms |\n", st.connectMs);
        std::printf("| gui / nhan echo | %u / %u (sai thu tu %u) |\n", sent, recv, outOfOrder);
        std::printf("| RTT app trung binh | %.1f ms |\n", recv ? static_cast<double>(rttSum) / recv : 0.0);
        std::printf("| RTT ping / KCP srtt | %u / %u ms |\n", st.rttMs, st.kcpRttMs);
        std::printf("| byte gui / nhan | %llu / %llu (goi %llu / %llu, retransmit %u) |\n", static_cast<unsigned long long>(st.bytesSent),
                    static_cast<unsigned long long>(st.bytesRecv), static_cast<unsigned long long>(st.packetsSent),
                    static_cast<unsigned long long>(st.packetsRecv), st.retransmits);
        std::printf("| lech dong ho server | %lld ms |\n", static_cast<long long>(st.serverOffsetMs));
        client.disconnect();
        client.update(0.016f);
        platform::sleepMs(50);
        client.shutdown();
    }
    if (runServer) {
        server.update(nowMs());
        TE_LOG_INFO("sample", "server: echo %u message, %llu byte vao", echoed, static_cast<unsigned long long>(server.stats().bytesIn));
        server.stop();
    }
    return recv == sent || !runClient ? 0 : 2;
}
