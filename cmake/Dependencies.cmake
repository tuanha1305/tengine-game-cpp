# Thu vien ben thu ba qua CPM (pin version). SYSTEM YES de khong ap -Werror cua minh len header ho.
# CPM.cmake duoc vendor tai cmake/CPM.cmake (v0.42.0) de configure khong can mang.
include(CPM)

# Mac dinh cache source ve ${CMAKE_SOURCE_DIR}/.cpm_cache de khong tai lai.
if(NOT CPM_SOURCE_CACHE AND NOT DEFINED ENV{CPM_SOURCE_CACHE})
  set(CPM_SOURCE_CACHE "${CMAKE_SOURCE_DIR}/.cpm_cache" CACHE PATH "CPM source cache")
endif()

# ---------------------------------------------------------------------------
# Vulkan: headers + volk (loader runtime, khong can SDK) + VMA
# ---------------------------------------------------------------------------
if(TE_RHI_VULKAN)
  set(TE_VOLK_DEFINES "")
  if(TE_PLATFORM_ANDROID)
    set(TE_VOLK_DEFINES VK_USE_PLATFORM_ANDROID_KHR)
  endif()
  CPMAddPackage(
    NAME VulkanHeaders
    GITHUB_REPOSITORY KhronosGroup/Vulkan-Headers
    GIT_TAG vulkan-sdk-1.3.296.0
    SYSTEM YES)
  CPMAddPackage(
    NAME volk
    GITHUB_REPOSITORY zeux/volk
    GIT_TAG vulkan-sdk-1.3.296.0
    SYSTEM YES
    OPTIONS "VOLK_PULL_IN_VULKAN ON" "VOLK_INSTALL OFF" "VOLK_STATIC_DEFINES ${TE_VOLK_DEFINES}"
            "VULKAN_HEADERS_INSTALL_DIR ${VulkanHeaders_SOURCE_DIR}")
  CPMAddPackage(
    NAME VulkanMemoryAllocator
    GITHUB_REPOSITORY GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator
    GIT_TAG v3.1.0
    SYSTEM YES)
endif()

# ---------------------------------------------------------------------------
# Desktop host: SDL3 (cua so, input, surface). Khong dung tren Android/iOS.
# ---------------------------------------------------------------------------
if(TE_HOST_DESKTOP)
  CPMAddPackage(
    NAME SDL3
    GITHUB_REPOSITORY libsdl-org/SDL
    GIT_TAG release-3.2.16
    SYSTEM YES
    OPTIONS
      "SDL_SHARED OFF" "SDL_STATIC ON" "SDL_TEST_LIBRARY OFF" "SDL_TESTS OFF" "SDL_EXAMPLES OFF"
      "SDL_INSTALL OFF" "SDL_AUDIO OFF" "SDL_CAMERA OFF" "SDL_GPU OFF" "SDL_RENDER OFF"
      "SDL_SENSOR OFF" "SDL_HAPTIC OFF" "SDL_POWER OFF" "SDL_DIALOG OFF" "SDL_OFFSCREEN OFF"
      "CMAKE_POLICY_VERSION_MINIMUM 3.10")
endif()

# ---------------------------------------------------------------------------
# Tool offline: glslang (GLSL -> SPIR-V) cho Phase 0. Slang thay the o Phase 1.
# ---------------------------------------------------------------------------
option(TE_BUILD_SHADERS "Compile shaders (GLSL -> SPIR-V) tren host desktop" ${TE_HOST_DESKTOP})
if(TE_BUILD_SHADERS AND TE_HOST_DESKTOP)
  CPMAddPackage(
    NAME glslang
    GITHUB_REPOSITORY KhronosGroup/glslang
    GIT_TAG 15.1.0
    SYSTEM YES
    OPTIONS
      "ENABLE_OPT OFF" "ENABLE_HLSL OFF" "ENABLE_GLSLANG_BINARIES ON" "BUILD_EXTERNAL OFF"
      "ENABLE_SPVREMAPPER OFF" "GLSLANG_TESTS OFF" "GLSLANG_ENABLE_INSTALL OFF" "BUILD_SHARED_LIBS OFF"
      "ENABLE_GLSLANG_JS OFF" "ENABLE_RTTI OFF" "ENABLE_EXCEPTIONS OFF" "ENABLE_PCH OFF")
  # SPIRV-Cross: SPIR-V -> MSL (Metal) / ESSL (GLES3). Assertions thay exception de khop -fno-exceptions.
  CPMAddPackage(
    NAME SPIRV-Cross
    GITHUB_REPOSITORY KhronosGroup/SPIRV-Cross
    GIT_TAG vulkan-sdk-1.3.296.0
    SYSTEM YES
    OPTIONS
      "SPIRV_CROSS_CLI OFF" "SPIRV_CROSS_ENABLE_TESTS OFF" "SPIRV_CROSS_SHARED OFF" "SPIRV_CROSS_STATIC ON"
      "SPIRV_CROSS_ENABLE_GLSL ON" "SPIRV_CROSS_ENABLE_MSL ON" "SPIRV_CROSS_ENABLE_HLSL OFF"
      "SPIRV_CROSS_ENABLE_CPP OFF" "SPIRV_CROSS_ENABLE_REFLECT OFF" "SPIRV_CROSS_ENABLE_C_API OFF"
      "SPIRV_CROSS_ENABLE_UTIL OFF" "SPIRV_CROSS_SKIP_INSTALL ON" "SPIRV_CROSS_EXCEPTIONS_TO_ASSERTIONS ON"
      "SPIRV_CROSS_FORCE_PIC ON")
endif()

# ---------------------------------------------------------------------------
# Test & profiler
# ---------------------------------------------------------------------------
if(TE_BUILD_TESTS AND TE_HOST_DESKTOP)
  CPMAddPackage(
    NAME doctest
    GITHUB_REPOSITORY doctest/doctest
    VERSION 2.4.11
    SYSTEM YES
    OPTIONS "DOCTEST_WITH_TESTS OFF" "DOCTEST_NO_INSTALL ON" "CMAKE_POLICY_VERSION_MINIMUM 3.10")
endif()

if(TE_ENABLE_PROFILER)
  CPMAddPackage(
    NAME tracy
    GITHUB_REPOSITORY wolfpld/tracy
    GIT_TAG v0.11.1
    SYSTEM YES
    OPTIONS "TRACY_ENABLE ON" "TRACY_ON_DEMAND ON" "CMAKE_POLICY_VERSION_MINIMUM 3.10")
endif()
