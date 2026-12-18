-- Sinh tu tengine.tep boi tools/protocol/protogen.py - KHONG SUA TAY.
-- Cung dinh dang voi te/net/protocol.h (LE; string/bytes [u16 len]; mang [u16 count]). u64/i64 -> number (<= 2^53).
--!strict
local P = {}

local function readu64(b: buffer, o: number): number
    return buffer.readu32(b, o) + buffer.readu32(b, o + 4) * 4294967296
end
local function writeu64(b: buffer, o: number, v: number)
    local hi = math.floor(v / 4294967296)
    buffer.writeu32(b, o, v - hi * 4294967296)
    buffer.writeu32(b, o + 4, hi)
end
local function readi64(b: buffer, o: number): number
    return buffer.readu32(b, o) + buffer.readi32(b, o + 4) * 4294967296
end
local function writei64(b: buffer, o: number, v: number)
    local hi = math.floor(v / 4294967296)
    buffer.writeu32(b, o, v - hi * 4294967296)
    buffer.writei32(b, o + 4, hi)
end
local function readstr(b: buffer, o: number): (string, number)
    local n = buffer.readu16(b, o)
    return buffer.readstring(b, o + 2, n), o + 2 + n
end
local function writestr(b: buffer, o: number, s: string): number
    local n = math.min(#s, 65535)
    buffer.writeu16(b, o, n)
    buffer.writestring(b, o + 2, s, n)
    return o + 2 + n
end

P.MoveFlags = {
    None = 0,
    Running = 1,
    Jumping = 2,
    Mounted = 4,
}
P.MoveFlagsName = {
    [0] = "None",
    [1] = "Running",
    [2] = "Jumping",
    [4] = "Mounted",
}

P.EntityKind = {
    Player = 0,
    Npc = 1,
    Monster = 2,
    Boss = 3,
    Pet = 4,
    Projectile = 5,
}
P.EntityKindName = {
    [0] = "Player",
    [1] = "Npc",
    [2] = "Monster",
    [3] = "Boss",
    [4] = "Pet",
    [5] = "Projectile",
}

P.Vec3 = {}
P.Vec3.name = "Vec3"
function P.Vec3.size(t: any): number
    local n = 0
    n = n + 4
    n = n + 4
    n = n + 4
    return n
end
function P.Vec3.writeAt(b: buffer, o: number, t: any): number
    buffer.writef32(b, o, t.x or 0); o += 4
    buffer.writef32(b, o, t.y or 0); o += 4
    buffer.writef32(b, o, t.z or 0); o += 4
    return o
end
function P.Vec3.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.x = buffer.readf32(b, o); o += 4
    t.y = buffer.readf32(b, o); o += 4
    t.z = buffer.readf32(b, o); o += 4
    return t, o
end
function P.Vec3.encode(t: any): buffer
    local b = buffer.create(P.Vec3.size(t))
    P.Vec3.writeAt(b, 0, t)
    return b
end
function P.Vec3.decode(b: buffer, o: number?): any
    local t = P.Vec3.readAt(b, o or 0)
    return t
end

P.Ack = {}
P.Ack.id = 0x0001
P.Ack.name = "Ack"
function P.Ack.size(t: any): number
    local n = 0
    n = n + 4
    n = n + 2
    return n
end
function P.Ack.writeAt(b: buffer, o: number, t: any): number
    buffer.writeu32(b, o, t.tick or 0); o += 4
    buffer.writeu16(b, o, t.ofId or 0); o += 2
    return o
end
function P.Ack.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.tick = buffer.readu32(b, o); o += 4
    t.ofId = buffer.readu16(b, o); o += 2
    return t, o
end
function P.Ack.encode(t: any): buffer
    local b = buffer.create(P.Ack.size(t))
    P.Ack.writeAt(b, 0, t)
    return b
end
function P.Ack.decode(b: buffer, o: number?): any
    local t = P.Ack.readAt(b, o or 0)
    return t
end

P.C2S_Login = {}
P.C2S_Login.id = 0x0101
P.C2S_Login.name = "C2S_Login"
function P.C2S_Login.size(t: any): number
    local n = 0
    n = n + 2 + math.min(#(t.account or ""), 65535)
    n = n + 2 + math.min(#(t.token or ""), 65535)
    n = n + 2
    return n
end
function P.C2S_Login.writeAt(b: buffer, o: number, t: any): number
    o = writestr(b, o, t.account or "")
    o = writestr(b, o, t.token or "")
    buffer.writeu16(b, o, t.clientVersion or 0); o += 2
    return o
end
function P.C2S_Login.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.account, o = readstr(b, o)
    t.token, o = readstr(b, o)
    t.clientVersion = buffer.readu16(b, o); o += 2
    return t, o
end
function P.C2S_Login.encode(t: any): buffer
    local b = buffer.create(P.C2S_Login.size(t))
    P.C2S_Login.writeAt(b, 0, t)
    return b
end
function P.C2S_Login.decode(b: buffer, o: number?): any
    local t = P.C2S_Login.readAt(b, o or 0)
    return t
end

P.C2S_EnterZone = {}
P.C2S_EnterZone.id = 0x0102
P.C2S_EnterZone.name = "C2S_EnterZone"
function P.C2S_EnterZone.size(t: any): number
    local n = 0
    n = n + 4
    n = n + 8
    return n
end
function P.C2S_EnterZone.writeAt(b: buffer, o: number, t: any): number
    buffer.writeu32(b, o, t.zoneId or 0); o += 4
    writeu64(b, o, t.characterId or 0); o += 8
    return o
end
function P.C2S_EnterZone.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.zoneId = buffer.readu32(b, o); o += 4
    t.characterId = readu64(b, o); o += 8
    return t, o
end
function P.C2S_EnterZone.encode(t: any): buffer
    local b = buffer.create(P.C2S_EnterZone.size(t))
    P.C2S_EnterZone.writeAt(b, 0, t)
    return b
end
function P.C2S_EnterZone.decode(b: buffer, o: number?): any
    local t = P.C2S_EnterZone.readAt(b, o or 0)
    return t
end

P.C2S_MoveInput = {}
P.C2S_MoveInput.id = 0x0110
P.C2S_MoveInput.name = "C2S_MoveInput"
function P.C2S_MoveInput.size(t: any): number
    local n = 0
    n = n + 4
    n = n + P.Vec3.size(t.pos)
    n = n + 4
    n = n + 1
    return n
end
function P.C2S_MoveInput.writeAt(b: buffer, o: number, t: any): number
    buffer.writeu32(b, o, t.tick or 0); o += 4
    o = P.Vec3.writeAt(b, o, t.pos or {})
    buffer.writef32(b, o, t.yaw or 0); o += 4
    buffer.writeu8(b, o, t.flags or 0); o += 1
    return o
end
function P.C2S_MoveInput.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.tick = buffer.readu32(b, o); o += 4
    t.pos, o = P.Vec3.readAt(b, o)
    t.yaw = buffer.readf32(b, o); o += 4
    t.flags = buffer.readu8(b, o); o += 1
    return t, o
end
function P.C2S_MoveInput.encode(t: any): buffer
    local b = buffer.create(P.C2S_MoveInput.size(t))
    P.C2S_MoveInput.writeAt(b, 0, t)
    return b
end
function P.C2S_MoveInput.decode(b: buffer, o: number?): any
    local t = P.C2S_MoveInput.readAt(b, o or 0)
    return t
end

P.C2S_CastSkill = {}
P.C2S_CastSkill.id = 0x0120
P.C2S_CastSkill.name = "C2S_CastSkill"
function P.C2S_CastSkill.size(t: any): number
    local n = 0
    n = n + 4
    n = n + 4
    n = n + 4
    n = n + P.Vec3.size(t.aim)
    return n
end
function P.C2S_CastSkill.writeAt(b: buffer, o: number, t: any): number
    buffer.writeu32(b, o, t.tick or 0); o += 4
    buffer.writeu32(b, o, t.skillId or 0); o += 4
    buffer.writeu32(b, o, t.targetNetId or 0); o += 4
    o = P.Vec3.writeAt(b, o, t.aim or {})
    return o
end
function P.C2S_CastSkill.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.tick = buffer.readu32(b, o); o += 4
    t.skillId = buffer.readu32(b, o); o += 4
    t.targetNetId = buffer.readu32(b, o); o += 4
    t.aim, o = P.Vec3.readAt(b, o)
    return t, o
end
function P.C2S_CastSkill.encode(t: any): buffer
    local b = buffer.create(P.C2S_CastSkill.size(t))
    P.C2S_CastSkill.writeAt(b, 0, t)
    return b
end
function P.C2S_CastSkill.decode(b: buffer, o: number?): any
    local t = P.C2S_CastSkill.readAt(b, o or 0)
    return t
end

P.C2S_Chat = {}
P.C2S_Chat.id = 0x0130
P.C2S_Chat.name = "C2S_Chat"
function P.C2S_Chat.size(t: any): number
    local n = 0
    n = n + 1
    n = n + 2 + math.min(#(t.text or ""), 65535)
    return n
end
function P.C2S_Chat.writeAt(b: buffer, o: number, t: any): number
    buffer.writeu8(b, o, t.channel or 0); o += 1
    o = writestr(b, o, t.text or "")
    return o
end
function P.C2S_Chat.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.channel = buffer.readu8(b, o); o += 1
    t.text, o = readstr(b, o)
    return t, o
end
function P.C2S_Chat.encode(t: any): buffer
    local b = buffer.create(P.C2S_Chat.size(t))
    P.C2S_Chat.writeAt(b, 0, t)
    return b
end
function P.C2S_Chat.decode(b: buffer, o: number?): any
    local t = P.C2S_Chat.readAt(b, o or 0)
    return t
end

P.S2C_LoginResult = {}
P.S2C_LoginResult.id = 0x0201
P.S2C_LoginResult.name = "S2C_LoginResult"
function P.S2C_LoginResult.size(t: any): number
    local n = 0
    n = n + 1
    n = n + 8
    n = n + 4
    n = n + 2 + math.min(#(t.message or ""), 65535)
    return n
end
function P.S2C_LoginResult.writeAt(b: buffer, o: number, t: any): number
    buffer.writeu8(b, o, t.result or 0); o += 1
    writeu64(b, o, t.characterId or 0); o += 8
    buffer.writeu32(b, o, t.serverTimeMs or 0); o += 4
    o = writestr(b, o, t.message or "")
    return o
end
function P.S2C_LoginResult.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.result = buffer.readu8(b, o); o += 1
    t.characterId = readu64(b, o); o += 8
    t.serverTimeMs = buffer.readu32(b, o); o += 4
    t.message, o = readstr(b, o)
    return t, o
end
function P.S2C_LoginResult.encode(t: any): buffer
    local b = buffer.create(P.S2C_LoginResult.size(t))
    P.S2C_LoginResult.writeAt(b, 0, t)
    return b
end
function P.S2C_LoginResult.decode(b: buffer, o: number?): any
    local t = P.S2C_LoginResult.readAt(b, o or 0)
    return t
end

P.S2C_ZoneReady = {}
P.S2C_ZoneReady.id = 0x0202
P.S2C_ZoneReady.name = "S2C_ZoneReady"
function P.S2C_ZoneReady.size(t: any): number
    local n = 0
    n = n + 4
    n = n + 4
    n = n + P.Vec3.size(t.spawnPos)
    n = n + 4
    return n
end
function P.S2C_ZoneReady.writeAt(b: buffer, o: number, t: any): number
    buffer.writeu32(b, o, t.zoneId or 0); o += 4
    buffer.writeu32(b, o, t.ownNetId or 0); o += 4
    o = P.Vec3.writeAt(b, o, t.spawnPos or {})
    buffer.writef32(b, o, t.spawnYaw or 0); o += 4
    return o
end
function P.S2C_ZoneReady.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.zoneId = buffer.readu32(b, o); o += 4
    t.ownNetId = buffer.readu32(b, o); o += 4
    t.spawnPos, o = P.Vec3.readAt(b, o)
    t.spawnYaw = buffer.readf32(b, o); o += 4
    return t, o
end
function P.S2C_ZoneReady.encode(t: any): buffer
    local b = buffer.create(P.S2C_ZoneReady.size(t))
    P.S2C_ZoneReady.writeAt(b, 0, t)
    return b
end
function P.S2C_ZoneReady.decode(b: buffer, o: number?): any
    local t = P.S2C_ZoneReady.readAt(b, o or 0)
    return t
end

P.EntityState = {}
P.EntityState.name = "EntityState"
function P.EntityState.size(t: any): number
    local n = 0
    n = n + 4
    n = n + P.Vec3.size(t.pos)
    n = n + 4
    n = n + 2
    n = n + 1
    n = n + 4
    return n
end
function P.EntityState.writeAt(b: buffer, o: number, t: any): number
    buffer.writeu32(b, o, t.netId or 0); o += 4
    o = P.Vec3.writeAt(b, o, t.pos or {})
    buffer.writef32(b, o, t.yaw or 0); o += 4
    buffer.writeu16(b, o, t.anim or 0); o += 2
    buffer.writeu8(b, o, t.flags or 0); o += 1
    buffer.writei32(b, o, t.hp or 0); o += 4
    return o
end
function P.EntityState.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.netId = buffer.readu32(b, o); o += 4
    t.pos, o = P.Vec3.readAt(b, o)
    t.yaw = buffer.readf32(b, o); o += 4
    t.anim = buffer.readu16(b, o); o += 2
    t.flags = buffer.readu8(b, o); o += 1
    t.hp = buffer.readi32(b, o); o += 4
    return t, o
end
function P.EntityState.encode(t: any): buffer
    local b = buffer.create(P.EntityState.size(t))
    P.EntityState.writeAt(b, 0, t)
    return b
end
function P.EntityState.decode(b: buffer, o: number?): any
    local t = P.EntityState.readAt(b, o or 0)
    return t
end

P.EntitySpawn = {}
P.EntitySpawn.name = "EntitySpawn"
function P.EntitySpawn.size(t: any): number
    local n = 0
    n = n + 4
    n = n + 1
    n = n + 4
    n = n + 2 + math.min(#(t.name or ""), 65535)
    n = n + P.Vec3.size(t.pos)
    n = n + 4
    n = n + 4
    n = n + 4
    return n
end
function P.EntitySpawn.writeAt(b: buffer, o: number, t: any): number
    buffer.writeu32(b, o, t.netId or 0); o += 4
    buffer.writeu8(b, o, t.kind or 0); o += 1
    buffer.writeu32(b, o, t.templateId or 0); o += 4
    o = writestr(b, o, t.name or "")
    o = P.Vec3.writeAt(b, o, t.pos or {})
    buffer.writef32(b, o, t.yaw or 0); o += 4
    buffer.writei32(b, o, t.hp or 0); o += 4
    buffer.writei32(b, o, t.hpMax or 0); o += 4
    return o
end
function P.EntitySpawn.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.netId = buffer.readu32(b, o); o += 4
    t.kind = buffer.readu8(b, o); o += 1
    t.templateId = buffer.readu32(b, o); o += 4
    t.name, o = readstr(b, o)
    t.pos, o = P.Vec3.readAt(b, o)
    t.yaw = buffer.readf32(b, o); o += 4
    t.hp = buffer.readi32(b, o); o += 4
    t.hpMax = buffer.readi32(b, o); o += 4
    return t, o
end
function P.EntitySpawn.encode(t: any): buffer
    local b = buffer.create(P.EntitySpawn.size(t))
    P.EntitySpawn.writeAt(b, 0, t)
    return b
end
function P.EntitySpawn.decode(b: buffer, o: number?): any
    local t = P.EntitySpawn.readAt(b, o or 0)
    return t
end

P.S2C_Snapshot = {}
P.S2C_Snapshot.id = 0x0210
P.S2C_Snapshot.name = "S2C_Snapshot"
function P.S2C_Snapshot.size(t: any): number
    local n = 0
    n = n + 4
    n = n + 4
    n = n + 2
    for _, v in ipairs(t.entities or {}) do
        n = n + P.EntityState.size(v)
    end
    n = n + 2
    for _, v in ipairs(t.removed or {}) do
        n = n + 4
    end
    return n
end
function P.S2C_Snapshot.writeAt(b: buffer, o: number, t: any): number
    buffer.writeu32(b, o, t.tick or 0); o += 4
    buffer.writeu32(b, o, t.ackInputTick or 0); o += 4
    do
        local arr = t.entities or {}
        buffer.writeu16(b, o, #arr); o += 2
        for _, v in ipairs(arr) do
            o = P.EntityState.writeAt(b, o, v or {})
        end
    end
    do
        local arr = t.removed or {}
        buffer.writeu16(b, o, #arr); o += 2
        for _, v in ipairs(arr) do
            buffer.writeu32(b, o, v or 0); o += 4
        end
    end
    return o
end
function P.S2C_Snapshot.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.tick = buffer.readu32(b, o); o += 4
    t.ackInputTick = buffer.readu32(b, o); o += 4
    do
        local n = buffer.readu16(b, o); o += 2
        local arr = table.create(n)
        for i = 1, n do
            arr[i], o = P.EntityState.readAt(b, o)
        end
        t.entities = arr
    end
    do
        local n = buffer.readu16(b, o); o += 2
        local arr = table.create(n)
        for i = 1, n do
            arr[i] = buffer.readu32(b, o); o += 4
        end
        t.removed = arr
    end
    return t, o
end
function P.S2C_Snapshot.encode(t: any): buffer
    local b = buffer.create(P.S2C_Snapshot.size(t))
    P.S2C_Snapshot.writeAt(b, 0, t)
    return b
end
function P.S2C_Snapshot.decode(b: buffer, o: number?): any
    local t = P.S2C_Snapshot.readAt(b, o or 0)
    return t
end

P.S2C_EntitySpawn = {}
P.S2C_EntitySpawn.id = 0x0211
P.S2C_EntitySpawn.name = "S2C_EntitySpawn"
function P.S2C_EntitySpawn.size(t: any): number
    local n = 0
    n = n + 4
    n = n + 2
    for _, v in ipairs(t.entities or {}) do
        n = n + P.EntitySpawn.size(v)
    end
    return n
end
function P.S2C_EntitySpawn.writeAt(b: buffer, o: number, t: any): number
    buffer.writeu32(b, o, t.tick or 0); o += 4
    do
        local arr = t.entities or {}
        buffer.writeu16(b, o, #arr); o += 2
        for _, v in ipairs(arr) do
            o = P.EntitySpawn.writeAt(b, o, v or {})
        end
    end
    return o
end
function P.S2C_EntitySpawn.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.tick = buffer.readu32(b, o); o += 4
    do
        local n = buffer.readu16(b, o); o += 2
        local arr = table.create(n)
        for i = 1, n do
            arr[i], o = P.EntitySpawn.readAt(b, o)
        end
        t.entities = arr
    end
    return t, o
end
function P.S2C_EntitySpawn.encode(t: any): buffer
    local b = buffer.create(P.S2C_EntitySpawn.size(t))
    P.S2C_EntitySpawn.writeAt(b, 0, t)
    return b
end
function P.S2C_EntitySpawn.decode(b: buffer, o: number?): any
    local t = P.S2C_EntitySpawn.readAt(b, o or 0)
    return t
end

P.S2C_SkillResult = {}
P.S2C_SkillResult.id = 0x0220
P.S2C_SkillResult.name = "S2C_SkillResult"
function P.S2C_SkillResult.size(t: any): number
    local n = 0
    n = n + 4
    n = n + 4
    n = n + 4
    n = n + 1
    n = n + 2
    for _, v in ipairs(t.hitNetIds or {}) do
        n = n + 4
    end
    n = n + 2
    for _, v in ipairs(t.damage or {}) do
        n = n + 4
    end
    return n
end
function P.S2C_SkillResult.writeAt(b: buffer, o: number, t: any): number
    buffer.writeu32(b, o, t.tick or 0); o += 4
    buffer.writeu32(b, o, t.casterNetId or 0); o += 4
    buffer.writeu32(b, o, t.skillId or 0); o += 4
    buffer.writeu8(b, o, t.result or 0); o += 1
    do
        local arr = t.hitNetIds or {}
        buffer.writeu16(b, o, #arr); o += 2
        for _, v in ipairs(arr) do
            buffer.writeu32(b, o, v or 0); o += 4
        end
    end
    do
        local arr = t.damage or {}
        buffer.writeu16(b, o, #arr); o += 2
        for _, v in ipairs(arr) do
            buffer.writei32(b, o, v or 0); o += 4
        end
    end
    return o
end
function P.S2C_SkillResult.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.tick = buffer.readu32(b, o); o += 4
    t.casterNetId = buffer.readu32(b, o); o += 4
    t.skillId = buffer.readu32(b, o); o += 4
    t.result = buffer.readu8(b, o); o += 1
    do
        local n = buffer.readu16(b, o); o += 2
        local arr = table.create(n)
        for i = 1, n do
            arr[i] = buffer.readu32(b, o); o += 4
        end
        t.hitNetIds = arr
    end
    do
        local n = buffer.readu16(b, o); o += 2
        local arr = table.create(n)
        for i = 1, n do
            arr[i] = buffer.readi32(b, o); o += 4
        end
        t.damage = arr
    end
    return t, o
end
function P.S2C_SkillResult.encode(t: any): buffer
    local b = buffer.create(P.S2C_SkillResult.size(t))
    P.S2C_SkillResult.writeAt(b, 0, t)
    return b
end
function P.S2C_SkillResult.decode(b: buffer, o: number?): any
    local t = P.S2C_SkillResult.readAt(b, o or 0)
    return t
end

P.S2C_Chat = {}
P.S2C_Chat.id = 0x0230
P.S2C_Chat.name = "S2C_Chat"
function P.S2C_Chat.size(t: any): number
    local n = 0
    n = n + 1
    n = n + 2 + math.min(#(t.from or ""), 65535)
    n = n + 2 + math.min(#(t.text or ""), 65535)
    return n
end
function P.S2C_Chat.writeAt(b: buffer, o: number, t: any): number
    buffer.writeu8(b, o, t.channel or 0); o += 1
    o = writestr(b, o, t.from or "")
    o = writestr(b, o, t.text or "")
    return o
end
function P.S2C_Chat.readAt(b: buffer, o: number): (any, number)
    local t = {}
    t.channel = buffer.readu8(b, o); o += 1
    t.from, o = readstr(b, o)
    t.text, o = readstr(b, o)
    return t, o
end
function P.S2C_Chat.encode(t: any): buffer
    local b = buffer.create(P.S2C_Chat.size(t))
    P.S2C_Chat.writeAt(b, 0, t)
    return b
end
function P.S2C_Chat.decode(b: buffer, o: number?): any
    local t = P.S2C_Chat.readAt(b, o or 0)
    return t
end

P.byId = {
    [0x0001] = P.Ack,
    [0x0101] = P.C2S_Login,
    [0x0102] = P.C2S_EnterZone,
    [0x0110] = P.C2S_MoveInput,
    [0x0120] = P.C2S_CastSkill,
    [0x0130] = P.C2S_Chat,
    [0x0201] = P.S2C_LoginResult,
    [0x0202] = P.S2C_ZoneReady,
    [0x0210] = P.S2C_Snapshot,
    [0x0211] = P.S2C_EntitySpawn,
    [0x0220] = P.S2C_SkillResult,
    [0x0230] = P.S2C_Chat,
}
function P.nameOf(id: number): string?
    local m = P.byId[id]
    return if m then m.name else nil
end
-- [u16 id][payload] (tang app; session ma hoa them)
function P.encodeMessage(m: any, t: any): buffer
    local b = buffer.create(2 + m.size(t))
    buffer.writeu16(b, 0, m.id)
    m.writeAt(b, 2, t)
    return b
end
function P.decodeMessage(b: buffer): (string?, any)
    local m = P.byId[buffer.readu16(b, 0)]
    if not m then return nil, nil end
    local t = m.readAt(b, 2)
    return m.name, t
end

return P
