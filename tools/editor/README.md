# te_editor — Editor ImGui v0

Editor chạy **cùng runtime engine** trong 1 exe (roadmap 64, docs/02 §4.14): `te_editor` = viewer sample 10 build thêm
`TE_EDITOR` + thư viện `te::editor` (`editor/`, Dear ImGui 1.92 qua CPM, chỉ desktop khi `TE_BUILD_TOOLS=ON`). Mọi
tham số CLI của viewer dùng được (`--manifest/--scene/--server/--account/--script/--frames/--screenshot`), thêm:

```
te_editor --manifest cooked/zones.manifest --scene 008_SZ [--placements <file.teplace>] [--remote host[:7790]]
```

- **F10** ẩn/hiện editor; khi ImGui giữ chuột/phím thì app không nhận input (`Window::setEventHook`). Layout lưu `te_editor.ini`.
- Font UI `assets/fonts/UTM-Cafeta.ttf` (fallback `NotoSans-Regular.ttf`); màn hình ≥ 1400 px cao → scale 1,5.

## Panel

| Panel | Làm gì |
|---|---|
| Hierarchy | Entity có `Name` trong registry, lọc theo tên, double-click → camera nhìn vào. |
| Inspector | Sửa tên, vị trí/yaw/scale (kéo), nút *Nhìn vào* / *Người chơi đi tới* / *Xoá*, liệt kê component; entity đặt từ bảng placements thì đồng bộ ngược vào bảng. |
| Đặt object | Danh sách asset `Scene` trong pak đã mount; bật *Đặt* rồi click xuống đất (`pickGround`) → entity `SceneInstance` (tự `mountScenePaks`), yaw ngẫu nhiên, scale, *Đặt tại người chơi*; bảng **placements** Lưu/Nạp (`framework/placements.h`, text `teplace 1 <zone>` + `scene x y z yaw scale [tên]`), *Đặt lại* / *Xoá hết*. Viewer thường cũng nạp bảng qua `--placements`. |
| Material | Material đã lên GPU: baseColor, alphaCutoff, tiling → `SceneRenderer::setMaterialParams` (UBO + bind group mới, không cook lại; chưa lưu ra asset). |
| CVar | Bảng mọi CVar, sửa int/float/bool tại chỗ. |
| Play | `DevServer` **trong tiến trình** (spawn tại người chơi/camera, bot, cổng 7788) + nối/ngắt `MmoClient` (+ server ngoài), nút kỹ năng 1–3, chạy file Luau (hot-reload theo mtime). |
| Thiết bị | `RemoteServer` (`framework/remote.h`, TCP 7790): điện thoại/viewer nối bằng `--remote host:7790` hoặc `setprop debug.tengine.remote`; bảng peer (tên, nền tảng, stat cuối, tuổi), gửi `cvar`/`goto`/`script` (gửi nội dung file Luau)/`reload` (pak)/`hud`/`stat`/`ping` tới 1 hoặc mọi thiết bị, nhận `ok/err` + log thiết bị. |
| Thống kê | Đồ thị frame-time, stats renderer/world/script/ImGui. |
| Log | Ring log engine (`copyRecentLog`), đổi mức log. |

## Giao thức remote (text, TCP, khung `[len u16][payload]`)

Thiết bị → editor: `hello <tên> <nền tảng> 1`, `stat ms= fps= draw= visible= tri= ent= rss= net= rtt= script_err=` (1 Hz),
`log <mức> <dòng>`, `ok <lệnh>`, `err <lệnh> <lý do>`. Editor → thiết bị: `cvar <tên> <giá trị>`, `goto x y z`,
`script <tên>\n<nguồn Luau>` (chạy `runSource "remote:<tên>"`), `reload`, `hud`, `stat`, `ping`. Thiết bị mất editor → nối
lại sau 3 s; editor gỡ peer im lặng 15 s. Android qua USB: `adb reverse tcp:7790 tcp:7790` + `setprop debug.tengine.remote
127.0.0.1:7790` (tên thiết bị = `debug.tengine.account` hoặc `android`); qua WiFi cần mở firewall cho `te_editor.exe`.

## Đo (desktop RTX, zone 008_SZ)

| | |
|---|---|
| ImGui CPU, 4 panel mặc định | 0,2–0,35 ms/frame (panel 0,2–0,3 + ghi lệnh 0,02–0,03), 11 draw, 4,4 k vertex, 1 texture |
| viewer desktop ↔ editor localhost | `ping/cvar/goto/stat/hud/script` trả `ok` trong < 1 frame; cvar lạ → `err` |
| Redmi Note 11 qua adb reverse | nối ngay khi app mở; stat 1 Hz `ms=28.7 fps=35 draw=196 tri=277k rss=210`; tắt editor → tự nối lại sau 3 s |

Log `editor: imgui ...` mỗi 600 frame; test `te_tests -tc="framework:*"` (placements round-trip, remote hello/stat/log +
cvar/goto/script + ok/err + mất kết nối).

Chưa làm: gizmo kéo trong viewport, undo/redo, preview VFX/UI layout, lưu material ra asset, docking/multi-viewport,
chụp màn hình thiết bị qua remote.
