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
adb logcat -s vk:V sample:V stress:V android:V   # log engine theo channel; "stress" = ket qua benchmark moi 300 frame
adb exec-out run-as com.tengine.sample.triangle cat files/te_screenshot.ppm > shot.ppm   # readback GPU frame 60 (.mesh/.stress cho 02/03)
```

Native build dùng `shaders/compiled/*.spv.h` đã commit (`-DTE_BUILD_SHADERS=OFF`), nên không cần glslang trên
máy build Android. Khi sửa shader: build desktop trước để sinh lại header rồi commit.

## Cấu trúc runtime

`android_main` (samples/01_triangle/main_android.cpp) → `te::platform::AndroidHost` (engine/platform/src/android)
xử lý lifecycle, giao event **đồng bộ** trong `pollEvents()`: `SurfaceReady` → tạo `rhi::Device` (Vulkan,
`VK_KHR_android_surface`) → vẽ; `SurfaceLost` → huỷ device ngay trong handler (window bị huỷ sau khi glue trả
về); pause → block chờ event (không đốt pin). Phase 1: Swappy (frame pacing), Memory Advice, Oboe.

Đã kiểm tra trên MuMu Player (Android 15 x86_64 + Houdini, Vulkan 1.3 qua lớp dịch): vẽ đúng, lifecycle
HOME/quay lại đúng. Bài học: surface báo `currentTransform = ROTATE_90` → phải yêu cầu `IDENTITY` (compositor
xoay) nếu chưa pre-rotate, và `VK_SUBOPTIMAL_KHR` khi đó **không** được coi là lệnh tạo lại swapchain.

Lưu ý: CI job Android chỉ build thư viện engine bằng CMake thuần (không Gradle, không prefab) → host
GameActivity và APK chưa được build trên CI. Chưa chạy trên điện thoại thật.
