#include "town_app.h"

#include <te/core/log.h>
#include <te/world/components.h>

#include <cstdio>
#include <cstring>

using namespace te;

namespace {
const char* const kTownModules[] = {"scripts/town", "scripts/combat"};
}

void TownApp::configure(ViewerApp& app) {
    app.setUiScreen("ui/town");
    app.setScriptModules(kTownModules, 2);
}

bool TownApp::init(ViewerApp& app, const TownConfig& cfg) {
    m_app = &app;
    m_cfg = cfg;
    m_spawned = false;
    m_autoplaySent = false;
    m_townZone[0] = m_lastZone[0] = '\0';
    if (app.hasServer() && !cfg.crowdExplicit) {
        m_cfg.crowd = 0; // co server: nguoi choi khac/bot do server dieu khien, khong them dam dong cuc bo
        TE_LOG_INFO("town", "co --server: tat dam dong cuc bo (dat --crowd N de ep)");
    }
    return true;
}

void TownApp::shutdown() {
    if (m_app && m_crowd.active()) m_crowd.despawn(m_app->world());
    m_app = nullptr;
}

// Prefab dam dong: scene "scenes/npc_*" trong pak co clip "animations/<ten>/walk" (NPC cua zone da inject clip), toi da 16.
// Khong co -> "npc_10yingwei" (bot cua te_devserver) neu mount duoc.
void TownApp::spawnCrowd() {
    resource::ResourceSystem& res = m_app->resources();
    m_prefabCount = 0;
    res.forEachAsset([&](const resource::AssetInfo& a) {
        if (a.type != resource::AssetType::Scene || m_prefabCount >= 16) return;
        if (std::strncmp(a.path, "scenes/npc_", 11) != 0 && std::strncmp(a.path, "scenes/NPC_", 11) != 0) return;
        const char* name = a.path + 7;
        if (std::strlen(name) >= sizeof(m_prefabNames[0])) return;
        char clip[160];
        std::snprintf(clip, sizeof(clip), "animations/%s/walk", name);
        if (!res.hasAsset(resource::makeAssetId(clip))) return;
        std::snprintf(clip, sizeof(clip), "animations/%s/idle", name);
        if (!res.hasAsset(resource::makeAssetId(clip))) return;
        std::snprintf(m_prefabNames[m_prefabCount], sizeof(m_prefabNames[0]), "%s", name);
        m_prefabs[m_prefabCount] = m_prefabNames[m_prefabCount];
        ++m_prefabCount;
    });
    if (m_prefabCount == 0) {
        const resource::AssetId sid = resource::makeAssetId("scenes/npc_10yingwei");
        if (!res.hasAsset(sid)) res.mountScenePaks(sid);
        if (res.hasAsset(sid)) {
            std::snprintf(m_prefabNames[0], sizeof(m_prefabNames[0]), "npc_10yingwei");
            m_prefabs[0] = m_prefabNames[0];
            m_prefabCount = 1;
        }
    }
    if (m_prefabCount == 0) {
        TE_LOG_WARN("town", "khong co prefab NPC nao co clip idle/walk trong pak -> khong co dam dong");
        return;
    }
    world::WorldSystem& w = m_app->world();
    float3 center(0.0f, 0.0f, 0.0f);
    const world::Entity player = m_app->playerEntity();
    if (world::valid(player) && w.registry().valid(player)) center = w.registry().get<world::LocalTransform>(player).position;
    world::CrowdDesc cd;
    cd.prefabs = Span<const char* const>(m_prefabs, m_prefabCount);
    cd.count = m_cfg.crowd;
    cd.center = center;
    cd.radius = m_cfg.crowdRadius;
    cd.seed = m_cfg.seed;
    cd.namePrefix = "dan";
    const u32 n = m_crowd.spawn(w, cd);
    TE_LOG_INFO("town", "dam dong %u/%u nhan vat tu %u prefab (dau tien '%s'), tam (%.0f, %.0f, %.0f) r %.0f m", n, m_cfg.crowd, m_prefabCount,
                m_prefabs[0], static_cast<f64>(center.x), static_cast<f64>(center.y), static_cast<f64>(center.z), static_cast<f64>(m_cfg.crowdRadius));
}

void TownApp::update(f32 dt) {
    if (!m_app) return;
    if (!m_spawned && m_app->sceneReady()) {
        m_spawned = true;
        std::snprintf(m_townZone, sizeof(m_townZone), "%s", m_app->zoneName());
        std::snprintf(m_lastZone, sizeof(m_lastZone), "%s", m_app->zoneName());
        if (m_cfg.crowd) spawnCrowd();
    }
    if (m_spawned && !m_autoplaySent && m_app->script().isInitialized()) {
        m_autoplaySent = true;
        if (m_cfg.autoplay) {
            const script::ScriptArg args[1] = {script::ScriptArg::boolean(true)};
            m_app->script().emitArgs("town:autoplay", Span<const script::ScriptArg>(args, 1));
            TE_LOG_INFO("town", "autoplay bat: script tu di lai / vao-ra pho ban / danh boss (soak)");
        }
    }
    // doi zone (te.zone.switch): dam dong chi o thanh -> go khi roi, dat lai khi ve (zone moi san sang)
    if (m_spawned && std::strcmp(m_lastZone, m_app->zoneName()) != 0) {
        std::snprintf(m_lastZone, sizeof(m_lastZone), "%s", m_app->zoneName());
        if (m_crowd.active()) m_crowd.despawn(m_app->world());
    }
    if (m_spawned && m_cfg.crowd && !m_crowd.active() && !m_app->zoneSwitching() && std::strcmp(m_lastZone, m_townZone) == 0 &&
        m_crowd.stats().members == 0) {
        spawnCrowd();
    }
    if (m_crowd.active()) m_crowd.update(m_app->world(), dt);
    ++m_frames;
    m_frameAccum += dt;
    m_statAccum += dt;
    if (m_statAccum >= 1.0f && m_app->script().isInitialized()) {
        // town:stats(so nhan vat, dang di, fps, ms/frame) -> Luau ghi dong HUD
        const f32 fps = m_frameAccum > 0.0f ? static_cast<f32>(m_frames) / m_frameAccum : 0.0f;
        const world::CrowdStats& cs = m_crowd.stats();
        const script::ScriptArg args[4] = {script::ScriptArg::num(cs.members), script::ScriptArg::num(cs.moving),
                                           script::ScriptArg::num(static_cast<f64>(fps)),
                                           script::ScriptArg::num(static_cast<f64>(m_app->frameMs()))};
        m_app->script().emitArgs("town:stats", Span<const script::ScriptArg>(args, 4));
        m_statAccum = 0.0f;
        m_frames = 0;
        m_frameAccum = 0.0f;
    }
}
