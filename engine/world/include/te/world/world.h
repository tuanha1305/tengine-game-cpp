#pragma once
// Module world (docs/02 §4.6): EnTT registry la nguon su that gameplay; transform hierarchy (transform.h), camera
// (camera.h), input mapping (input_map.h), NPC tu bang spawn (npc_spawner.h). WorldSystem bo registry + dong bo
// SceneInstance -> SceneRenderer::setSceneRoot moi khi WorldTransform doi. Chua: spatial index, prefab blob, streaming.
#include <te/core/types.h>
#include <te/world/camera.h>
#include <te/world/character.h>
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
    CharacterStats characters;  // update() cuoi
    u32 audioSources = 0, audioVoices = 0; // nguon am cua zone / dang phat (updateAudio() cuoi)
};

// Tao nhan vat (nguoi choi/NPC di chuyen) tu scene prefab "scenes/<prefab>" + clip "animations/<prefab>/idle|walk|run".
struct CharacterDesc {
    const char* prefab = "";   // vd "npc_duanyu1year"
    f32 radius = 0.4f, height = 1.8f, stepHeight = 0.5f;
    f32 speed = 4.5f;          // m/s khi chay
    f32 walkSpeed = 1.6f, runSpeed = 3.5f; // nguong clip
    bool player = false;       // them PlayerTag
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

    // Am thanh zone: bank "audio/<zone>" -> BGM (bus Bgm, crossfade), am moi truong (bus Ambient, lap), nguon dat
    // trong canh = entity con nhom "audio" (AudioSourceComponent). Can attachAudio + attachRenderer(res). false = khong co bank.
    TE_API void attachAudio(audio::AudioSystem* audio);
    audio::AudioSystem* audio() const noexcept { return m_audio; }
    TE_API bool loadZoneAudio(const char* zone, f32 fadeSec = 1.0f);
    TE_API void unloadZoneAudio(f32 fadeSec = 0.5f);
    // Moi frame sau update(): dat nguoi nghe (camera) va bat/tat nguon theo khoang cach.
    TE_API void updateAudio(float3 listenerPos, float3 listenerForward, float3 listenerUp);

    // Collision + navmesh cua zone ("collision/<zone>", "navmesh/<zone>"; thieu cai nao bo cai do). true = co it nhat 1.
    TE_API bool loadZonePhysics(const char* zone);
    TE_API void unloadZonePhysics();
    ZonePhysics zonePhysics() const noexcept {
        ZonePhysics z;
        z.collision = m_collision.valid() ? &m_collision : nullptr;
        z.navmesh = m_nav.valid() ? &m_nav : nullptr;
        return z;
    }
    const physics::CollisionMesh& collision() const noexcept { return m_collision; }
    const nav::NavMesh& navmesh() const noexcept { return m_nav; }
    // Nhan vat: scene entity + CharacterBody + NavAgent + Locomotion (+ PlayerTag). Vi tri bam nen/navmesh neu co.
    TE_API Entity createCharacter(const char* name, const CharacterDesc& desc, float3 position, f32 yaw = 0.0f);
    Entity player() const;
    // Click-to-move: duong navmesh toi target. false = khong toi duoc.
    TE_API bool moveTo(Entity e, float3 target);
    // Diem nen duoi tia (collision; khong co thi cat mat phang y = planeY roi bam navmesh). false = khong trung.
    TE_API bool pickGround(float3 origin, float3 dir, f32 maxT, float3& out, f32 planeY = 0.0f) const;

private:
    void removeScenesOf(Entity e);

    WorldConfig m_config;
    WorldStats m_stats;
    Registry m_reg;
    renderer::SceneRenderer* m_renderer = nullptr;
    resource::ResourceSystem* m_res = nullptr;
    NpcSpawner m_npcs;
    Entity m_npcRoot = kNullEntity;
    physics::CollisionMesh m_collision;
    nav::NavMesh m_nav;
    audio::AudioSystem* m_audio = nullptr;
    Entity m_audioRoot = kNullEntity;
    Vector<audio::ClipHandle> m_zoneClips{systemAllocator(), MemTag::Audio}; // clip cua bank (giai phong khi doi zone)
    audio::VoiceHandle m_ambientVoice;
    bool m_initialized = false;
};

} // namespace te::world
