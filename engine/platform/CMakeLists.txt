set(TE_PLATFORM_SOURCES src/platform_common.cpp)
if(TE_PLATFORM_WINDOWS)
  list(APPEND TE_PLATFORM_SOURCES src/desktop/platform_win32.cpp)
else()
  list(APPEND TE_PLATFORM_SOURCES src/desktop/platform_posix.cpp)
endif()

te_add_module(platform
  SOURCES ${TE_PLATFORM_SOURCES}
  HEADERS include/te/platform/platform.h
  PUBLIC_DEPS te::core
)
