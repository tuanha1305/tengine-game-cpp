-- Sample 20_town: tui do, chat, doi thoai NPC bang Luau + data (cook: te_cooker --script samples/20_town/scripts ->
-- module "scripts/town"; hoac chay truc tiep: sample_20_town --script samples/20_town/scripts/town.luau, sua file = nap lai).
-- Man hinh "ui/town" do ViewerApp mo (handle qua su kien "zone"); C++ (TownApp) phat "town:stats"(nhanVat, dangDi, fps, ms).

local screen = nil
local chatOn = true
local invOn, npcsOn, dlgOn = false, false, false
local chat = {}            -- { who=, text= }, toi da 40 dong
local npcList = {}         -- index hang -> entity (danh sach NPC gan)
local talkTarget = nil     -- entity NPC dang di toi de noi chuyen
local talkNpc = nil        -- NPC dang noi chuyen
local stats = { members = 0, moving = 0, fps = 0, ms = 0 }

-- Zone (vertical slice, roadmap 74): thanh 008_SZ (net zone 1) <-> pho ban 018_JY (net zone 2, instance rieng + boss)
local zones = {
    town = { name = "008_SZ", id = 1, spawn = vector.create(-143, 50, 133), label = "Tô Châu Thành" },
    dungeon = { name = "018_JY", id = 2, spawn = vector.create(-31.7, 50.5, 34.1), label = "Phó bản Động Quật Long" },
}
local inDungeon = false
local autoplay = false     -- town:autoplay(true) tu C++ (--autoplay / debug.tengine.autoplay): soak tu choi
local autoSkill = 0

-- Tui do: data (20 o)
local inv = {
    { name = "Linh Thạch", count = 12, use = "tiền" },
    { name = "Hồi Huyết Đan", count = 3, use = "hồi 50 máu" },
    { name = "Kiếm Gỗ", count = 1, use = "vũ khí" },
    { name = "Bùa Hộ Thân", count = 2, use = "miễn 1 đòn" },
    { name = "Bánh Bao", count = 5, use = "hồi 10 máu" },
}
local invCap = 20

-- Doi thoai NPC: theo ten (khop mot phan, khong phan biet hoa thuong); mac dinh cho NPC la.
local dialogues = {
    { match = "bá tánh", text = "Thành Tô Châu dạo này đông người lắm, tiên sinh mới tới à?",
      options = { { text = "Hỏi đường tới Tụ Hiền Trang", reply = "Đi về hướng bắc, qua cầu đá là tới." },
                  { text = "Mua Bánh Bao (1 Linh Thạch)", buy = { name = "Bánh Bao", cost = 1, use = "hồi 10 máu" } },
                  { text = "Tạm biệt", close = true } } },
    { match = "lính", text = "Trong thành cấm đánh nhau! Có việc gì thì nói mau.",
      options = { { text = "Hỏi về bọn cướp", reply = "Lạn Lư Tặc hay quấy phá ngoài thành phía tây. Cẩn thận." },
                  { text = "Tạm biệt", close = true } } },
    { match = "", text = "Chào tiên sinh. Ta bận lắm, có chuyện gì không?",
      options = { { text = "Hỏi thăm", reply = "Mùa này hoa đào Tô Châu đẹp lắm, nên dạo một vòng." },
                  { text = "Vào phó bản Động Quật Long", zone = "dungeon" },
                  { text = "Tạm biệt", close = true } } },
}

local function fmtDist(d)
    if d < 10 then return string.format("%.1f m", d) end
    return string.format("%.0f m", d)
end

local function set(path, v)
    if screen then te.ui.set(screen, path, v) end
end

local function pushChat(who, text)
    table.insert(chat, { who = who .. ":", text = text })
    while #chat > 40 do table.remove(chat, 1) end
    if screen then te.ui.setItems(screen, "chat.items", chat) end
end

local function refreshInv()
    if not screen then return end
    local items = {}
    for i, it in ipairs(inv) do items[i] = { name = it.name, count = "x" .. it.count } end
    te.ui.setItems(screen, "inv.items", items)
    set("inv.info", string.format("%d/%d ô", #inv, invCap))
end

local function addItem(name, n, use)
    for _, it in ipairs(inv) do
        if it.name == name then it.count += n; refreshInv(); return true end
    end
    if #inv >= invCap then return false end
    table.insert(inv, { name = name, count = n, use = use or "" })
    refreshInv()
    return true
end

local function takeItem(name, n)
    for i, it in ipairs(inv) do
        if it.name == name then
            if it.count < n then return false end
            it.count -= n
            if it.count <= 0 then table.remove(inv, i) end
            refreshInv()
            return true
        end
    end
    return false
end

local function refreshNpcs()
    if not screen then return end
    local p = te.world.player()
    local pos = p and te.world.position(p) or vector.create(0, 0, 0)
    local items = {}
    npcList = {}
    for i, e in ipairs(te.world.npcs(pos, 12)) do
        local q = te.world.position(e)
        if q then
            npcList[#npcList + 1] = e
            items[#items + 1] = { name = te.world.name(e) or "?", dist = fmtDist(vector.magnitude(q - pos)) }
        end
    end
    te.ui.setItems(screen, "npcs.items", items)
end

local function refreshHud()
    if not screen then return end
    local p = te.world.player()
    if p then
        local pos = te.world.position(p)
        set("hud.info", string.format("Người chơi (%.0f, %.0f, %.0f) %.1f m/s | %d entity | mạng %s", pos.x, pos.y, pos.z,
            te.world.speed(p), te.world.count(), te.net and te.net.state() or "-"))
    end
    set("hud.town", string.format("Đám đông %d người (%d đang đi) | %.0f fps %.1f ms", stats.members, stats.moving, stats.fps, stats.ms))
    set("hud.chatBtn", chatOn and "Ẩn chat" or "Chat")
end

local function showDialogue(npc)
    talkNpc = npc
    local name = te.world.name(npc) or "NPC"
    local lower = string.lower(name)
    local d = dialogues[#dialogues]
    for _, cand in ipairs(dialogues) do
        if cand.match ~= "" and string.find(lower, cand.match, 1, true) then d = cand; break end
    end
    set("dlg.name", name)
    set("dlg.text", d.text)
    for i = 1, 3 do
        local o = d.options[i]
        set("dlg.opt" .. i, o and o.text or "")
        set("dlg.has" .. i, o ~= nil)
    end
    dlgOn = true
    set("dlg.visible", true)
    talkNpc = { entity = npc, data = d }
end

local function closeDialogue()
    dlgOn = false
    set("dlg.visible", false)
    talkNpc = nil
end

local function pickOption(i)
    if not talkNpc then return end
    local o = talkNpc.data.options[i]
    if not o then return end
    if o.close then closeDialogue(); return end
    if o.zone then
        closeDialogue()
        goZone(zones[o.zone])
        return
    end
    if o.reply then
        set("dlg.text", o.reply)
        pushChat(te.world.name(talkNpc.entity) or "NPC", o.reply)
    end
    if o.buy then
        if takeItem("Linh Thạch", o.buy.cost) and addItem(o.buy.name, 1, o.buy.use) then
            set("dlg.text", string.format("Đây, %s của ngươi. (-%d Linh Thạch)", o.buy.name, o.buy.cost))
            pushChat("Hệ thống", string.format("Mua %s (-%d Linh Thạch)", o.buy.name, o.buy.cost))
        else
            set("dlg.text", "Ngươi không đủ Linh Thạch hoặc túi đã đầy!")
        end
    end
end

local function online()
    return te.net ~= nil and te.net.state() == "InZone"
end

local function goZone(z)
    if te.zone.switching() then return false end
    local ok = te.zone.switch(z.name, z.id, z.spawn.x, z.spawn.y, z.spawn.z)
    if ok then pushChat("Hệ thống", "Đang chuyển tới " .. z.label .. "...") end
    return ok
end

local function refreshZoneUi()
    inDungeon = te.zone.name() == zones.dungeon.name
    set("hud.zoneBtn", inDungeon and "Về thành" or "Phó bản")
    set("hud.zone", inDungeon and "018_JY (phó bản)" or te.zone.name())
    set("combat.visible", online())
    if online() and te.combat then
        local list = te.combat.skills() or {}
        for i = 1, 3 do
            local sk = list[i]
            set("combat.s" .. i, sk and sk.name or ("Kỹ năng " .. i))
        end
    end
end

local function refreshCombat()
    if not online() or not te.combat then return end
    local own = te.net.ownId()
    local hp = own and te.net.hp(own) or nil
    local t = te.combat.target()
    local line = string.format("Bạn HP %s", hp and tostring(hp) or "?")
    if t and t ~= 0 then
        local e = te.net.entity(t)
        if e then line = line .. string.format(" | Mục tiêu %s HP %d/%d", e.name or ("#" .. t), e.hp, e.hpMax) end
    else
        line = line .. " | Chưa có mục tiêu (chạm Mục tiêu)"
    end
    set("combat.target", line)
end

local function sendChat(text)
    if not text or text == "" then return end
    pushChat("Tôi", text)
    if te.net and te.net.state() == "InZone" then te.net.chat(text, 0) end
    te.log("chat: " .. text)
end

te.on("zone", function(uiScreen)
    screen = (uiScreen and uiScreen > 0) and uiScreen or nil
    te.log(string.format("town: zone san sang, %d entity, UI %s", te.world.count(), tostring(screen)))
    set("chat.visible", chatOn)
    set("inv.visible", invOn)
    set("npcs.visible", npcsOn)
    set("dlg.visible", dlgOn)
    refreshInv()
    refreshNpcs()
    refreshHud()
    refreshZoneUi()
    pushChat("Hệ thống", "Chào mừng tới Tô Châu Thành! Chạm NPC trong danh sách để nói chuyện.")
    if te.audio then te.audio.setBus("bgm", 0.35) end
end)

te.on("town:stats", function(members, moving, fps, ms)
    stats.members, stats.moving, stats.fps, stats.ms = members, moving, fps, ms
end)

-- nut
te.on("ui:OnBag", function() invOn = not invOn; if invOn then npcsOn = false; set("npcs.visible", false) end; set("inv.visible", invOn) end)
te.on("ui:OnNpcList", function() npcsOn = not npcsOn; if npcsOn then invOn = false; set("inv.visible", false); refreshNpcs() end; set("npcs.visible", npcsOn) end)
te.on("ui:OnChatToggle", function() chatOn = not chatOn; set("chat.visible", chatOn); if not chatOn then te.ui.blur() end; refreshHud() end)
te.on("ui:OnChatSubmit", function(s, text)
    sendChat(text)
    te.ui.value(s, te.ui.find(s, "chatInput"), "")
end)
te.on("ui:OnChatSend", function(s)
    local w = te.ui.find(s, "chatInput")
    sendChat(te.ui.value(s, w))
    te.ui.value(s, w, "")
    te.ui.blur()
end)
te.on("ui:OnQuick1", function() sendChat("Chào mọi người!") end)
te.on("ui:OnQuick2", function() sendChat("Cứu với!") end)
te.on("ui:OnChatItem", function(s, idx) local c = chat[idx + 1]; if c then te.log("chat chon: " .. c.who .. " " .. c.text) end end)
te.on("ui:OnInvItem", function(s, idx)
    local it = inv[idx + 1]
    if not it then return end
    if it.use == "tiền" or it.use == "vũ khí" then
        pushChat("Hệ thống", string.format("%s: %s, không dùng trực tiếp được.", it.name, it.use))
        return
    end
    pushChat("Hệ thống", string.format("Dùng %s (%s).", it.name, it.use))
    takeItem(it.name, 1)
end)
te.on("ui:OnNpc", function(s, idx)
    local e = npcList[idx + 1]
    local p = te.world.player()
    if e and p then
        local q = te.world.position(e)
        if q and te.world.moveTo(p, q) then
            talkTarget = e
            pushChat("Hệ thống", "Đang đi tới " .. (te.world.name(e) or "NPC") .. "...")
        else
            pushChat("Hệ thống", "Không tìm được đường tới NPC.")
        end
    end
end)
te.on("ui:OnDlg1", function() pickOption(1) end)
te.on("ui:OnDlg2", function() pickOption(2) end)
te.on("ui:OnDlg3", function() pickOption(3) end)

-- chat tu mang (te_devserver / nguoi choi khac; kenh 2 = he thong, vd "Pho ban hoan thanh")
te.on("net:chat", function(from, text, channel)
    pushChat(from, text)
end)
te.on("net:stage", function(stage)
    refreshZoneUi()
    if stage == "InZone" then pushChat("Hệ thống", "Đã nối server (zone " .. tostring(te.zone.id()) .. ")") end
end)

-- doi zone: thanh <-> pho ban (te.zone, ViewerApp::requestZone; co server -> MmoClient::enterZone)
te.on("zone:changed", function(name)
    talkTarget = nil
    closeDialogue()
    refreshZoneUi()
    refreshNpcs()
    pushChat("Hệ thống", inDungeon and "Đã vào phó bản. Chạm Mục tiêu rồi dùng kỹ năng để hạ Động Quật Long!" or "Đã về Tô Châu Thành.")
end)
te.on("ui:OnZoneBtn", function() goZone(inDungeon and zones.town or zones.dungeon) end)

-- chien dau (te.combat, chi khi noi server)
te.on("ui:OnTarget", function() if online() then te.combat.cycleTarget(30) end end)
for i = 1, 3 do
    te.on("ui:OnSkill" .. i, function()
        if not online() then return end
        local ok, why = te.combat.cast(i)
        if not ok then pushChat("Hệ thống", string.format("Kỹ năng %d: %s", i, tostring(why))) end
    end)
end
te.on("combat:hit", function(caster, target, dmg, skillId)
    local own = te.net.ownId()
    if caster == own then
        pushChat("Chiến", string.format("Bạn gây %d sát thương lên %s", dmg, te.net.name(target) or ("#" .. tostring(target))))
    elseif target == own then
        pushChat("Chiến", string.format("%s gây %d sát thương lên bạn", te.net.name(caster) or "Boss", dmg))
    end
end)
te.on("combat:reject", function(skillId, code) te.log(string.format("combat: ky nang %d bi tu choi (%s)", skillId, tostring(code))) end)
te.every(0.5, refreshCombat)

-- autoplay (soak 2 gio): moi 10 s di toi diem ngau nhien (+ doi khi chat), moi 150 s doi thanh <-> pho ban, trong pho ban
-- moi 2 s chon muc tieu / di toi / tung ky nang luan phien
te.on("town:autoplay", function(on)
    autoplay = on
    pushChat("Hệ thống", on and "Autoplay bật (soak)" or "Autoplay tắt")
end)
te.every(10, function()
    if not autoplay then return end
    local p = te.world.player()
    if not p then return end
    local pos = te.world.position(p)
    local a, r = math.random() * 2 * math.pi, 5 + math.random() * 20
    te.world.moveTo(p, pos + vector.create(math.cos(a) * r, 0, math.sin(a) * r))
    if math.random() < 0.3 then sendChat(({ "Chào cả nhà!", "Ai đi phó bản không?", "Tô Châu đẹp quá" })[math.random(3)]) end
end)
te.every(150, function()
    if autoplay then goZone(inDungeon and zones.town or zones.dungeon) end
end)
te.every(2, function()
    if not (autoplay and inDungeon and online()) then return end
    local t = te.combat.target()
    if not t or t == 0 then te.combat.cycleTarget(40); t = te.combat.target() end
    if not t or t == 0 then return end
    local e = te.net.entity(t)
    local p = te.world.player()
    if not e or not p then return end
    local d = vector.magnitude(e.pos - te.world.position(p))
    if d > 12 then
        te.world.moveTo(p, e.pos)
    else
        autoSkill += 1
        te.combat.cast((autoSkill % 3) + 1)
    end
end)

-- toi gan NPC dang di toi (< 3 m) -> mo hop thoai
te.every(0.25, function()
    if not talkTarget then return end
    local p = te.world.player()
    local q = te.world.position(talkTarget)
    if not p or not q then talkTarget = nil; return end
    local d = vector.magnitude(q - te.world.position(p))
    if d < 3.0 then
        showDialogue(talkTarget)
        talkTarget = nil
    end
end)

te.every(0.5, refreshHud)
te.every(2, function() if npcsOn then refreshNpcs() end end)
