set(TE_PLATFORM_SOURCES src/platform_common.cpp src/touch.cpp src/socket.cpp)
set(TE_PLATFORM_HEADERS include/te/platform/platform.h include/te/platform/touch.h include/te/platform/input.h include/te/platform/socket.h)
set(TE_PLATFORM_DEPS "")
if(TE_PLATFORM_WINDOWS)
  list(APPEND TE_PLATFORM_SOURCES src/desktop/platform_win32.cpp)
  list(APPEND TE_PLATFORM_DEPS ws2_32 bcrypt)
else()
  list(APPEND TE_PLATFORM_SOURCES src/desktop/platform_posix.cpp)
endif()
if(TE_HOST_DESKTOP)
  list(APPEND TE_PLATFORM_SOURCES src/desktop/window_sdl3.cpp)
  list(APPEND TE_PLATFORM_HEADERS include/te/platform/window.h)
  list(APPEND TE_PLATFORM_DEPS SDL3::SDL3-static)
endif()
if(TE_PLATFORM_ANDROID AND TE_ANDROID_GAMEACTIVITY)
  # Prefab tu Gradle (androidx.games:games-activity). Khong co khi build CMake thuan (CI) -> bo qua host.
  find_package(game-activity REQUIRED CONFIG)
  list(APPEND TE_PLATFORM_SOURCES src/android/android_host.cpp)
  list(APPEND TE_PLATFORM_HEADERS include/te/platform/android_host.h)
  list(APPEND TE_PLATFORM_DEPS android log)
endif()

te_add_module(platform
  SOURCES ${TE_PLATFORM_SOURCES}
  HEADERS ${TE_PLATFORM_HEADERS}
  PUBLIC_DEPS te::core
  PRIVATE_DEPS ${TE_PLATFORM_DEPS}
)
if(TE_HOST_DESKTOP)
  target_compile_definitions(te_platform PUBLIC TE_HAS_WINDOW=1)
endif()
if(TE_PLATFORM_ANDROID AND TE_ANDROID_GAMEACTIVITY)
  # PUBLIC: app shared lib can link game-activity_static de co JNI entry + native_app_glue.
  target_link_libraries(te_platform PUBLIC game-activity::game-activity_static)
  target_compile_definitions(te_platform PUBLIC TE_HAS_ANDROID_HOST=1)
endif()
