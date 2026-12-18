#include "viewer_app.h"

#include <te/platform/platform.h>

#include <cstdio>
#include <cstring>

using namespace te;
using namespace te::rhi;

bool ViewerApp::initResources() {
    JobSystem::Config jc; // auto: hardware_concurrency - 2, toi da 6
    if (!m_jobs.init(jc)) {
        return false;
    }
    resource::ResourceConfig rc;
    rc.allowReferenceAssets = true; // sample dev; build ship tat qua TE_ALLOW_REFERENCE_ASSETS=OFF
    rc.jobs = &m_jobs;
    rc.pakMode = m_pakMode;
    rc.hotReload = m_hotReload;
    m_rssBefore = platform::queryProcessResidentBytes();
    TE_LOG_INFO("sample", "job system: %u worker; nap scene %s; pak %s%s", m_jobs.workerCount(),
                m_syncLoad ? "dong bo" : "async", resource::pakOpenModeName(m_pakMode),
                m_hotReload ? "; hot-reload bat" : "");
    return m_res.init(rc);
}

bool ViewerApp::init(Device* dev, Span<const char* const> pakPaths, const char* sceneName) {
    m_dev = dev;
    if (!initResources()) {
        return false;
    }
    for (const char* p : pakPaths) {
        if (m_res.mountPak(p) < 0) {
            return false;
        }
    }
    return initScene(sceneName);
}

bool ViewerApp::initWithManifest(Device* dev, const char* manifestPath, const char* sceneName) {
    m_dev = dev;
    if (!initResources() || !m_res.loadManifest(manifestPath)) {
        return false;
    }
    return mountZoneAndInit(sceneName);
}

bool ViewerApp::initWithManifestMemory(Device* dev, Span<const u8> manifestBytes,
                                       resource::ResourceSystem::PakOpener opener, void* user, const char* sceneName) {
    m_dev = dev;
    if (!initResources() || !m_res.loadManifestFromMemory(manifestBytes, "")) {
        return false;
    }
    m_res.setPakOpener(opener, user);
    return mountZoneAndInit(sceneName);
}

bool ViewerApp::mountZoneAndInit(const char* sceneName) {
    char path[256];
    std::snprintf(path, sizeof(path), "scenes/%s", sceneName);
    if (!m_res.mountScenePaks(resource::makeAssetId(path))) {
        return false;
    }
    m_useManifest = true;
    TE_LOG_INFO("sample", "manifest: %u pak mount cho zone '%s' (%u asset)", m_res.paksMounted(), sceneName,
                m_res.stats().assetsRegistered);
    return initScene(sceneName);
}

bool ViewerApp::initFromMemory(Device* dev, Span<const u8> pakBytes, const char* sceneName) {
    m_dev = dev;
    if (!initResources() || m_res.mountPakFromMemory(pakBytes) < 0) {
        return false;
    }
    return initScene(sceneName);
}

bool ViewerApp::initFromFile(Device* dev, platform::FileHandle file, u64 offset, u64 size, const char* sceneName) {
    m_dev = dev;
    if (!initResources()) {
        platform::closeFile(file);
        return false;
    }
    if (m_res.mountPakFromFile(file, offset, size, "<apk>") < 0) {
        return false; // PakFile da dong file
    }
    return initScene(sceneName);
}

bool ViewerApp::initScene(const char* sceneName) {
    Device* dev = m_dev;
    renderer::SceneRendererConfig cfg;
    cfg.framesInFlight = 3;
    cfg.maxInstancesPerFrame = 16384;
    cfg.gpuBudgetBytes = static_cast<u64>(m_budgetMb) << 20;
    cfg.loadPriorityByDistance = m_loadPriority;
    cfg.loadNearDistance = m_nearDistance;
    cfg.hlod = m_hlodScale > 0.0f;
    cfg.hlodDistanceScale = m_hlodScale > 0.0f ? m_hlodScale : 1.0f;
    if (!m_renderer.init(dev, &m_res, cfg)) {
        return false;
    }
    char path[256];
    std::snprintf(path, sizeof(path), "scenes/%s", sceneName);
    m_loadSw.reset();
    m_scene1 = m_renderer.addScene(resource::makeAssetId(path));
    if (m_scene1.isValid() && m_syncLoad) {
        m_renderer.waitScene();
    }
    if (!m_scene1.isValid()) {
        TE_LOG_ERROR("sample", "Khong nap duoc scene '%s'", path);
        return false;
    }
    if (m_syncLoad) {
        TE_LOG_INFO("sample", "nap dong bo: %.0f ms", m_loadSw.elapsedMs());
        m_readyLogged = true;
    }
    // animation: clip cua scene nay trong registry ("animations/<scene>/...")
    {
        char prefix[256];
        std::snprintf(prefix, sizeof(prefix), "animations/%s/", sceneName);
        const usize plen = std::strlen(prefix);
        m_res.forEachAsset([&](const resource::AssetInfo& a) {
            if (a.type == resource::AssetType::Animation && std::strncmp(a.path, prefix, plen) == 0) {
                m_clips.pushBack(a.id);
            }
        });
        if (m_animName && std::strcmp(m_animName, "none") == 0) {
            TE_LOG_INFO("sample", "anim: bind pose (%u clip trong pak)", static_cast<u32>(m_clips.size()));
        } else if (m_animName) {
            char apath[256];
            std::snprintf(apath, sizeof(apath), "animations/%s/%s", sceneName, m_animName);
            const resource::AssetId id = resource::makeAssetId(apath);
            for (usize i = 0; i < m_clips.size(); ++i) {
                if (m_clips[i] == id) m_clipCursor = static_cast<u32>(i);
            }
            m_renderer.playAnimation(m_scene1, id, true, m_animSpeed);
            TE_LOG_INFO("sample", "anim: phat '%s' x%.2f (%u clip trong pak)", apath, static_cast<double>(m_animSpeed),
                        static_cast<u32>(m_clips.size()));
        } else if (!m_clips.empty()) {
            playClip(0);
        }
    }
    const AABB& b = m_renderer.sceneBounds();
    m_target = m_hasTargetOverride ? m_targetOverride : b.center();
    const f32 radius = length(b.extents());
    // NPC theo bang spawn cua zone (cook voi --spawns): them sau khi lay bounds de camera van khung theo zone
    if (m_npc) {
        char spath[256];
        std::snprintf(spath, sizeof(spath), "spawns/%s", sceneName);
        if (m_res.hasAsset(resource::makeAssetId(spath))) {
            m_npcs.spawn(m_res, m_renderer, sceneName, m_animSpeed, &m_questSrc);
            if (m_syncLoad) {
                m_renderer.waitScene();
            }
        }
    }
    // zone: trong canh (gan tuong thanh), khong nhin tu ngoai; nhan vat (pak co clip): nhin tu ngoai
    m_distance = radius * (m_distScale > 0.0f ? m_distScale : (m_clips.empty() ? 0.55f : 2.2f));
    m_near = max(0.1f, radius * 0.002f);
    TE_LOG_INFO("sample", "scene bounds (%.1f %.1f %.1f)-(%.1f %.1f %.1f), radius %.1f",
                static_cast<double>(b.min.x), static_cast<double>(b.min.y), static_cast<double>(b.min.z),
                static_cast<double>(b.max.x), static_cast<double>(b.max.y), static_cast<double>(b.max.z),
                static_cast<double>(radius));
    return true;
}

void ViewerApp::playClip(u32 index) {
    if (m_clips.empty()) {
        return;
    }
    m_clipCursor = index % static_cast<u32>(m_clips.size());
    const resource::AssetId id = m_clips[m_clipCursor];
    m_renderer.playAnimation(m_scene1, id, true, m_animSpeed);
    const char* path = "?";
    m_res.forEachAsset([&](const resource::AssetInfo& a) {
        if (a.id == id) path = a.path;
    });
    TE_LOG_INFO("sample", "anim: phat '%s' x%.2f (clip %u/%u, F2 doi)", path, static_cast<double>(m_animSpeed),
                m_clipCursor + 1, static_cast<u32>(m_clips.size()));
}

void ViewerApp::shutdown() {
    if (!m_dev) {
        return;
    }
    m_dev->waitIdle();
    m_npcs.despawn(m_renderer);
    m_renderer.shutdown();
    if (m_depth.isValid()) {
        m_dev->destroyTexture(m_depth);
    }
    m_res.shutdown();
    m_jobs.shutdown();
    m_dev = nullptr;
}

void ViewerApp::ensureDepth(u32 w, u32 h) {
    if (m_depth.isValid() && m_depthW == w && m_depthH == h) {
        return;
    }
    if (m_depth.isValid()) {
        m_dev->destroyTexture(m_depth);
    }
    TextureDesc dd;
    dd.format = Format::D32_FLOAT;
    dd.width = w;
    dd.height = h;
    dd.usage = TextureUsage::DepthStencil | TextureUsage::Transient;
    dd.debugName = "depth";
    m_depth = m_dev->createTexture(dd);
    m_depthW = w;
    m_depthH = h;
}

void ViewerApp::render(u32 width, u32 height, f32 dt, f32 timeSec, const ViewerInput& in) {
    u32 sw = 0, sh = 0;
    m_dev->swapchainSize(sw, sh);
    ensureDepth(sw ? sw : width, sh ? sh : height);
    m_res.update(dt); // go pak hoan + poll hot-reload
    if (m_renderer.stats().hotAssets != m_hotLogged) {
        m_hotLogged = m_renderer.stats().hotAssets;
        const renderer::SceneRenderStats& s = m_renderer.stats();
        TE_LOG_INFO("sample", "hot-reload: %u asset doi, %u scene nap lai, %u muc cache bo; pak mo lai %u lan",
                    s.hotAssets, s.hotScenes, s.hotEvictions, m_res.stats().hotReloads);
        m_readyLogged = false; // log lai "san sang sau N frame"
        m_framesSinceRequest = 0;
        m_loadSw.reset();
    }

    if (in.toggleAutoRotate) {
        m_autoRotate = !m_autoRotate;
    }
    if (in.nextAnim) {
        playClip(m_clipCursor + 1);
    }
    if (in.toggleWalk) {
        m_walk = !m_walk;
        if (m_walk) { // tam mat ~ giua chieu cao canh (chua co raycast dia hinh; Q/E chinh do cao qua zoom)
            const AABB& sb = m_renderer.sceneBounds();
            m_target.y = sb.center().y + 2.0f;
            m_pitch = 0.0f;
        }
    }
    if (m_autoRotate && !m_walk) {
        m_yaw += dt * 0.15f;
    }
    m_yaw += in.orbitDx;
    m_pitch = clamp(m_pitch + in.orbitDy, -1.4f, 1.4f);
    if (m_walk) {
        m_target.y += in.zoom * 0.5f; // di bo: Q/E/lan chuot = len/xuong
    } else {
        m_distance = clamp(m_distance * (1.0f - in.zoom * 0.1f), m_near * 4.0f, 100000.0f);
    }
    const float3 forward = normalize(float3(-te::cos(m_pitch) * te::sin(m_yaw), 0.0f, -te::cos(m_pitch) * te::cos(m_yaw)));
    const float3 right = normalize(cross(forward, float3(0, 1, 0)));
    m_target += forward * (in.panForward * m_distance * 0.02f) + right * (in.panRight * m_distance * 0.02f);

    const float3 toEye{te::cos(m_pitch) * te::sin(m_yaw), te::sin(m_pitch), te::cos(m_pitch) * te::cos(m_yaw)};
    const float3 eye = m_walk ? m_target : m_target + toEye * m_distance;
    const float3 lookTarget = m_walk ? m_target - toEye : m_target;
    renderer::SceneCamera cam;
    cam.view = float4x4::lookAt(eye, lookTarget, float3(0, 1, 0));
    const f32 aspect = static_cast<f32>(width) / static_cast<f32>(height ? height : 1u);
    const f32 fovY = radians(55.0f);
    cam.proj = float4x4::perspectiveReverseZInfinite(fovY, aspect, m_near);
    cam.position = eye;
    cam.tanHalfFovY = te::tan(fovY * 0.5f);

    renderer::SceneRenderTarget rt;
    rt.color = m_dev->swapchainTexture();
    rt.depth = m_depth;
    rt.width = width;
    rt.height = height;
    rt.preRotation = surfaceRotationMatrix(m_dev->surfaceTransform());
    m_renderer.render(rt, cam, m_renderer.defaultLighting(), timeSec);
    ++m_framesSinceRequest;
    if (m_scene2) { // demo streaming zone: them zone ke, roi go zone dau -> cache LRU
        if (m_framesSinceRequest == 60) {
            char path[256];
            std::snprintf(path, sizeof(path), "scenes/%s", m_scene2);
            const resource::AssetId id2 = resource::makeAssetId(path);
            if (m_useManifest && !m_res.mountScenePaks(id2)) {
                TE_LOG_ERROR("sample", "stream: khong mount duoc pak cua '%s'", m_scene2);
            }
            m_scene2Handle = m_renderer.addScene(id2);
            TE_LOG_INFO("sample", "stream: them scene '%s' (%s); pak mount %u, map %.1f MB, %u asset", m_scene2,
                        m_scene2Handle.isValid() ? "ok" : "loi", m_res.paksMounted(),
                        static_cast<double>(m_res.stats().pakMappedBytes) / 1e6, m_res.stats().assetsRegistered);
        } else if (m_framesSinceRequest == 120) {
            const resource::AssetId id1 = m_renderer.sceneId(m_scene1);
            m_renderer.removeScene(m_scene1);
            if (m_useManifest) {
                m_res.unmountScenePaks(id1);
                m_res.update(0.0f);
            }
            const renderer::SceneRenderStats& s = m_renderer.stats();
            TE_LOG_INFO("sample",
                        "stream: go scene dau -> cache %.1f MB (%.1f MB 0 ref), xoa %u muc, %u mesh %u tex; pak mount "
                        "%u, map %.1f MB, %u asset",
                        static_cast<double>(s.gpuVertexBytes + s.gpuIndexBytes + s.gpuTextureBytes) / 1e6,
                        static_cast<double>(s.gpuUnusedBytes) / 1e6, s.evictions, s.meshes, s.textures,
                        m_res.paksMounted(), static_cast<double>(m_res.stats().pakMappedBytes) / 1e6,
                        m_res.stats().assetsRegistered);
        }
    }
    if (!m_nearLogged && m_renderer.stats().loadNearReady) {
        m_nearLogged = true;
        TE_LOG_INFO("sample", "nap async: vat trong %.0f m quanh camera san sang sau %u frame, %.0f ms (uu tien %s)",
                    static_cast<double>(m_nearDistance), m_framesSinceRequest, m_renderer.stats().loadNearMs,
                    m_loadPriority ? "bat" : "tat");
    }
    if (!m_readyLogged && m_renderer.isSceneReady()) {
        m_readyLogged = true;
        const resource::ResourceStats& rs = m_res.stats();
        TE_LOG_INFO("sample",
                    "nap async: san sang sau %u frame, %.0f ms (renderer %.0f ms) | pak %s: copy %.1f MB, map %.1f MB, "
                    "doc nen %.1f MB -> %.1f MB | RSS %.1f -> %.1f MB",
                    m_framesSinceRequest, m_loadSw.elapsedMs(), m_renderer.stats().loadMs,
                    resource::pakOpenModeName(m_res.pakCount() ? m_res.pak(0).mode() : m_pakMode),
                    static_cast<double>(rs.pakResidentBytes) / 1e6, static_cast<double>(rs.pakMappedBytes) / 1e6,
                    static_cast<double>(rs.bytesCompressed) / 1e6, static_cast<double>(rs.bytesLoaded) / 1e6,
                    static_cast<double>(m_rssBefore) / 1e6,
                    static_cast<double>(platform::queryProcessResidentBytes()) / 1e6);
    }
}

void ViewerApp::logStats() const {
    const renderer::SceneRenderStats& s = m_renderer.stats();
    const DeviceStats& d = m_dev->stats();
    TE_LOG_INFO("sample",
                "visible %u/%u | draw %u | instance %u | tri %llu | lod %u/%u/%u/%u | cull %.2f ms record %.2f ms | "
                "GPU vb %.1f ib %.1f tex %.1f MB (0 ref %.1f, xoa %u) | pipelines %u | dev buf %.1f tex %.1f MB | "
                "scene %u load %u/%u%s | cell %u/%u thay, %u chi tiet (%u dang nap), hlod ve %u, %u o nhom, %u bi che, PVS loai %u | "
                "skin %u (%u anim, %u lod, %u dung, %.2f ms) draw skin %u | npc %u/%u (an %u) | RSS %.0f MB",
                s.visible, s.renderables, s.drawCalls, s.instances, static_cast<unsigned long long>(s.triangles),
                s.lodHistogram[0], s.lodHistogram[1], s.lodHistogram[2], s.lodHistogram[3], s.cullMs, s.recordMs,
                static_cast<double>(s.gpuVertexBytes) / 1e6, static_cast<double>(s.gpuIndexBytes) / 1e6,
                static_cast<double>(s.gpuTextureBytes) / 1e6, static_cast<double>(s.gpuUnusedBytes) / 1e6, s.evictions,
                s.pipelines, static_cast<double>(d.bufferBytes) / 1e6, static_cast<double>(d.textureBytes) / 1e6,
                s.scenes, s.loadDone, s.loadTotal, m_renderer.isSceneReady() ? "" : " (dang nap)", s.cellsVisible,
                s.cells, s.cellsDetail, s.cellsLoading, s.hlodVisible, s.cellGroups, s.cellsCovered, s.cellsPvsCulled,
                s.skins, s.skinsAnimated, s.skinsLod, s.skinsFrozen, s.animMs, s.skinnedDraws, m_npcs.stats().spawned,
                m_npcs.stats().entries, m_npcs.stats().hiddenQuest,
                static_cast<double>(platform::queryProcessResidentBytes()) / 1e6);
}

void ViewerApp::setQuests(const char* spec) {
    using namespace world;
    m_questTable.clear();
    m_questSrc = NpcQuestSource{NpcQuestMode::Window};
    if (!spec || std::strcmp(spec, "window") == 0) return;
    if (std::strcmp(spec, "none") == 0) {
        m_questSrc.mode = NpcQuestMode::None;
        return;
    }
    if (std::strcmp(spec, "all") == 0) {
        m_questSrc.mode = NpcQuestMode::All;
        return;
    }
    // id=a|c|s[m],id=...
    const char* p = spec;
    while (*p) {
        char* end = nullptr;
        const unsigned long id = std::strtoul(p, &end, 10);
        if (end == p || *end != '=') {
            TE_LOG_WARN("sample", "--quests: bo qua '%s' (can id=a|c|s[m])", p);
            break;
        }
        QuestEntry q{static_cast<u32>(id), {}};
        for (p = end + 1; *p && *p != ','; ++p) {
            if (*p == 'a') q.info.stage = QuestStage::Accepted;
            else if (*p == 'c') q.info.stage = QuestStage::Complete;
            else if (*p == 's') q.info.stage = QuestStage::Submitted;
            else if (*p == 'm') q.info.main = true;
        }
        m_questTable.pushBack(q);
        if (*p == ',') ++p;
    }
    m_questSrc.mode = NpcQuestMode::Query;
    m_questSrc.query = &ViewerApp::queryQuest;
    m_questSrc.user = this;
}

world::QuestInfo ViewerApp::queryQuest(void* user, u32 id) {
    const auto* self = static_cast<const ViewerApp*>(user);
    for (usize i = 0; i < self->m_questTable.size(); ++i) {
        if (self->m_questTable[i].id == id) return self->m_questTable[i].info;
    }
    return world::QuestInfo{};
}

bool ViewerApp::saveScreenshotPpm(const char* path) {
    Vector<u8> rgba(systemAllocator(), MemTag::Game);
    u32 w = 0, h = 0;
    if (!m_dev->readbackSwapchain(rgba, w, h)) {
        TE_LOG_ERROR("sample", "readbackSwapchain that bai");
        return false;
    }
    char header[64];
    const int hl = std::snprintf(header, sizeof(header), "P6\n%u %u\n255\n", w, h);
    Vector<u8> file(systemAllocator(), MemTag::Game);
    file.resize(static_cast<usize>(hl) + static_cast<usize>(w) * h * 3);
    std::memcpy(file.data(), header, static_cast<usize>(hl));
    u8* dst = file.data() + hl;
    for (usize i = 0; i < static_cast<usize>(w) * h; ++i) {
        dst[i * 3 + 0] = rgba[i * 4 + 0];
        dst[i * 3 + 1] = rgba[i * 4 + 1];
        dst[i * 3 + 2] = rgba[i * 4 + 2];
    }
    const bool ok = platform::writeFile(path, Span<const u8>(file.data(), file.size()));
    TE_LOG_INFO("sample", "screenshot %ux%u -> %s (%s)", w, h, path, ok ? "ok" : "LOI");
    return ok;
}
