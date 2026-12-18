#include <te/framework/replication.h>

#include <te/core/log.h>

#include <cmath>
#include <cstring>

namespace te::framework {

f32 wrapAngle(f32 a) noexcept {
    while (a > kPi) a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}

f32 lerpAngle(f32 a, f32 b, f32 t) noexcept { return a + wrapAngle(b - a) * t; }

void ReplicatedEntity::pushSample(const EntitySample& s) noexcept {
    if (sampleCount < kSamples) {
        samples[(sampleHead + sampleCount) % kSamples] = s;
        ++sampleCount;
    } else {
        samples[sampleHead] = s;
        sampleHead = (sampleHead + 1) % kSamples;
    }
    latestTick = s.tick;
}

ReplicationClient::ReplicationClient() = default;

ReplicationClient::~ReplicationClient() { reset(false); }

void ReplicationClient::init(const ReplicationConfig& cfg, IReplicationListener* listener) {
    reset(false);
    m_cfg = cfg;
    if (m_cfg.tickHz == 0) m_cfg.tickHz = 20;
    if (m_cfg.maxInputHistory == 0) m_cfg.maxInputHistory = 1;
    m_listener = listener;
}

void ReplicationClient::reset(bool notify) {
    Vector<ReplicatedEntity*> all;
    m_entities.forEach([&](const u32&, ReplicatedEntity*& e) { all.pushBack(e); });
    m_entities.clear();
    for (ReplicatedEntity* e : all) {
        if (notify && m_listener) m_listener->onDespawn(*e);
        delete e;
    }
    m_inputs.clear();
    m_latestTick = 0;
    m_clockValid = false;
    m_tickOffsetMs = 0.0;
    m_stats.entities = 0;
    m_stats.inputsPending = 0;
    m_stats.latestTick = 0;
}

ReplicatedEntity* ReplicationClient::find(u32 netId) noexcept {
    ReplicatedEntity** p = m_entities.find(netId);
    return p ? *p : nullptr;
}

const ReplicatedEntity* ReplicationClient::find(u32 netId) const noexcept {
    ReplicatedEntity* const* p = m_entities.find(netId);
    return p ? *p : nullptr;
}

void ReplicationClient::observeTick(u32 tick, u64 nowMs) {
    if (tick > m_latestTick) m_latestTick = tick;
    const f64 offset = static_cast<f64>(tick) * static_cast<f64>(tickMs()) - static_cast<f64>(nowMs);
    if (!m_clockValid) {
        m_tickOffsetMs = offset;
        m_clockValid = true;
    } else if (offset > m_tickOffsetMs + static_cast<f64>(tickMs())) {
        m_tickOffsetMs = offset; // goi den som hon du doan (dong ho minh tre) -> nhay len ngay
    } else {
        m_tickOffsetMs += (offset - m_tickOffsetMs) * 0.1; // den muon -> keo xuong tu tu (jitter)
    }
    m_stats.latestTick = m_latestTick;
    m_stats.tickOffsetMs = static_cast<f32>(m_tickOffsetMs);
}

f32 ReplicationClient::renderTick(u64 nowMs) const noexcept {
    if (!m_clockValid) return 0.0f;
    const f64 renderMs = static_cast<f64>(nowMs) + m_tickOffsetMs - static_cast<f64>(m_cfg.interpBufferMs);
    const f64 t = renderMs / static_cast<f64>(tickMs());
    return t < 0.0 ? 0.0f : static_cast<f32>(t);
}

ReplicatedEntity& ReplicationClient::spawnEntity(const proto::EntitySpawn& s, u32 tick, u64 nowMs) {
    ReplicatedEntity* e = find(s.netId);
    const bool fresh = e == nullptr;
    if (fresh) {
        e = new ReplicatedEntity();
        e->netId = s.netId;
        m_entities.insert(s.netId, e);
    }
    e->kind = s.kind;
    e->templateId = s.templateId;
    std::strncpy(e->name, s.name.c_str(), ReplicatedEntity::kNameMax - 1);
    e->name[ReplicatedEntity::kNameMax - 1] = '\0';
    e->hpMax = s.hpMax;
    e->own = s.netId == m_ownNetId && m_ownNetId != 0;
    e->sampleCount = 0;
    e->sampleHead = 0;
    EntitySample sm;
    sm.tick = tick;
    sm.pos = float3(s.pos.x, s.pos.y, s.pos.z);
    sm.yaw = s.yaw;
    sm.hp = s.hp;
    e->pushSample(sm);
    e->latestMs = nowMs;
    e->pos = sm.pos;
    e->yaw = sm.yaw;
    e->hp = sm.hp;
    e->speed = 0.0f;
    e->extrapolating = false;
    if (fresh) {
        ++m_stats.spawns;
        if (m_listener) m_listener->onSpawn(*e, s);
    }
    m_stats.entities = m_entities.size();
    return *e;
}

void ReplicationClient::despawnEntity(u32 netId) {
    ReplicatedEntity* e = find(netId);
    if (!e) return;
    m_entities.erase(netId);
    ++m_stats.despawns;
    m_stats.entities = m_entities.size();
    if (m_listener) m_listener->onDespawn(*e);
    delete e;
}

void ReplicationClient::onSpawn(const proto::S2C_EntitySpawn& msg, u64 nowMs) {
    ++m_stats.spawnMessages;
    observeTick(msg.tick, nowMs);
    for (const proto::EntitySpawn& s : msg.entities) spawnEntity(s, msg.tick, nowMs);
}

void ReplicationClient::applyState(ReplicatedEntity& e, const proto::EntityState& s, u32 tick, u64 nowMs) {
    if (e.sampleCount && tick <= e.latestTick) {
        ++m_stats.staleSamples;
        return;
    }
    EntitySample sm;
    sm.tick = tick;
    sm.pos = float3(s.pos.x, s.pos.y, s.pos.z);
    sm.yaw = s.yaw;
    sm.anim = s.anim;
    sm.flags = s.flags;
    sm.hp = s.hp;
    e.pushSample(sm);
    e.latestMs = nowMs;
    ++m_stats.statesApplied;
    if (s.hp != e.hp) {
        const i32 old = e.hp;
        e.hp = s.hp;
        if (m_listener) m_listener->onHpChanged(e, old);
    }
}

void ReplicationClient::reconcile(ReplicatedEntity& own, const proto::EntityState& s, u32 ackInputTick) {
    const float3 serverPos(s.pos.x, s.pos.y, s.pos.z);
    own.pos = serverPos;
    own.yaw = s.yaw;
    own.anim = s.anim;
    own.flags = s.flags;
    // Input da duoc server xu ly toi ackInputTick: so vi tri du doan tai tick do voi vi tri server.
    const InputRecord* rec = nullptr;
    usize keepFrom = 0;
    for (usize i = 0; i < m_inputs.size(); ++i) {
        if (m_inputs[i].tick <= ackInputTick) {
            rec = &m_inputs[i];
            keepFrom = i + 1;
        } else {
            break;
        }
    }
    if (rec && rec->tick == ackInputTick) {
        const float3 delta = serverPos - rec->pos;
        const f32 dist = length(delta);
        if (dist > m_cfg.correctionThreshold) {
            ++m_stats.corrections;
            m_stats.lastCorrectionM = dist;
            const bool snap = dist > m_cfg.snapThreshold;
            if (snap) ++m_stats.snaps;
            // dich cac du doan chua ack theo delta: lan ack sau khong bao loi lai cung sai lech
            for (usize i = keepFrom; i < m_inputs.size(); ++i) m_inputs[i].pos = m_inputs[i].pos + delta;
            if (m_listener) m_listener->onOwnCorrection(own, delta, snap);
        }
    }
    if (keepFrom) {
        // xoa input da ack (giu thu tu)
        const usize n = m_inputs.size() - keepFrom;
        for (usize i = 0; i < n; ++i) m_inputs[i] = m_inputs[i + keepFrom];
        m_inputs.resize(n);
    }
    m_stats.inputsPending = static_cast<u32>(m_inputs.size());
}

void ReplicationClient::onSnapshot(const proto::S2C_Snapshot& msg, u64 nowMs) {
    ++m_stats.snapshots;
    observeTick(msg.tick, nowMs);
    for (const u32 id : msg.removed) despawnEntity(id);
    for (const proto::EntityState& s : msg.entities) {
        ReplicatedEntity* e = find(s.netId);
        if (!e) {
            ++m_stats.unknownStates;
            continue;
        }
        if (e->own) {
            const i32 oldHp = e->hp;
            e->hp = s.hp;
            e->latestTick = msg.tick;
            e->latestMs = nowMs;
            reconcile(*e, s, msg.ackInputTick);
            if (oldHp != s.hp && m_listener) m_listener->onHpChanged(*e, oldHp);
            if (m_listener) m_listener->onState(*e);
        } else {
            applyState(*e, s, msg.tick, nowMs);
        }
    }
}

void ReplicationClient::recordInput(u32 tick, float3 predictedPos, f32 yaw, u8 flags) {
    InputRecord r;
    r.tick = tick;
    r.pos = predictedPos;
    r.yaw = yaw;
    r.flags = flags;
    if (m_inputs.size() >= m_cfg.maxInputHistory) m_inputs.erase(0);
    m_inputs.pushBack(r);
    m_stats.inputsPending = static_cast<u32>(m_inputs.size());
}

void ReplicationClient::interpolate(ReplicatedEntity& e, f32 rt, u64 nowMs) {
    TE_UNUSED(nowMs);
    if (e.sampleCount == 0) return;
    const f32 tickSec = tickMs() * 0.001f;
    const EntitySample& newest = e.sampleAt(e.sampleCount - 1);
    const EntitySample& oldest = e.sampleAt(0);
    e.extrapolating = false;
    e.anim = newest.anim;
    e.flags = newest.flags;
    if (rt <= static_cast<f32>(oldest.tick)) {
        e.pos = oldest.pos;
        e.yaw = oldest.yaw;
        e.speed = 0.0f;
        return;
    }
    if (rt >= static_cast<f32>(newest.tick)) {
        // Ngoai suy theo van toc 2 mau cuoi, toi da maxExtrapolationMs; qua -> dung tai mau cuoi.
        const f32 aheadTicks = rt - static_cast<f32>(newest.tick);
        const f32 maxTicks = static_cast<f32>(m_cfg.maxExtrapolationMs) / tickMs();
        if (e.sampleCount >= 2 && aheadTicks > 0.0f && maxTicks > 0.0f) {
            const EntitySample& prev = e.sampleAt(e.sampleCount - 2);
            const f32 dtTicks = static_cast<f32>(newest.tick - prev.tick);
            if (dtTicks > 0.0f) {
                const float3 vel = (newest.pos - prev.pos) * (1.0f / (dtTicks * tickSec));
                const f32 t = aheadTicks < maxTicks ? aheadTicks : maxTicks;
                e.pos = newest.pos + vel * (t * tickSec);
                e.yaw = newest.yaw;
                e.speed = aheadTicks < maxTicks ? length(vel) : 0.0f;
                e.extrapolating = aheadTicks < maxTicks;
                if (e.extrapolating) ++m_stats.extrapolations;
                else ++m_stats.holds;
                return;
            }
        }
        e.pos = newest.pos;
        e.yaw = newest.yaw;
        e.speed = 0.0f;
        return;
    }
    // Tim 2 mau kep rt
    for (u32 i = 0; i + 1 < e.sampleCount; ++i) {
        const EntitySample& a = e.sampleAt(i);
        const EntitySample& b = e.sampleAt(i + 1);
        if (rt >= static_cast<f32>(a.tick) && rt <= static_cast<f32>(b.tick)) {
            const f32 span = static_cast<f32>(b.tick - a.tick);
            const f32 t = span > 0.0f ? (rt - static_cast<f32>(a.tick)) / span : 1.0f;
            e.pos = lerp(a.pos, b.pos, t);
            e.yaw = lerpAngle(a.yaw, b.yaw, t);
            e.speed = span > 0.0f ? length(b.pos - a.pos) / (span * tickSec) : 0.0f;
            e.anim = b.anim;
            e.flags = b.flags;
            return;
        }
    }
    e.pos = newest.pos;
    e.yaw = newest.yaw;
    e.speed = 0.0f;
}

void ReplicationClient::update(u64 nowMs) {
    if (!m_clockValid) return;
    const f32 rt = renderTick(nowMs);
    m_stats.renderTick = rt;
    m_entities.forEach([&](const u32&, ReplicatedEntity*& e) {
        if (e->own) return;
        interpolate(*e, rt, nowMs);
        if (m_listener) m_listener->onState(*e);
    });
}

} // namespace te::framework
