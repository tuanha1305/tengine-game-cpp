# platforms/android

Project Gradle cho host Android: `GameActivity` (AGDK, prefab `androidx.games:games-activity`) nap shared lib
native của sample/game; `externalNativeBuild` gọi CMake root của repo với
`-DTE_ANDROID_GAMEACTIVITY=ON -DANDROID_STL=c++_static`, ABI `arm64-v8a`, minSdk 26.

## Build

Yêu cầu (đã chạy thật): Android Studio 2026.2 với **AGP 9.5**, **Gradle 9.6**, **NDK 28.2.13676358**,
**CMake 3.31.6** (SDK Manager → SDK Tools), JDK = JBR 25 kèm Studio. `local.properties` (không commit) trỏ
`sdk.dir` tới SDK.

```
cd platforms/android
gradle wrapper --gradle-version 9.6.0    # lần đầu (repo không commit gradle-wrapper.jar; Studio tự tạo)
./gradlew :app:installTriangleDebug      # sample 01 (flavor triangle); installMeshDebug = 02; installStressDebug = 03
./gradlew :app:installViewerDebug        # sample 10 scene viewer: dong goi cooked/*.pak cua repo vao APK assets (cook truoc)
./gradlew :app:installTownDebug          # sample 20 town (flavor town, com.tengine.sample.town): dam dong + UI chat (ban phim ao); setprop debug.tengine.crowd 40
adb logcat -s vk:V sample:V stress:V android:V   # log engine theo channel; "stress" = ket qua benchmark moi 300 frame
adb exec-out run-as com.tengine.sample.triangle cat files/te_screenshot.ppm > shot.ppm   # readback GPU frame 60 (.mesh/.stress cho 02/03)
```

Native build dùng `shaders/compiled/*.spv.h` đã commit (`-DTE_BUILD_SHADERS=OFF`), nên không cần glslang trên
máy build Android. Khi sửa shader: build desktop trước để sinh lại header rồi commit.

## Cấu trúc runtime

`android_main` (samples/01_triangle/main_android.cpp) → `te::platform::AndroidHost` (engine/platform/src/android)
xử lý lifecycle, giao event **đồng bộ** trong `pollEvents()`: `SurfaceReady` → tạo `rhi::Device` (Vulkan,
`VK_KHR_android_surface`, hoặc GLES3 qua EGL) → vẽ; `SurfaceLost` → huỷ device ngay trong handler (window bị huỷ sau khi
glue trả về); pause → block chờ event (không đốt pin). Phase 1: Memory Advice, Oboe.

Chọn backend lúc chạy (sample đọc `samples/common/sample_android.h`): `adb shell setprop debug.tengine.backend gles3`
rồi mở lại app; đặt rỗng (`setprop debug.tengine.backend '""'`) để về Vulkan. GLES3 dùng depth 24 bit của EGL window
(không pre-rotation, không Swappy; swap interval qua `eglSwapInterval`). MuMu (Adreno 640 nhãn, ES 3.2): triangle/mesh/stress
đều chạy, stress dynamic 9.3 ms, instanced 4.2 ms (Vulkan: 8.2 / 5.2).

Đã kiểm tra trên MuMu Player (Android 15 x86_64 + Houdini, Vulkan 1.3 qua lớp dịch): vẽ đúng, lifecycle
HOME/quay lại đúng. Surface báo `currentTransform = ROTATE_90` → backend **pre-rotate**: swapchain
1080×1920 với `preTransform = ROTATE_90` (nội dung xoay 90° theo chiều kim đồng hồ), viewport/scissor được
backend xoay, app chỉ cần nhân `surfaceRotationMatrix(dev->surfaceTransform())` vào projection và lấy kích
thước depth từ `swapchainSize()`. `readbackSwapchain` trả về ảnh theo hướng cửa sổ (1920×1080) nên screenshot
so sánh được với desktop. `VK_SUBOPTIMAL_KHR` chỉ tạo lại swapchain khi extent/transform thực sự đổi.
Pipeline cache Vulkan lưu ở `files/te_pipeline_cache.bin` (tự lưu sau khi có pipeline mới, vì Android kill
process không qua destructor).

Frame pacing: backend Vulkan dùng **Swappy** (AGDK `games-frame-pacing`, prefab `swappy_static`, bật bằng
`-DTE_ANDROID_SWAPPY=ON` từ Gradle; build CMake thuần không có) khi `vsync = true` và app truyền
`DeviceDesc::androidJniEnv/androidActivity` (`AndroidHost::jniEnv()/javaActivity()`). Engine tắt auto swap
interval của Swappy: nhịp do engine đặt qua `Device::setTargetFrameNs()` (0 = chu kỳ màn hình, 33333333 = 30 fps);
sample mesh demo đổi 60 → 30 → 60 fps ở frame 300/600 và log `ms/frame` mỗi 120 frame. Prefab Swappy đòi STL
shared nên APK sample dùng `c++_shared` (thêm `libc++_shared.so`). `vsync = false` (stress) bỏ qua Swappy.

Kéo file nhị phân từ máy phải dùng `adb exec-out run-as <pkg> cat files/x.ppm > x.ppm` (`adb shell` trên
Windows đổi LF→CRLF, ảnh bị lệch kênh màu theo dải).

Có `zones.manifest` trong assets (cook nhiều `--input`) thì viewer đọc manifest và `mountScenePaks` qua `setPakOpener`
(mỗi pak = fd + offset trong APK); không có thì mount 1 pak `008_SZ.pak`. Pak có bảng spawn `spawns/<zone>` (cook với
`--spawns`) → viewer tự thêm NPC của zone (log `world: spawn zone`). `setprop debug.tengine.scene <zone>` đổi zone
(vd cook thêm `tests/assets/gltf/Fox.glb` vào bộ zones rồi `setprop debug.tengine.scene Fox` → nhân vật skinned, tự phát
clip đầu tiên trong pak).
Pak trong APK để `noCompress "pak"` (zstd bên trong rồi) → `AAsset_openFileDescriptor64` cho fd + offset → `mountPakFromFile` mmap
thẳng, không copy vào heap (MuMu: `.apk mmap` PSS 7 MB sau khi thả trang, native heap 10,8 MB); asset bị nén thì fallback
đọc buffer → `mountPakFromMemory`.

Sample 10 (`viewer`, 2026-12-17, MuMu): pak `008_SZ` ASTC 6×6 9,0 MB đọc từ `AAssetManager` 51 ms, nạp scene + upload GPU
618 ms (Vulkan) / 314 ms (GLES3), 16,7 ms/frame cả hai backend (vsync 60; cull 0,3–0,5 ms, record 0,3 ms Vulkan / 1,2 ms
GLES3), 185 draw call, 7,3 MB texture ASTC nạp thẳng (`caps.astc = 1`). Lớp dịch Vulkan của MuMu báo `dev tex 117 MB` vì
giải nén ASTC trên host; GLES3 báo 15,6 MB (số thật của máy ARM).

Touch (`te/platform/touch.h`, `AndroidHost::touchEvents()` từ `GameActivityMotionEvent`): 1 ngón kéo = xoay (đi bộ:
nhìn), 2 ngón pinch = zoom (đi bộ: lên/xuống), 2 ngón kéo = dời mục tiêu, chạm = đi tới chỗ chạm khi có người chơi
(zone có `collision/navmesh`, mặc định `npc_duanyu1year`), không có người chơi thì bật/tắt tự xoay; chạm đôi = orbit ↔
đi bộ. Host chỉ đưa `TouchGestureFrame` (có `tapX/tapY`), `ViewerApp` map qua `world::InputMap`. `TouchGesture` không phụ thuộc nền (test `test_platform_touch.cpp`); thử trên MuMu qua `adb shell input
swipe/tap` (pinch chưa giả lập được, chỉ có test đơn vị). Lưu ý MuMu xoay ngang 1920×1080: toạ độ `input tap` là của
màn hình đã xoay (y < 1080), và GameActivity mặc định chỉ nhận nguồn touchscreen nên `AndroidHost` đặt motion filter
nhận thêm mouse/stylus (MuMu gửi tap nhanh dạng chuột).

HUD debug (`renderer::DebugDraw`) bật sẵn trên Android: góc trái trên hiện ms/fps, draw/tri, cell/HLOD, skin, RSS,
vị trí người chơi (chữ scale 2 với màn ≥ 1000 px cao); capsule + đường navmesh của người chơi vẽ bằng đường 3D.
Overlay vẽ ở pass riêng sau scene (LoadOp::Load), đúng hướng với pre-rotation Vulkan.

Âm thanh: `te::audio` (miniaudio) mở AAudio (fallback OpenSL) lúc `ViewerApp::init`; zone có bank `audio/<zone>` thì phát
nhạc + môi trường + nguồn 3D theo camera (`008_SZ`: 2 voice nền + nguồn nước khi lại gần). `main_android.cpp` gọi
`setPaused` khi activity pause/resume (AAudio dừng stream). MuMu: log `audio AAudio N voice`.

Script: `te::script` (Luau) khởi tạo cùng world; pak chung có module `scripts/viewer` (cook `--script`) thì tự chạy
(tour 3 điểm cho người chơi, log `[script]`). Không có hot-reload file trên Android (chỉ bytecode từ pak); HUD dòng `script N module ...`.

UI: `te::ui` mở `ui/viewer` + `fonts/default` nếu pak có (cook `--ui samples/10_scene_viewer/ui --font assets/fonts/UTM-Cafeta.ttf`; font UI chính thức là UTM Cafeta, Noto Sans chỉ cho test): bảng bên phải
(info, nút Tour/BGM/ẩn, List NPC gần → chạm = đi tới); ngón chạm đầu tiên là con trỏ UI (bấm/kéo cuộn/tap), chạm trên UI
không xuyên xuống scene (không click-to-move). dp = min(w/1280, h/720) → 1920×1080 = 1.5. HUD dòng `ui ...`.

VFX: `te::vfx` (cook `--vfx samples/10_scene_viewer/vfx`): script spawn đống lửa + vòng linh khí theo người chơi, kiếm khí khi
chạy; half-res tự bật theo fill (`--vfx-half` trên desktop, Android mặc định auto). HUD dòng `vfx ...`, log tag `vfx`.

Tier: `setprop debug.tengine.tier low|mid|high` (preset `te/renderer/quality.h`: bóng, MSAA, anisotropy, terrain, `r.cellBudget`, `r.renderScale` 0,7/0,85/1, `r.viewDistance` 220/400/∞ m, `r.hlodScale` 0,5/0,75/1); ghi đè CVar lẻ sau preset: `setprop debug.tengine.cvars "r.renderScale=0.6,r.viewDistance=150"` (xoá: `setprop debug.tengine.cvars ""`). Đo hiệu năng CPU nên dùng bản Release (CMake -O2, ký key debug, không phải bản phát hành): `./gradlew :app:installViewerRelease`. Đo GPU: HUD dòng `GPU N ms: upload+bong | scene | vfx+blit | hud | ui` (timestamp Vulkan, trễ 2 frame; GLES3 chưa có) và log `gpu ...` mỗi 600 frame; bisect lớp vẽ bằng `r.drawMask` (vd `setprop debug.tengine.cvars "r.drawMask=65533"` = bỏ alpha test; bit: 1 opaque 2 alphaTest 4 unlit 8 blend 16 trời 32 skinned 64 terrain 128 blob 256 hlod 512 cell); `setprop debug.tengine.hud 0` / `debug.tengine.ui 0` tắt overlay; `cat /sys/class/kgsl/kgsl-3d0/gpubusy` (Adreno) xem GPU bận. Redmi Note 11 (Adreno 610) tier Low: 27–28 ms Vulkan / 24 ms GLES3 (docs/04 §3.1); không đặt thì gợi ý theo RAM (`sysinfo`, ≤ 4,5 GiB (máy 4 GB) → Low, ≤ 6,5 GiB → Mid) và backend (GLES3 → Low). Governor (độ phân giải động): mặc định bật, giữ `r.governorTargetMs` 33,3 ms theo GPU timestamp (Vulkan) hoặc ms/frame CPU (GLES3), trần theo nhiệt máy (AThermal, Android 11+), RSS vượt 3× `--budget-mb` → `r.cellBudget` 4; HUD dòng `governor ...`; tắt `setprop debug.tengine.cvars "r.governor=0"`, ép hạ `"r.governorTargetMs=20"`. Crash report: `<internalDataPath>/te_crash.txt` (backtrace module+offset, symbolize bằng `ndk-stack`/`addr2line` với `.so` debug), lần chạy sau log `crash report lan truoc` + ghi `te_analytics.jsonl`; thử bằng `setprop debug.tengine.crashtest 1` (crash cố ý ở frame 30). Soak: `setprop debug.tengine.soak 1` (camera đi vòng zone, log `soak frame ...` mỗi 600 frame). MuMu 1080p: tier High/Mid đều 60 fps. Mạng (roadmap 70): `setprop debug.tengine.server 192.168.0.137:7788` (+ `debug.tengine.account ten`) → viewer nối `te_devserver` (KCP/UDP, thất bại → TCP cùng cổng); PC chạy server phải mở firewall cho `te_devserver.exe` (UDP+TCP 7788, cần quyền admin: `netsh advfirewall firewall add rule name=te_devserver dir=in action=allow program="<đường dẫn>\te_devserver.exe"`), không mở được thì đi đường USB: `adb reverse tcp:7788 tcp:7788` + `setprop debug.tengine.server 127.0.0.1:7788` + `setprop debug.tengine.tcp 1` (TCP thẳng qua tunnel adb). Redmi Note 11 qua adb reverse: RTT 8 ms, 13 entity trong AOI, 20 snapshot/s ≈ 7,7 KB/s về, 44 s không rớt; log `net InZone ...` mỗi 600 frame. Xoá: `setprop debug.tengine.server ""`. **Device remote (roadmap 64):** `adb reverse tcp:7790 tcp:7790` + `setprop debug.tengine.remote 127.0.0.1:7790` → viewer nối `te_editor` (panel *Thiết bị*): gửi stat 1 Hz + log, nhận `cvar/goto/script/reload/hud/stat/ping` (xem [tools/editor](../../tools/editor/README.md)); tên thiết bị = `debug.tengine.account` hoặc `android`; mất editor thì tự nối lại sau 3 s. Redmi Note 11: stat `ms=28.7 fps=35 rss=210`. Xoá: `setprop debug.tengine.remote ""`. **Bàn phím ảo (roadmap 65):** ô nhập UI (`Input`) có focus → `AndroidHost::setSoftKeyboard` gọi `GameActivity_showSoftInput`; chữ đi qua GameTextInput (`GameActivity_getTextInputState` khi glue báo `textInputState`), host giữ bản sao và đồng bộ 2 chiều với ô nhập (`setImeText` khi script xoá chữ), Enter/Done → `UiKey::Enter` (sự kiện Submit); bỏ focus → ẩn bàn phím. Sample 20 (`installTownDebug`): chạm ô chat → gõ → Enter/Gửi. **Vertical slice (roadmap 74):** `installTownRelease` + `adb reverse tcp:7788 tcp:7788` + `setprop debug.tengine.server 127.0.0.1:7788`, `debug.tengine.tcp 1`, `debug.tengine.autoplay 1` (tự đi/chat, 150 s đổi thành↔phó bản, tự đánh boss) nối `te_devserver --bots 100 --dungeon-zone 018_JY`; giữ màn hình sáng khi soak: `adb shell svc power stayon true`. Redmi Note 11 Low: 101 entity trong AOI ổn định 28,6 ms/frame (≈ 35 FPS; `r.maxSkins` 48 → 112 skin ẩn, GPU 26–28 ms), vọt 45 ms chỉ vài giây đầu khi nạp prefab, 53 entity 24,5 ms, RSS 167–210 MB (docs/05 mục 74).

Chất lượng ảnh (tier High): `r.msaa` = 4 (MSAA resolve trong tile, gần như miễn phí trên Adreno/Mali; máy yếu đặt 1) và `r.anisotropy` = 4; HUD dòng đầu `msaa 4x aniso 4x`. GLES3 dùng renderbuffer MSAA + `glBlitFramebuffer` resolve.

Bóng: Android mặc định `r.shadow` = 1 (tier Mid: CSM 1 cascade 1024², chỉ caster động) + bóng tĩnh bake + probe SH từ `light/<zone>` (cook tự bake); máy yếu đặt `r.shadow` = 0 (blob dưới chân). HUD dòng `bong ...`, log `renderer: light bake: ...`.

Lưu ý: CI job Android chỉ build thư viện engine bằng CMake thuần (không Gradle, không prefab) → host
GameActivity và APK chưa được build trên CI. Chưa chạy trên điện thoại thật.
