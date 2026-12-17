set(TE_RHI_SOURCES src/rhi.cpp)
set(TE_RHI_DEFS "")
set(TE_RHI_PRIVATE_DEPS "")

if(TE_RHI_NULL)
  list(APPEND TE_RHI_SOURCES src/null/null_device.cpp)
endif()
# Backend that: chi bat define khi da co source, tranh loi link symbol chua ton tai.
if(TE_RHI_VULKAN AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/vulkan/vulkan_device.cpp)
  list(APPEND TE_RHI_DEFS TE_RHI_VULKAN=1 VK_NO_PROTOTYPES)
  file(GLOB _vk_src CONFIGURE_DEPENDS src/vulkan/*.cpp)
  list(APPEND TE_RHI_SOURCES ${_vk_src})
  list(APPEND TE_RHI_PRIVATE_DEPS volk::volk Vulkan::Headers GPUOpen::VulkanMemoryAllocator)
  if(TE_PLATFORM_ANDROID AND TE_ANDROID_SWAPPY)
    # AGDK Frame Pacing (prefab tu Gradle: androidx.games:games-frame-pacing). Build CMake thuan (CI) -> tat.
    find_package(games-frame-pacing REQUIRED CONFIG)
    list(APPEND TE_RHI_DEFS TE_HAS_SWAPPY=1)
    list(APPEND TE_RHI_PRIVATE_DEPS games-frame-pacing::swappy_static android log)
  endif()
  # VMA implementation: header ben thu ba, tat warning rieng cho TU nay.
  set_source_files_properties(src/vulkan/vma_impl.cpp PROPERTIES
    COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>")
endif()
if(TE_RHI_METAL AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/metal/metal_device.mm)
  list(APPEND TE_RHI_DEFS TE_RHI_METAL=1)
  file(GLOB _mtl_mm CONFIGURE_DEPENDS src/metal/*.mm)
  file(GLOB _mtl_cpp CONFIGURE_DEPENDS src/metal/*.cpp)
  list(APPEND TE_RHI_SOURCES ${_mtl_mm} ${_mtl_cpp})
  # Objective-C++ voi ARC; (__bridge T*) la cast kieu C bat buoc.
  set_source_files_properties(${_mtl_mm} PROPERTIES COMPILE_OPTIONS "-fobjc-arc;-Wno-old-style-cast")
  list(APPEND TE_RHI_PRIVATE_DEPS "-framework Metal" "-framework QuartzCore" "-framework Foundation"
                                  "-framework CoreGraphics")
endif()
if(TE_RHI_GLES3 AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/gles3/gles3_device.cpp)
  list(APPEND TE_RHI_DEFS TE_RHI_GLES3=1)
  file(GLOB _gles_src CONFIGURE_DEPENDS src/gles3/*.cpp)
  list(APPEND TE_RHI_SOURCES ${_gles_src})
  # Header GLES3 Khronos vendored (desktop khong co); ham GL nap dong qua getProcAddress. Android: EGL + dl.
  set(TE_RHI_GLES_INCLUDE ${CMAKE_CURRENT_SOURCE_DIR}/src/gles3/khronos)
  if(TE_PLATFORM_ANDROID)
    list(APPEND TE_RHI_PRIVATE_DEPS EGL dl)
  endif()
endif()

te_add_module(rhi
  SOURCES ${TE_RHI_SOURCES}
  HEADERS include/te/rhi/rhi.h
  PUBLIC_DEPS te::core
  PRIVATE_DEPS ${TE_RHI_PRIVATE_DEPS}
)
# Backend defines chi o PRIVATE: lop tren hoi qua isBackendCompiled(), khong #ifdef.
if(TE_RHI_DEFS)
  target_compile_definitions(te_rhi PRIVATE ${TE_RHI_DEFS})
endif()
if(TE_RHI_GLES_INCLUDE)
  target_include_directories(te_rhi SYSTEM PRIVATE ${TE_RHI_GLES_INCLUDE})
endif()
