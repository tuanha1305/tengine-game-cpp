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
# Runtime: zstd (giai nen pak). Static, khong program/test, khong legacy.
# ---------------------------------------------------------------------------
CPMAddPackage(
  NAME zstd
  GITHUB_REPOSITORY facebook/zstd
  GIT_TAG v1.5.6
  SOURCE_SUBDIR build/cmake
  SYSTEM YES
  OPTIONS
    "ZSTD_BUILD_PROGRAMS OFF" "ZSTD_BUILD_SHARED OFF" "ZSTD_BUILD_STATIC ON" "ZSTD_BUILD_TESTS OFF"
    "ZSTD_LEGACY_SUPPORT OFF" "ZSTD_MULTITHREAD_SUPPORT OFF" "ZSTD_BUILD_CONTRIB OFF"
    "CMAKE_POLICY_VERSION_MINIMUM 3.10")
if(TARGET libzstd_static)
  # Header nam o lib/ cua source; target static khong export include dir khi dung ngoai install.
  target_include_directories(libzstd_static SYSTEM INTERFACE "$<BUILD_INTERFACE:${zstd_SOURCE_DIR}/lib>")
  set_target_properties(libzstd_static PROPERTIES FOLDER "third_party")
endif()

# ---------------------------------------------------------------------------
# EnTT (header-only): registry ECS cua world/ (docs/02 §4.6). Khong RTTI/exception van chay.
# ---------------------------------------------------------------------------
CPMAddPackage(
  NAME EnTT
  GITHUB_REPOSITORY skypjack/entt
  GIT_TAG v3.15.0
  SYSTEM YES
  OPTIONS "ENTT_INSTALL OFF" "ENTT_BUILD_TESTING OFF" "ENTT_BUILD_DOCS OFF")

# ---------------------------------------------------------------------------
# Recast/Detour (docs/02 §4.8): Detour cho runtime (navmesh query), Recast chi cooker dung (dung navmesh offline).
# Khong exception/RTTI, cap phat qua dtAlloc (malloc).
# ---------------------------------------------------------------------------
CPMAddPackage(
  NAME recastnavigation
  GITHUB_REPOSITORY recastnavigation/recastnavigation
  GIT_TAG v1.6.0
  SYSTEM YES
  OPTIONS "RECASTNAVIGATION_DEMO OFF" "RECASTNAVIGATION_TESTS OFF" "RECASTNAVIGATION_EXAMPLES OFF"
          "RECASTNAVIGATION_STATIC ON" "BUILD_SHARED_LIBS OFF" "CMAKE_POLICY_VERSION_MINIMUM 3.10")
if(recastnavigation_ADDED)
  foreach(t Recast Detour DetourCrowd DetourTileCache DebugUtils)
    if(TARGET ${t})
      set_target_properties(${t} PROPERTIES FOLDER "third_party" POSITION_INDEPENDENT_CODE ON)
      if(MSVC) # TeCompiler.cmake bo /EHsc toan cuc; Luau dung try/catch noi bo (ParseError) -> bat lai cho rieng Luau
        target_compile_options(${t} PRIVATE /EHsc)
      endif()
    endif()
  endforeach()
endif()

# ---------------------------------------------------------------------------
# stb (header-only, moi platform): stb_image cho cooker, stb_easy_font cho debug overlay cua renderer.
# ---------------------------------------------------------------------------
CPMAddPackage(
  NAME stb
  GITHUB_REPOSITORY nothings/stb
  GIT_TAG 5c205738c191bcb0abc65c4febfa9bd25ff35234
  DOWNLOAD_ONLY YES)
add_library(te_stb INTERFACE)
target_include_directories(te_stb SYSTEM INTERFACE "${stb_SOURCE_DIR}")

# ---------------------------------------------------------------------------
# miniaudio (docs/02 §4.10): engine am thanh header-only, backend he dieu hanh nap luc chay (dlopen) tru Apple (link
# framework, MA_NO_RUNTIME_LINKING). Vorbis qua extras/stb_vorbis.c trong cung repo. 1 TU rieng engine/audio/src/miniaudio_impl.cpp.
# ---------------------------------------------------------------------------
CPMAddPackage(
  NAME miniaudio
  GITHUB_REPOSITORY mackron/miniaudio
  GIT_TAG 0.11.26
  DOWNLOAD_ONLY YES)
add_library(te_miniaudio INTERFACE)
target_include_directories(te_miniaudio SYSTEM INTERFACE "${miniaudio_SOURCE_DIR}")
if(APPLE)
  target_link_libraries(te_miniaudio INTERFACE "-framework CoreFoundation" "-framework CoreAudio" "-framework AudioToolbox")
  if(TE_PLATFORM_IOS)
    target_link_libraries(te_miniaudio INTERFACE "-framework AVFoundation") # AVAudioSession
  else()
    target_link_libraries(te_miniaudio INTERFACE "-framework AudioUnit")
  endif()
  target_compile_definitions(te_miniaudio INTERFACE MA_NO_RUNTIME_LINKING=1)
elseif(UNIX AND NOT ANDROID)
  target_link_libraries(te_miniaudio INTERFACE ${CMAKE_DL_LIBS} m)
endif()

# ---------------------------------------------------------------------------
# Luau (docs/02 §4.12): VM + Compiler (compile offline trong cooker va hot-reload desktop). EXCLUDE_FROM_ALL de chi build
# target duoc link (Luau.Analysis/CodeGen khong dung). Luau tu build voi exception (noi bo), API C khong nem ra ngoai.
# ---------------------------------------------------------------------------
CPMAddPackage(
  NAME luau
  GITHUB_REPOSITORY luau-lang/luau
  GIT_TAG 0.750
  SYSTEM YES
  EXCLUDE_FROM_ALL YES
  OPTIONS "LUAU_BUILD_CLI OFF" "LUAU_BUILD_TESTS OFF" "LUAU_BUILD_WEB OFF" "LUAU_EXTERN_C ON"
          "CMAKE_POLICY_VERSION_MINIMUM 3.10")
if(luau_ADDED)
  foreach(t Luau.Ast Luau.Compiler Luau.VM Luau.Config Luau.CodeGen Luau.Analysis Luau.EqSat Luau.Require Luau.RequireNavigator Luau.CLI.lib)
    if(TARGET ${t})
      set_target_properties(${t} PROPERTIES FOLDER "third_party" POSITION_INDEPENDENT_CODE ON)
      if(MSVC) # TeCompiler.cmake bo /EHsc toan cuc; Luau dung try/catch noi bo (ParseError) -> bat lai cho rieng Luau
        target_compile_options(${t} PRIVATE /EHsc)
      endif()
    endif()
  endforeach()
endif()

# ---------------------------------------------------------------------------
# UI (docs/02 §4.11, docs/07): Yoga (layout flexbox) + FreeType (glyph cache). Moi platform. Khong zlib/png/harfbuzz/brotli
# (font TTF thuong, subset san).
# ---------------------------------------------------------------------------
CPMAddPackage(
  NAME yoga
  GITHUB_REPOSITORY facebook/yoga
  GIT_TAG v3.2.1
  DOWNLOAD_ONLY YES) # CMake goc keo GoogleTest cho tests -> chi add thu muc thu vien
if(yoga_ADDED)
  set(_te_saved_verbose "${CMAKE_VERBOSE_MAKEFILE}")
  add_subdirectory("${yoga_SOURCE_DIR}/yoga" "${CMAKE_BINARY_DIR}/_deps/yogacore-build" EXCLUDE_FROM_ALL SYSTEM)
  set(CMAKE_VERBOSE_MAKEFILE "${_te_saved_verbose}")
  if(TARGET yogacore)
    set_target_properties(yogacore PROPERTIES FOLDER "third_party" POSITION_INDEPENDENT_CODE ON
                          INTERPROCEDURAL_OPTIMIZATION OFF)
    target_include_directories(yogacore SYSTEM INTERFACE "${yoga_SOURCE_DIR}")
    if(MSVC)
      target_compile_options(yogacore PRIVATE /EHsc)
    endif()
  endif()
endif()
CPMAddPackage(
  NAME freetype
  GITHUB_REPOSITORY freetype/freetype
  GIT_TAG VER-2-13-3
  SYSTEM YES
  EXCLUDE_FROM_ALL YES
  OPTIONS "FT_DISABLE_ZLIB ON" "FT_DISABLE_BZIP2 ON" "FT_DISABLE_PNG ON" "FT_DISABLE_HARFBUZZ ON" "FT_DISABLE_BROTLI ON"
          "SKIP_INSTALL_ALL ON" "BUILD_SHARED_LIBS OFF" "CMAKE_POLICY_VERSION_MINIMUM 3.10")
if(freetype_ADDED AND TARGET freetype)
  set_target_properties(freetype PROPERTIES FOLDER "third_party" POSITION_INDEPENDENT_CODE ON)
endif()

# ---------------------------------------------------------------------------
# Tool offline (cooker): cgltf (header-only), meshoptimizer, pugixml (XML UI -> .uib).
# ---------------------------------------------------------------------------
if(TE_BUILD_TOOLS AND TE_HOST_DESKTOP)
  CPMAddPackage(
    NAME pugixml
    GITHUB_REPOSITORY zeux/pugixml
    GIT_TAG v1.14
    SYSTEM YES
    EXCLUDE_FROM_ALL YES
    OPTIONS "PUGIXML_NO_EXCEPTIONS ON" "PUGIXML_BUILD_SHARED_LIBS OFF" "PUGIXML_INSTALL OFF" "PUGIXML_BUILD_TESTS OFF"
            "CMAKE_POLICY_VERSION_MINIMUM 3.10")
  if(pugixml_ADDED AND TARGET pugixml-static)
    set_target_properties(pugixml-static PROPERTIES FOLDER "third_party")
    if(MSVC)
      target_compile_options(pugixml-static PRIVATE /EHsc) # <ostream> cua STL can unwind (C4530)
    endif()
  endif()
  CPMAddPackage(
    NAME cgltf
    GITHUB_REPOSITORY jkuhlmann/cgltf
    GIT_TAG v1.14
    DOWNLOAD_ONLY YES)
  CPMAddPackage(
    NAME meshoptimizer
    GITHUB_REPOSITORY zeux/meshoptimizer
    GIT_TAG v0.22
    SYSTEM YES
    OPTIONS "MESHOPT_BUILD_DEMO OFF" "MESHOPT_BUILD_GLTFPACK OFF" "MESHOPT_BUILD_SHARED_LIBS OFF"
            "MESHOPT_INSTALL OFF")
  add_library(te_cgltf INTERFACE)
  target_include_directories(te_cgltf SYSTEM INTERFACE "${cgltf_SOURCE_DIR}")
  if(TARGET meshoptimizer)
    set_target_properties(meshoptimizer PROPERTIES FOLDER "third_party")
  endif()
endif()

# ---------------------------------------------------------------------------
# astcenc (Arm): encoder ASTC cho cooker + decoder phan mem cho runtime desktop (TE_ASTC_DECODE).
# 1 ISA moi lan configure: x86-64 -> SSE4.1 (moi CPU tu 2008), arm64 -> NEON. Target: astcenc-<isa>-static.
# ---------------------------------------------------------------------------
if((TE_BUILD_TOOLS AND TE_HOST_DESKTOP) OR TE_ASTC_DECODE)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64|ARM64")
    set(_te_astc_isa neon)
    set(_te_astc_isa_opt "ASTCENC_ISA_NEON ON")
  else()
    set(_te_astc_isa sse4.1)
    set(_te_astc_isa_opt "ASTCENC_ISA_SSE41 ON")
  endif()
  # astcenc o Debug (-O0 / /Od /RTC1) cham ~10x -> ep -O2 cho rieng thu vien nay (tool offline + decode dev).
  set(_te_saved_debug_flags "${CMAKE_CXX_FLAGS_DEBUG}")
  if(MSVC)
    string(REGEX REPLACE "/RTC1|/Od" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} /O2")
  else()
    set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -O2")
  endif()
  CPMAddPackage(
    NAME astcenc
    GITHUB_REPOSITORY ARM-software/astc-encoder
    GIT_TAG 5.3.0
    SYSTEM YES
    OPTIONS "ASTCENC_CLI OFF" "ASTCENC_WERROR OFF" "ASTCENC_UNIVERSAL_BUILD OFF" "ASTCENC_SHAREDLIB OFF"
            "ASTCENC_UNITTEST OFF" ${_te_astc_isa_opt})
  set(CMAKE_CXX_FLAGS_DEBUG "${_te_saved_debug_flags}")
  add_library(te_astcenc INTERFACE)
  target_link_libraries(te_astcenc INTERFACE astcenc-${_te_astc_isa}-static)
  target_include_directories(te_astcenc SYSTEM INTERFACE "${astcenc_SOURCE_DIR}/Source")
  set_target_properties(astcenc-${_te_astc_isa}-static PROPERTIES FOLDER "third_party")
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

# ---------------------------------------------------------------------------
# KCP (docs/02 §4.13): ARQ tren UDP cho transport chinh cua net/. 1 file C, bien dich rieng tat warning.
# ---------------------------------------------------------------------------
CPMAddPackage(
  NAME kcp
  GITHUB_REPOSITORY skywind3000/kcp
  GIT_TAG 1.7
  DOWNLOAD_ONLY YES)
add_library(te_kcp STATIC "${kcp_SOURCE_DIR}/ikcp.c")
target_include_directories(te_kcp SYSTEM PUBLIC "${kcp_SOURCE_DIR}")
set_target_properties(te_kcp PROPERTIES FOLDER "third_party" POSITION_INDEPENDENT_CODE ON)
target_compile_options(te_kcp PRIVATE "$<IF:$<C_COMPILER_ID:MSVC>,/w,-w>")

# ---------------------------------------------------------------------------
# Monocypher (docs/02 §4.13): X25519 + XChaCha20-Poly1305 + BLAKE2b cho session crypto. Cung thuat toan/wire voi
# libsodium (crypto_aead_xchacha20poly1305_ietf, crypto_scalarmult) nhung chi 1 file C ~2k dong, khong can build system
# rieng tren Android/iOS -> chon thay libsodium (server dung libsodium van tuong thich).
# ---------------------------------------------------------------------------
CPMAddPackage(
  NAME monocypher
  GITHUB_REPOSITORY LoupVaillant/Monocypher
  GIT_TAG 4.0.3
  DOWNLOAD_ONLY YES)
add_library(te_monocypher STATIC "${monocypher_SOURCE_DIR}/src/monocypher.c")
target_include_directories(te_monocypher SYSTEM PUBLIC "${monocypher_SOURCE_DIR}/src")
set_target_properties(te_monocypher PROPERTIES FOLDER "third_party" POSITION_INDEPENDENT_CODE ON)
target_compile_options(te_monocypher PRIVATE "$<IF:$<C_COMPILER_ID:MSVC>,/w,-w>")

# ---------------------------------------------------------------------------
# Dear ImGui (editor desktop, roadmap 64): chi khi build tool tren host desktop. Backend platform = SDL3 cua minh,
# backend renderer = te::editor ImGuiRhiRenderer (RHI). Khong ap -Werror cua minh len code ho.
# ---------------------------------------------------------------------------
if(TE_HOST_DESKTOP AND TE_BUILD_TOOLS)
  CPMAddPackage(
    NAME imgui
    GITHUB_REPOSITORY ocornut/imgui
    GIT_TAG v1.92.9
    DOWNLOAD_ONLY YES)
  add_library(te_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp)
  target_include_directories(te_imgui SYSTEM PUBLIC "${imgui_SOURCE_DIR}" "${imgui_SOURCE_DIR}/backends")
  target_link_libraries(te_imgui PUBLIC SDL3::SDL3-static)
  target_compile_definitions(te_imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS)
  target_compile_features(te_imgui PUBLIC cxx_std_17)
  set_target_properties(te_imgui PROPERTIES FOLDER "third_party")
endif()
