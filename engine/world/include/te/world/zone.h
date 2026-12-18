#pragma once
// Zone (docs/02 §4.6, roadmap "world/ Zone -> Cell"): 1 zone = scene cook "scenes/<ten>" + (tuy chon) bang spawn NPC
// "spawns/<ten>", collision/navmesh "collision|navmesh/<ten>", bank am thanh "audio/<ten>", bo pak theo manifest.
// WorldSystem::loadZone mount pak (neu co manifest) + them entity scene + NPC/vat ly/am thanh cho zone chinh;
// unloadZone go nguoc lai va tra pak; switchZone (chuyen canh) nap zone moi, zone cu giu den khi zone moi san sang
// (renderer da nap xong) roi moi go -> khong co frame trong. Chi 1 zone chinh (primary) co NPC/vat ly/am thanh
// (NpcSpawner/CollisionMesh/bank am thanh la don le); zone phu (ke ben, streaming) chi co hinh hoc.
#include <te/core/types.h>
#include <te/renderer/scene_renderer.h>
#include <te/resource/resource.h>
#include <te/world/components.h>
#include <te/world/entity.h>
#include <te/world/npc_spawner.h>

namespace te::world {

struct ZoneHandle {
    u32 index = ~0u;
    u32 generation = 0;
    bool isValid() const noexcept { return index != ~0u; }
    bool operator==(const ZoneHandle&) const noexcept = default;
};

struct ZoneDesc {
    const char* name = "";               // ten zone (khong co tien to "scenes/")
    LocalTransform root;                 // vi tri zone trong the gioi (zone ke dat lech; mac dinh = khong gian cook)
    bool primary = true;                 // zone chinh: NPC + collision/navmesh + am thanh (zone chinh cu bi ha xuong phu)
    bool npcs = true;                    // spawnNpcs neu pak co "spawns/<ten>" (chi zone chinh)
    f32 npcClipSpeed = 1.0f;
    const NpcQuestSource* quests = nullptr;
    bool physics = true;                 // loadZonePhysics (chi zone chinh)
    bool audio = true;                   // loadZoneAudio (chi zone chinh, can attachAudio)
    f32 audioFadeSec = 1.0f;
    bool mountPaks = true;               // mountScenePaks qua manifest (bo qua neu khong co manifest)
};

struct ZoneInfo {
    char name[64] = {};
    resource::AssetId sceneId = resource::kInvalidAssetId;
    Entity entity = kNullEntity;          // entity goc (SceneInstance so huu scene); con cua no: nhom "npcs" neu la zone chinh
    renderer::SceneHandle scene;
    bool primary = false;
    bool mounted = false;                 // da mountScenePaks -> unloadZone tra lai
    bool physics = false;                 // collision/navmesh da nap
    bool audio = false;                   // bank am thanh da nap
    bool pendingUnload = false;           // switchZone: go khi zone moi san sang
    u32 npcs = 0;
    f64 loadMs = 0.0;                     // thoi gian loadZone (CPU, chua tinh nap async)
};

} // namespace te::world
