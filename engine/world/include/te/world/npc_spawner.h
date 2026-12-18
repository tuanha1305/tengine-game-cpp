#pragma once
// NpcSpawner: doc bang spawn "spawns/<zone>" (SpawnTable, cook tu tools/unity_extract/export_spawns.py qua te_cooker
// --spawns) -> moi entry = 1 scene prefab them vao SceneRenderer voi root = translate(position) * rotY(yaw) * scale,
// phat clip vong (idle). Scene thieu trong registry -> bo qua (dem missing). Anim LOD do renderer lo (animLodDistance).
// Dieu kien nhiem vu (SpawnEntry::questStart/startMode/questEnd/endMode, ClientSceneNpc conditions): spawnVisible()
// hoi trang thai quest cua nguoi choi qua NpcQuestSource; khong co nguon -> moi quest chua nhan -> NPC co dieu kien an.
#include <te/core/core.h>
#include <te/renderer/scene_renderer.h>
#include <te/resource/resource.h>

namespace te::world {

enum class QuestStage : u8 {
    None = 0,      // chua nhan (hoac khong biet)
    Accepted = 1,  // dang lam
    Complete = 2,  // xong, chua nop
    Submitted = 3, // da nop (ke ca nhiem vu truoc do trong chuoi)
};

struct QuestInfo {
    QuestStage stage = QuestStage::None;
    bool main = false; // nhiem vu chinh (Mission_Config type 1): vai kieu hien NPC ngay khi nhan
};

enum class NpcQuestMode : u8 {
    None = 0, // moi quest chua nhan: NPC co dieu kien an het (= khong co nguon)
    Query,    // hoi query(user, questId) tung quest (game/Lua)
    Window,   // gia dinh da qua quest mo NPC, chua dong toi quest dong: thay NPC "thuong truc" cua map (viewer/debug)
    All,      // bo qua dieu kien (debug)
};

// Nguon trang thai nhiem vu cua nguoi choi.
struct NpcQuestSource {
    NpcQuestMode mode = NpcQuestMode::None;
    QuestInfo (*query)(void* user, u32 questId) = nullptr; // Query: null -> None
    void* user = nullptr;
};

// Quy tac hien NPC theo [questStart, startMode, questEnd, endMode] (chuyen tu lacduong-threejs mission-state.js present()):
//   vao: 1 start da nop | (chinh & dang lam); 2 da nop | (chinh & xong chua nop); 3 dang lam/xong; 4,5 da nop | dang lam
//        (5: bien mat khi dang lam quest end); 6 da nop | xong chua nop; 7 da nop.
//   ra (questEnd != 0): 1 end da nop | (chinh & dang lam); 2 da nop | (chinh & xong); 3 khong dang lam end; 4,5 da nop |
//        dang lam; 6 da nop | xong; 7,8 da nop.
// quests null = NpcQuestMode::None.
TE_API bool spawnVisible(const resource::SpawnEntry& e, const NpcQuestSource* quests);

struct NpcSpawnStats {
    u32 entries = 0, spawned = 0, missingScene = 0, grounded = 0, withClip = 0, hiddenQuest = 0;
    f64 spawnMs = 0.0;
};

struct NpcSpawned {
    renderer::SceneHandle scene;
    resource::AssetId sceneId = resource::kInvalidAssetId;
    float3 position;
    f32 yaw = 0.0f;
    f32 scale = 1.0f;
    u32 uid = 0;
    const char* name = ""; // tro vao blob bang (song cung NpcSpawner)
};

class NpcSpawner {
public:
    NpcSpawner() = default;
    ~NpcSpawner() = default;
    TE_NONCOPYABLE(NpcSpawner);

    // Nap bang + them moi scene qua duoc dieu kien nhiem vu. false = khong co bang / bang hong (khong them gi).
    // Goi lai = despawn truoc (doi trang thai quest -> goi lai).
    TE_API bool spawn(resource::ResourceSystem& res, renderer::SceneRenderer& renderer, resource::AssetId table,
                      f32 clipSpeed = 1.0f, const NpcQuestSource* quests = nullptr);
    bool spawn(resource::ResourceSystem& res, renderer::SceneRenderer& renderer, const char* zone, f32 clipSpeed = 1.0f,
               const NpcQuestSource* quests = nullptr);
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
