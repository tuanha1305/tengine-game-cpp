#include "viewer_app.h"
#include <cstdio>
#include <cstring>

using namespace te;
namespace {
using animation::State;
using world::PartSlot;
constexpr const char* states[] = {"idle", "walk", "run", "attack", "skill", "hit", "death"};
constexpr const char* slots[] = {"body", "head", "face", "hair", "clothes", "weapon", "accessory"};
}

void ViewerApp::loadCharacter() {
    char path[256];
    std::snprintf(path, sizeof(path), "characters/%s", m_actorName);
    const auto id = resource::makeAssetId(path);
    Vector<u8> blob;
    resource::character::Definition def;
    resource::AssetInfo info;
    m_actorSerial = m_res.changeSerial();
    if (!m_res.loadBlob(id, blob, resource::AssetType::Character) ||
        !resource::character::Definition::decode(blob.span(), def) ||
        !m_res.findAsset(def.driver, info) || info.type != resource::AssetType::Scene ||
        std::strncmp(info.path, "scenes/", 7) || std::strlen(info.path + 7) >= sizeof(m_driverName) ||
        (m_actorReady && def.driver != m_actor.driver)) {
        TE_LOG_WARN("sample", "character %s unavailable or incompatible, retaining current prefab", path);
        return;
    }
    m_actor = def;
    m_definition = id;
    std::snprintf(m_driverName, sizeof(m_driverName), "%s", info.path + 7);
    m_playerPrefab = m_driverName;
    TE_LOG_INFO("sample", "character %s, driver %s, %u items", path, m_driverName, def.count);
}

bool ViewerApp::equipItem(const char* name) {
    if (!m_actorReady || !name) return false;
    const auto* item = m_actor.find(fnv1a64(name));
    return item && m_equipment.equip(item->slot, item->part);
}

bool ViewerApp::clearSlot(const char* name) {
    if (!m_actorReady || !name) return false;
    for (u32 i = 0; i < static_cast<u32>(PartSlot::Count); ++i)
        if (!std::strcmp(name, slots[i])) return m_equipment.equip(static_cast<PartSlot>(i), {});
    return false;
}

void ViewerApp::cyclePart(PartSlot slot) {
    if (slot == PartSlot::Clothes) {
        bool overlays = false;
        for (u32 i = 0; i < m_actor.count; ++i) overlays |= m_actor.items[i].slot == slot;
        if (!overlays) slot = PartSlot::Body; // full outfits replace the base mesh
    }
    const auto current = m_renderer.sceneId(m_equipment.equipped(slot));
    bool next = !current;
    for (u32 i = 0; i < m_actor.count; ++i) {
        const auto& item = m_actor.items[i];
        if (item.slot != slot) continue;
        if (next) {
            m_equipment.equip(slot, item.part);
            return;
        }
        next = item.part.scene == current;
    }
    m_equipment.equip(slot, {});
}

const char* ViewerApp::actorState() const {
    return m_actorReady ? states[static_cast<u32>(m_controller.state())] : "unavailable";
}

bool ViewerApp::setPlaybackRate(f32 rate) {
    if (!m_actorReady || !(rate >= 0 && rate <= 8)) return false;
    m_controller.playbackRate = rate;
    return true;
}

bool ViewerApp::playAction(const char* name, bool interrupt) {
    if (!m_actorReady || !name) return false;
    if (!std::strcmp(name, "reset")) {
        m_controller.reset();
        return true;
    }
    for (u32 i = static_cast<u32>(State::Attack); i < animation::kStates; ++i)
        if (!std::strcmp(name, states[i])) return m_controller.play(m_actor.graph, static_cast<State>(i), interrupt);
    return false;
}

void ViewerApp::onCue(void* user, State state, const animation::Marker& marker) {
    auto& app = *static_cast<ViewerApp*>(user);
    const auto pos = app.m_world.registry().get<world::LocalTransform>(app.m_player).position;
    using animation::Cue;
    if (marker.cue == Cue::Footstep || marker.cue == Cue::Sound) {
        if (marker.asset) app.vfxSound({marker.asset, pos});
    } else if (marker.asset && app.m_vfx.isInitialized()) {
        resource::AssetInfo info;
        if (app.m_res.findAsset(marker.asset, info) && info.type == resource::AssetType::VfxEffect)
            app.m_vfx.spawnAsset(info.path, pos);
    }
    // Presentation only. Damage is always applied by the server.
    if (app.m_script.isInitialized()) {
        const char* hooks[] = {"character:footstep", "character:sound", "character:effect", "character:impact"};
        const script::ScriptArg args[] = {script::ScriptArg::string(states[static_cast<u32>(state)]),
                                         script::ScriptArg::num(static_cast<f64>(marker.phase))};
        app.m_script.emitArgs(hooks[static_cast<u32>(marker.cue)], args);
    }
}

void ViewerApp::updateCharacter(f32 dt) {
    if (m_actorSerial != m_res.changeSerial()) {
        for (auto id : m_res.changesSince(m_actorSerial)) {
            if (id != m_definition) continue;
            loadCharacter();
            break;
        }
        m_actorSerial = m_res.changeSerial();
    }
    if (m_input.pressed(NextClothes)) cyclePart(PartSlot::Clothes);
    if (m_input.pressed(NextHair)) cyclePart(PartSlot::Hair);
    if (m_input.pressed(NextWeapon)) cyclePart(PartSlot::Weapon);
    if (m_input.pressed(NextAction)) {
        const char* cycle[] = {"attack", "skill", "hit", "death", "reset"};
        playAction(cycle[m_actionIndex++ % 5], true);
    }
    if (!m_combat.isInitialized()) {
        if (m_input.pressed(Skill1)) playAction("attack", true);
        if (m_input.pressed(Skill2)) playAction("skill", true);
        if (m_input.pressed(Skill3)) playAction("hit", true);
    }
    m_equipment.tick();
    if (m_frame % 120 == 0) {
        TE_LOG_INFO("sample", "actor %s, body %u hair %u face %u weapon %u failures %u", actorState(),
                    m_equipment.equipped(PartSlot::Body).value, m_equipment.equipped(PartSlot::Hair).value,
                    m_equipment.equipped(PartSlot::Face).value, m_equipment.equipped(PartSlot::Weapon).value,
                    m_equipment.failures());
    }
    auto& reg = m_world.registry();
    const auto h = reg.get<world::SceneInstance>(m_player).handle;
    const f32 speed = reg.get<world::Locomotion>(m_player).speed;
    // A script responding to an impact may start another action. Dispatch after advancing the clock.
    struct QueuedCue {
        State state;
        animation::Marker marker;
    };
    struct Queue {
        QueuedCue events[2 * 8 * animation::kMaxMarkers];
        u32 count = 0;
    } queue;
    auto enqueue = [](void* data, State state, const animation::Marker& marker) {
        auto& q = *static_cast<Queue*>(data);
        if (q.count < 2 * 8 * animation::kMaxMarkers) q.events[q.count++] = {state, marker};
    };
    const auto plan = m_controller.tick(m_actor.graph, dt, speed, enqueue, &queue);
    if (plan.motionClip && !m_net.isInitialized()) {
        const auto& t = reg.get<world::LocalTransform>(m_player);
        const float3 delta = rotate(t.rotation, m_renderer.rootDelta(h, plan.motionClip, plan.motionFrom,
                                                                      plan.motionTo, plan.motionLoop));
        const auto zone = m_world.zonePhysics();
        const auto& body = reg.get<world::CharacterBody>(m_player);
        const physics::CapsuleParams cap{body.radius, body.height, body.stepHeight, body.maxSlopeDeg};
        float3 p = t.position + delta;
        if (zone.collision) p = physics::moveCapsule(*zone.collision, cap, t.position, delta).position;
        world::setLocalPosition(reg, m_player, p);
    }
    m_renderer.setPosePlan(h, plan);
    for (u32 i = 0; i < queue.count; ++i) onCue(this, queue.events[i].state, queue.events[i].marker);
}
