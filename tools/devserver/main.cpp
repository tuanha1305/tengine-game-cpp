// te_devserver --port 7777 --bots 20 [--spawn x,y,z] [--aoi 100] [--hz 20] [--seconds N] [--no-encrypt]
// Server dev toi gian cho viewer (--server host:port) va test tai. In thong ke moi 5 s.
#include <te/core/core.h>
#include <te/framework/dev_server.h>
#include <te/net/transport.h>
#include <te/platform/platform.h>
#include <te/resource/resource.h>
#include <te/world/world.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace te;

int main(int argc, char** argv) {
    setLogLevel(LogLevel::Info);
    framework::DevServerConfig cfg;
    cfg.port = 7777;
    cfg.bots = 20;
    f64 seconds = 0.0;
    const char* manifest = nullptr;
    const char* zoneName = nullptr;
    const char* dungeonName = nullptr; // --dungeon-zone 018_JY: collision zone pho ban (bam y boss/nguoi choi)
    cfg.dungeonSpawnPos = float3(-31.7f, 50.5f, 34.1f); // tam navmesh 018_JY (zone pho ban mac dinh cua sample 20)
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--port") == 0 && i + 1 < argc) cfg.port = static_cast<u16>(std::atoi(argv[++i]));
        else if (std::strcmp(argv[i], "--bots") == 0 && i + 1 < argc) cfg.bots = static_cast<u32>(std::atoi(argv[++i]));
        else if (std::strcmp(argv[i], "--aoi") == 0 && i + 1 < argc) cfg.aoiRadius = static_cast<f32>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--hz") == 0 && i + 1 < argc) cfg.tickHz = static_cast<u32>(std::atoi(argv[++i]));
        else if (std::strcmp(argv[i], "--bot-radius") == 0 && i + 1 < argc) cfg.botRadius = static_cast<f32>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--bot-speed") == 0 && i + 1 < argc) cfg.botSpeed = static_cast<f32>(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--zone-id") == 0 && i + 1 < argc) cfg.zoneId = static_cast<u32>(std::atoi(argv[++i]));
        else if (std::strcmp(argv[i], "--manifest") == 0 && i + 1 < argc) manifest = argv[++i];
        else if (std::strcmp(argv[i], "--zone") == 0 && i + 1 < argc) zoneName = argv[++i];
        else if (std::strcmp(argv[i], "--dungeon-zone") == 0 && i + 1 < argc) dungeonName = argv[++i];
        else if (std::strcmp(argv[i], "--dungeon-zone-id") == 0 && i + 1 < argc) cfg.dungeonZoneId = static_cast<u32>(std::atoi(argv[++i]));
        else if (std::strcmp(argv[i], "--boss-hp") == 0 && i + 1 < argc) cfg.bossHp = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--boss-damage") == 0 && i + 1 < argc) cfg.bossDamage = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--dungeon-spawn") == 0 && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%f,%f,%f", &cfg.dungeonSpawnPos.x, &cfg.dungeonSpawnPos.y, &cfg.dungeonSpawnPos.z) != 3) {
                std::fprintf(stderr, "--dungeon-spawn can x,y,z\n");
                return 2;
            }
        }
        else if (std::strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) seconds = std::atof(argv[++i]);
        else if (std::strcmp(argv[i], "--no-encrypt") == 0) cfg.session.encrypt = false;
        else if (std::strcmp(argv[i], "--no-tcp") == 0) cfg.tcp = false;
        else if (std::strcmp(argv[i], "--verbose") == 0) setLogLevel(LogLevel::Debug);
        else if (std::strcmp(argv[i], "--spawn") == 0 && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%f,%f,%f", &cfg.spawnPos.x, &cfg.spawnPos.y, &cfg.spawnPos.z) != 3) {
                std::fprintf(stderr, "--spawn can x,y,z\n");
                return 2;
            }
        } else {
            std::fprintf(stderr,
                         "dung: te_devserver [--port 7777] [--bots 20] [--aoi 100] [--hz 20] [--spawn x,y,z] [--bot-radius 30]\n"
                         "                   [--bot-speed 2.5] [--zone-id 1] [--manifest cooked/zones.manifest --zone 008_SZ] (collision zone: bam y)\n"
                         "                   [--dungeon-zone 018_JY] [--dungeon-zone-id 2] [--dungeon-spawn x,y,z] [--boss-hp 400] [--boss-damage 8]\n"
                         "                   [--seconds N] [--no-encrypt] [--no-tcp] [--verbose]\n");
            return 2;
        }
    }
    // Dia hinh zone (tuy chon): mount pak theo manifest, nap collision/navmesh -> bot/nguoi choi bam nen phia server
    resource::ResourceSystem res;
    world::WorldSystem world;
    if (manifest && zoneName) {
        resource::ResourceConfig rc;
        if (!res.init(rc) || !res.loadManifest(manifest)) {
            std::fprintf(stderr, "khong doc duoc manifest '%s'\n", manifest);
            return 1;
        }
        char path[256];
        std::snprintf(path, sizeof(path), "scenes/%s", zoneName);
        res.mountScenePaks(resource::makeAssetId(path));
        if (!world.init(world::WorldConfig{})) return 1;
        world.attachRenderer(nullptr, &res);
        if (!world.loadZonePhysics(zoneName)) {
            std::fprintf(stderr, "zone '%s' khong co collision/navmesh trong pak\n", zoneName);
            return 1;
        }
        cfg.world = &world;
        TE_LOG_INFO("devserver", "dia hinh zone '%s': collision %s, navmesh %s", zoneName, world.collision().valid() ? "co" : "-",
                    world.navmesh().valid() ? "co" : "-");
    }
    world::WorldSystem dungeonWorld; // pho ban: collision rieng (cung ResourceSystem, pak theo manifest)
    if (manifest && zoneName && dungeonName && cfg.dungeonZoneId) {
        char path[256];
        std::snprintf(path, sizeof(path), "scenes/%s", dungeonName);
        res.mountScenePaks(resource::makeAssetId(path));
        if (dungeonWorld.init(world::WorldConfig{})) {
            dungeonWorld.attachRenderer(nullptr, &res);
            if (dungeonWorld.loadZonePhysics(dungeonName)) {
                cfg.dungeonWorld = &dungeonWorld;
                TE_LOG_INFO("devserver", "dia hinh pho ban '%s' (zone id %u): collision %s", dungeonName, cfg.dungeonZoneId,
                            dungeonWorld.collision().valid() ? "co" : "-");
            } else {
                TE_LOG_WARN("devserver", "pho ban '%s' khong co collision trong pak -> giu y spawn", dungeonName);
            }
        }
    }
    framework::DevServer server;
    if (!server.start(cfg)) {
        std::fprintf(stderr, "khong mo duoc cong %u\n", cfg.port);
        return 1;
    }
    const u64 start = net::nowMs();
    u64 nextReport = start + 5000;
    while (true) {
        const u64 now = net::nowMs();
        server.update(now);
        if (now >= nextReport) {
            const framework::DevServerStats& s = server.stats();
            TE_LOG_INFO("devserver", "peer %u (nguoi choi %u, bot %u) | tick %llu, %.2f ms (max %.2f) | snapshot %llu, input %llu, "
                        "kep %u | AOI vao %llu ra %llu | pho ban %u mo, doi zone %llu, boss ha %llu | in %.1f KB out %.1f KB",
                        s.peers, s.players, s.bots, static_cast<unsigned long long>(s.ticks), static_cast<f64>(s.lastTickMs),
                        static_cast<f64>(s.maxTickMs), static_cast<unsigned long long>(s.snapshotsSent),
                        static_cast<unsigned long long>(s.inputs), s.clampedInputs, static_cast<unsigned long long>(s.aoiEnter),
                        static_cast<unsigned long long>(s.aoiLeave), s.dungeons, static_cast<unsigned long long>(s.zoneChanges),
                        static_cast<unsigned long long>(s.bossKills), static_cast<f64>(s.bytesIn) / 1024.0,
                        static_cast<f64>(s.bytesOut) / 1024.0);
            nextReport += 5000;
        }
        if (seconds > 0.0 && static_cast<f64>(now - start) >= seconds * 1000.0) break;
        platform::sleepMs(2);
    }
    server.stop();
    return 0;
}
