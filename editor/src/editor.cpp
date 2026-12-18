// EditorHost: ImGui (SDL3 platform backend + renderer RHI) + panel. Xem editor.h.
#include <te/editor/editor.h>

#include <te/core/cvar.h>
#include <te/core/log.h>
#include <te/core/time.h>
#include <te/net/transport.h>
#include <te/platform/platform.h>
#include <te/world/components.h>
#include <te/world/transform.h>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace te::editor {

namespace {

constexpr usize kRemoteLogMax = 200;
constexpr usize kLogBufBytes = 48 * 1024;

bool containsNoCase(const char* hay, const char* needle) {
    if (!needle || !needle[0]) return true;
    const usize n = std::strlen(needle);
    for (const char* p = hay; *p; ++p) {
        usize i = 0;
        while (i < n && p[i] && std::tolower(static_cast<unsigned char>(p[i])) == std::tolower(static_cast<unsigned char>(needle[i]))) ++i;
        if (i == n) return true;
    }
    return false;
}

const char* mmoStage(const framework::MmoClient* m) { return m ? framework::mmoStageName(m->stage()) : "-"; }

} // namespace

// ---------------------------------------------------------------------------
// Khoi tao / vong doi
// ---------------------------------------------------------------------------
bool EditorHost::init(platform::Window& window, rhi::Device* dev, const EditorConfig& cfg) {
    shutdown();
    if (!dev || !window.sdlWindow()) return false;
    m_cfg = cfg;
    m_visible = cfg.visible;
    m_showDemo = cfg.demoWindow;
    m_window = &window;
    m_dev = dev;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = "te_editor.ini";
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    ImGui::GetStyle().FontScaleMain = cfg.uiScale > 0.0f ? cfg.uiScale : 1.0f;
    // Font co dau tieng Viet khi chay tu goc repo: UTM Cafeta (font UI cua game, khong commit) roi Noto Sans (fallback
    // test/CI); khong co -> font mac dinh ImGui (ASCII, ten NPC co dau hien '?').
    const char* fonts[] = {"assets/fonts/UTM-Cafeta.ttf", "assets/fonts/NotoSans-Regular.ttf"};
    for (const char* f : fonts) {
        if (platform::fileExists(f) && io.Fonts->AddFontFromFileTTF(f, 17.0f)) {
            TE_LOG_INFO("editor", "font %s", f);
            break;
        }
    }
    ImGui::GetStyle().WindowRounding = 4.0f;
    auto* sdlWin = static_cast<SDL_Window*>(window.sdlWindow());
    const bool okPlatform = dev->caps().backend == rhi::Backend::Vulkan ? ImGui_ImplSDL3_InitForVulkan(sdlWin) : ImGui_ImplSDL3_InitForOther(sdlWin);
    if (!okPlatform || !m_renderer.init(dev, 3)) {
        TE_LOG_ERROR("editor", "khong khoi tao duoc ImGui (platform %d)", okPlatform ? 1 : 0);
        shutdown();
        return false;
    }
    window.setEventHook(&EditorHost::eventThunk, this);
    m_remote.setLogSink(&EditorHost::remoteLogThunk, this);
    m_remotePort = cfg.remotePort;
    if (cfg.remotePort) m_remote.start(cfg.remotePort);
    m_serverPort = cfg.devServerPort;
    if (cfg.placementsPath) {
        std::snprintf(m_placementsPath, sizeof(m_placementsPath), "%s", cfg.placementsPath);
        if (m_placements.load(cfg.placementsPath)) {
            m_placedEntities.clear();
            for (usize i = 0; i < m_placements.items.size(); ++i) m_placedEntities.pushBack(world::kNullEntity);
            m_showPlace = true;
            TE_LOG_INFO("editor", "placements '%s': %u object (%u dong bo qua)", cfg.placementsPath, static_cast<u32>(m_placements.items.size()),
                        m_placements.skipped);
        }
    } else {
        std::snprintf(m_placementsPath, sizeof(m_placementsPath), "placements_%s.txt", cfg.zoneName && cfg.zoneName[0] ? cfg.zoneName : "zone");
    }
    std::snprintf(m_placements.zone, sizeof(m_placements.zone), "%s", cfg.zoneName ? cfg.zoneName : "");
    m_logBuf.resize(kLogBufBytes);
    TE_LOG_INFO("editor", "editor san sang (F10 an/hien, remote cong %u)", m_remote.port());
    return true;
}

void EditorHost::shutdown() {
    if (!m_dev) return;
    if (m_window) m_window->setEventHook(nullptr, nullptr);
    m_remote.stop();
    m_devServer.stop();
    m_renderer.shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    m_window = nullptr;
    m_dev = nullptr;
}

bool EditorHost::eventThunk(const void* ev, void* user) {
    auto* self = static_cast<EditorHost*>(user);
    const auto* e = static_cast<const SDL_Event*>(ev);
    if (e->type == SDL_EVENT_KEY_DOWN && e->key.key == SDLK_F10 && !e->key.repeat) {
        self->m_visible = !self->m_visible;
        return true;
    }
    if (!self->m_visible) return false;
    ImGui_ImplSDL3_ProcessEvent(e);
    const ImGuiIO& io = ImGui::GetIO();
    switch (e->type) {
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL: return io.WantCaptureMouse;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_TEXT_EDITING: return io.WantCaptureKeyboard;
    default: return false;
    }
}

void EditorHost::remoteLogThunk(void* user, u32 peerId, const char* line) {
    auto* self = static_cast<EditorHost*>(user);
    LogLine l;
    std::snprintf(l.text, sizeof(l.text), "#%u %s", peerId, line);
    if (self->m_remoteLog.size() >= kRemoteLogMax) self->m_remoteLog.erase(0);
    self->m_remoteLog.pushBack(l);
}

bool EditorHost::wantsMouse() const noexcept { return m_dev && m_visible && ImGui::GetIO().WantCaptureMouse; }
bool EditorHost::wantsKeyboard() const noexcept { return m_dev && m_visible && ImGui::GetIO().WantCaptureKeyboard; }

void EditorHost::update(u64 nowMs) {
    if (!m_dev) return;
    if (m_devServer.stats().entities || m_devServer.udpPort()) m_devServer.update(nowMs);
    m_remote.update(nowMs);
    m_stats.remotePeers = m_remote.peerCount();
}

void EditorHost::beginFrame(f32 dt) {
    if (!m_dev) return;
    Stopwatch sw;
    m_frameHist[m_frameHistPos] = m_ctx.frameMs > 0.0f ? m_ctx.frameMs : dt * 1000.0f;
    m_frameHistPos = (m_frameHistPos + 1) % 180u;
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    if (m_visible) {
        refreshAssetLists();
        drawMenuBar();
        u32 panels = 0;
        if (m_showHierarchy) { drawHierarchy(); ++panels; }
        if (m_showInspector) { drawInspector(); ++panels; }
        if (m_showPlace) { drawPlace(); ++panels; }
        if (m_showMaterials) { drawMaterials(); ++panels; }
        if (m_showCVars) { drawCVars(); ++panels; }
        if (m_showPlay) { drawPlay(); ++panels; }
        if (m_showRemote) { drawRemote(); ++panels; }
        if (m_showStats) { drawStats(); ++panels; }
        if (m_showLog) { drawLog(); ++panels; }
        if (m_showDemo) ImGui::ShowDemoWindow(&m_showDemo);
        m_stats.panels = panels;
    }
    m_stats.imguiMs = static_cast<f32>(sw.elapsedMs());
}

void EditorHost::endFrame(const renderer::SceneRenderTarget& screen) {
    if (!m_dev) return;
    ImGui::Render();
    m_renderer.render(screen, ImGui::GetDrawData());
    m_stats.draw = m_renderer.stats();
    // Moi 600 frame log 1 dong de do chi phi editor (cung nhip voi log stats cua viewer).
    if (++m_frameCount % 600 == 0) {
        TE_LOG_INFO("editor", "imgui %.2f ms (panel %.2f + ghi lenh %.2f) | %u draw %u vtx %u idx | %u tex | %u panel | %u thiet bi",
                    static_cast<f64>(m_stats.imguiMs + m_stats.draw.cpuMs), static_cast<f64>(m_stats.imguiMs),
                    static_cast<f64>(m_stats.draw.cpuMs), m_stats.draw.draws, m_stats.draw.vertices, m_stats.draw.indices,
                    m_stats.draw.textures, m_stats.panels, m_stats.remotePeers);
    }
}

// ---------------------------------------------------------------------------
// Asset list (scene prefab / material) tu ResourceSystem
// ---------------------------------------------------------------------------
void EditorHost::refreshAssetLists() {
    if (!m_ctx.res) return;
    const u32 paks = m_ctx.res->pakCount();
    if (paks == m_assetPakCount) return;
    m_assetPakCount = paks;
    m_scenes.clear();
    m_materials.clear();
    m_ctx.res->forEachAsset([&](const resource::AssetInfo& a) {
        if (a.type != resource::AssetType::Scene && a.type != resource::AssetType::Material) return;
        AssetEntry e;
        e.id = a.id;
        std::snprintf(e.path, sizeof(e.path), "%s", a.path && a.path[0] ? a.path : "?");
        (a.type == resource::AssetType::Scene ? m_scenes : m_materials).pushBack(e);
    });
    auto sortByPath = [](Vector<AssetEntry>& v) {
        for (usize i = 1; i < v.size(); ++i) {
            for (usize j = i; j > 0 && std::strcmp(v[j - 1].path, v[j].path) > 0; --j) {
                const AssetEntry t = v[j];
                v[j] = v[j - 1];
                v[j - 1] = t;
            }
        }
    };
    sortByPath(m_scenes);
    sortByPath(m_materials);
}

// ---------------------------------------------------------------------------
// Menu
// ---------------------------------------------------------------------------
void EditorHost::drawMenuBar() {
    if (!ImGui::BeginMainMenuBar()) return;
    if (ImGui::BeginMenu("Panel")) {
        ImGui::MenuItem("Hierarchy", nullptr, &m_showHierarchy);
        ImGui::MenuItem("Inspector", nullptr, &m_showInspector);
        ImGui::MenuItem("Dat object", nullptr, &m_showPlace);
        ImGui::MenuItem("Material", nullptr, &m_showMaterials);
        ImGui::MenuItem("CVar", nullptr, &m_showCVars);
        ImGui::MenuItem("Play", nullptr, &m_showPlay);
        ImGui::MenuItem("Thiet bi (remote)", nullptr, &m_showRemote);
        ImGui::MenuItem("Thong ke", nullptr, &m_showStats);
        ImGui::MenuItem("Log", nullptr, &m_showLog);
        ImGui::Separator();
        ImGui::MenuItem("ImGui demo", nullptr, &m_showDemo);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("Luu placements", "Ctrl+S")) savePlacements();
        if (ImGui::MenuItem("Nap lai placements")) {
            if (m_placements.load(m_placementsPath)) {
                for (world::Entity e : m_placedEntities) {
                    if (world::valid(e) && m_ctx.world && m_ctx.world->registry().valid(e)) m_ctx.world->destroyEntity(e);
                }
                m_placedEntities.clear();
                for (usize i = 0; i < m_placements.items.size(); ++i) m_placedEntities.pushBack(world::kNullEntity);
                spawnPlacements();
            }
        }
        ImGui::EndMenu();
    }
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) savePlacements();
    ImGui::Separator();
    ImGui::TextDisabled("%.1f ms | %s | F10 an/hien | %s", static_cast<f64>(m_ctx.frameMs), mmoStage(m_ctx.mmo),
                        m_placeMode ? "DANG DAT OBJECT: click xuong dat" : "");
    ImGui::EndMainMenuBar();
}

// ---------------------------------------------------------------------------
// Hierarchy + Inspector
// ---------------------------------------------------------------------------
void EditorHost::drawHierarchy() {
    ImGui::SetNextWindowSize(ImVec2(300, 420), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(10, 30), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Hierarchy", &m_showHierarchy)) {
        ImGui::End();
        return;
    }
    if (!m_ctx.world) {
        ImGui::TextDisabled("khong co world");
        ImGui::End();
        return;
    }
    world::Registry& reg = m_ctx.world->registry();
    ImGui::InputTextWithHint("##loc", "loc ten", m_filter, sizeof(m_filter));
    u32 total = 0, shown = 0;
    if (ImGui::BeginChild("list", ImVec2(0, 0), ImGuiChildFlags_Borders)) {
        for (world::Entity e : reg.view<world::Name>()) {
            ++total;
            const world::Name& nm = reg.get<world::Name>(e);
            if (!containsNoCase(nm.c_str(), m_filter)) continue;
            ++shown;
            char label[80];
            const char* tag = e == m_ctx.player ? " [player]" : e == m_ctx.camera ? " [camera]" : reg.all_of<world::NpcInfo>(e) ? " [npc]" : reg.all_of<world::SceneInstance>(e) ? "" : " [*]";
            std::snprintf(label, sizeof(label), "%s%s##%u", nm.c_str(), tag, entt::to_integral(e));
            if (ImGui::Selectable(label, m_selected == e)) m_selected = e;
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && m_ctx.focus && reg.all_of<world::LocalTransform>(e)) {
                m_ctx.focus(m_ctx.user, reg.get<world::LocalTransform>(e).position);
            }
        }
    }
    ImGui::EndChild();
    ImGui::End();
    TE_UNUSED(total);
    TE_UNUSED(shown);
}

void EditorHost::drawInspector() {
    ImGui::SetNextWindowSize(ImVec2(340, 360), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(10, 460), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Inspector", &m_showInspector)) {
        ImGui::End();
        return;
    }
    world::Registry* reg = m_ctx.world ? &m_ctx.world->registry() : nullptr;
    if (!reg || !world::valid(m_selected) || !reg->valid(m_selected)) {
        ImGui::TextDisabled("chon 1 entity trong Hierarchy");
        ImGui::End();
        return;
    }
    const world::Entity e = m_selected;
    ImGui::Text("entity #%u", entt::to_integral(e));
    if (auto* nm = reg->try_get<world::Name>(e)) {
        char buf[world::Name::kMax];
        std::memcpy(buf, nm->value, sizeof(buf));
        if (ImGui::InputText("ten", buf, sizeof(buf))) nm->set(buf);
    }
    if (auto* lt = reg->try_get<world::LocalTransform>(e)) {
        world::LocalTransform t = *lt;
        bool changed = false;
        float pos[3] = {t.position.x, t.position.y, t.position.z};
        if (ImGui::DragFloat3("vi tri", pos, 0.05f)) {
            t.position = float3(pos[0], pos[1], pos[2]);
            changed = true;
        }
        f32 yawDeg = world::yawOf(t.rotation) * 180.0f / kPi;
        if (ImGui::DragFloat("yaw (do)", &yawDeg, 0.5f, -180.0f, 180.0f)) {
            t.rotation = quat::fromAxisAngle(float3::unitY(), yawDeg * kPi / 180.0f);
            changed = true;
        }
        f32 sc = t.scale.x;
        if (ImGui::DragFloat("scale", &sc, 0.01f, 0.01f, 100.0f)) {
            t.scale = float3(sc, sc, sc);
            changed = true;
        }
        if (changed) {
            world::setLocal(*reg, e, t);
            for (usize i = 0; i < m_placedEntities.size(); ++i) { // dong bo bang placements
                if (m_placedEntities[i] == e) {
                    m_placements.items[i].pos = t.position;
                    m_placements.items[i].yaw = world::yawOf(t.rotation);
                    m_placements.items[i].scale = t.scale.x;
                }
            }
        }
        if (m_ctx.focus && ImGui::Button("Nhin vao")) m_ctx.focus(m_ctx.user, t.position);
        ImGui::SameLine();
        if (m_ctx.gotoPos && ImGui::Button("Nguoi choi di toi")) m_ctx.gotoPos(m_ctx.user, t.position);
        ImGui::SameLine();
        if (e != m_ctx.player && e != m_ctx.camera && ImGui::Button("Xoa")) {
            for (usize i = 0; i < m_placedEntities.size(); ++i) {
                if (m_placedEntities[i] == e) {
                    removePlacement(i);
                    break;
                }
            }
            if (reg->valid(e)) m_ctx.world->destroyEntity(e);
            m_selected = world::kNullEntity;
            ImGui::End();
            return;
        }
    }
    if (auto* si = reg->try_get<world::SceneInstance>(e)) {
        const char* path = "?";
        for (const AssetEntry& a : m_scenes) {
            if (a.id == si->scene) {
                path = a.path;
                break;
            }
        }
        ImGui::Text("scene: %s (%016llx)%s", path, static_cast<unsigned long long>(si->scene), si->ownsScene ? "" : " [chung]");
    }
    if (auto* cb = reg->try_get<world::CharacterBody>(e)) {
        ImGui::Text("CharacterBody r %.2f h %.2f %s", static_cast<f64>(cb->radius), static_cast<f64>(cb->height), cb->grounded ? "tren dat" : "roi");
    }
    if (auto* na = reg->try_get<world::NavAgent>(e)) {
        ImGui::Text("NavAgent %u diem, %.1f m/s", na->count, static_cast<f64>(na->speed));
    }
    if (auto* lo = reg->try_get<world::Locomotion>(e)) {
        static const char* st[] = {"idle", "walk", "run"};
        ImGui::Text("Locomotion %s %.2f m/s", lo->state < 3 ? st[lo->state] : "-", static_cast<f64>(lo->speed));
    }
    if (auto* npc = reg->try_get<world::NpcInfo>(e)) {
        ImGui::Text("NPC uid %u", npc->uid);
    }
    if (auto* hi = reg->try_get<world::Hierarchy>(e)) {
        ImGui::Text("con: %u, do sau %u", hi->childCount, hi->depth);
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Dat object (placements)
// ---------------------------------------------------------------------------
void EditorHost::placeAt(float3 pos) {
    if (!m_ctx.world || m_placeSel >= m_scenes.size()) return;
    const AssetEntry& a = m_scenes[m_placeSel];
    framework::Placement p;
    std::snprintf(p.scene, sizeof(p.scene), "%s", a.path);
    p.pos = pos;
    p.yaw = m_placeRandomYaw ? static_cast<f32>(std::fmod(static_cast<f64>(nowNs() % 628318u), 628318.0) / 100000.0) : m_placeYawDeg * kPi / 180.0f;
    p.scale = m_placeScale > 0.0f ? m_placeScale : 1.0f;
    const char* stem = std::strrchr(a.path, '/');
    std::snprintf(p.name, sizeof(p.name), "%s_%u", stem ? stem + 1 : a.path, static_cast<u32>(m_placements.items.size()));
    world::LocalTransform lt;
    lt.position = p.pos;
    lt.rotation = quat::fromAxisAngle(float3::unitY(), p.yaw);
    lt.scale = float3(p.scale, p.scale, p.scale);
    if (m_ctx.res && !m_ctx.res->hasAsset(a.id)) m_ctx.res->mountScenePaks(a.id); // manifest: pak prefab chua mount
    const world::Entity e = m_ctx.world->addSceneEntity(p.name, a.id, lt);
    if (!world::valid(e)) {
        TE_LOG_WARN("editor", "khong dat duoc '%s'", a.path);
        return;
    }
    m_placements.items.pushBack(p);
    m_placedEntities.pushBack(e);
    m_selected = e;
    m_stats.placed = static_cast<u32>(m_placements.items.size());
    TE_LOG_INFO("editor", "dat '%s' tai (%.1f, %.1f, %.1f)", a.path, static_cast<f64>(pos.x), static_cast<f64>(pos.y), static_cast<f64>(pos.z));
}

void EditorHost::removePlacement(usize index) {
    if (index >= m_placements.items.size()) return;
    const world::Entity e = m_placedEntities[index];
    if (world::valid(e) && m_ctx.world && m_ctx.world->registry().valid(e)) m_ctx.world->destroyEntity(e);
    if (m_selected == e) m_selected = world::kNullEntity;
    m_placements.items.erase(index);
    m_placedEntities.erase(index);
    m_stats.placed = static_cast<u32>(m_placements.items.size());
}

u32 EditorHost::spawnPlacements() {
    if (!m_ctx.world) return 0;
    u32 n = 0;
    while (m_placedEntities.size() < m_placements.items.size()) m_placedEntities.pushBack(world::kNullEntity);
    for (usize i = 0; i < m_placements.items.size(); ++i) {
        if (world::valid(m_placedEntities[i]) && m_ctx.world->registry().valid(m_placedEntities[i])) continue;
        const framework::Placement& p = m_placements.items[i];
        world::LocalTransform lt;
        lt.position = p.pos;
        lt.rotation = quat::fromAxisAngle(float3::unitY(), p.yaw);
        lt.scale = float3(p.scale, p.scale, p.scale);
        if (m_ctx.res && !m_ctx.res->hasAsset(p.sceneId())) m_ctx.res->mountScenePaks(p.sceneId());
        m_placedEntities[i] = m_ctx.world->addSceneEntity(p.name[0] ? p.name : p.scene, p.sceneId(), lt);
        if (world::valid(m_placedEntities[i])) ++n;
    }
    m_stats.placed = static_cast<u32>(m_placements.items.size());
    return n;
}

bool EditorHost::savePlacements(const char* path) {
    const char* p = path && path[0] ? path : m_placementsPath;
    const bool ok = m_placements.save(p);
    TE_LOG_INFO("editor", "luu placements '%s': %s (%u object)", p, ok ? "ok" : "LOI", static_cast<u32>(m_placements.items.size()));
    return ok;
}

bool EditorHost::handleViewportClick(f32 px, f32 py) {
    if (!m_visible || !m_placeMode || !m_ctx.pickGround) return false;
    float3 hit;
    if (!m_ctx.pickGround(m_ctx.user, px, py, hit)) {
        TE_LOG_INFO("editor", "click (%.0f, %.0f): khong trung dat", static_cast<f64>(px), static_cast<f64>(py));
        return true;
    }
    placeAt(hit);
    return true;
}

void EditorHost::drawPlace() {
    ImGui::SetNextWindowSize(ImVec2(360, 420), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Dat object", &m_showPlace)) {
        ImGui::End();
        return;
    }
    ImGui::InputTextWithHint("##locscene", "loc scene prefab", m_placeFilter, sizeof(m_placeFilter));
    if (ImGui::BeginChild("scenes", ImVec2(0, 160), ImGuiChildFlags_Borders)) {
        for (u32 i = 0; i < static_cast<u32>(m_scenes.size()); ++i) {
            if (!containsNoCase(m_scenes[i].path, m_placeFilter)) continue;
            if (ImGui::Selectable(m_scenes[i].path, m_placeSel == i)) m_placeSel = i;
        }
    }
    ImGui::EndChild();
    ImGui::Checkbox("Che do dat: click trai xuong dat", &m_placeMode);
    ImGui::Checkbox("yaw ngau nhien", &m_placeRandomYaw);
    if (!m_placeRandomYaw) ImGui::DragFloat("yaw (do)", &m_placeYawDeg, 1.0f, -180.0f, 180.0f);
    ImGui::DragFloat("scale", &m_placeScale, 0.01f, 0.05f, 20.0f);
    if (m_ctx.player != world::kNullEntity && m_ctx.world && m_ctx.world->registry().valid(m_ctx.player) && ImGui::Button("Dat tai nguoi choi")) {
        placeAt(m_ctx.world->registry().get<world::LocalTransform>(m_ctx.player).position);
    }
    ImGui::Separator();
    ImGui::InputText("file", m_placementsPath, sizeof(m_placementsPath));
    if (ImGui::Button("Luu")) savePlacements();
    ImGui::SameLine();
    if (ImGui::Button("Nap + dat")) {
        if (m_placements.load(m_placementsPath)) {
            for (world::Entity e : m_placedEntities) {
                if (world::valid(e) && m_ctx.world && m_ctx.world->registry().valid(e)) m_ctx.world->destroyEntity(e);
            }
            m_placedEntities.clear();
            spawnPlacements();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Xoa het")) {
        while (!m_placements.items.empty()) removePlacement(m_placements.items.size() - 1);
    }
    ImGui::Text("%u object da dat", static_cast<u32>(m_placements.items.size()));
    if (ImGui::BeginChild("placed", ImVec2(0, 0), ImGuiChildFlags_Borders)) {
        for (usize i = 0; i < m_placements.items.size(); ++i) {
            const framework::Placement& p = m_placements.items[i];
            char label[160];
            std::snprintf(label, sizeof(label), "%s (%.1f, %.1f, %.1f)##p%u", p.name, static_cast<f64>(p.pos.x), static_cast<f64>(p.pos.y),
                          static_cast<f64>(p.pos.z), static_cast<u32>(i));
            if (ImGui::Selectable(label, m_selected == m_placedEntities[i])) m_selected = m_placedEntities[i];
            if (ImGui::BeginPopupContextItem()) {
                if (ImGui::MenuItem("Xoa")) {
                    removePlacement(i);
                    ImGui::EndPopup();
                    break;
                }
                ImGui::EndPopup();
            }
        }
    }
    ImGui::EndChild();
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Material
// ---------------------------------------------------------------------------
void EditorHost::drawMaterials() {
    ImGui::SetNextWindowSize(ImVec2(380, 420), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Material", &m_showMaterials)) {
        ImGui::End();
        return;
    }
    if (!m_ctx.renderer) {
        ImGui::TextDisabled("khong co renderer");
        ImGui::End();
        return;
    }
    ImGui::InputTextWithHint("##locmat", "loc ten material", m_matFilter, sizeof(m_matFilter));
    u32 loaded = 0;
    if (ImGui::BeginChild("mats", ImVec2(0, 200), ImGuiChildFlags_Borders)) {
        for (u32 i = 0; i < static_cast<u32>(m_materials.size()); ++i) {
            renderer::SceneRenderer::MaterialParams mp;
            const bool onGpu = m_ctx.renderer->materialParams(m_materials[i].id, mp);
            if (!onGpu) continue;
            ++loaded;
            if (!containsNoCase(m_materials[i].path, m_matFilter)) continue;
            char label[160];
            std::snprintf(label, sizeof(label), "%s%s%s%s##m%u", m_materials[i].path, mp.alphaTest ? " [cutout]" : "", mp.splat ? " [splat]" : "",
                          mp.water ? " [nuoc]" : mp.unlit ? " [unlit]" : "", i);
            if (ImGui::Selectable(label, m_matSel == i)) m_matSel = i;
        }
    }
    ImGui::EndChild();
    ImGui::Text("%u material tren GPU / %u trong pak", loaded, static_cast<u32>(m_materials.size()));
    if (m_matSel < m_materials.size()) {
        renderer::SceneRenderer::MaterialParams mp;
        if (m_ctx.renderer->materialParams(m_materials[m_matSel].id, mp)) {
            bool changed = false;
            float col[4] = {mp.baseColor.x, mp.baseColor.y, mp.baseColor.z, mp.baseColor.w};
            if (ImGui::ColorEdit4("baseColor", col)) {
                mp.baseColor = float4(col[0], col[1], col[2], col[3]);
                changed = true;
            }
            if (mp.alphaTest && ImGui::SliderFloat("alphaCutoff", &mp.alphaCutoff, 0.01f, 0.99f)) changed = true;
            if (mp.splat) {
                float til[4] = {mp.layerTiling.x, mp.layerTiling.y, mp.layerTiling.z, mp.layerTiling.w};
                if (ImGui::DragFloat4("tiling lop", til, 0.1f, 0.1f, 256.0f)) {
                    mp.layerTiling = float4(til[0], til[1], til[2], til[3]);
                    changed = true;
                }
            }
            if (changed) m_ctx.renderer->setMaterialParams(m_materials[m_matSel].id, mp);
            ImGui::TextDisabled("sua truc tiep UBO tren GPU (khong ghi vao asset)");
        }
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// CVar
// ---------------------------------------------------------------------------
void EditorHost::drawCVars() {
    ImGui::SetNextWindowSize(ImVec2(420, 460), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("CVar", &m_showCVars)) {
        ImGui::End();
        return;
    }
    ImGui::InputTextWithHint("##loccvar", "loc (vd r.)", m_cvarFilter, sizeof(m_cvarFilter));
    if (ImGui::BeginTable("cvars", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("ten", ImGuiTableColumnFlags_WidthStretch, 0.5f);
        ImGui::TableSetupColumn("gia tri", ImGuiTableColumnFlags_WidthStretch, 0.5f);
        ImGui::TableHeadersRow();
        CVarRegistry::forEach([&](CVar& c) {
            if (!containsNoCase(c.name(), m_cvarFilter)) return;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(c.name());
            if (ImGui::IsItemHovered() && c.description() && c.description()[0]) ImGui::SetTooltip("%s", c.description());
            ImGui::TableNextColumn();
            ImGui::PushID(c.name());
            ImGui::SetNextItemWidth(-1.0f);
            if (c.type() == CVarType::Bool) {
                bool b = c.asBool();
                if (ImGui::Checkbox("##b", &b)) c.setBool(b);
            } else if (c.type() == CVarType::Int) {
                int v = c.asInt();
                if (ImGui::InputInt("##i", &v)) c.setInt(v);
            } else {
                f32 v = c.asFloat();
                if (ImGui::DragFloat("##f", &v, 0.01f)) c.setFloat(v);
            }
            ImGui::PopID();
        });
        ImGui::EndTable();
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Play-in-editor: DevServer trong tien trinh + MmoClient cua app
// ---------------------------------------------------------------------------
void EditorHost::drawPlay() {
    ImGui::SetNextWindowSize(ImVec2(360, 330), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 370.0f, 30.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Play", &m_showPlay)) {
        ImGui::End();
        return;
    }
    const bool running = m_devServer.udpPort() != 0;
    ImGui::SeparatorText("Server dev (trong tien trinh)");
    ImGui::BeginDisabled(running);
    ImGui::InputInt("cong", &m_serverPort);
    ImGui::InputInt("bot", &m_bots);
    ImGui::DragFloat("ban kinh bot", &m_botRadius, 0.5f, 1.0f, 200.0f);
    ImGui::EndDisabled();
    if (!running) {
        if (ImGui::Button("Bat server")) {
            framework::DevServerConfig sc;
            sc.port = static_cast<u16>(m_serverPort);
            sc.bots = static_cast<u32>(m_bots < 0 ? 0 : m_bots);
            sc.botRadius = m_botRadius;
            sc.world = m_ctx.world;
            if (m_ctx.world && world::valid(m_ctx.player) && m_ctx.world->registry().valid(m_ctx.player)) {
                sc.spawnPos = m_ctx.world->registry().get<world::LocalTransform>(m_ctx.player).position;
            } else if (m_ctx.world && world::valid(m_ctx.camera) && m_ctx.world->registry().valid(m_ctx.camera)) {
                sc.spawnPos = m_ctx.world->registry().get<world::LocalTransform>(m_ctx.camera).position;
            }
            if (!m_devServer.start(sc)) TE_LOG_WARN("editor", "khong bat duoc server dev cong %d", m_serverPort);
        }
    } else {
        const framework::DevServerStats& ss = m_devServer.stats();
        ImGui::Text("UDP %u / TCP %u | %u peer, %u entity (%u bot)", m_devServer.udpPort(), m_devServer.tcpPort(), ss.peers, ss.entities, ss.bots);
        ImGui::Text("tick %.2f ms (max %.2f) | snapshot %llu | input %llu (kep %u) | skill %llu (tu choi %u)",
                    static_cast<f64>(ss.lastTickMs), static_cast<f64>(ss.maxTickMs), static_cast<unsigned long long>(ss.snapshotsSent),
                    static_cast<unsigned long long>(ss.inputs), ss.clampedInputs, static_cast<unsigned long long>(ss.skills), ss.skillsRejected);
        if (ImGui::Button("Tat server")) {
            if (m_ctx.disconnectServer) m_ctx.disconnectServer(m_ctx.user);
            m_devServer.stop();
        }
    }
    ImGui::SeparatorText("Client (MmoClient cua app)");
    const bool inZone = m_ctx.mmo && m_ctx.mmo->inZone();
    const bool connected = m_ctx.mmo && m_ctx.mmo->stage() != framework::MmoStage::Idle && m_ctx.mmo->stage() != framework::MmoStage::Failed;
    ImGui::InputText("host", m_serverHost, sizeof(m_serverHost));
    ImGui::InputText("account", m_account, sizeof(m_account));
    ImGui::Checkbox("TCP", &m_serverTcp);
    if (!connected) {
        if (m_ctx.connectServer && ImGui::Button("Ket noi")) {
            const u16 port = static_cast<u16>(running ? m_devServer.udpPort() : m_serverPort);
            if (!m_ctx.connectServer(m_ctx.user, m_serverHost, port, m_account, m_serverTcp)) TE_LOG_WARN("editor", "ket noi that bai");
        }
        if (m_ctx.mmo && m_ctx.mmo->stage() == framework::MmoStage::Failed) ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "%s", m_ctx.mmo->lastError());
    } else {
        ImGui::Text("%s | net id %u | rtt %u ms | %u entity | snapshot %llu", mmoStage(m_ctx.mmo), m_ctx.mmo->ownNetId(), m_ctx.mmo->stats().rttMs,
                    m_ctx.mmo->replication().count(), static_cast<unsigned long long>(m_ctx.mmo->stats().snapshots));
        if (m_ctx.disconnectServer && ImGui::Button("Ngat")) m_ctx.disconnectServer(m_ctx.user);
    }
    if (inZone && m_ctx.combat && m_ctx.combat->isInitialized()) {
        ImGui::SeparatorText("Combat");
        const framework::CombatStats& cs = m_ctx.combat->stats();
        const framework::ReplicatedEntity* t = cs.target ? m_ctx.mmo->replication().find(cs.target) : nullptr;
        ImGui::Text("muc tieu: %s | cast %u trung %u (%lld dmg) tu choi %u/%u", t ? t->name : "khong", cs.casts, cs.hits,
                    static_cast<long long>(cs.damageDealt), cs.rejectedLocal, cs.rejectedServer);
        const framework::ReplicatedEntity* own = m_ctx.mmo->replication().own();
        if (ImGui::Button("Tab muc tieu") && own) m_ctx.combat->cycleTarget(own->pos, 40.0f);
        for (u32 k = 1; k <= 3; ++k) {
            ImGui::SameLine();
            char b[16];
            std::snprintf(b, sizeof(b), "Ky nang %u", k);
            if (ImGui::Button(b)) m_ctx.combat->cast(k, net::nowMs());
        }
    }
    ImGui::SeparatorText("Script");
    ImGui::InputText("file Luau", m_scriptPath, sizeof(m_scriptPath));
    if (m_ctx.runScriptFile && ImGui::Button("Chay / nap lai")) {
        if (!m_ctx.runScriptFile(m_ctx.user, m_scriptPath)) TE_LOG_WARN("editor", "script '%s' loi", m_scriptPath);
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Thiet bi (device remote)
// ---------------------------------------------------------------------------
void EditorHost::drawRemote() {
    ImGui::SetNextWindowSize(ImVec2(460, 420), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Thiet bi (remote)", &m_showRemote)) {
        ImGui::End();
        return;
    }
    if (!m_remote.running()) {
        ImGui::InputInt("cong TCP", &m_remotePort);
        if (ImGui::Button("Lang nghe")) m_remote.start(static_cast<u16>(m_remotePort));
        ImGui::TextDisabled("thiet bi: setprop debug.tengine.remote <ip:cong> (adb reverse tcp:%d tcp:%d + 127.0.0.1)", m_remotePort, m_remotePort);
    } else {
        ImGui::Text("cong %u | %u thiet bi | khung vao %u ra %u", m_remote.port(), m_remote.peerCount(), m_remote.framesIn(), m_remote.framesOut());
        ImGui::SameLine();
        if (ImGui::SmallButton("Dong")) m_remote.stop();
    }
    const u64 nowMs = net::nowMs();
    if (ImGui::BeginChild("peers", ImVec2(0, 120), ImGuiChildFlags_Borders)) {
        for (u32 i = 0; i < m_remote.peerCount(); ++i) {
            const framework::RemotePeerInfo* p = m_remote.peer(i);
            char label[200];
            std::snprintf(label, sizeof(label), "#%u %s [%s] %s | %us truoc##r%u", p->id, p->name, p->platform, p->address,
                          static_cast<u32>((nowMs - p->lastSeenMs) / 1000u), p->id);
            if (ImGui::Selectable(label, m_remoteSel == p->id)) m_remoteSel = p->id;
            ImGui::TextWrapped("  %s", p->lastStat[0] ? p->lastStat : "(chua co stat)");
        }
        if (m_remote.peerCount() == 0) ImGui::TextDisabled("chua co thiet bi nao noi");
    }
    ImGui::EndChild();
    const bool any = m_remote.peerCount() > 0;
    const bool toAll = m_remoteSel == 0 || !m_remote.findPeer(m_remoteSel);
    auto sendCmd = [&](const char* head, Span<const u8> payload = {}) {
        if (toAll) m_remote.broadcast(head, payload);
        else m_remote.send(m_remoteSel, head, payload);
    };
    ImGui::BeginDisabled(!any);
    ImGui::Text("gui toi: %s", toAll ? "tat ca" : "thiet bi da chon");
    ImGui::InputText("cvar", m_remoteCvar, sizeof(m_remoteCvar));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    ImGui::InputText("=", m_remoteValue, sizeof(m_remoteValue));
    ImGui::SameLine();
    if (ImGui::Button("Gui cvar")) {
        char head[160];
        std::snprintf(head, sizeof(head), "cvar %s %s", m_remoteCvar, m_remoteValue);
        sendCmd(head);
    }
    ImGui::InputFloat3("goto", m_remoteGoto);
    ImGui::SameLine();
    if (ImGui::Button("Gui goto")) {
        char head[128];
        std::snprintf(head, sizeof(head), "goto %.2f %.2f %.2f", static_cast<f64>(m_remoteGoto[0]), static_cast<f64>(m_remoteGoto[1]),
                      static_cast<f64>(m_remoteGoto[2]));
        sendCmd(head);
    }
    if (m_ctx.world && world::valid(m_ctx.player) && m_ctx.world->registry().valid(m_ctx.player)) {
        ImGui::SameLine();
        if (ImGui::SmallButton("= vi tri nguoi choi")) {
            const float3 p = m_ctx.world->registry().get<world::LocalTransform>(m_ctx.player).position;
            m_remoteGoto[0] = p.x;
            m_remoteGoto[1] = p.y;
            m_remoteGoto[2] = p.z;
        }
    }
    ImGui::InputText("script", m_remoteScript, sizeof(m_remoteScript));
    ImGui::SameLine();
    if (ImGui::Button("Gui script")) {
        Vector<u8> src;
        if (platform::readFile(m_remoteScript, src)) {
            const char* stem = std::strrchr(m_remoteScript, '/');
            const char* stem2 = std::strrchr(m_remoteScript, '\\');
            if (stem2 && (!stem || stem2 > stem)) stem = stem2;
            char head[160];
            std::snprintf(head, sizeof(head), "script %s", stem ? stem + 1 : m_remoteScript);
            sendCmd(head, src.span());
        } else {
            TE_LOG_WARN("editor", "khong doc duoc '%s'", m_remoteScript);
        }
    }
    if (ImGui::Button("reload pak")) sendCmd("reload");
    ImGui::SameLine();
    if (ImGui::Button("ping")) sendCmd("ping");
    ImGui::SameLine();
    if (ImGui::Button("HUD")) sendCmd("hud");
    ImGui::SameLine();
    if (ImGui::Button("stat ngay")) sendCmd("stat");
    ImGui::EndDisabled();
    ImGui::SeparatorText("Log tu thiet bi");
    if (ImGui::BeginChild("rlog", ImVec2(0, 0), ImGuiChildFlags_Borders)) {
        for (const LogLine& l : m_remoteLog) ImGui::TextUnformatted(l.text);
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 2.0f) ImGui::SetScrollHereY(1.0f);
    }
    ImGui::EndChild();
    ImGui::End();
}

// ---------------------------------------------------------------------------
// Thong ke + Log
// ---------------------------------------------------------------------------
void EditorHost::drawStats() {
    ImGui::SetNextWindowSize(ImVec2(360, 300), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 370.0f, 370.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Thong ke", &m_showStats)) {
        ImGui::End();
        return;
    }
    f32 mx = 1.0f;
    for (f32 v : m_frameHist) mx = max(mx, v);
    char overlay[48];
    std::snprintf(overlay, sizeof(overlay), "%.2f ms (max %.1f)", static_cast<f64>(m_ctx.frameMs), static_cast<f64>(mx));
    ImGui::PlotLines("##ms", m_frameHist, 180, static_cast<int>(m_frameHistPos), overlay, 0.0f, mx * 1.1f, ImVec2(-1, 60));
    if (m_ctx.renderer) {
        const renderer::SceneRenderStats& s = m_ctx.renderer->stats();
        ImGui::Text("ve %u/%u | draw %u | instance %u | tri %llu", s.visible, s.renderables, s.drawCalls, s.instances,
                    static_cast<unsigned long long>(s.triangles));
        ImGui::Text("cull %.2f ms record %.2f ms | mesh %u tex %u mat %u pso %u", s.cullMs, s.recordMs, s.meshes, s.textures, s.materials, s.pipelines);
    }
    if (m_ctx.world) {
        const world::WorldStats& w = m_ctx.world->stats();
        ImGui::Text("world %u entity (%u npc) | %u transform | %.2f ms | %u zone", w.entities, w.npcs, w.transformsUpdated, w.updateMs, w.zones);
    }
    if (m_ctx.script && m_ctx.script->isInitialized()) {
        const script::ScriptStats& sc = m_ctx.script->stats();
        ImGui::Text("script %u module %u hook %u timer %.2f ms %u KB %u loi", sc.modules, sc.hooks, sc.timers, static_cast<f64>(sc.updateMs), sc.memoryKb,
                    sc.errors);
    }
    ImGui::Text("imgui %.2f ms | %u draw %u vtx %u idx | %u tex | %u panel", static_cast<f64>(m_stats.imguiMs + m_stats.draw.cpuMs), m_stats.draw.draws,
                m_stats.draw.vertices, m_stats.draw.indices, m_stats.draw.textures, m_stats.panels);
    ImGui::Text("placements %u | remote %u thiet bi", m_stats.placed, m_stats.remotePeers);
    ImGui::End();
}

void EditorHost::drawLog() {
    ImGui::SetNextWindowSize(ImVec2(700, 240), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(320, ImGui::GetIO().DisplaySize.y - 250.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Log", &m_showLog)) {
        ImGui::End();
        return;
    }
    static const char* levels[] = {"Trace", "Debug", "Info", "Warn", "Error"};
    int lvl = static_cast<int>(getLogLevel());
    if (lvl > 4) lvl = 4;
    ImGui::SetNextItemWidth(120);
    if (ImGui::Combo("muc", &lvl, levels, 5)) setLogLevel(static_cast<LogLevel>(lvl));
    ImGui::SameLine();
    ImGui::Text("%llu dong", static_cast<unsigned long long>(logLineCount()));
    if (ImGui::BeginChild("log", ImVec2(0, 0), ImGuiChildFlags_Borders)) {
        const usize n = copyRecentLog(m_logBuf.data(), m_logBuf.size());
        ImGui::TextUnformatted(m_logBuf.data(), m_logBuf.data() + n);
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 2.0f) ImGui::SetScrollHereY(1.0f);
    }
    ImGui::EndChild();
    ImGui::End();
}

} // namespace te::editor
