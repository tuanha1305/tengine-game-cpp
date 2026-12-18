#include <te/world/world.h>

#include <te/core/assert.h>
#include <te/core/log.h>
#include <te/core/time.h>

#include <cstring>

namespace te::world {

WorldSystem::~WorldSystem() {
    if (m_initialized) {
        shutdown();
    }
}

bool WorldSystem::init(const WorldConfig& cfg) {
    TE_ASSERT(!m_initialized);
    m_config = cfg;
    m_initialized = true;
    TE_LOG_DEBUG("world", "init");
    return true;
}

void WorldSystem::shutdown() {
    if (!m_initialized) {
        return;
    }
    despawnNpcs();
    if (m_renderer) {
        for (Entity e : m_reg.view<SceneInstance>()) {
            const SceneInstance& si = m_reg.get<SceneInstance>(e);
            if (si.ownsScene && si.handle.isValid()) m_renderer->removeScene(si.handle);
        }
    }
    m_reg.clear();
    m_renderer = nullptr;
    m_res = nullptr;
    m_initialized = false;
    TE_LOG_DEBUG("world", "shutdown (%llu update)", static_cast<unsigned long long>(m_stats.updates));
}

void WorldSystem::attachRenderer(renderer::SceneRenderer* renderer, resource::ResourceSystem* res) {
    m_renderer = renderer;
    m_res = res;
}

void WorldSystem::update(f32 dt) {
    TE_UNUSED(dt);
    Stopwatch sw;
    const TransformStats ts = updateTransforms(m_reg);
    u32 synced = 0;
    if (m_renderer) {
        for (Entity e : m_reg.view<SceneInstance, WorldTransform>()) {
            SceneInstance& si = m_reg.get<SceneInstance>(e);
            const float3x4& w = m_reg.get<WorldTransform>(e).matrix;
            if (!si.handle.isValid() || std::memcmp(&w, &si.synced, sizeof(float3x4)) == 0) continue;
            if (m_renderer->setSceneRoot(si.handle, w)) ++synced;
            si.synced = w;
        }
    }
    ++m_stats.updates;
    m_stats.transformsUpdated = ts.updated;
    m_stats.dirtyRoots = ts.dirtyRoots;
    m_stats.sceneRootsSynced = synced;
    m_stats.entities = static_cast<u32>(m_reg.storage<Entity>().free_list());
    m_stats.updateMs = sw.elapsedMs();
}

Entity WorldSystem::createEntity(const char* name, Entity parent) { return createTransformEntity(m_reg, name, parent); }

Entity WorldSystem::createEntity(const char* name, const LocalTransform& local, Entity parent) {
    return createTransformEntity(m_reg, name, local, parent);
}

Entity WorldSystem::addSceneEntity(const char* name, resource::AssetId scene, const LocalTransform& local, Entity parent) {
    if (!m_renderer) {
        TE_LOG_WARN("world", "addSceneEntity '%s': chua gan renderer", name);
        return kNullEntity;
    }
    const float3x4 parentWorld = valid(parent) ? m_reg.get<WorldTransform>(parent).matrix : float3x4::identity();
    const float3x4 root = parentWorld * local.matrix();
    const renderer::SceneHandle h = m_renderer->addScene(scene, root);
    if (!h.isValid()) {
        TE_LOG_WARN("world", "addSceneEntity '%s': scene %016llx khong them duoc", name,
                    static_cast<unsigned long long>(scene));
        return kNullEntity;
    }
    const Entity e = createTransformEntity(m_reg, name, local, parent);
    m_reg.get<WorldTransform>(e).matrix = root;
    SceneInstance si;
    si.handle = h;
    si.scene = scene;
    si.synced = root;
    si.ownsScene = true;
    m_reg.emplace<SceneInstance>(e, si);
    return e;
}

void WorldSystem::removeScenesOf(Entity e) {
    if (SceneInstance* si = m_reg.try_get<SceneInstance>(e)) {
        if (m_renderer && si->ownsScene && si->handle.isValid()) m_renderer->removeScene(si->handle);
        si->handle = renderer::SceneHandle{};
    }
    forEachChild(m_reg, e, [&](Entity c) { removeScenesOf(c); });
}

void WorldSystem::destroyEntity(Entity e) {
    if (!m_reg.valid(e)) return;
    removeScenesOf(e);
    destroyHierarchy(m_reg, e);
}

Entity WorldSystem::createCamera(const char* name, const CameraComponent& cam, Entity parent) {
    return world::createCamera(m_reg, name, cam, parent);
}

u32 WorldSystem::spawnNpcs(const char* zone, f32 clipSpeed, const NpcQuestSource* quests) {
    char path[256];
    std::snprintf(path, sizeof(path), "spawns/%s", zone);
    return spawnNpcs(resource::makeAssetId(path), clipSpeed, quests);
}

u32 WorldSystem::spawnNpcs(resource::AssetId table, f32 clipSpeed, const NpcQuestSource* quests) {
    despawnNpcs();
    if (!m_renderer || !m_res) {
        TE_LOG_WARN("world", "spawnNpcs: chua gan renderer/resource");
        return 0;
    }
    if (!m_npcs.spawn(*m_res, *m_renderer, table, clipSpeed, quests)) {
        return 0;
    }
    m_npcRoot = createTransformEntity(m_reg, "npcs");
    const Span<const NpcSpawned> list = m_npcs.spawned();
    for (usize i = 0; i < list.size(); ++i) {
        const NpcSpawned& n = list[i];
        LocalTransform t;
        t.position = n.position;
        t.rotation = quat::fromAxisAngle(float3::unitY(), n.yaw);
        t.scale = float3(n.scale, n.scale, n.scale);
        const Entity e = createTransformEntity(m_reg, n.name, t, m_npcRoot);
        m_reg.get<WorldTransform>(e).matrix = t.matrix();
        SceneInstance si;
        si.handle = n.scene;
        si.scene = n.sceneId;
        si.synced = t.matrix();
        si.ownsScene = false; // NpcSpawner go khi despawn
        m_reg.emplace<SceneInstance>(e, si);
        NpcInfo info;
        info.uid = n.uid;
        m_reg.emplace<NpcInfo>(e, info);
    }
    m_stats.npcs = static_cast<u32>(list.size());
    return m_stats.npcs;
}

void WorldSystem::despawnNpcs() {
    if (valid(m_npcRoot) && m_reg.valid(m_npcRoot)) {
        destroyHierarchy(m_reg, m_npcRoot); // SceneInstance khong so huu -> khong removeScene
    }
    m_npcRoot = kNullEntity;
    if (m_renderer) m_npcs.despawn(*m_renderer);
    m_stats.npcs = 0;
}

} // namespace te::world
