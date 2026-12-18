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

## Đo

Xem `docs/05-roadmap.md` mục 65 (desktop RTX và Redmi Note 11 tier Low, bản Release).
