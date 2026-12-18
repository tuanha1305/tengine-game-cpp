#pragma once
// Editor ImGui v0 (roadmap 64, docs/02 §5 "editor"): chay CUNG runtime engine trong 1 exe voi app (te_editor = viewer +
// te::editor). App cung cap EditorContext (con tro he thong + callback); EditorHost ve panel:
//   Hierarchy (entity registry) | Inspector (transform, component, xoa) | Dat object (scene prefab, click xuong dat,
//   bang placements luu/nap) | Material (sua baseColor/cutoff/tiling tren GPU) | CVar | Play (DevServer trong tien trinh +
//   ket noi MmoClient + combat) | Thiet bi (RemoteServer: stat/log tu dien thoai, gui cvar/goto/script/reload) | Thong ke | Log
// Input: ImGui nhan SDL_Event qua Window::setEventHook; khi ImGui giu chuot/phim, Window khong cap nhat InputState cua app.
#include <te/editor/imgui_rhi.h>
#include <te/framework/combat.h>
#include <te/framework/dev_server.h>
#include <te/framework/mmo_client.h>
#include <te/framework/placements.h>
#include <te/framework/remote.h>
#include <te/platform/window.h>
#include <te/renderer/scene_renderer.h>
#include <te/resource/resource.h>
#include <te/script/script.h>
#include <te/world/world.h>

namespace te::editor {

struct EditorConfig {
    u16 remotePort = framework::kRemoteDefaultPort; // 0 = khong mo RemoteServer luc init
    u16 devServerPort = 7788;
    const char* placementsPath = nullptr; // file bang dat object (nap luc init neu co, "Luu" ghi lai)
    const char* zoneName = "";
    f32 uiScale = 1.0f;
    bool visible = true; // F10 bat/tat
    bool demoWindow = false;
};

// App cap nhat moi frame (setContext) - con tro co the null (panel tuong ung an).
struct EditorContext {
    world::WorldSystem* world = nullptr;
    renderer::SceneRenderer* renderer = nullptr;
    resource::ResourceSystem* res = nullptr;
    script::ScriptSystem* script = nullptr;
    framework::MmoClient* mmo = nullptr;
    framework::CombatClient* combat = nullptr;
    world::Entity camera = world::kNullEntity;
    world::Entity player = world::kNullEntity;
    f32 frameMs = 0.0f;
    void* user = nullptr;
    bool (*connectServer)(void* user, const char* host, u16 port, const char* account, bool tcp) = nullptr;
    void (*disconnectServer)(void* user) = nullptr;
    bool (*pickGround)(void* user, f32 px, f32 py, float3& hit) = nullptr; // tia tu diem man hinh (toa do logic) xuong dat
    void (*focus)(void* user, float3 target) = nullptr;                    // camera nhin vao diem
    void (*gotoPos)(void* user, float3 p) = nullptr;                       // nguoi choi di toi
    bool (*runScriptFile)(void* user, const char* path) = nullptr;         // chay/hot-reload file Luau
};

struct EditorStats {
    u32 panels = 0;
    u32 placed = 0;
    u32 remotePeers = 0;
    f32 imguiMs = 0.0f; // NewFrame + ve panel (CPU)
    ImGuiRhiStats draw;
};

class EditorHost {
public:
    EditorHost() = default;
    ~EditorHost() { shutdown(); }
    TE_NONCOPYABLE(EditorHost);

    TE_API bool init(platform::Window& window, rhi::Device* dev, const EditorConfig& cfg);
    TE_API void shutdown();
    bool isInitialized() const noexcept { return m_dev != nullptr; }
    void setContext(const EditorContext& ctx) noexcept { m_ctx = ctx; }
    const EditorContext& context() const noexcept { return m_ctx; }

    // Dau frame (sau Window::pollEvents): ImGui::NewFrame + ve panel. width/height = kich thuoc logic cua so.
    TE_API void beginFrame(f32 dt);
    // Sau app.render(), truoc Device::endFrame(): ImGui::Render + ve len screen.color (LoadOp::Load).
    TE_API void endFrame(const renderer::SceneRenderTarget& screen);
    // DevServer trong tien trinh + RemoteServer (goi moi frame, truoc app update de MmoClient nhan snapshot moi nhat).
    TE_API void update(u64 nowMs);
    TE_API bool wantsMouse() const noexcept;
    TE_API bool wantsKeyboard() const noexcept;
    // App goi khi chuot trai bam ngoai ImGui (toa do logic). true = editor dung click (dang o che do dat object).
    TE_API bool handleViewportClick(f32 px, f32 py);
    bool placing() const noexcept { return m_placeMode; }
    bool visible() const noexcept { return m_visible; }
    void setVisible(bool v) noexcept { m_visible = v; }

    framework::DevServer& devServer() noexcept { return m_devServer; }
    framework::RemoteServer& remote() noexcept { return m_remote; }
    framework::PlacementTable& placements() noexcept { return m_placements; }
    // Dat lai cac placement da nap vao world (goi sau khi zone san sang). Tra ve so entity tao.
    TE_API u32 spawnPlacements();
    TE_API bool savePlacements(const char* path = nullptr);
    const EditorStats& stats() const noexcept { return m_stats; }

private:
    static bool eventThunk(const void* ev, void* user);
    static void remoteLogThunk(void* user, u32 peerId, const char* line);
    void drawMenuBar();
    void drawHierarchy();
    void drawInspector();
    void drawPlace();
    void drawMaterials();
    void drawCVars();
    void drawPlay();
    void drawRemote();
    void drawStats();
    void drawLog();
    void refreshAssetLists();
    void placeAt(float3 pos);
    void removePlacement(usize index);

    struct AssetEntry {
        resource::AssetId id = resource::kInvalidAssetId;
        char path[96] = {};
    };
    struct LogLine {
        char text[200] = {};
    };

    rhi::Device* m_dev = nullptr;
    platform::Window* m_window = nullptr;
    EditorConfig m_cfg;
    EditorContext m_ctx;
    ImGuiRhiRenderer m_renderer;
    framework::DevServer m_devServer;
    framework::RemoteServer m_remote;
    framework::PlacementTable m_placements;
    Vector<world::Entity> m_placedEntities; // song song m_placements.items (kNullEntity = chua dat)
    EditorStats m_stats;
    u32 m_frameCount = 0;
    bool m_visible = true;
    bool m_showHierarchy = true, m_showInspector = true, m_showPlace = false, m_showMaterials = false, m_showCVars = false,
         m_showPlay = true, m_showRemote = false, m_showStats = true, m_showLog = false, m_showDemo = false;
    world::Entity m_selected = world::kNullEntity;
    char m_filter[64] = {};
    char m_matFilter[64] = {};
    char m_cvarFilter[64] = {};
    char m_placeFilter[64] = {};
    Vector<AssetEntry> m_scenes, m_materials;
    u32 m_assetPakCount = ~0u;
    u32 m_placeSel = ~0u;
    bool m_placeMode = false;
    bool m_placeRandomYaw = true;
    f32 m_placeYawDeg = 0.0f, m_placeScale = 1.0f;
    char m_placementsPath[260] = {};
    u32 m_matSel = ~0u;
    char m_serverHost[64] = "127.0.0.1";
    int m_serverPort = 7788;
    int m_bots = 12;
    f32 m_botRadius = 25.0f;
    bool m_serverTcp = false;
    char m_account[32] = "editor";
    int m_remotePort = framework::kRemoteDefaultPort;
    char m_remoteCvar[64] = "r.renderScale";
    char m_remoteValue[32] = "0.75";
    char m_remoteScript[260] = "samples/10_scene_viewer/scripts/viewer.luau";
    f32 m_remoteGoto[3] = {0, 0, 0};
    u32 m_remoteSel = 0;
    Vector<LogLine> m_remoteLog;
    f32 m_frameHist[180] = {};
    u32 m_frameHistPos = 0;
    Vector<char> m_logBuf;
    char m_scriptPath[260] = "samples/10_scene_viewer/scripts/viewer.luau";
};

} // namespace te::editor
