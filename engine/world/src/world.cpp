#include <te/world/world.h>

#include <te/resource/asset_views.h>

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
    for (usize i = 0; i < m_zones.size(); ++i) {
        if (m_zones[i].active) unloadZone(ZoneHandle{static_cast<u32>(i), m_zones[i].generation});
    }
    m_zones.clear();
    m_primaryZone = ZoneHandle{};
    m_zoneSwitching = false;
    despawnNpcs();
    unloadZoneAudio(0.0f);
    unloadZonePhysics();
    m_audio = nullptr;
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
    Stopwatch sw;
    CharacterStats cs;
    updateAgents(m_reg, zonePhysics(), dt, cs);
    updateLocomotion(m_reg, m_renderer, cs);
    m_stats.characters = cs;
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
    if (m_zoneSwitching) finishZoneSwitch();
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
    return spawnNpcs(table, clipSpeed, quests, kNullEntity);
}

u32 WorldSystem::spawnNpcs(resource::AssetId table, f32 clipSpeed, const NpcQuestSource* quests, Entity parent) {
    despawnNpcs();
    if (!m_renderer || !m_res) {
        TE_LOG_WARN("world", "spawnNpcs: chua gan renderer/resource");
        return 0;
    }
    if (!m_npcs.spawn(*m_res, *m_renderer, table, clipSpeed, quests)) {
        return 0;
    }
    m_npcRoot = createTransformEntity(m_reg, "npcs", valid(parent) && m_reg.valid(parent) ? parent : kNullEntity);
    const float3x4 parentWorld = valid(parent) && m_reg.valid(parent) ? m_reg.get<WorldTransform>(parent).matrix
                                                                      : float3x4::identity();
    const Span<const NpcSpawned> list = m_npcs.spawned();
    for (usize i = 0; i < list.size(); ++i) {
        const NpcSpawned& n = list[i];
        LocalTransform t;
        t.position = n.position;
        t.rotation = quat::fromAxisAngle(float3::unitY(), n.yaw);
        t.scale = float3(n.scale, n.scale, n.scale);
        const Entity e = createTransformEntity(m_reg, n.name, t, m_npcRoot);
        m_reg.get<WorldTransform>(e).matrix = parentWorld * t.matrix();
        SceneInstance si;
        si.handle = n.scene;
        si.scene = n.sceneId;
        si.synced = t.matrix(); // NpcSpawner dat theo khong gian zone; zone lech -> update() gui root moi
        si.ownsScene = false; // NpcSpawner go khi despawn
        m_reg.emplace<SceneInstance>(e, si);
        NpcInfo info;
        info.uid = n.uid;
        m_reg.emplace<NpcInfo>(e, info);
    }
    m_stats.npcs = static_cast<u32>(list.size());
    return m_stats.npcs;
}

bool WorldSystem::loadZonePhysics(const char* zone) {
    unloadZonePhysics();
    if (!m_res) return false;
    char path[256];
    Vector<u8> blob;
    std::snprintf(path, sizeof(path), "collision/%s", zone);
    const resource::AssetId cid = resource::makeAssetId(path);
    if (m_res->hasAsset(cid) && m_res->loadBlob(cid, blob, resource::AssetType::Collision)) {
        m_collision.load(static_cast<Vector<u8>&&>(blob));
    }
    std::snprintf(path, sizeof(path), "navmesh/%s", zone);
    const resource::AssetId nid = resource::makeAssetId(path);
    blob = Vector<u8>{};
    if (m_res->hasAsset(nid) && m_res->loadBlob(nid, blob, resource::AssetType::NavMesh)) {
        m_nav.load(blob.span());
    }
    if (m_collision.valid() || m_nav.valid()) {
        TE_LOG_INFO("world", "zone '%s': collision %u instance / %u tam giac (%.1f MB), navmesh %u poly (%.0f KB)", zone,
                    m_collision.instanceCount(), m_collision.triangleCount(), static_cast<f64>(m_collision.bytes()) / 1e6,
                    m_nav.stats().polys, static_cast<f64>(m_nav.stats().bytes) / 1e3);
        return true;
    }
    return false;
}

void WorldSystem::unloadZonePhysics() {
    m_collision.clear();
    m_nav.clear();
}

void WorldSystem::attachAudio(audio::AudioSystem* a) {
    m_audio = a;
}

bool WorldSystem::loadZoneAudio(const char* zone, f32 fadeSec) {
    unloadZoneAudio(fadeSec);
    if (!m_audio || !m_res) return false;
    char path[256];
    std::snprintf(path, sizeof(path), "audio/%s", zone);
    const resource::AssetId bankId = resource::makeAssetId(path);
    Vector<u8> blob;
    if (!m_res->hasAsset(bankId) || !m_res->loadBlob(bankId, blob, resource::AssetType::AudioBank)) {
        return false;
    }
    const resource::AudioBankView bank = resource::AudioBankView::parse(blob.span());
    if (!bank.valid()) {
        TE_LOG_WARN("world", "zone '%s': bank audio sai dinh dang", zone);
        return false;
    }
    // clip: nap 1 lan theo AssetId (nhieu nguon dung chung 1 clip)
    struct Loaded {
        resource::AssetId id;
        audio::ClipHandle clip;
    };
    Vector<Loaded> loaded(systemAllocator(), MemTag::Audio);
    auto clipFor = [&](resource::AssetId id) -> audio::ClipHandle {
        if (id == resource::kInvalidAssetId) return {};
        for (usize i = 0; i < loaded.size(); ++i) {
            if (loaded[i].id == id) return loaded[i].clip;
        }
        Vector<u8> cb;
        audio::ClipHandle h;
        if (m_res->hasAsset(id) && m_res->loadBlob(id, cb, resource::AssetType::AudioClip)) {
            h = m_audio->loadClip(cb.span(), zone);
            if (h.isValid()) m_zoneClips.pushBack(h);
        } else {
            TE_LOG_WARN("world", "zone '%s': thieu clip audio %llx", zone, static_cast<unsigned long long>(id));
        }
        loaded.pushBack(Loaded{id, h});
        return h;
    };
    const audio::ClipHandle music = clipFor(bank.header->music);
    const audio::ClipHandle ambient = clipFor(bank.header->ambient);
    if (music.isValid()) {
        m_audio->playBgm(music, fadeSec);
    }
    if (ambient.isValid()) {
        audio::PlayDesc d;
        d.bus = audio::AudioBus::Ambient;
        d.loop = true;
        d.priority = 250;
        d.fadeInSec = fadeSec;
        m_ambientVoice = m_audio->play(ambient, d);
    }
    m_audioRoot = createEntity("audio");
    u32 sources = 0;
    for (const resource::AudioSourceEntry& e : bank.entries()) {
        const audio::ClipHandle c = clipFor(e.clip);
        if (!c.isValid()) continue;
        LocalTransform lt;
        lt.position = e.position;
        const Entity ent = createEntity(bank.string(e.nameOffset), lt, m_audioRoot);
        AudioSourceComponent src;
        src.clip = c;
        src.nearDistance = e.nearDistance;
        src.farDistance = e.farDistance;
        src.volume = e.volume;
        src.pitch = e.pitch;
        src.loop = (e.flags & resource::AudioSourceFlag_Loop) != 0;
        src.autoPlay = (e.flags & resource::AudioSourceFlag_Auto) != 0;
        src.id = e.id;
        m_reg.emplace<AudioSourceComponent>(ent, src);
        ++sources;
    }
    m_stats.audioSources = sources;
    TE_LOG_INFO("world", "zone '%s': audio nhac %s, moi truong %s, %u nguon dat, %u clip", zone, music.isValid() ? "co" : "khong",
                ambient.isValid() ? "co" : "khong", sources, static_cast<u32>(m_zoneClips.size()));
    return true;
}

void WorldSystem::unloadZoneAudio(f32 fadeSec) {
    if (m_audio) {
        if (m_ambientVoice.isValid()) m_audio->stop(m_ambientVoice, fadeSec);
        if (m_zoneClips.size()) m_audio->playBgm(audio::ClipHandle{}, fadeSec); // fade bai cu
        if (valid(m_audioRoot) && m_reg.valid(m_audioRoot)) {
            for (Entity e : m_reg.view<AudioSourceComponent>()) {
                const AudioSourceComponent& src = m_reg.get<AudioSourceComponent>(e);
                if (src.voice.isValid()) m_audio->stop(src.voice, fadeSec);
            }
        }
        for (usize i = 0; i < m_zoneClips.size(); ++i) m_audio->unloadClip(m_zoneClips[i]); // giai phong khi voice dung
    }
    m_zoneClips.clear();
    m_ambientVoice = {};
    if (valid(m_audioRoot) && m_reg.valid(m_audioRoot)) destroyEntity(m_audioRoot);
    m_audioRoot = kNullEntity;
    m_stats.audioSources = 0;
    m_stats.audioVoices = 0;
}

void WorldSystem::updateAudio(float3 listenerPos, float3 listenerForward, float3 listenerUp) {
    if (!m_audio) return;
    m_audio->setListener(listenerPos, listenerForward, listenerUp);
    u32 voices = 0;
    for (Entity e : m_reg.view<AudioSourceComponent>()) {
        AudioSourceComponent& src = m_reg.get<AudioSourceComponent>(e);
        const float3 pos = m_reg.all_of<WorldTransform>(e) ? m_reg.get<WorldTransform>(e).position()
                                                           : m_reg.get<LocalTransform>(e).position;
        const f32 dist = length(pos - listenerPos);
        if (src.voice.isValid() && !m_audio->isPlaying(src.voice)) src.voice = {};
        if (src.voice.isValid()) {
            if (dist > src.farDistance * 2.0f) {
                m_audio->stop(src.voice, 0.3f);
                src.voice = {};
            } else {
                m_audio->setVoicePosition(src.voice, pos);
                ++voices;
            }
        } else if (src.autoPlay && dist < src.farDistance * 1.5f && (src.loop || !src.played)) {
            audio::PlayDesc d;
            d.bus = audio::AudioBus::Ambient;
            d.spatial = true;
            d.position = pos;
            d.nearDistance = src.nearDistance;
            d.farDistance = src.farDistance;
            d.volume = src.volume;
            d.pitch = src.pitch;
            d.loop = src.loop;
            d.priority = 100;
            d.fadeInSec = 0.2f;
            src.voice = m_audio->play(src.clip, d);
            src.played = true;
            if (src.voice.isValid()) ++voices;
        }
    }
    m_stats.audioVoices = voices;
}

Entity WorldSystem::createCharacter(const char* name, const CharacterDesc& desc, float3 position, f32 yaw) {
    char path[256];
    std::snprintf(path, sizeof(path), "scenes/%s", desc.prefab);
    const resource::AssetId scene = resource::makeAssetId(path);
    float3 pos = position;
    bool grounded = false;
    if (m_collision.valid()) {
        grounded = physics::snapToGround(m_collision, pos, 2.0f, 50.0f);
    } else if (m_nav.valid()) {
        float3 onNav;
        if (m_nav.nearestPoint(pos, float3(4.0f, 50.0f, 4.0f), onNav)) pos = onNav;
    }
    LocalTransform t;
    t.position = pos;
    t.rotation = quat::fromAxisAngle(float3::unitY(), yaw);
    const Entity e = addSceneEntity(name, scene, t);
    if (!valid(e)) return kNullEntity;
    CharacterBody body;
    body.radius = desc.radius;
    body.height = desc.height;
    body.stepHeight = desc.stepHeight;
    body.grounded = grounded;
    m_reg.emplace<CharacterBody>(e, body);
    NavAgent ag;
    ag.speed = desc.speed;
    m_reg.emplace<NavAgent>(e, ag);
    Locomotion lo;
    lo.walkSpeed = desc.walkSpeed;
    lo.runSpeed = desc.runSpeed;
    const char* clipNames[3] = {"idle", "walk", "run"};
    resource::AssetId* clips[3] = {&lo.idle, &lo.walk, &lo.run};
    for (int i = 0; i < 3; ++i) {
        std::snprintf(path, sizeof(path), "animations/%s/%s", desc.prefab, clipNames[i]);
        const resource::AssetId id = resource::makeAssetId(path);
        if (m_res && m_res->hasAsset(id)) *clips[i] = id;
    }
    m_reg.emplace<Locomotion>(e, lo);
    if (desc.player) m_reg.emplace<PlayerTag>(e);
    TE_LOG_INFO("world", "nhan vat '%s' (%s) tai (%.1f, %.1f, %.1f); clip idle %s, walk %s, run %s", name, desc.prefab,
                static_cast<f64>(pos.x), static_cast<f64>(pos.y), static_cast<f64>(pos.z),
                lo.idle != resource::kInvalidAssetId ? "co" : "-", lo.walk != resource::kInvalidAssetId ? "co" : "-",
                lo.run != resource::kInvalidAssetId ? "co" : "-");
    return e;
}

Entity WorldSystem::player() const {
    const auto view = m_reg.view<PlayerTag>();
    return view.begin() != view.end() ? *view.begin() : kNullEntity;
}

bool WorldSystem::moveTo(Entity e, float3 target) { return navigateTo(m_reg, e, zonePhysics(), target); }

bool WorldSystem::pickGround(float3 origin, float3 dir, f32 maxT, float3& out, f32 planeY) const {
    if (m_collision.valid()) {
        physics::RayHit hit;
        if (!m_collision.raycast(origin, dir, maxT, hit)) return false;
        out = hit.point;
        return true;
    }
    if (te::abs(dir.y) < 1e-6f) return false;
    const f32 t = (planeY - origin.y) / dir.y;
    if (t <= 0.0f || t > maxT) return false;
    out = origin + dir * t;
    if (m_nav.valid()) {
        float3 onNav;
        if (m_nav.nearestPoint(out, float3(4.0f, 20.0f, 4.0f), onNav)) out = onNav;
    }
    return true;
}

void WorldSystem::despawnNpcs() {
    if (valid(m_npcRoot) && m_reg.valid(m_npcRoot)) {
        destroyHierarchy(m_reg, m_npcRoot); // SceneInstance khong so huu -> khong removeScene
    }
    m_npcRoot = kNullEntity;
    if (m_renderer) m_npcs.despawn(*m_renderer);
    m_stats.npcs = 0;
}

// --- Zone ---

WorldSystem::ZoneSlot* WorldSystem::zoneSlot(ZoneHandle h) noexcept {
    if (!h.isValid() || h.index >= m_zones.size()) return nullptr;
    ZoneSlot& s = m_zones[h.index];
    return s.active && s.generation == h.generation ? &s : nullptr;
}

const WorldSystem::ZoneSlot* WorldSystem::zoneSlot(ZoneHandle h) const noexcept {
    if (!h.isValid() || h.index >= m_zones.size()) return nullptr;
    const ZoneSlot& s = m_zones[h.index];
    return s.active && s.generation == h.generation ? &s : nullptr;
}

const ZoneInfo* WorldSystem::zone(ZoneHandle h) const noexcept {
    const ZoneSlot* s = zoneSlot(h);
    return s ? &s->info : nullptr;
}

ZoneHandle WorldSystem::findZone(const char* name) const noexcept {
    for (usize i = 0; i < m_zones.size(); ++i) {
        if (m_zones[i].active && std::strcmp(m_zones[i].info.name, name) == 0) {
            return ZoneHandle{static_cast<u32>(i), m_zones[i].generation};
        }
    }
    return ZoneHandle{};
}

bool WorldSystem::isZoneReady(ZoneHandle h) const noexcept {
    const ZoneSlot* s = zoneSlot(h);
    return s && m_renderer && m_renderer->isSceneReady(s->info.scene);
}

ZoneHandle WorldSystem::loadZone(const ZoneDesc& desc) {
    if (!m_renderer || !m_res) {
        TE_LOG_WARN("world", "loadZone '%s': chua gan renderer/resource", desc.name);
        return ZoneHandle{};
    }
    Stopwatch sw;
    char path[256];
    std::snprintf(path, sizeof(path), "scenes/%s", desc.name);
    const resource::AssetId sceneId = resource::makeAssetId(path);
    bool mounted = false;
    if (desc.mountPaks && m_res->hasManifest()) {
        mounted = m_res->mountScenePaks(sceneId);
        if (!mounted && !m_res->hasAsset(sceneId)) {
            TE_LOG_ERROR("world", "loadZone '%s': khong mount duoc pak theo manifest", desc.name);
            return ZoneHandle{};
        }
    }
    if (!m_res->hasAsset(sceneId)) {
        TE_LOG_ERROR("world", "loadZone '%s': khong co '%s' trong pak", desc.name, path);
        if (mounted) m_res->unmountScenePaks(sceneId);
        return ZoneHandle{};
    }
    const Entity e = addSceneEntity(desc.name, sceneId, desc.root);
    if (!valid(e)) {
        if (mounted) m_res->unmountScenePaks(sceneId);
        return ZoneHandle{};
    }
    usize slot = m_zones.size();
    for (usize i = 0; i < m_zones.size(); ++i) {
        if (!m_zones[i].active) {
            slot = i;
            break;
        }
    }
    if (slot == m_zones.size()) m_zones.pushBack(ZoneSlot{});
    ZoneSlot& z = m_zones[slot];
    z.active = true;
    z.info = ZoneInfo{};
    std::snprintf(z.info.name, sizeof(z.info.name), "%s", desc.name);
    z.info.sceneId = sceneId;
    z.info.entity = e;
    z.info.scene = m_reg.get<SceneInstance>(e).handle;
    z.info.mounted = mounted;
    const ZoneHandle h{static_cast<u32>(slot), z.generation};
    if (desc.primary) {
        if (ZoneSlot* old = zoneSlot(m_primaryZone)) {
            old->info.primary = false; // NPC/vat ly/am thanh cua zone cu bi thay boi cac load* duoi
            old->info.npcs = 0;
            old->info.physics = old->info.audio = false;
        }
        m_primaryZone = h;
        z.info.primary = true;
        if (desc.npcs) {
            std::snprintf(path, sizeof(path), "spawns/%s", desc.name);
            const resource::AssetId tid = resource::makeAssetId(path);
            if (m_res->hasAsset(tid)) z.info.npcs = spawnNpcs(tid, desc.npcClipSpeed, desc.quests, e);
        }
        if (desc.physics) z.info.physics = loadZonePhysics(desc.name);
        if (desc.audio) z.info.audio = loadZoneAudio(desc.name, desc.audioFadeSec);
    }
    z.info.loadMs = sw.elapsedMs();
    ++m_stats.zoneLoads;
    ++m_stats.zones;
    TE_LOG_INFO("world", "zone '%s' nap (%s%s; pak %s, %u NPC, vat ly %s, am thanh %s) %.1f ms", desc.name,
                desc.primary ? "chinh" : "phu", m_zoneSwitching ? ", chuyen canh" : "",
                mounted ? "manifest" : "co san", z.info.npcs, z.info.physics ? "co" : "khong",
                z.info.audio ? "co" : "khong", z.info.loadMs);
    return h;
}

bool WorldSystem::unloadZone(ZoneHandle h) {
    ZoneSlot* z = zoneSlot(h);
    if (!z) return false;
    ZoneInfo info = z->info;
    if (info.primary) {
        despawnNpcs();
        unloadZonePhysics();
        unloadZoneAudio(0.5f);
        m_primaryZone = ZoneHandle{};
    }
    destroyEntity(info.entity); // SceneInstance so huu -> removeScene; NPC con (khong so huu) da despawn
    if (info.mounted && m_res) {
        m_res->unmountScenePaks(info.sceneId);
        m_res->update(0.0f);
    }
    z->active = false;
    ++z->generation;
    z->info = ZoneInfo{};
    ++m_stats.zoneUnloads;
    --m_stats.zones;
    TE_LOG_INFO("world", "zone '%s' go", info.name);
    return true;
}

ZoneHandle WorldSystem::switchZone(const ZoneDesc& desc) {
    ZoneDesc d = desc;
    d.primary = true;
    for (usize i = 0; i < m_zones.size(); ++i) {
        if (m_zones[i].active) m_zones[i].info.pendingUnload = true;
    }
    const ZoneHandle h = loadZone(d);
    if (!h.isValid()) {
        for (usize i = 0; i < m_zones.size(); ++i) m_zones[i].info.pendingUnload = false;
        return h;
    }
    m_zoneSwitching = true;
    m_stats.zoneSwitching = true;
    if (m_zones[h.index].info.pendingUnload) m_zones[h.index].info.pendingUnload = false;
    finishZoneSwitch(); // zone moi da san sang (nap dong bo) -> go ngay
    return h;
}

void WorldSystem::finishZoneSwitch() {
    const ZoneSlot* nz = zoneSlot(m_primaryZone);
    if (nz && m_renderer && !m_renderer->isSceneReady(nz->info.scene)) return;
    for (usize i = 0; i < m_zones.size(); ++i) {
        if (m_zones[i].active && m_zones[i].info.pendingUnload) {
            unloadZone(ZoneHandle{static_cast<u32>(i), m_zones[i].generation});
        }
    }
    m_zoneSwitching = false;
    m_stats.zoneSwitching = false;
    ++m_stats.zoneSwitches;
}

} // namespace te::world
