# platforms/android

Project Gradle cho host Android: `GameActivity` (AGDK, prefab `androidx.games:games-activity`) nap shared lib
native của sample/game; `externalNativeBuild` gọi CMake root của repo với
`-DTE_ANDROID_GAMEACTIVITY=ON -DANDROID_STL=c++_static`, ABI `arm64-v8a`, minSdk 26.

## Build

Yêu cầu: Android Studio (hoặc SDK command line) với **NDK 27.2.12479018** và **CMake 3.30.5** (SDK Manager →
SDK Tools), JDK 17.

```
cd platforms/android
gradle wrapper --gradle-version 8.9      # lần đầu (repo không commit gradle-wrapper.jar)
./gradlew :app:installDebug              # build native + APK, cài lên máy đang cắm
adb logcat -s TEngine                    # log của engine
```

Native build dùng `shaders/compiled/*.spv.h` đã commit (`-DTE_BUILD_SHADERS=OFF`), nên không cần glslang trên
máy build Android. Khi sửa shader: build desktop trước để sinh lại header rồi commit.

## Cấu trúc runtime

`android_main` (samples/01_triangle/main_android.cpp) → `te::platform::AndroidHost` (engine/platform/src/android)
xử lý lifecycle, giao event **đồng bộ** trong `pollEvents()`: `SurfaceReady` → tạo `rhi::Device` (Vulkan,
`VK_KHR_android_surface`) → vẽ; `SurfaceLost` → huỷ device ngay trong handler (window bị huỷ sau khi glue trả
về); pause → block chờ event (không đốt pin). Phase 1: Swappy (frame pacing), Memory Advice, Oboe.

Lưu ý: CI job Android chỉ build thư viện engine bằng CMake thuần (không Gradle, không prefab) → host
GameActivity và APK chưa được build trên CI.
