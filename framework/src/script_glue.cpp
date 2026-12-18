// Thu vien Luau te.net / te.combat (framework/combat.h). Dang ky truoc sandbox qua ScriptConfig::registerExtra.
#include <te/framework/combat.h>

#include <te/core/log.h>

#include <lua.h>
#include <lualib.h>

#include <cstring>

namespace te::framework {

namespace {

LuauNetContext* ctx(lua_State* L) { return static_cast<LuauNetContext*>(lua_touserdata(L, lua_upvalueindex(1))); }
MmoClient* mmoOf(lua_State* L) {
    LuauNetContext* c = ctx(L);
    return c ? c->mmo : nullptr;
}
CombatClient* combatOf(lua_State* L) {
    LuauNetContext* c = ctx(L);
    return c ? c->combat : nullptr;
}

// --- te.net ---
int l_netState(lua_State* L) {
    MmoClient* m = mmoOf(L);
    lua_pushstring(L, m ? mmoStageName(m->stage()) : "Idle");
    return 1;
}
int l_netRtt(lua_State* L) {
    MmoClient* m = mmoOf(L);
    lua_pushunsigned(L, m ? m->stats().rttMs : 0u);
    return 1;
}
int l_netOwnId(lua_State* L) {
    MmoClient* m = mmoOf(L);
    lua_pushunsigned(L, m ? m->ownNetId() : 0u);
    return 1;
}
void pushEntity(lua_State* L, const ReplicatedEntity& e) {
    lua_createtable(L, 0, 8);
    lua_pushunsigned(L, e.netId);
    lua_setfield(L, -2, "id");
    lua_pushstring(L, e.name);
    lua_setfield(L, -2, "name");
    lua_pushvector(L, e.pos.x, e.pos.y, e.pos.z);
    lua_setfield(L, -2, "pos");
    lua_pushinteger(L, e.hp);
    lua_setfield(L, -2, "hp");
    lua_pushinteger(L, e.hpMax);
    lua_setfield(L, -2, "hpMax");
    lua_pushunsigned(L, e.kind);
    lua_setfield(L, -2, "kind");
    lua_pushboolean(L, e.own ? 1 : 0);
    lua_setfield(L, -2, "own");
    lua_pushnumber(L, static_cast<f64>(e.speed));
    lua_setfield(L, -2, "speed");
    lua_pushnumber(L, static_cast<f64>(e.yaw));
    lua_setfield(L, -2, "yaw");
}
int l_netEntities(lua_State* L) {
    MmoClient* m = mmoOf(L);
    lua_createtable(L, m ? static_cast<int>(m->replication().count()) : 0, 0);
    if (!m) return 1;
    int n = 0;
    m->replication().forEach([&](ReplicatedEntity& e) {
        pushEntity(L, e);
        lua_rawseti(L, -2, ++n);
    });
    return 1;
}
int l_netPosition(lua_State* L) {
    MmoClient* m = mmoOf(L);
    const ReplicatedEntity* e = m ? m->replication().find(luaL_checkunsigned(L, 1)) : nullptr;
    if (!e) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushvector(L, e->pos.x, e->pos.y, e->pos.z);
    return 1;
}
int l_netName(lua_State* L) {
    MmoClient* m = mmoOf(L);
    const ReplicatedEntity* e = m ? m->replication().find(luaL_checkunsigned(L, 1)) : nullptr;
    if (!e) lua_pushnil(L);
    else lua_pushstring(L, e->name);
    return 1;
}
int l_netHp(lua_State* L) {
    MmoClient* m = mmoOf(L);
    const ReplicatedEntity* e = m ? m->replication().find(luaL_checkunsigned(L, 1)) : nullptr;
    if (!e) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, e->hp);
    lua_pushinteger(L, e->hpMax);
    return 2;
}
int l_netEntity(lua_State* L) {
    MmoClient* m = mmoOf(L);
    const ReplicatedEntity* e = m ? m->replication().find(luaL_checkunsigned(L, 1)) : nullptr;
    if (!e) lua_pushnil(L);
    else pushEntity(L, *e);
    return 1;
}
int l_netChat(lua_State* L) {
    MmoClient* m = mmoOf(L);
    const char* text = luaL_checkstring(L, 1);
    const u8 channel = static_cast<u8>(luaL_optunsigned(L, 2, 0));
    lua_pushboolean(L, m && m->sendChat(channel, text) ? 1 : 0);
    return 1;
}
int l_netSend(lua_State* L) {
    MmoClient* m = mmoOf(L);
    const u16 id = static_cast<u16>(luaL_checkunsigned(L, 1));
    size_t len = 0;
    const char* bytes = nullptr;
    if (lua_isbuffer(L, 2)) bytes = static_cast<const char*>(lua_tobuffer(L, 2, &len));
    else bytes = luaL_checklstring(L, 2, &len);
    lua_pushboolean(L, m && m->send(id, Span<const u8>(reinterpret_cast<const u8*>(bytes), len)) ? 1 : 0);
    return 1;
}

// --- te.combat ---
int l_combatDefine(lua_State* L) {
    CombatClient* c = combatOf(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    if (!c) {
        lua_pushunsigned(L, 0);
        return 1;
    }
    const int n = lua_objlen(L, 1);
    u32 added = 0;
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 1, i);
        if (lua_istable(L, -1)) {
            SkillDef d;
            auto num = [&](const char* key, f64 def) {
                lua_getfield(L, -1, key);
                const f64 v = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : def;
                lua_pop(L, 1);
                return v;
            };
            auto str = [&](const char* key, char* out, usize cap) {
                lua_getfield(L, -1, key);
                if (lua_isstring(L, -1)) {
                    std::strncpy(out, lua_tostring(L, -1), cap - 1);
                    out[cap - 1] = '\0';
                }
                lua_pop(L, 1);
            };
            d.id = static_cast<u32>(num("id", 0));
            str("name", d.name, SkillDef::kNameMax);
            d.cooldownMs = static_cast<u32>(num("cooldownMs", 1000));
            d.range = static_cast<f32>(num("range", 15.0));
            d.castMs = static_cast<u32>(num("castMs", 0));
            d.baseDamage = static_cast<i32>(num("baseDamage", 10));
            d.anim = static_cast<u16>(num("anim", 0));
            str("vfxCast", d.vfxCast, SkillDef::kNameMax);
            str("vfxHit", d.vfxHit, SkillDef::kNameMax);
            if (d.id) {
                c->skills().set(d);
                ++added;
            }
        }
        lua_pop(L, 1);
    }
    lua_pushunsigned(L, added);
    return 1;
}
void pushSkill(lua_State* L, const SkillDef& d) {
    lua_createtable(L, 0, 9);
    lua_pushunsigned(L, d.id);
    lua_setfield(L, -2, "id");
    lua_pushstring(L, d.name);
    lua_setfield(L, -2, "name");
    lua_pushunsigned(L, d.cooldownMs);
    lua_setfield(L, -2, "cooldownMs");
    lua_pushnumber(L, static_cast<f64>(d.range));
    lua_setfield(L, -2, "range");
    lua_pushunsigned(L, d.castMs);
    lua_setfield(L, -2, "castMs");
    lua_pushinteger(L, d.baseDamage);
    lua_setfield(L, -2, "baseDamage");
    lua_pushstring(L, d.vfxCast);
    lua_setfield(L, -2, "vfxCast");
    lua_pushstring(L, d.vfxHit);
    lua_setfield(L, -2, "vfxHit");
    lua_pushunsigned(L, d.anim);
    lua_setfield(L, -2, "anim");
}
int l_combatSkills(lua_State* L) {
    CombatClient* c = combatOf(L);
    lua_createtable(L, c ? static_cast<int>(c->skills().skills.size()) : 0, 0);
    if (!c) return 1;
    int n = 0;
    for (const SkillDef& d : c->skills().skills) {
        pushSkill(L, d);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}
int l_combatSkill(lua_State* L) {
    CombatClient* c = combatOf(L);
    const SkillDef* d = c ? c->skills().find(luaL_checkunsigned(L, 1)) : nullptr;
    if (!d) lua_pushnil(L);
    else pushSkill(L, *d);
    return 1;
}
int l_combatCast(lua_State* L) {
    CombatClient* c = combatOf(L);
    const u32 id = luaL_checkunsigned(L, 1);
    const CastReject r = c ? c->cast(id, net::nowMs()) : CastReject::NotInZone;
    lua_pushboolean(L, r == CastReject::None ? 1 : 0);
    lua_pushstring(L, castRejectName(r));
    return 2;
}
int l_combatTarget(lua_State* L) {
    CombatClient* c = combatOf(L);
    lua_pushunsigned(L, c ? c->target() : 0u);
    return 1;
}
int l_combatSetTarget(lua_State* L) {
    CombatClient* c = combatOf(L);
    if (c) c->setTarget(luaL_optunsigned(L, 1, 0));
    return 0;
}
int l_combatCycleTarget(lua_State* L) {
    CombatClient* c = combatOf(L);
    const f32 range = static_cast<f32>(luaL_optnumber(L, 1, 40.0));
    u32 id = 0;
    if (c && c->mmo()) {
        const ReplicatedEntity* own = c->mmo()->replication().own();
        if (own) id = c->cycleTarget(own->pos, range);
    }
    lua_pushunsigned(L, id);
    return 1;
}
int l_combatCooldown(lua_State* L) {
    CombatClient* c = combatOf(L);
    lua_pushunsigned(L, c ? c->cooldownLeftMs(luaL_checkunsigned(L, 1), net::nowMs()) : 0u);
    return 1;
}

struct Fn {
    const char* name;
    lua_CFunction fn;
};
void registerLib(lua_State* L, const char* name, const Fn* fns, LuauNetContext* ctxPtr) {
    lua_createtable(L, 0, 12);
    for (const Fn* f = fns; f->name; ++f) {
        lua_pushlightuserdata(L, ctxPtr);
        lua_pushcclosure(L, f->fn, f->name, 1);
        lua_setfield(L, -2, f->name);
    }
    lua_setfield(L, -2, name); // te[name] = lib
}

} // namespace

void registerLuauNet(lua_State* L, LuauNetContext* c) {
    static const Fn netFns[] = {{"state", l_netState},       {"rtt", l_netRtt},   {"ownId", l_netOwnId}, {"entities", l_netEntities},
                                {"entity", l_netEntity},     {"position", l_netPosition}, {"name", l_netName}, {"hp", l_netHp},
                                {"chat", l_netChat},         {"send", l_netSend}, {nullptr, nullptr}};
    static const Fn combatFns[] = {{"define", l_combatDefine},   {"skills", l_combatSkills},     {"skill", l_combatSkill},
                                   {"cast", l_combatCast},       {"target", l_combatTarget},     {"setTarget", l_combatSetTarget},
                                   {"cycleTarget", l_combatCycleTarget}, {"cooldown", l_combatCooldown}, {nullptr, nullptr}};
    lua_getglobal(L, "te");
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_createtable(L, 0, 2);
        lua_setglobal(L, "te");
        lua_getglobal(L, "te");
    }
    registerLib(L, "net", netFns, c);
    registerLib(L, "combat", combatFns, c);
    lua_pop(L, 1);
}

void registerLuauNetExtra(lua_State* L, void* user) { registerLuauNet(L, static_cast<LuauNetContext*>(user)); }

} // namespace te::framework
