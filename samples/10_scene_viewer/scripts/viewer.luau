-- Script demo cua sample 10 (cook: te_cooker --script samples/10_scene_viewer/scripts -> asset "scripts/viewer";
-- hoac chay truc tiep: sample_10_scene_viewer --script samples/10_scene_viewer/scripts/viewer.luau, sua file = nap lai).
-- API (te.log/warn noi chuoi cac doi so, dung string.format): te.log/warn/time/dt/on/schedule/every/cancel,
-- te.cvar.get/set, te.world.*, te.audio.setBus/bus, te.ui.* (man hinh "ui/viewer" do ViewerApp mo; su kien ui:<Handler>).

local tourStep = 0
local tour = {
    vector.create(-215, 51, 120),
    vector.create(-229, 51, 132),
    vector.create(-240, 51, 118),
}
local screen = nil     -- man hinh ui/viewer: ViewerApp mo va dua handle qua su kien "zone"(screen)
local npcList = {}     -- index hang -> entity
local bgmOn = true
local tourOn = false

local function fmtDist(d)
    if d < 10 then return string.format("%.1f m", d) end
    return string.format("%.0f m", d)
end

local function refreshNpcs()
    if not screen then return end
    local p = te.world.player()
    local pos = p and te.world.position(p) or vector.create(0, 0, 0)
    local rows = {}
    npcList = {}
    -- engine sap theo khoang cach va cat con 12 NPC gan nhat (tranh vuot ngan sach script tren may yeu)
    for _, e in ipairs(te.world.npcs(pos, 12)) do
        local q = te.world.position(e)
        if q then
            table.insert(rows, { e = e, d = vector.magnitude(q - pos), name = te.world.name(e) or "?" })
        end
    end
    local items = {}
    for i, r in ipairs(rows) do
        npcList[i] = r.e
        items[i] = { name = r.name, dist = fmtDist(r.d) }
    end
    te.ui.setItems(screen, "npc.items", items)
end

local function refreshInfo()
    if not screen then return end
    local p = te.world.player()
    if p then
        local pos = te.world.position(p)
        te.ui.set(screen, "hud.info", string.format("Nguoi choi (%.0f, %.0f, %.0f) %.1f m/s | %d entity | tour %s",
            pos.x, pos.y, pos.z, te.world.speed(p), te.world.count(), tourOn and "bat" or "tat"))
    else
        te.ui.set(screen, "hud.info", string.format("%d entity (khong co nguoi choi)", te.world.count()))
    end
    te.ui.set(screen, "hud.bgm", bgmOn and "BGM: bat" or "BGM: tat")
end

te.on("zone", function(uiScreen)
    te.log(string.format("zone san sang: %d entity, nguoi choi %s", te.world.count(), tostring(te.world.player())))
    if te.audio then
        te.audio.setBus("bgm", 0.4)
    end
    screen = (uiScreen and uiScreen > 0) and uiScreen or nil
    refreshInfo()
    refreshNpcs()
end)

-- nut UI
te.on("ui:OnTour", function()
    tourOn = not tourOn
    te.log("tour " .. (tourOn and "bat" or "tat"))
    refreshInfo()
end)
te.on("ui:OnBgm", function()
    bgmOn = not bgmOn
    if te.audio then te.audio.setBus("bgm", bgmOn and 0.4 or 0.0) end
    refreshInfo()
end)
te.on("ui:OnHide", function(s)
    te.ui.close(s)
    if s == screen then screen = nil end
end)
te.on("ui:OnNpc", function(s, index)
    local e = npcList[index + 1]
    local p = te.world.player()
    if e and p then
        local q = te.world.position(e)
        if q and te.world.moveTo(p, q) then
            te.log(string.format("di toi NPC '%s'", te.world.name(e) or "?"))
        else
            te.warn("khong tim duoc duong toi NPC")
        end
    end
end)

-- moi 6 s: tour (khi bat) cho nguoi choi di toi diem tiep theo
te.every(6, function()
    local p = te.world.player()
    if not p or not tourOn then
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

te.every(0.5, refreshInfo)
te.every(2, refreshNpcs)

local accum = 0
te.on("update", function(dt)
    accum += dt
    if accum >= 30 then
        accum = 0
        te.log(string.format("script song %.0f s, r.debugView = %d", te.time(), te.cvar.get("r.debugView")))
    end
end)
