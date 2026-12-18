#pragma once
// Sample 20_town (roadmap 65): thanh pho 1 cell dong nguoi = viewer sample 10 (host main.cpp/main_android.cpp dung chung,
// TE_TOWN=1) + TownApp bo quanh ViewerApp:
//   - dam dong world::Crowd: N nhan vat prefab NPC cua zone (co clip idle/walk) di lang thang tren navmesh quanh nguoi choi
//   - UI "ui/town" (samples/20_town/ui): tui do, chat (o nhap Input + ban phim ao Android), danh sach NPC, hop thoai
//   - script "scripts/town" (Luau): tui do, chat local/net, doi thoai NPC theo bang data; nhan su kien town:stats tu C++
// Muc tieu: 60 nhan vat, 30 FPS may Low (Redmi Note 11), RSS <= 600 MB.
#include "viewer_app.h"
#include <te/world/crowd.h>

struct TownConfig {
    te::u32 crowd = 60;          // so nhan vat dam dong (0 = tat); co --server ma khong dat --crowd -> 0 (bot server thay)
    bool crowdExplicit = false;  // --crowd / debug.tengine.crowd da dat
    te::f32 crowdRadius = 35.0f; // ban kinh quanh nguoi choi (m)
    te::u32 seed = 1;
    bool autoplay = false;       // vertical slice soak (roadmap 74): script tu di lai, vao/ra pho ban, danh boss (town:autoplay)
};

class TownApp {
public:
    // Truoc ViewerApp::init: man hinh UI + module script cua town.
    void configure(ViewerApp& app);
    // Sau ViewerApp::init.
    bool init(ViewerApp& app, const TownConfig& cfg);
    // Moi frame truoc app.render(): dat dam dong khi zone san sang, cap nhat dam dong, gui thong ke sang Luau (1 Hz).
    void update(te::f32 dt);
    void shutdown();
    const te::world::CrowdStats& crowdStats() const { return m_crowd.stats(); }
    bool crowdSpawned() const { return m_spawned; }

private:
    void spawnCrowd();
    ViewerApp* m_app = nullptr;
    TownConfig m_cfg;
    te::world::Crowd m_crowd;
    bool m_spawned = false;
    bool m_autoplaySent = false;
    char m_townZone[64] = {};   // zone dau (thanh): dam dong chi o day
    char m_lastZone[64] = {};
    te::f32 m_statAccum = 0.0f;
    te::u32 m_frames = 0;
    te::f32 m_frameAccum = 0.0f;
    char m_prefabNames[16][64] = {};
    const char* m_prefabs[16] = {};
    te::u32 m_prefabCount = 0;
};
