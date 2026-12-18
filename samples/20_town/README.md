# Sample 20 — `20_town` (thị trấn: đám đông + UI túi đồ/chat + NPC đối thoại)

Mục tiêu (roadmap 65): 1 cell thành phố (`008_SZ` Tô Châu Thành), **60 nhân vật đi lại** quanh người chơi, UI
inventory/chat với **ô nhập chữ** (bàn phím thật trên desktop, bàn phím ảo trên Android), NPC đối thoại viết bằng Luau +
data; mục tiêu 30 FPS máy Low, ≤ 600 MB.

Sample dùng lại toàn bộ host của viewer (`samples/10_scene_viewer/main.cpp` / `main_android.cpp` + `ViewerApp`) build
thêm `TE_TOWN=1`, cộng lớp mỏng `TownApp` (`town_app.h/.cpp`): đổi màn hình UI sang `ui/town`, module Luau `scripts/town`
(thay `scripts/viewer`, vẫn kèm `scripts/combat`), spawn đám đông bằng `te::world::Crowd` (`engine/world/crowd.h`) khi
scene sẵn sàng, phát `town:stats(nhânVật, đangĐi, fps, ms)` 1 Hz cho script. Mọi tham số CLI của viewer dùng được.

```
# cook (bộ zone, thêm UI + script của sample này; asset tham chiếu chỉ để dev, không phát hành)
te_cooker ... --ui samples/10_scene_viewer/ui --ui samples/20_town/ui --script samples/10_scene_viewer/scripts \
    --script samples/20_town/scripts --font assets/fonts/UTM-Cafeta.ttf --name zones --output cooked --source-class reference
# desktop
build/windows-gcc-debug/samples/20_town/sample_20_town --manifest cooked/zones.manifest --scene 008_SZ [--crowd 60] [--crowd-radius 35] [--seed 1]
# Android (flavor town; setprop debug.tengine.crowd 40 đổi số người)
cd platforms/android && ./gradlew :app:installTownDebug   # hoặc installTownRelease để đo
```

## Thành phần

| Phần | File | Ghi chú |
|---|---|---|
| Đám đông | `engine/world/crowd.h` (`Crowd::spawn/update/despawn`, `CrowdDesc`, `CrowdStats`) | Mỗi người = `WorldSystem::createCharacter` (CharacterBody + NavAgent + Locomotion) từ prefab NPC có clip `idle/walk`; máy trạng thái đứng (1–5 s) ↔ đi tới điểm ngẫu nhiên trong đĩa bán kính R qua navmesh (`moveTo`), tốc độ 1,0–2,2 m/s; log `dam dong: n/n ...`. Prefab lấy tự động từ pak (`scenes/npc_*` có `animations/<tên>/walk`), tối đa 16 loại. |
| UI | `ui/town.xml` + `strings.txt` + `panel/btn/row.png` | HUD góc trái (`hud.zone/info/town`), nút phải (Túi đồ / NPC / Chat), khung chat góc dưới trái: `List` `chat.items` + **`Input`** `chatInput` (`placeholder`, `maxLength=120`, `onSubmit=OnChatSubmit`) + nút Gửi + 2 câu nhanh; cửa sổ túi đồ (`inv.items`, chạm = dùng), danh sách NPC gần (`npcs.items`, chạm = đi tới), hộp thoại (`dlg.name/text/opt1..3`, `dlg.has1..3`). |
| Script | `scripts/town.luau` | Túi đồ data (Linh Thạch, Hồi Huyết Đan, ...), chat (`te.ui.value` đọc/xoá ô nhập, `te.net.chat` khi `InZone`, nhận `net:chat`), NPC gần (`te.world.npcs`) → `te.world.moveTo`, tới < 3 m mở hộp thoại; bảng thoại theo tên NPC (khớp chuỗi con, mặc định), lựa chọn `reply`/`buy` (trừ Linh Thạch, cộng vật phẩm)/`close`. |
| Ô nhập (engine) | `te/ui/ui.h` `UiNodeType::Input`, `textInput/key/focus/blur/setFocusedText`; `Window::setTextInput` (SDL3 `SDL_StartTextInput`); `AndroidHost::setSoftKeyboard/setImeText/takeImeTextChanged/takeImeEnter` (GameTextInput) | Chạm/click vào ô → focus (con trỏ nhấp nháy, placeholder mờ, `*` khi `password`); phím thường → `textInput`, Backspace xoá 1 codepoint, Enter → sự kiện `Submit` (`ui:<onSubmit>(screen, text)`), Esc/chạm ngoài → bỏ focus; khi UI đang nhập, phím của scene bị chặn. Luau: `te.ui.value(s, w [, text])`, `te.ui.focus(s, w)`, `te.ui.blur()`, `te.ui.focused()`. |

## Vertical slice (roadmap 74)

Cùng binary, thêm `--server host:port` (Android: `setprop debug.tengine.server ...`) để chạy online với `te_devserver`: 100 bot trong AOI, 2 zone
(`008_SZ` thành + `018_JY` phó bản instance riêng từng người chơi, boss "Động Quật Long"), đổi zone và đánh boss từ UI hoặc tự động.

```
te_devserver --port 7788 --bots 100 --aoi 100 --bot-radius 30 --spawn -143,50,133 --manifest cooked/zones.manifest --zone 008_SZ --dungeon-zone 018_JY [--seconds 7200]
sample_20_town --manifest cooked/zones.manifest --scene 008_SZ --server 127.0.0.1:7788 [--autoplay] [--script my.luau]
# Android: adb reverse tcp:7788 tcp:7788; setprop debug.tengine.server 127.0.0.1:7788; setprop debug.tengine.tcp 1; setprop debug.tengine.autoplay 1
```

| Phần | Ghi chú |
|---|---|
| Đổi zone | Nút bên phải (`hud.zoneBtn`: "Vào phó bản" / "Về thành") hoặc lựa chọn NPC "Vào phó bản Động Quật Long" → Luau `te.zone.switch(tên, netZoneId, x, y, z)`: `ViewerApp::requestZone` đổi map cục bộ (`WorldSystem::switchZone`, pak zone mount theo manifest), đặt người chơi ở spawn (`pickGround`), rồi `MmoClient::enterZone(id)`; xong phát `zone:changed(tên)`. Bảng `zones` trong `town.luau` (town id 1 spawn (-143, 50, 133); dungeon id 2 spawn (-31.7, 50.5, 34.1)). |
| Combat | Khung góc dưới phải (`combat.visible` khi online): HP mình, mục tiêu + HP, nút Mục tiêu (`te.combat.cycleTarget(30)`) và 3 kỹ năng (`te.combat.cast`); `combat:hit` → dòng chat, `combat:reject` → lý do. Boss (`EntityKind::Boss`) vẽ bằng prefab `boss_dongkulong`; server báo "Phó bản hoàn thành" qua chat hệ thống. |
| Autoplay | `--autoplay` / `debug.tengine.autoplay 1` → `town:autoplay(true)`: mỗi 10 s đi ngẫu nhiên (30 % kèm chat), mỗi 150 s đổi thành↔phó bản, trong phó bản mỗi 2 s khoá mục tiêu (`cycleTarget(40)`), > 12 m thì đi tới, không thì đánh xoay vòng 3 kỹ năng. Dùng cho soak 2 giờ. |
| Đám đông khi online | `TownApp` đặt crowd = 0 khi có `--server` (bot server thay dân), trừ khi `--crowd N` tường minh; despawn khi rời thành, spawn lại khi về. |
| Ngân sách skin | CVar `r.maxSkins` (Low 48, Mid 96, High 0): chỉ skin gần camera nhất được cập nhật/vẽ, HUD `skin N (... M an)`. |

## Đo

Xem `docs/05-roadmap.md` mục 65 (đám đông offline) và mục 74 (vertical slice online, soak 2 giờ) — desktop RTX và Redmi Note 11 tier Low, bản Release.
