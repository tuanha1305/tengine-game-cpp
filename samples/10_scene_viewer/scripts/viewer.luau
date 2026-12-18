-- Script demo cua sample 10 (cook: te_cooker --script samples/10_scene_viewer/scripts -> asset "scripts/viewer";
-- hoac chay truc tiep: sample_10_scene_viewer --script samples/10_scene_viewer/scripts/viewer.luau, sua file = nap lai).
-- API (te.log/warn noi chuoi cac doi so, dung string.format): te.log/warn/time/dt/on/schedule/every/cancel, te.cvar.get/set, te.world.*, te.audio.setBus/bus.

local tourStep = 0
local tour = {
    vector.create(-215, 51, 120),
    vector.create(-229, 51, 132),
    vector.create(-240, 51, 118),
}

te.on("zone", function()
    te.log(string.format("zone san sang: %d entity, nguoi choi %s", te.world.count(), tostring(te.world.player())))
    -- nhac nen nho lai mot chut khi dang xem
    if te.audio then
        te.audio.setBus("bgm", 0.4)
    end
end)

-- moi 6 s: cho nguoi choi di toi diem tiep theo trong tour (chi khi zone co navmesh + nguoi choi)
te.every(6, function()
    local p = te.world.player()
    if not p then
        return
    end
    tourStep = tourStep % #tour + 1
    local target = tour[tourStep]
    if te.world.moveTo(p, target) then
        te.log(string.format("tour %d/%d -> (%.0f, %.0f, %.0f)", tourStep, #tour, target.x, target.y, target.z))
    else
        te.warn(string.format("tour %d: khong tim duoc duong", tourStep))
    end
end)

-- sau 2 s: liet ke vai NPC gan nguoi choi
te.schedule(2, function()
    local p = te.world.player()
    if not p then
        return
    end
    local pos = te.world.position(p)
    te.log(string.format("nguoi choi tai (%.1f, %.1f, %.1f), toc do %.1f m/s", pos.x, pos.y, pos.z, te.world.speed(p)))
end)

local accum = 0
te.on("update", function(dt)
    accum += dt
    if accum >= 30 then
        accum = 0
        te.log(string.format("script song %.0f s, r.debugView = %d", te.time(), te.cvar.get("r.debugView")))
    end
end)
