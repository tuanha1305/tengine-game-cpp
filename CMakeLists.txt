cmake_minimum_required(VERSION 3.28)

project(TEngine
  VERSION 0.1.0
  DESCRIPTION "Engine 3D C++20 cho MMORPG tien hiep mobile (Android/iOS), nham may yeu"
  LANGUAGES C CXX)

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
option(TE_BUILD_TESTS     "Build unit tests (doctest)"                 ON)
option(TE_BUILD_SAMPLES   "Build samples"                              ON)
option(TE_BUILD_TOOLS     "Build offline tools (cooker, shaderc)"      ON)
option(TE_ENABLE_ASSERTS  "Enable TE_ASSERT in all configs"            ON)
option(TE_ENABLE_PROFILER "Enable Tracy profiler hooks"                OFF)
option(TE_ENABLE_HOTRELOAD "Enable asset/shader hot-reload (desktop)"  ON)
option(TE_WARNINGS_AS_ERRORS "Treat warnings as errors"                ON)
option(TE_ALLOW_REFERENCE_ASSETS "Cho phep runtime mount pak asset Reference (docs/06 §0). Build Store/ship: OFF" ON)
option(TE_ANDROID_GAMEACTIVITY "Android: host GameActivity (prefab, chi khi build qua Gradle)" OFF)
option(TE_ANDROID_SWAPPY "Android: frame pacing Swappy trong backend Vulkan (prefab games-frame-pacing)" OFF)

# Backends: mac dinh theo platform; co the bat tat tay.
if(ANDROID)
  set(_te_vk ON)
  set(_te_mtl OFF)
  set(_te_gles ON)
elseif(APPLE)
  set(_te_vk OFF)
  set(_te_mtl ON)
  set(_te_gles OFF)
else()
  set(_te_vk ON)
  set(_te_mtl OFF)
  set(_te_gles ON) # desktop: context ES 3.0 qua SDL (NVIDIA/AMD/Mesa ho tro ES profile) de test backend
endif()
option(TE_RHI_VULKAN "Build Vulkan RHI backend"    ${_te_vk})
option(TE_RHI_METAL  "Build Metal RHI backend"     ${_te_mtl})
option(TE_RHI_GLES3  "Build OpenGL ES 3.0 backend" ${_te_gles})
option(TE_RHI_NULL   "Build null RHI backend (tests/headless)" ON)

# ---------------------------------------------------------------------------
# Global settings
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(APPLE)
  enable_language(OBJCXX) # backend Metal (.mm)
  set(CMAKE_OBJCXX_STANDARD 20)
  set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
  set(CMAKE_OBJCXX_EXTENSIONS OFF)
endif()
set(CMAKE_CXX_SCAN_FOR_MODULES OFF) # khong dung C++20 modules; tranh buoc scan cham
set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(TePlatform)
# Desktop dev: giai nen ASTC bang phan mem (astcenc) khi GPU khong ho tro (NVIDIA/AMD/Intel desktop),
# de 1 pak mobile chay duoc ca tren PC. Mobile: OFF (GPU co ASTC; khong keo astcenc vao binary).
option(TE_ASTC_DECODE "Desktop: giai nen ASTC phan mem khi GPU khong ho tro" ${TE_HOST_DESKTOP})
if(NOT TE_HOST_DESKTOP)
  set(TE_ASTC_DECODE OFF)
endif()
include(TeCompiler)
include(TeModule)
include(Dependencies)
include(TeShaders)

# ---------------------------------------------------------------------------
# Engine modules (phu thuoc chi di xuong; xem docs/02-kien-truc-engine.md §2)
# ---------------------------------------------------------------------------
if(TE_BUILD_SHADERS AND TE_HOST_DESKTOP)
  # te_spv2msl/te_spv2glsl: can cho te_add_spirv_shaders cua module engine (renderer) va sample.
  add_subdirectory(tools/shaderc)
endif()

add_subdirectory(engine/core)
add_subdirectory(engine/platform)
add_subdirectory(engine/rhi)
add_subdirectory(engine/resource)
add_subdirectory(engine/animation)
add_subdirectory(engine/renderer)
add_subdirectory(engine/world)
add_subdirectory(engine/physics)
add_subdirectory(engine/vfx)
add_subdirectory(engine/audio)
add_subdirectory(engine/ui)
add_subdirectory(engine/script)
add_subdirectory(engine/net)
add_subdirectory(engine/runtime)
add_subdirectory(framework)

if(TE_BUILD_TOOLS AND TE_HOST_DESKTOP)
  add_subdirectory(editor) # te::editor: Dear ImGui tren RHI + panel (roadmap 64), chi desktop
  add_subdirectory(tools)
endif()
if(TE_BUILD_SAMPLES)
  add_subdirectory(samples)
endif()
if(TE_BUILD_TESTS AND TE_HOST_DESKTOP)
  enable_testing()
  add_subdirectory(tests)
endif()

te_print_summary()
