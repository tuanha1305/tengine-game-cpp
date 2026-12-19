-- Combat loop phia client bang Luau + data (roadmap 71). Chay khi viewer --server (te.net/te.combat do framework dang ky).
-- Data: bang ky nang (id, cooldown, tam, VFX). Logic: framework CombatClient kiem tra cooldown/tam, gui C2S_CastSkill,
-- server tra S2C_SkillResult -> su kien "combat:hit"/"combat:reject"; script phat VFX, log, chat.
-- Su kien: combat:cast(skillId, targetId) | combat:hit(casterId, targetId, damage, skillId) | combat:reject(skillId, lyDo)
--          combat:target(netId) | net:stage(ten) | net:chat(from, text, channel) | net:spawn/despawn(netId)

local skills = {
    { id = 1, name = "Kiem Khi", cooldownMs = 1000, range = 15, castMs = 0,   baseDamage = 10, vfxCast = "vfx/swordqi", vfxHit = "vfx/swordqi" },
    { id = 2, name = "Hoa Cau",  cooldownMs = 3000, range = 15, castMs = 300, baseDamage = 10, vfxCast = "vfx/hoacau",  vfxHit = "vfx/shockwave" },
    { id = 3, name = "Loi Kich", cooldownMs = 6000, range = 12, castMs = 500, baseDamage = 10, vfxCast = "vfx/lingqi",  vfxHit = "vfx/shockwave" },
}
local byId = {}
for _, s in ipairs(skills) do byId[s.id] = s end

if te.combat then
    te.log(string.format("combat: dinh nghia %d ky nang", te.combat.define(skills)))
end

local castFx = {} -- skillId -> vfx id dang phat tai nguoi cast

local function spawnAt(name, pos, yaw, scale, life)
    if not (te.vfx and name and name ~= "" and pos) then return nil end
    local id = te.vfx.spawn(name, pos, yaw or 0, scale or 1)
    if id and life then
        te.schedule(life, function() te.vfx.stop(id) end)
    end
    return id
end

te.on("combat:cast", function(skillId, targetId)
    local s = byId[skillId]
    local me = te.net and te.net.ownId() or 0
    local p = te.world.player()
    local pos = p and te.world.position(p) or (te.net and te.net.position(me))
    if s and pos then
        if castFx[skillId] then te.vfx.stop(castFx[skillId]) end
        local yaw = p and te.world.yaw(p) or 0
        if s.vfxCast == "vfx/hoacau" then
            -- qua cau bay tu nguc nguoi cast toi muc tieu (node aim + dyn speed theo khoang cach; xem vfx/hoacau.xml)
            local id = spawnAt(s.vfxCast, pos + vector.create(0, 1.2, 0), yaw, 1.0)
            local tp = targetId and te.net and te.net.position(targetId)
            if id and tp then te.vfx.target(id, tp + vector.create(0, 1.0, 0)) end
            castFx[skillId] = nil -- tu ket thuc (khong lap)
        else
            castFx[skillId] = spawnAt(s.vfxCast, pos + vector.create(0, 0.1, 0), yaw, 0.8, 0.6)
        end
    end
end)

te.on("combat:hit", function(casterId, targetId, damage, skillId)
    local s = byId[skillId]
    local pos = te.net and te.net.position(targetId)
    local me = te.net and te.net.ownId() or 0
    if targetId == me then
        local p = te.world.player()
        pos = p and te.world.position(p) or pos
    end
    if s and pos then spawnAt(s.vfxHit, pos + vector.create(0, 1.0, 0), 0, 0.6, 0.8) end
    local hp, hpMax = 0, 0
    if te.net then hp, hpMax = te.net.hp(targetId) end
    te.log(string.format("combat: #%d %s #%d -%d (%s) hp %s/%s", casterId, casterId == me and "danh" or "danh",
        targetId, damage, s and s.name or tostring(skillId), tostring(hp), tostring(hpMax)))
end)

te.on("combat:reject", function(skillId, why)
    local s = byId[skillId]
    te.warn(string.format("combat: %s bi tu choi (ma %d)", s and s.name or tostring(skillId), why))
end)

te.on("combat:target", function(netId)
    if netId > 0 and te.net then
        te.log(string.format("combat: muc tieu #%d %s", netId, tostring(te.net.name(netId))))
    end
end)

te.on("net:stage", function(stage)
    te.log("net: " .. stage)
    if stage == "InZone" and te.net then
        te.schedule(1.0, function() te.net.chat("xin chao tu Luau", 0) end)
    end
end)

te.on("net:chat", function(from, text, channel)
    te.log(string.format("chat[%d] %s: %s", channel, from, text))
end)
