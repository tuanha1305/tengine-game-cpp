set(TE_PLATFORM_SOURCES src/platform_common.cpp)
set(TE_PLATFORM_HEADERS include/te/platform/platform.h)
set(TE_PLATFORM_DEPS "")
if(TE_PLATFORM_WINDOWS)
  list(APPEND TE_PLATFORM_SOURCES src/desktop/platform_win32.cpp)
else()
  list(APPEND TE_PLATFORM_SOURCES src/desktop/platform_posix.cpp)
endif()
if(TE_HOST_DESKTOP)
  list(APPEND TE_PLATFORM_SOURCES src/desktop/window_sdl3.cpp)
  list(APPEND TE_PLATFORM_HEADERS include/te/platform/window.h)
  list(APPEND TE_PLATFORM_DEPS SDL3::SDL3-static)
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
