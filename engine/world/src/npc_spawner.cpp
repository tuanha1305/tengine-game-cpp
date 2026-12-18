#include <te/world/npc_spawner.h>

#include <te/core/log.h>
#include <te/resource/asset_views.h>

#include <cstdio>

namespace te::world {

using namespace resource;

bool spawnVisible(const SpawnEntry& e, const NpcQuestSource* quests) {
    if (e.questStart == 0 || e.startMode == 0) return true; // khong dieu kien
    const NpcQuestMode mode = quests ? quests->mode : NpcQuestMode::None;
    if (mode == NpcQuestMode::All) return true;
    QuestInfo a, b;
    if (mode == NpcQuestMode::Window) {
        a.stage = QuestStage::Submitted; // da qua moc mo NPC, chua lam nhiem vu dong
    } else if (mode == NpcQuestMode::Query && quests->query) {
        a = quests->query(quests->user, e.questStart);
        if (e.questEnd != 0) b = quests->query(quests->user, e.questEnd);
    }
    const bool afterStart = a.stage == QuestStage::Submitted;
    const bool onStart = a.stage == QuestStage::Accepted || a.stage == QuestStage::Complete;
    const bool doneStart = a.stage == QuestStage::Complete;
    const bool afterEnd = b.stage == QuestStage::Submitted;
    const bool onEnd = b.stage == QuestStage::Accepted || b.stage == QuestStage::Complete;
    const bool doneEnd = b.stage == QuestStage::Complete;
    bool enter = false, leave = false;
    switch (e.startMode) {
    case 1: enter = afterStart || (a.main && onStart); break;
    case 2: enter = afterStart || (a.main && onStart && doneStart); break;
    case 3: enter = onStart; break;
    case 4: enter = afterStart || onStart; break;
    case 5: enter = afterStart || onStart; leave = onEnd; break;
    case 6: enter = afterStart || (onStart && doneStart); break;
    case 7: enter = afterStart; break;
    default: break;
    }
    if (!enter || leave || e.questEnd == 0) return enter && !leave;
    switch (e.endMode) {
    case 1: leave = afterEnd || (b.main && onEnd); break;
    case 2: leave = afterEnd || (b.main && onEnd && doneEnd); break;
    case 3: leave = !onEnd; break;
    case 4:
    case 5: leave = afterEnd || onEnd; break;
    case 6: leave = afterEnd || (onEnd && doneEnd); break;
    case 7:
    case 8: leave = afterEnd; break;
    default: break;
    }
    return !leave;
}

bool NpcSpawner::spawn(ResourceSystem& res, renderer::SceneRenderer& renderer, const char* zone, f32 clipSpeed,
                       const NpcQuestSource* quests) {
    char path[256];
    std::snprintf(path, sizeof(path), "spawns/%s", zone);
    return spawn(res, renderer, makeAssetId(path), clipSpeed, quests);
}

bool NpcSpawner::spawn(ResourceSystem& res, renderer::SceneRenderer& renderer, AssetId table, f32 clipSpeed,
                       const NpcQuestSource* quests) {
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
        if (!spawnVisible(e, quests)) {
            ++m_stats.hiddenQuest;
            continue;
        }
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
        n.scale = e.scale;
        n.uid = e.uid;
        n.name = tv.name(e);
        m_spawned.pushBack(n);
        ++m_stats.spawned;
        TE_LOG(m_stats.spawned <= 3 ? LogLevel::Info : LogLevel::Debug, "world", "  npc '%s' uid %u tai (%.1f, %.1f, %.1f) yaw %.0f%s",
               n.name, n.uid, static_cast<f64>(n.position.x), static_cast<f64>(n.position.y), static_cast<f64>(n.position.z),
               static_cast<f64>(degrees(n.yaw)), (e.flags & SpawnFlag_Grounded) ? " (do nen)" : "");
    }
    m_stats.spawnMs = sw.elapsedMs();
    TE_LOG_INFO("world",
                "spawn zone '%s': %u/%u NPC them (%u co clip, %u do nen, %u thieu scene, %u an theo nhiem vu) trong %.1f ms",
                tv.zoneName(), m_stats.spawned, m_stats.entries, m_stats.withClip, m_stats.grounded, m_stats.missingScene,
                m_stats.hiddenQuest, m_stats.spawnMs);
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
