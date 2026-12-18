#include <te/world/npc_spawner.h>

#include <te/core/log.h>
#include <te/resource/asset_views.h>

#include <cstdio>

namespace te::world {

using namespace resource;

bool NpcSpawner::spawn(ResourceSystem& res, renderer::SceneRenderer& renderer, const char* zone, f32 clipSpeed) {
    char path[256];
    std::snprintf(path, sizeof(path), "spawns/%s", zone);
    return spawn(res, renderer, makeAssetId(path), clipSpeed);
}

bool NpcSpawner::spawn(ResourceSystem& res, renderer::SceneRenderer& renderer, AssetId table, f32 clipSpeed) {
    despawn(renderer);
    m_stats = NpcSpawnStats();
    if (!res.hasAsset(table)) {
        return false;
    }
    Stopwatch sw;
    if (!res.loadBlob(table, m_blob, AssetType::SpawnTable)) {
        return false;
    }
    const SpawnTableView tv = SpawnTableView::parse(m_blob.span());
    if (!tv.valid()) {
        TE_LOG_ERROR("world", "bang spawn %016llx hong", static_cast<unsigned long long>(table));
        m_blob.clear();
        return false;
    }
    const Span<const SpawnEntry> entries = tv.entries();
    m_stats.entries = static_cast<u32>(entries.size());
    m_spawned.reserve(entries.size());
    u32 missingLogged = 0;
    for (const SpawnEntry& e : entries) {
        if (!res.hasAsset(e.scene)) {
            ++m_stats.missingScene;
            if (missingLogged++ < 8) {
                TE_LOG_WARN("world", "spawn '%s' (uid %u): scene %016llx chua cook -> bo", tv.name(e), e.uid,
                            static_cast<unsigned long long>(e.scene));
            }
            continue;
        }
        const float3x4 root = float3x4::trs(e.position, quat::fromAxisAngle(float3::unitY(), e.yaw),
                                            float3(e.scale, e.scale, e.scale));
        const renderer::SceneHandle h = renderer.addScene(e.scene, root);
        if (!h.isValid()) {
            ++m_stats.missingScene;
            continue;
        }
        if (e.clip != kInvalidAssetId) {
            renderer.playAnimation(h, e.clip, true, clipSpeed, 0.0f);
            ++m_stats.withClip;
        }
        if (e.flags & SpawnFlag_Grounded) ++m_stats.grounded;
        NpcSpawned n;
        n.scene = h;
        n.sceneId = e.scene;
        n.position = e.position;
        n.yaw = e.yaw;
        n.uid = e.uid;
        n.name = tv.name(e);
        m_spawned.pushBack(n);
        ++m_stats.spawned;
        if (m_stats.spawned <= 3) {
            TE_LOG_INFO("world", "  npc '%s' tai (%.1f, %.1f, %.1f) yaw %.0f%s", n.name, static_cast<f64>(n.position.x),
                        static_cast<f64>(n.position.y), static_cast<f64>(n.position.z), static_cast<f64>(degrees(n.yaw)),
                        (e.flags & SpawnFlag_Grounded) ? " (do nen)" : "");
        }
    }
    m_stats.spawnMs = sw.elapsedMs();
    TE_LOG_INFO("world", "spawn zone '%s': %u/%u NPC them (%u co clip, %u do nen, %u thieu scene) trong %.1f ms",
                tv.zoneName(), m_stats.spawned, m_stats.entries, m_stats.withClip, m_stats.grounded,
                m_stats.missingScene, m_stats.spawnMs);
    return true;
}

void NpcSpawner::despawn(renderer::SceneRenderer& renderer) {
    for (usize i = 0; i < m_spawned.size(); ++i) {
        renderer.removeScene(m_spawned[i].scene);
    }
    m_spawned.clear();
    m_blob.clear();
}

} // namespace te::world
