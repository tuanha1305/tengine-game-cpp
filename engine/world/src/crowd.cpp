#include <te/world/crowd.h>

#include <te/core/log.h>
#include <te/core/time.h>
#include <te/world/components.h>
#include <te/world/world.h>

#include <cstdio>

namespace te::world {

f32 Crowd::rand01() {
    // xorshift32: xac dinh theo seed (test lap lai duoc)
    m_rng ^= m_rng << 13;
    m_rng ^= m_rng >> 17;
    m_rng ^= m_rng << 5;
    return static_cast<f32>(m_rng & 0xFFFFFFu) / static_cast<f32>(0x1000000u);
}

u32 Crowd::spawn(WorldSystem& world, const CrowdDesc& desc) {
    despawn(world);
    m_stats = CrowdStats{};
    if (desc.prefabs.empty() || desc.count == 0) return 0;
    m_center = desc.center;
    m_radius = max(desc.radius, 1.0f);
    m_idleMin = max(desc.idleMinSec, 0.0f);
    m_idleMax = max(desc.idleMaxSec, m_idleMin);
    m_rng = desc.seed ? desc.seed : 1u;
    const Stopwatch sw;
    for (u32 i = 0; i < desc.count; ++i) {
        CharacterDesc cd;
        cd.prefab = desc.prefabs[i % desc.prefabs.size()];
        cd.speed = desc.speedMin + (desc.speedMax - desc.speedMin) * rand01();
        cd.walkSpeed = desc.walkSpeed;
        cd.runSpeed = desc.runSpeed;
        // dat deu trong dia (sqrt de khong dam o tam)
        const f32 ang = rand01() * 2.0f * kPi, rr = m_radius * 0.85f * sqrt(rand01());
        const float3 pos = m_center + float3(cos(ang) * rr, 0.0f, sin(ang) * rr);
        char name[48];
        std::snprintf(name, sizeof(name), "%s_%02u", desc.namePrefix ? desc.namePrefix : "dan", i + 1);
        const Entity e = world.createCharacter(name, cd, pos, rand01() * 2.0f * kPi);
        if (!valid(e)) {
            ++m_stats.spawnFails;
            continue;
        }
        CrowdMember m;
        m.entity = e;
        m.speed = cd.speed;
        m.state = 0;
        m.idleLeft = m_idleMin + (m_idleMax - m_idleMin) * rand01() * 0.5f; // lan dau nghi ngan de dam dong "song" ngay
        m_members.pushBack(m);
    }
    m_stats.members = static_cast<u32>(m_members.size());
    TE_LOG_INFO("world", "dam dong: %u/%u nhan vat (%u prefab) quanh (%.0f, %.0f, %.0f) r %.0f m, %.1f ms", m_stats.members, desc.count,
                static_cast<u32>(desc.prefabs.size()), static_cast<f64>(m_center.x), static_cast<f64>(m_center.y),
                static_cast<f64>(m_center.z), static_cast<f64>(m_radius), sw.elapsedMs());
    return m_stats.members;
}

bool Crowd::pickTarget(WorldSystem& world, CrowdMember& m) {
    Registry& reg = world.registry();
    if (!reg.valid(m.entity)) return false;
    const float3 cur = reg.get<LocalTransform>(m.entity).position;
    // 3 lan thu: diem ngau nhien trong dia quanh tam, y = cao do hien tai (navmesh nearestPoint tim trong +-4 m)
    for (int attempt = 0; attempt < 3; ++attempt) {
        const f32 ang = rand01() * 2.0f * kPi, rr = m_radius * sqrt(rand01());
        float3 target = m_center + float3(cos(ang) * rr, 0.0f, sin(ang) * rr);
        target.y = cur.y;
        const float3 d = target - cur;
        if (d.x * d.x + d.z * d.z < 4.0f) continue; // qua gan: chon lai
        if (world.moveTo(m.entity, target)) {
            ++m_stats.paths;
            return true;
        }
    }
    ++m_stats.pathFails;
    return false;
}

void Crowd::update(WorldSystem& world, f32 dt) {
    if (m_members.empty()) return;
    const Stopwatch sw;
    Registry& reg = world.registry();
    u32 moving = 0, idle = 0;
    for (usize i = 0; i < m_members.size();) {
        CrowdMember& m = m_members[i];
        if (!reg.valid(m.entity)) { // entity bi go ngoai (zone go) -> bo khoi danh sach
            m_members.eraseSwap(i);
            continue;
        }
        if (m.state == 1) {
            const NavAgent* ag = reg.try_get<NavAgent>(m.entity);
            if (!ag || !ag->moving()) {
                m.state = 0;
                m.idleLeft = m_idleMin + (m_idleMax - m_idleMin) * rand01();
            }
        } else {
            m.idleLeft -= dt;
            if (m.idleLeft <= 0.0f) {
                if (pickTarget(world, m)) m.state = 1;
                else m.idleLeft = 1.0f; // khong co duong: thu lai sau 1 s
            }
        }
        if (m.state == 1) ++moving;
        else ++idle;
        ++i;
    }
    m_stats.members = static_cast<u32>(m_members.size());
    m_stats.moving = moving;
    m_stats.idle = idle;
    m_stats.updateMs = sw.elapsedMs();
}

void Crowd::despawn(WorldSystem& world) {
    Registry& reg = world.registry();
    for (const CrowdMember& m : m_members) {
        if (reg.valid(m.entity)) world.destroyEntity(m.entity);
    }
    m_members.clear();
    m_stats.members = m_stats.moving = m_stats.idle = 0;
}

} // namespace te::world
