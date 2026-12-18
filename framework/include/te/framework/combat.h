#pragma once
// Combat loop phia client (roadmap 71): bang ky nang (data: Luau `te.combat.define` hoac C++), khoa muc tieu (nearest/cycle
// trong replication), cast -> kiem tra cooldown/tam cuc bo -> C2S_CastSkill -> S2C_SkillResult -> onHit (damage number, VFX,
// hp) / onCastRejected. Hieu ung cast phat ngay khi bam (du doan), server tu choi -> onCastRejected de script rollback.
// Khong phu thuoc world/renderer: app/Luau ve so damage, vong muc tieu, VFX (te.on("combat:hit"/"combat:cast"/...)).
#include <te/core/containers/vector.h>
#include <te/core/math/all.h>
#include <te/framework/mmo_client.h>

namespace te::script {
class ScriptSystem;
}

namespace te::framework {

struct SkillDef {
    static constexpr usize kNameMax = 32;
    u32 id = 0;
    char name[kNameMax] = {};
    u32 cooldownMs = 1000;
    f32 range = 15.0f;     // m; 0 = khong can muc tieu (aim = vi tri minh)
    u32 castMs = 0;        // thoi gian niem (client khoa cast khac trong luc nay)
    i32 baseDamage = 10;   // server: damage = baseDamage + id % 7 (server dev)
    char vfxCast[kNameMax] = {}; // "vfx/<ten>" phat tai nguoi cast (script dung)
    char vfxHit[kNameMax] = {};  // tai muc tieu khi trung
    u16 anim = 0;
};

struct SkillTable {
    Vector<SkillDef> skills;
    TE_API const SkillDef* find(u32 id) const noexcept;
    TE_API void set(const SkillDef& def); // thay neu trung id, khong thi them
    TE_API void clear();
    // 3 ky nang mac dinh (cung bang voi DevServer): 1 Kiem Khi (cd 1 s, 15 m), 2 Hoa Cau (cd 3 s, 15 m), 3 Loi Kich (cd 6 s, 12 m)
    TE_API static void defaults(SkillTable& t);
};

enum class CastReject : u8 {
    None = 0,
    NotInZone,
    UnknownSkill,
    Cooldown,
    Casting,       // dang niem ky nang khac
    NoTarget,
    OutOfRange,
    ServerRange,   // S2C_SkillResult.result 1
    ServerCooldown, // result 2
    ServerOther,
    Timeout,       // khong co ket qua sau 2 s
};
TE_API const char* castRejectName(CastReject r) noexcept;

class ICombatListener {
public:
    virtual ~ICombatListener() = default;
    virtual void onTargetChanged(u32 netId) { TE_UNUSED(netId); }
    virtual void onCastStart(const SkillDef& skill, u32 targetNetId, float3 aim) {
        TE_UNUSED(skill);
        TE_UNUSED(targetNetId);
        TE_UNUSED(aim);
    }
    virtual void onCastRejected(u32 skillId, CastReject why) {
        TE_UNUSED(skillId);
        TE_UNUSED(why);
    }
    // Moi muc tieu trung (ca khi nguoi khac cast: casterNetId != minh)
    virtual void onHit(u32 casterNetId, u32 targetNetId, i32 damage, u32 skillId) {
        TE_UNUSED(casterNetId);
        TE_UNUSED(targetNetId);
        TE_UNUSED(damage);
        TE_UNUSED(skillId);
    }
};

struct CombatStats {
    u32 casts = 0, rejectedLocal = 0, rejectedServer = 0, timeouts = 0;
    u32 hits = 0, hitsTaken = 0, kills = 0;
    i64 damageDealt = 0, damageTaken = 0;
    u32 target = 0;
    u32 pending = 0;
    u32 lastResultMs = 0; // tre cast -> ket qua
};

class CombatClient {
public:
    CombatClient() = default;
    TE_NONCOPYABLE(CombatClient);

    TE_API void init(MmoClient& mmo, const SkillTable& table, ICombatListener* listener = nullptr);
    TE_API void shutdown();
    bool isInitialized() const noexcept { return m_mmo != nullptr; }
    SkillTable& skills() noexcept { return m_skills; }
    const SkillTable& skills() const noexcept { return m_skills; }
    // Script nhan su kien: "combat:target"(netId), "combat:cast"(skillId, targetId), "combat:reject"(skillId, lyDo),
    // "combat:hit"(casterId, targetId, damage, skillId)
    void attachScript(script::ScriptSystem* s) noexcept { m_script = s; }

    TE_API void setTarget(u32 netId);
    u32 target() const noexcept { return m_target; }
    void clearTarget() { setTarget(0); }
    // Muc tieu ke tiep theo khoang cach tu ownPos (bo qua minh, bo muc tieu hien tai), trong maxRange. 0 = khong co.
    TE_API u32 cycleTarget(float3 ownPos, f32 maxRange = 40.0f);
    TE_API u32 nearestTarget(float3 ownPos, f32 maxRange = 40.0f) const;

    // Cast: kiem tra zone/cooldown/muc tieu/tam (theo vi tri server cua minh) roi gui. None = da gui.
    TE_API CastReject cast(u32 skillId, u64 nowMs);
    TE_API void onSkillResult(const proto::S2C_SkillResult& r, u64 nowMs);
    TE_API void update(u64 nowMs); // muc tieu bien mat -> bo; cast cho qua 2 s -> Timeout
    TE_API u32 cooldownLeftMs(u32 skillId, u64 nowMs) const noexcept;
    bool casting(u64 nowMs) const noexcept { return nowMs < m_castUntilMs; }
    const CombatStats& stats() const noexcept { return m_stats; }
    MmoClient* mmo() const noexcept { return m_mmo; }

private:
    struct Cooldown {
        u32 skillId = 0;
        u64 untilMs = 0;
    };
    struct Pending {
        u32 skillId = 0;
        u32 targetNetId = 0;
        u64 sentMs = 0;
    };
    void reject(u32 skillId, CastReject why);
    void emitHit(u32 caster, u32 target, i32 damage, u32 skillId);

    MmoClient* m_mmo = nullptr;
    ICombatListener* m_listener = nullptr;
    script::ScriptSystem* m_script = nullptr;
    SkillTable m_skills;
    Vector<Cooldown> m_cooldowns;
    Vector<Pending> m_pending;
    u32 m_target = 0;
    u64 m_castUntilMs = 0;
    CombatStats m_stats;
};

// Thu vien Luau cho game script (goi tu ScriptConfig::registerExtra, truoc sandbox):
//   te.net.state() -> "InZone"...; te.net.rtt() ms; te.net.ownId(); te.net.entities() -> {{id,name,pos,hp,hpMax,kind,own,speed}};
//   te.net.position(id) -> vector|nil; te.net.name(id); te.net.hp(id) -> hp, hpMax; te.net.chat(text, [channel]); te.net.send(id, bytes)
//   te.combat.define({ {id=1, name=.., cooldownMs=.., range=.., castMs=.., baseDamage=.., vfxCast=.., vfxHit=.., anim=..}, ... })
//   te.combat.skills() -> bang; te.combat.cast(id) -> true | false, lyDo; te.combat.target()/setTarget(id)/cycleTarget([range])
//   te.combat.cooldown(id) -> ms con lai
struct LuauNetContext {
    MmoClient* mmo = nullptr;
    CombatClient* combat = nullptr;
};
TE_API void registerLuauNet(lua_State* L, LuauNetContext* ctx);
// Dung lam ScriptConfig::registerExtra (user = LuauNetContext*).
TE_API void registerLuauNetExtra(lua_State* L, void* user);

} // namespace te::framework
