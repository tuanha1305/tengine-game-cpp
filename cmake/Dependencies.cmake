# Thu vien ben thu ba qua CPM (pin version). Them dan theo roadmap:
# entt, ozz-animation, meshoptimizer, mimalloc, zstd, miniaudio, freetype, yoga,
# luau, kcp, libsodium, flatbuffers, recastnavigation, tracy, SPIRV-Cross, ...
# CPM.cmake duoc vendor tai cmake/CPM.cmake (v0.42.0) de configure khong can mang.
include(CPM)

# Mac dinh cache source ve ${CMAKE_SOURCE_DIR}/.cpm_cache de khong tai lai.
if(NOT CPM_SOURCE_CACHE AND NOT DEFINED ENV{CPM_SOURCE_CACHE})
  set(CPM_SOURCE_CACHE "${CMAKE_SOURCE_DIR}/.cpm_cache" CACHE PATH "CPM source cache")
endif()

if(TE_BUILD_TESTS AND TE_HOST_DESKTOP)
  CPMAddPackage(
    NAME doctest
    GITHUB_REPOSITORY doctest/doctest
    VERSION 2.4.11
    OPTIONS "DOCTEST_WITH_TESTS OFF" "DOCTEST_NO_INSTALL ON" "CMAKE_POLICY_VERSION_MINIMUM 3.10")
endif()

if(TE_ENABLE_PROFILER)
  CPMAddPackage(
    NAME tracy
    GITHUB_REPOSITORY wolfpld/tracy
    GIT_TAG v0.11.1
    OPTIONS "TRACY_ENABLE ON" "TRACY_ON_DEMAND ON" "CMAKE_POLICY_VERSION_MINIMUM 3.5")
  if(TARGET TracyClient)
    te_suppress_warnings(TracyClient)
  endif()
endif()
