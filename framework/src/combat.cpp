#include <te/framework/combat.h>

#include <te/core/log.h>
#include <te/script/script.h>

#include <cstring>

namespace te::framework {

const SkillDef* SkillTable::find(u32 id) const noexcept {
    for (const SkillDef& s : skills) {
        if (s.id == id) return &s;
    }
    return nullptr;
}

void SkillTable::set(const SkillDef& def) {
    for (SkillDef& s : skills) {
        if (s.id == def.id) {
            s = def;
            return;
        }
    }
    skills.pushBack(def);
}

void SkillTable::clear() { skills.clear(); }

void SkillTable::defaults(SkillTable& t) {
    t.clear();
    SkillDef a;
    a.id = 1;
    std::strncpy(a.name, "Kiem Khi", SkillDef::kNameMax - 1);
    a.cooldownMs = 1000;
    a.range = 15.0f;
    std::strncpy(a.vfxCast, "vfx/swordqi", SkillDef::kNameMax - 1);
    std::strncpy(a.vfxHit, "vfx/swordqi", SkillDef::kNameMax - 1);
    t.skills.pushBack(a);
    SkillDef b;
    b.id = 2;
    std::strncpy(b.name, "Hoa Cau", SkillDef::kNameMax - 1);
    b.cooldownMs = 3000;
    b.range = 15.0f;
    b.castMs = 300;
    std::strncpy(b.vfxCast, "vfx/lingqi", SkillDef::kNameMax - 1);
    std::strncpy(b.vfxHit, "vfx/campfire", SkillDef::kNameMax - 1);
    t.skills.pushBack(b);
    SkillDef c;
    c.id = 3;
    std::strncpy(c.name, "Loi Kich", SkillDef::kNameMax - 1);
    c.cooldownMs = 6000;
    c.range = 12.0f;
    c.castMs = 500;
    std::strncpy(c.vfxCast, "vfx/lingqi", SkillDef::kNameMax - 1);
    std::strncpy(c.vfxHit, "vfx/swordqi", SkillDef::kNameMax - 1);
    t.skills.pushBack(c);
}

const char* castRejectName(CastReject r) noexcept {
    switch (r) {
    case CastReject::None: return "ok";
    case CastReject::NotInZone: return "chua vao zone";
    case CastReject::UnknownSkill: return "ky nang la";
    case CastReject::Cooldown: return "cooldown";
    case CastReject::Casting: return "dang niem";
    case CastReject::NoTarget: return "khong co muc tieu";
    case CastReject::OutOfRange: return "ngoai tam";
    case CastReject::ServerRange: return "server: ngoai tam";
    case CastReject::ServerCooldown: return "server: cooldown";
    case CastReject::ServerOther: return "server: tu choi";
    case CastReject::Timeout: return "khong co ket qua";
    }
    return "?";
}

void CombatClient::init(MmoClient& mmo, const SkillTable& table, ICombatListener* listener) {
    shutdown();
    m_mmo = &mmo;
    m_listener = listener;
    m_skills.clear();
    for (const SkillDef& s : table.skills) m_skills.skills.pushBack(s);
    m_stats = CombatStats{};
}

void CombatClient::shutdown() {
    m_mmo = nullptr;
    m_listener = nullptr;
    m_cooldowns.clear();
    m_pending.clear();
    m_target = 0;
    m_castUntilMs = 0;
}

void CombatClient::setTarget(u32 netId) {
    if (netId == m_target) return;
    m_target = netId;
    m_stats.target = netId;
    if (m_listener) m_listener->onTargetChanged(netId);
    if (m_script) m_script->emit("combat:target", static_cast<f64>(netId));
}

u32 CombatClient::nearestTarget(float3 ownPos, f32 maxRange) const {
    if (!m_mmo) return 0;
    u32 best = 0;
    f32 bestD = maxRange * maxRange;
    const_cast<ReplicationClient&>(m_mmo->replication()).forEach([&](ReplicatedEntity& e) {
        if (e.own || e.hp <= 0) return;
        const f32 d = lengthSq(e.pos - ownPos);
        if (d <= bestD) {
            bestD = d;
            best = e.netId;
        }
    });
    return best;
}

u32 CombatClient::cycleTarget(float3 ownPos, f32 maxRange) {
    if (!m_mmo) return 0;
    // sap theo khoang cach, lay phan tu sau muc tieu hien tai (vong lai dau)
    struct Cand {
        u32 id;
        f32 d;
    };
    Vector<Cand> cands;
    m_mmo->replication().forEach([&](ReplicatedEntity& e) {
        if (e.own || e.hp <= 0) return;
        const f32 d = lengthSq(e.pos - ownPos);
        if (d <= maxRange * maxRange) cands.pushBack({e.netId, d});
    });
    if (cands.empty()) {
        setTarget(0);
        return 0;
    }
    for (usize i = 1; i < cands.size(); ++i) {
        for (usize j = i; j > 0 && cands[j - 1].d > cands[j].d; --j) {
            const Cand t = cands[j];
            cands[j] = cands[j - 1];
            cands[j - 1] = t;
        }
    }
    usize next = 0;
    for (usize i = 0; i < cands.size(); ++i) {
        if (cands[i].id == m_target) {
            next = (i + 1) % cands.size();
            break;
        }
    }
    setTarget(cands[next].id);
    return m_target;
}

u32 CombatClient::cooldownLeftMs(u32 skillId, u64 nowMs) const noexcept {
    for (const Cooldown& c : m_cooldowns) {
        if (c.skillId == skillId) return c.untilMs > nowMs ? static_cast<u32>(c.untilMs - nowMs) : 0u;
    }
    return 0;
}

void CombatClient::reject(u32 skillId, CastReject why) {
    if (why >= CastReject::ServerRange) ++m_stats.rejectedServer;
    else ++m_stats.rejectedLocal;
    if (m_listener) m_listener->onCastRejected(skillId, why);
    if (m_script) m_script->emit("combat:reject", static_cast<f64>(skillId), static_cast<f64>(why));
}

CastReject CombatClient::cast(u32 skillId, u64 nowMs) {
    CastReject why = CastReject::None;
    const SkillDef* def = m_skills.find(skillId);
    const ReplicatedEntity* own = m_mmo ? m_mmo->replication().own() : nullptr;
    float3 aim{0, 0, 0};
    if (!m_mmo || !m_mmo->inZone() || !own) why = CastReject::NotInZone;
    else if (!def) why = CastReject::UnknownSkill;
    else if (cooldownLeftMs(skillId, nowMs) > 0) why = CastReject::Cooldown;
    else if (nowMs < m_castUntilMs) why = CastReject::Casting;
    else if (def->range > 0.0f) {
        const ReplicatedEntity* t = m_target ? m_mmo->replication().find(m_target) : nullptr;
        if (!t) why = CastReject::NoTarget;
        else if (distance(t->pos, own->pos) > def->range) why = CastReject::OutOfRange;
        else aim = t->pos;
    } else {
        aim = own->pos;
    }
    if (why != CastReject::None) {
        reject(skillId, why);
        return why;
    }
    if (!m_mmo->sendCastSkill(skillId, def->range > 0.0f ? m_target : 0u, aim)) {
        reject(skillId, CastReject::NotInZone);
        return CastReject::NotInZone;
    }
    bool found = false;
    for (Cooldown& c : m_cooldowns) {
        if (c.skillId == skillId) {
            c.untilMs = nowMs + def->cooldownMs;
            found = true;
        }
    }
    if (!found) m_cooldowns.pushBack({skillId, nowMs + def->cooldownMs});
    m_castUntilMs = nowMs + def->castMs;
    m_pending.pushBack({skillId, def->range > 0.0f ? m_target : 0u, nowMs});
    ++m_stats.casts;
    m_stats.pending = static_cast<u32>(m_pending.size());
    if (m_listener) m_listener->onCastStart(*def, def->range > 0.0f ? m_target : 0u, aim);
    if (m_script) m_script->emit("combat:cast", static_cast<f64>(skillId), static_cast<f64>(def->range > 0.0f ? m_target : 0u));
    return CastReject::None;
}

void CombatClient::emitHit(u32 caster, u32 target, i32 damage, u32 skillId) {
    if (m_listener) m_listener->onHit(caster, target, damage, skillId);
    if (m_script) {
        const script::ScriptArg args[4] = {script::ScriptArg::num(caster), script::ScriptArg::num(target),
                                           script::ScriptArg::num(damage), script::ScriptArg::num(skillId)};
        m_script->emitArgs("combat:hit", Span<const script::ScriptArg>(args, 4));
    }
}

void CombatClient::onSkillResult(const proto::S2C_SkillResult& r, u64 nowMs) {
    const u32 ownId = m_mmo ? m_mmo->ownNetId() : 0;
    const bool mine = r.casterNetId == ownId && ownId != 0;
    if (mine) {
        for (usize i = 0; i < m_pending.size(); ++i) {
            if (m_pending[i].skillId == r.skillId) {
                m_stats.lastResultMs = static_cast<u32>(nowMs - m_pending[i].sentMs);
                m_pending.erase(i);
                break;
            }
        }
        m_stats.pending = static_cast<u32>(m_pending.size());
        if (r.result != 0) {
            // server tu choi -> bo cooldown cuc bo de bam lai duoc
            for (usize i = 0; i < m_cooldowns.size(); ++i) {
                if (m_cooldowns[i].skillId == r.skillId) m_cooldowns.erase(i);
            }
            m_castUntilMs = 0;
            reject(r.skillId, r.result == 1 ? CastReject::ServerRange
                                            : (r.result == 2 ? CastReject::ServerCooldown : CastReject::ServerOther));
            return;
        }
    }
    for (usize i = 0; i < r.hitNetIds.size(); ++i) {
        const i32 dmg = i < r.damage.size() ? r.damage[i] : 0;
        if (mine) {
            ++m_stats.hits;
            m_stats.damageDealt += dmg;
        }
        if (r.hitNetIds[i] == ownId && ownId != 0) {
            ++m_stats.hitsTaken;
            m_stats.damageTaken += dmg;
        }
        emitHit(r.casterNetId, r.hitNetIds[i], dmg, r.skillId);
    }
}

void CombatClient::update(u64 nowMs) {
    if (!m_mmo) return;
    if (m_target && (!m_mmo->inZone() || !m_mmo->replication().find(m_target))) setTarget(0);
    for (usize i = 0; i < m_pending.size();) {
        if (nowMs - m_pending[i].sentMs > 2000) {
            const u32 id = m_pending[i].skillId;
            m_pending.erase(i);
            ++m_stats.timeouts;
            reject(id, CastReject::Timeout);
        } else {
            ++i;
        }
    }
    m_stats.pending = static_cast<u32>(m_pending.size());
    for (usize i = 0; i < m_cooldowns.size();) {
        if (m_cooldowns[i].untilMs <= nowMs) m_cooldowns.eraseSwap(i);
        else ++i;
    }
}

} // namespace te::framework
