# Xac dinh platform dich va dat cac bien TE_PLATFORM_*, TE_HOST_DESKTOP.
if(ANDROID)
  set(TE_PLATFORM_NAME "android")
  set(TE_PLATFORM_ANDROID ON)
elseif(IOS OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
  set(TE_PLATFORM_NAME "ios")
  set(TE_PLATFORM_IOS ON)
elseif(APPLE)
  set(TE_PLATFORM_NAME "macos")
  set(TE_PLATFORM_MACOS ON)
elseif(WIN32)
  set(TE_PLATFORM_NAME "windows")
  set(TE_PLATFORM_WINDOWS ON)
elseif(UNIX)
  set(TE_PLATFORM_NAME "linux")
  set(TE_PLATFORM_LINUX ON)
else()
  message(FATAL_ERROR "Platform khong duoc ho tro: ${CMAKE_SYSTEM_NAME}")
endif()

if(TE_PLATFORM_WINDOWS OR TE_PLATFORM_MACOS OR TE_PLATFORM_LINUX)
  set(TE_HOST_DESKTOP ON)
else()
  set(TE_HOST_DESKTOP OFF)
endif()

# Interface target mang define platform cho moi module.
add_library(te_platform_defs INTERFACE)
add_library(te::platform_defs ALIAS te_platform_defs)
string(TOUPPER "${TE_PLATFORM_NAME}" _te_plat_upper)
target_compile_definitions(te_platform_defs INTERFACE
  TE_PLATFORM_${_te_plat_upper}=1
  $<$<BOOL:${TE_HOST_DESKTOP}>:TE_HOST_DESKTOP=1>
  $<$<BOOL:${TE_ENABLE_ASSERTS}>:TE_ENABLE_ASSERTS=1>
  $<$<BOOL:${TE_ENABLE_PROFILER}>:TE_ENABLE_PROFILER=1>
  $<$<BOOL:${TE_ENABLE_HOTRELOAD}>:TE_ENABLE_HOTRELOAD=1>
  $<$<BOOL:${TE_ALLOW_REFERENCE_ASSETS}>:TE_ALLOW_REFERENCE_ASSETS=1>
  $<$<CONFIG:Debug>:TE_DEBUG=1>
  $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:TE_RELEASE=1>
)
