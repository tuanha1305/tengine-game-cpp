#include <te/world/character.h>

#include <te/core/log.h>
#include <te/core/math/math.h>
#include <te/renderer/scene_renderer.h>
#include <te/world/transform.h>

#include <cmath>

namespace te::world {

f32 yawFromDirection(float3 dir) noexcept {
    // forward cuc bo = -Z; xoay yaw quanh +Y: forward = (-sin yaw, 0, -cos yaw)
    if (te::abs(dir.x) < 1e-6f && te::abs(dir.z) < 1e-6f) return 0.0f;
    return std::atan2(-dir.x, -dir.z);
}

f32 yawOf(const quat& q) noexcept {
    const float3x4 m = float3x4::trs(float3(0, 0, 0), q, float3(1, 1, 1));
    const float3 f = m.column(2) * -1.0f;
    return yawFromDirection(f);
}

namespace {

f32 wrapAngle(f32 a) noexcept {
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

} // namespace

bool navigateTo(Registry& reg, Entity e, const ZonePhysics& zone, float3 target) {
    if (!reg.valid(e) || !reg.all_of<NavAgent, LocalTransform>(e)) return false;
    NavAgent& ag = reg.get<NavAgent>(e);
    const float3 from = reg.get<LocalTransform>(e).position;
    ag.count = 0;
    ag.cursor = 0;
    if (zone.navmesh && zone.navmesh->valid()) {
        float3 goal = target;
        if (!zone.navmesh->nearestPoint(target, float3(2.0f, 4.0f, 2.0f), goal)) return false;
        const u32 n = zone.navmesh->findPath(from, goal, ag.waypoints, NavAgent::kMaxWaypoints);
        if (n == 0) return false;
        ag.count = n;
        return true;
    }
    ag.waypoints[0] = target;
    ag.count = 1;
    return true;
}

void stopAgent(Registry& reg, Entity e) {
    if (!reg.valid(e) || !reg.all_of<NavAgent>(e)) return;
    NavAgent& ag = reg.get<NavAgent>(e);
    ag.count = ag.cursor = 0;
    ag.velocity = float3(0, 0, 0);
}

void updateAgents(Registry& reg, const ZonePhysics& zone, f32 dt, CharacterStats& stats) {
    if (dt <= 0.0f) return;
    dt = min(dt, 0.1f); // frame khung (nap) khong lam nhan vat nhay xa
    const bool hasCollision = zone.collision && zone.collision->valid();
    for (Entity e : reg.view<NavAgent, LocalTransform>()) {
        NavAgent& ag = reg.get<NavAgent>(e);
        LocalTransform& lt = reg.get<LocalTransform>(e);
        ++stats.agents;
        // 1. huong + van toc ngang theo waypoint
        float3 vel(0, 0, 0);
        if (ag.moving()) {
            ++stats.moving;
            f32 budget = ag.speed * dt;
            float3 pos = lt.position;
            while (ag.cursor < ag.count && budget > 0.0f) {
                float3 to = ag.waypoints[ag.cursor] - pos;
                to.y = 0.0f;
                const f32 d = length(to);
                if (d <= ag.arriveDistance) {
                    ++ag.cursor;
                    continue;
                }
                const f32 step = min(d, budget);
                pos += to * (step / d);
                budget -= step;
                if (step >= d) ++ag.cursor;
            }
            vel = (pos - lt.position) * (1.0f / dt);
            if (ag.cursor >= ag.count) ++stats.arrived;
        }
        ag.velocity = vel;
        float3 delta = vel * dt;
        // 2. quay mat theo huong di
        if (dot(vel, vel) > 1e-6f) {
            const f32 target = yawFromDirection(vel);
            const f32 cur = yawOf(lt.rotation);
            const f32 diff = wrapAngle(target - cur);
            const f32 maxStep = ag.turnRateRad * dt;
            const f32 ny = cur + clamp(diff, -maxStep, maxStep);
            lt.rotation = quat::fromAxisAngle(float3::unitY(), ny);
        }
        // 3. capsule / navmesh / tu do
        CharacterBody* body = reg.try_get<CharacterBody>(e);
        if (body && body->useCollision && hasCollision) {
            if (!body->grounded) body->velocityY -= zone.gravity * dt;
            delta.y += body->velocityY * dt;
            physics::CapsuleParams cap;
            cap.radius = body->radius;
            cap.height = body->height;
            cap.stepHeight = body->stepHeight;
            cap.maxSlopeDeg = body->maxSlopeDeg;
            const physics::MoveResult mr =
                physics::moveCapsule(*zone.collision, cap, lt.position, delta, body->grounded ? body->stepHeight : 0.0f);
            lt.position = mr.position;
            body->grounded = mr.grounded;
            if (mr.grounded) body->velocityY = 0.0f;
        } else if (zone.navmesh && zone.navmesh->valid()) {
            float3 p = lt.position + delta;
            float3 onNav;
            if (zone.navmesh->nearestPoint(p, float3(1.0f, 2.0f, 1.0f), onNav)) p = onNav;
            lt.position = p;
            if (body) body->grounded = true;
        } else {
            lt.position += delta;
        }
        if (Locomotion* lo = reg.try_get<Locomotion>(e)) {
            lo->speed = length(float3(vel.x, 0.0f, vel.z));
        }
        markTransformDirty(reg, e);
    }
}

void updateLocomotion(Registry& reg, renderer::SceneRenderer* renderer, CharacterStats& stats) {
    for (Entity e : reg.view<Locomotion>()) {
        Locomotion& lo = reg.get<Locomotion>(e);
        u8 next = lo.state == 255 ? 0 : lo.state;
        // hysteresis 10%
        if (lo.state == 2) {
            if (lo.speed < lo.runSpeed * 0.9f) next = lo.speed >= lo.walkSpeed ? 1 : 0;
        } else if (lo.state == 1) {
            if (lo.speed >= lo.runSpeed) next = 2;
            else if (lo.speed < lo.walkSpeed * 0.9f) next = 0;
        } else {
            if (lo.speed >= lo.runSpeed) next = 2;
            else if (lo.speed >= lo.walkSpeed) next = 1;
        }
        if (next == lo.state) continue;
        lo.state = next;
        ++stats.clipChanges;
        if (!renderer || lo.controlled) continue;
        const SceneInstance* si = reg.try_get<SceneInstance>(e);
        if (!si || !si->handle.isValid()) continue;
        const resource::AssetId clip = next == 2 ? lo.run : next == 1 ? lo.walk : lo.idle;
        if (clip == resource::kInvalidAssetId) continue;
        renderer->playAnimation(si->handle, clip, true, 1.0f, lo.blendSec);
    }
}

} // namespace te::world
