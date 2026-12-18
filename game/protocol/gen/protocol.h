// Sinh tu tengine.tep boi tools/protocol/protogen.py - KHONG SUA TAY.
#pragma once
#include <te/net/protocol.h>

namespace te::proto {

enum class MoveFlags : u8 {
    None = 0,
    Running = 1,
    Jumping = 2,
    Mounted = 4,
};
inline const char* MoveFlagsName(MoveFlags v) noexcept {
    switch (v) {
    case MoveFlags::None: return "None";
    case MoveFlags::Running: return "Running";
    case MoveFlags::Jumping: return "Jumping";
    case MoveFlags::Mounted: return "Mounted";
    }
    return "?";
}

enum class EntityKind : u8 {
    Player = 0,
    Npc = 1,
    Monster = 2,
    Boss = 3,
    Pet = 4,
    Projectile = 5,
};
inline const char* EntityKindName(EntityKind v) noexcept {
    switch (v) {
    case EntityKind::Player: return "Player";
    case EntityKind::Npc: return "Npc";
    case EntityKind::Monster: return "Monster";
    case EntityKind::Boss: return "Boss";
    case EntityKind::Pet: return "Pet";
    case EntityKind::Projectile: return "Projectile";
    }
    return "?";
}

struct Vec3 {
    f32 x = 0;
    f32 y = 0;
    f32 z = 0;

    void write(net::ByteWriter& w) const {
        w.f32_(x);
        w.f32_(y);
        w.f32_(z);
    }
    bool read(net::ByteReader& r) {
        x = r.f32_();
        y = r.f32_();
        z = r.f32_();
        return r.ok();
    }
};

struct Ack {
    static constexpr u16 kId = 0x0001;
    static constexpr const char* kName = "Ack";
    u32 tick = 0;
    u16 ofId = 0;

    void write(net::ByteWriter& w) const {
        w.u32_(tick);
        w.u16_(ofId);
    }
    bool read(net::ByteReader& r) {
        tick = r.u32_();
        ofId = r.u16_();
        return r.ok();
    }
};

struct C2S_Login {
    static constexpr u16 kId = 0x0101;
    static constexpr const char* kName = "C2S_Login";
    net::ProtoString account;
    net::ProtoString token;
    u16 clientVersion = 0;

    void write(net::ByteWriter& w) const {
        account.write(w);
        token.write(w);
        w.u16_(clientVersion);
    }
    bool read(net::ByteReader& r) {
        if (!account.read(r)) return false;
        if (!token.read(r)) return false;
        clientVersion = r.u16_();
        return r.ok();
    }
};

struct C2S_EnterZone {
    static constexpr u16 kId = 0x0102;
    static constexpr const char* kName = "C2S_EnterZone";
    u32 zoneId = 0;
    u64 characterId = 0;

    void write(net::ByteWriter& w) const {
        w.u32_(zoneId);
        w.u64_(characterId);
    }
    bool read(net::ByteReader& r) {
        zoneId = r.u32_();
        characterId = r.u64_();
        return r.ok();
    }
};

struct C2S_MoveInput {
    static constexpr u16 kId = 0x0110;
    static constexpr const char* kName = "C2S_MoveInput";
    u32 tick = 0;
    Vec3 pos;
    f32 yaw = 0;
    u8 flags = 0;

    void write(net::ByteWriter& w) const {
        w.u32_(tick);
        pos.write(w);
        w.f32_(yaw);
        w.u8_(flags);
    }
    bool read(net::ByteReader& r) {
        tick = r.u32_();
        if (!pos.read(r)) return false;
        yaw = r.f32_();
        flags = r.u8_();
        return r.ok();
    }
};

struct C2S_CastSkill {
    static constexpr u16 kId = 0x0120;
    static constexpr const char* kName = "C2S_CastSkill";
    u32 tick = 0;
    u32 skillId = 0;
    u32 targetNetId = 0;
    Vec3 aim;

    void write(net::ByteWriter& w) const {
        w.u32_(tick);
        w.u32_(skillId);
        w.u32_(targetNetId);
        aim.write(w);
    }
    bool read(net::ByteReader& r) {
        tick = r.u32_();
        skillId = r.u32_();
        targetNetId = r.u32_();
        if (!aim.read(r)) return false;
        return r.ok();
    }
};

struct C2S_Chat {
    static constexpr u16 kId = 0x0130;
    static constexpr const char* kName = "C2S_Chat";
    u8 channel = 0;
    net::ProtoString text;

    void write(net::ByteWriter& w) const {
        w.u8_(channel);
        text.write(w);
    }
    bool read(net::ByteReader& r) {
        channel = r.u8_();
        if (!text.read(r)) return false;
        return r.ok();
    }
};

struct S2C_LoginResult {
    static constexpr u16 kId = 0x0201;
    static constexpr const char* kName = "S2C_LoginResult";
    u8 result = 0;
    u64 characterId = 0;
    u32 serverTimeMs = 0;
    net::ProtoString message;

    void write(net::ByteWriter& w) const {
        w.u8_(result);
        w.u64_(characterId);
        w.u32_(serverTimeMs);
        message.write(w);
    }
    bool read(net::ByteReader& r) {
        result = r.u8_();
        characterId = r.u64_();
        serverTimeMs = r.u32_();
        if (!message.read(r)) return false;
        return r.ok();
    }
};

struct S2C_ZoneReady {
    static constexpr u16 kId = 0x0202;
    static constexpr const char* kName = "S2C_ZoneReady";
    u32 zoneId = 0;
    u32 ownNetId = 0;
    Vec3 spawnPos;
    f32 spawnYaw = 0;

    void write(net::ByteWriter& w) const {
        w.u32_(zoneId);
        w.u32_(ownNetId);
        spawnPos.write(w);
        w.f32_(spawnYaw);
    }
    bool read(net::ByteReader& r) {
        zoneId = r.u32_();
        ownNetId = r.u32_();
        if (!spawnPos.read(r)) return false;
        spawnYaw = r.f32_();
        return r.ok();
    }
};

struct EntityState {
    u32 netId = 0;
    Vec3 pos;
    f32 yaw = 0;
    u16 anim = 0;
    u8 flags = 0;
    i32 hp = 0;

    void write(net::ByteWriter& w) const {
        w.u32_(netId);
        pos.write(w);
        w.f32_(yaw);
        w.u16_(anim);
        w.u8_(flags);
        w.i32_(hp);
    }
    bool read(net::ByteReader& r) {
        netId = r.u32_();
        if (!pos.read(r)) return false;
        yaw = r.f32_();
        anim = r.u16_();
        flags = r.u8_();
        hp = r.i32_();
        return r.ok();
    }
};

struct EntitySpawn {
    u32 netId = 0;
    u8 kind = 0;
    u32 templateId = 0;
    net::ProtoString name;
    Vec3 pos;
    f32 yaw = 0;
    i32 hp = 0;
    i32 hpMax = 0;

    void write(net::ByteWriter& w) const {
        w.u32_(netId);
        w.u8_(kind);
        w.u32_(templateId);
        name.write(w);
        pos.write(w);
        w.f32_(yaw);
        w.i32_(hp);
        w.i32_(hpMax);
    }
    bool read(net::ByteReader& r) {
        netId = r.u32_();
        kind = r.u8_();
        templateId = r.u32_();
        if (!name.read(r)) return false;
        if (!pos.read(r)) return false;
        yaw = r.f32_();
        hp = r.i32_();
        hpMax = r.i32_();
        return r.ok();
    }
};

struct S2C_Snapshot {
    static constexpr u16 kId = 0x0210;
    static constexpr const char* kName = "S2C_Snapshot";
    u32 tick = 0;
    u32 ackInputTick = 0;
    Vector<EntityState> entities;
    Vector<u32> removed;

    void write(net::ByteWriter& w) const {
        w.u32_(tick);
        w.u32_(ackInputTick);
        w.count_(entities.size());
        for (usize i = 0; i < entities.size() && i < 0xFFFF; ++i) {
            entities[i].write(w);
        }
        w.count_(removed.size());
        for (usize i = 0; i < removed.size() && i < 0xFFFF; ++i) {
            w.u32_(removed[i]);
        }
    }
    bool read(net::ByteReader& r) {
        tick = r.u32_();
        ackInputTick = r.u32_();
        {
            const usize n = r.count_();
            if (!r.ok()) return false;
            entities.clear();
            entities.resize(n);
            for (usize i = 0; i < n; ++i) {
                if (!entities[i].read(r)) return false;
            }
        }
        {
            const usize n = r.count_();
            if (!r.ok()) return false;
            removed.clear();
            removed.resize(n);
            for (usize i = 0; i < n; ++i) {
                removed[i] = r.u32_();
            }
        }
        return r.ok();
    }
};

struct S2C_EntitySpawn {
    static constexpr u16 kId = 0x0211;
    static constexpr const char* kName = "S2C_EntitySpawn";
    u32 tick = 0;
    Vector<EntitySpawn> entities;

    void write(net::ByteWriter& w) const {
        w.u32_(tick);
        w.count_(entities.size());
        for (usize i = 0; i < entities.size() && i < 0xFFFF; ++i) {
            entities[i].write(w);
        }
    }
    bool read(net::ByteReader& r) {
        tick = r.u32_();
        {
            const usize n = r.count_();
            if (!r.ok()) return false;
            entities.clear();
            entities.resize(n);
            for (usize i = 0; i < n; ++i) {
                if (!entities[i].read(r)) return false;
            }
        }
        return r.ok();
    }
};

struct S2C_SkillResult {
    static constexpr u16 kId = 0x0220;
    static constexpr const char* kName = "S2C_SkillResult";
    u32 tick = 0;
    u32 casterNetId = 0;
    u32 skillId = 0;
    u8 result = 0;
    Vector<u32> hitNetIds;
    Vector<i32> damage;

    void write(net::ByteWriter& w) const {
        w.u32_(tick);
        w.u32_(casterNetId);
        w.u32_(skillId);
        w.u8_(result);
        w.count_(hitNetIds.size());
        for (usize i = 0; i < hitNetIds.size() && i < 0xFFFF; ++i) {
            w.u32_(hitNetIds[i]);
        }
        w.count_(damage.size());
        for (usize i = 0; i < damage.size() && i < 0xFFFF; ++i) {
            w.i32_(damage[i]);
        }
    }
    bool read(net::ByteReader& r) {
        tick = r.u32_();
        casterNetId = r.u32_();
        skillId = r.u32_();
        result = r.u8_();
        {
            const usize n = r.count_();
            if (!r.ok()) return false;
            hitNetIds.clear();
            hitNetIds.resize(n);
            for (usize i = 0; i < n; ++i) {
                hitNetIds[i] = r.u32_();
            }
        }
        {
            const usize n = r.count_();
            if (!r.ok()) return false;
            damage.clear();
            damage.resize(n);
            for (usize i = 0; i < n; ++i) {
                damage[i] = r.i32_();
            }
        }
        return r.ok();
    }
};

struct S2C_Chat {
    static constexpr u16 kId = 0x0230;
    static constexpr const char* kName = "S2C_Chat";
    u8 channel = 0;
    net::ProtoString from;
    net::ProtoString text;

    void write(net::ByteWriter& w) const {
        w.u8_(channel);
        from.write(w);
        text.write(w);
    }
    bool read(net::ByteReader& r) {
        channel = r.u8_();
        if (!from.read(r)) return false;
        if (!text.read(r)) return false;
        return r.ok();
    }
};

inline const char* messageName(u16 id) noexcept {
    switch (id) {
    case 0x0001: return "Ack";
    case 0x0101: return "C2S_Login";
    case 0x0102: return "C2S_EnterZone";
    case 0x0110: return "C2S_MoveInput";
    case 0x0120: return "C2S_CastSkill";
    case 0x0130: return "C2S_Chat";
    case 0x0201: return "S2C_LoginResult";
    case 0x0202: return "S2C_ZoneReady";
    case 0x0210: return "S2C_Snapshot";
    case 0x0211: return "S2C_EntitySpawn";
    case 0x0220: return "S2C_SkillResult";
    case 0x0230: return "S2C_Chat";
    default: return nullptr;
    }
}
inline constexpr u32 kMessageCount = 12;

} // namespace te::proto
