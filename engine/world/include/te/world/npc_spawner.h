#pragma once
// NpcSpawner: doc bang spawn "spawns/<zone>" (SpawnTable, cook tu tools/unity_extract/export_spawns.py qua te_cooker
// --spawns) -> moi entry = 1 scene prefab them vao SceneRenderer voi root = translate(position) * rotY(yaw) * scale,
// phat clip vong (idle). Scene thieu trong registry -> bo qua (dem missing). Anim LOD do renderer lo (animLodDistance).
#include <te/core/core.h>
#include <te/renderer/scene_renderer.h>
#include <te/resource/resource.h>

namespace te::world {

struct NpcSpawnStats {
    u32 entries = 0, spawned = 0, missingScene = 0, grounded = 0, withClip = 0;
    f64 spawnMs = 0.0;
};

struct NpcSpawned {
    renderer::SceneHandle scene;
    resource::AssetId sceneId = resource::kInvalidAssetId;
    float3 position;
    f32 yaw = 0.0f;
    u32 uid = 0;
    const char* name = ""; // tro vao blob bang (song cung NpcSpawner)
};

class NpcSpawner {
public:
    NpcSpawner() = default;
    ~NpcSpawner() = default;
    TE_NONCOPYABLE(NpcSpawner);

    // Nap bang + them moi scene. false = khong co bang / bang hong (khong them gi). Goi lai = despawn truoc.
    TE_API bool spawn(resource::ResourceSystem& res, renderer::SceneRenderer& renderer, resource::AssetId table,
                      f32 clipSpeed = 1.0f);
    bool spawn(resource::ResourceSystem& res, renderer::SceneRenderer& renderer, const char* zone, f32 clipSpeed = 1.0f);
    // Go moi scene da them (renderer con song).
    TE_API void despawn(renderer::SceneRenderer& renderer);
    Span<const NpcSpawned> spawned() const noexcept { return m_spawned.span(); }
    const NpcSpawnStats& stats() const noexcept { return m_stats; }
    bool active() const noexcept { return !m_spawned.empty(); }

private:
    Vector<u8> m_blob;
    Vector<NpcSpawned> m_spawned;
    NpcSpawnStats m_stats;
};

} // namespace te::world
