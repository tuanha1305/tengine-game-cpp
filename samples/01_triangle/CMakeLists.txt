include_directories(${CMAKE_SOURCE_DIR}/samples/common)
if(TE_HOST_DESKTOP)
  te_add_executable(sample_01_triangle SOURCES main.cpp triangle_app.cpp triangle_app.h
    DEPS te::rhi te::platform FOLDER "samples")
  te_add_spirv_shaders(sample_01_triangle SHADERS
    ${CMAKE_SOURCE_DIR}/shaders/triangle.vert
    ${CMAKE_SOURCE_DIR}/shaders/triangle.frag)
elseif(TE_PLATFORM_ANDROID AND TE_ANDROID_GAMEACTIVITY)
  # Shared lib nap boi GameActivity (android.app.lib_name trong AndroidManifest).
  add_library(te_sample_01_triangle SHARED main_android.cpp triangle_app.cpp triangle_app.h)
  target_link_libraries(te_sample_01_triangle PRIVATE te::compiler_flags te::platform_defs te::rhi te::platform)
  te_add_spirv_shaders(te_sample_01_triangle SHADERS
    ${CMAKE_SOURCE_DIR}/shaders/triangle.vert
    ${CMAKE_SOURCE_DIR}/shaders/triangle.frag)
  # Giu JNI entry cua GameActivity khi link static.
  target_link_options(te_sample_01_triangle PRIVATE
    -u Java_com_google_androidgamesdk_GameActivity_initializeNativeCode)
endif()
