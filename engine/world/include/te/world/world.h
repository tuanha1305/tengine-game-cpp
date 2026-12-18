#pragma once
// Module world (docs/02 §4.6): EnTT registry la nguon su that gameplay; transform hierarchy (transform.h), camera
// (camera.h), input mapping (input_map.h), NPC tu bang spawn (npc_spawner.h). WorldSystem bo registry + dong bo
// SceneInstance -> SceneRenderer::setSceneRoot moi khi WorldTransform doi. Chua: spatial index, prefab blob, streaming.
#include <te/core/types.h>
#include <te/world/camera.h>
#include <te/world/components.h>
#include <te/world/npc_spawner.h>
#include <te/world/transform.h>

namespace te::world {

struct WorldConfig {
    u32 reserved = 0;
};

struct WorldStats {
    u64 updates = 0;
    u32 entities = 0;          // entity con song trong registry
    u32 npcs = 0;              // entity NPC tu bang spawn
    u32 transformsUpdated = 0; // WorldTransform ghi trong update() cuoi
    u32 dirtyRoots = 0;
    u32 sceneRootsSynced = 0;  // setSceneRoot goi trong update() cuoi
    f64 updateMs = 0.0;
};

class WorldSystem {
public:
    WorldSystem() = default;
    ~WorldSystem();
    TE_NONCOPYABLE(WorldSystem);

    TE_API bool init(const WorldConfig& cfg);
    TE_API void shutdown();
    // updateTransforms + dong bo root scene cua entity co SceneInstance (renderer da gan).
    TE_API void update(f32 dt);
    bool isInitialized() const noexcept { return m_initialized; }
    const WorldStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "world"; }

    Registry& registry() noexcept { return m_reg; }
    const Registry& registry() const noexcept { return m_reg; }
    // Renderer/resource de addSceneEntity, spawnNpcs, destroyEntity go scene. null = world thuan (test/server).
    TE_API void attachRenderer(renderer::SceneRenderer* renderer, resource::ResourceSystem* res);
    renderer::SceneRenderer* renderer() const noexcept { return m_renderer; }

    TE_API Entity createEntity(const char* name, Entity parent = kNullEntity);
    TE_API Entity createEntity(const char* name, const LocalTransform& local, Entity parent = kNullEntity);
    // Entity + scene da cook dat theo transform (root = world cua entity). kNullEntity neu khong co renderer/scene.
    TE_API Entity addSceneEntity(const char* name, resource::AssetId scene, const LocalTransform& local,
                                 Entity parent = kNullEntity);
    // Huy entity + con chau; SceneInstance ownsScene -> removeScene.
    TE_API void destroyEntity(Entity e);
    TE_API Entity createCamera(const char* name, const CameraComponent& cam = CameraComponent{},
                               Entity parent = kNullEntity);
    Entity primaryCamera() const { return world::primaryCamera(m_reg); }
    bool buildSceneCamera(Entity cam, f32 aspect, renderer::SceneCamera& out) const {
        return world::buildSceneCamera(m_reg, cam, aspect, out);
    }

    // NPC: NpcSpawner them scene, moi NPC thanh entity con cua nhom "npcs" (NpcInfo + SceneInstance khong so huu).
    // Tra ve so NPC them. Goi lai = despawn truoc.
    TE_API u32 spawnNpcs(resource::AssetId table, f32 clipSpeed = 1.0f, const NpcQuestSource* quests = nullptr);
    TE_API u32 spawnNpcs(const char* zone, f32 clipSpeed = 1.0f, const NpcQuestSource* quests = nullptr);
    TE_API void despawnNpcs();
    const NpcSpawner& npcs() const noexcept { return m_npcs; }
    Entity npcRoot() const noexcept { return m_npcRoot; }

private:
    void removeScenesOf(Entity e);

    WorldConfig m_config;
    WorldStats m_stats;
    Registry m_reg;
    renderer::SceneRenderer* m_renderer = nullptr;
    resource::ResourceSystem* m_res = nullptr;
    NpcSpawner m_npcs;
    Entity m_npcRoot = kNullEntity;
    bool m_initialized = false;
};

} // namespace te::world
