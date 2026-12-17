include_directories(${CMAKE_SOURCE_DIR}/samples/common)
set(_srcs stress_app.cpp stress_app.h)
set(_shaders ${CMAKE_SOURCE_DIR}/shaders/stress_dynamic.vert ${CMAKE_SOURCE_DIR}/shaders/stress_instanced.vert
             ${CMAKE_SOURCE_DIR}/shaders/stress.frag)
if(TE_HOST_DESKTOP)
  te_add_executable(sample_03_rhi_stress SOURCES main.cpp ${_srcs} DEPS te::rhi te::platform FOLDER "samples")
  te_add_spirv_shaders(sample_03_rhi_stress SHADERS ${_shaders})
elseif(TE_PLATFORM_ANDROID AND TE_ANDROID_GAMEACTIVITY)
  add_library(te_sample_03_rhi_stress SHARED main_android.cpp ${_srcs})
  target_link_libraries(te_sample_03_rhi_stress PRIVATE te::compiler_flags te::platform_defs te::rhi te::platform)
  te_add_spirv_shaders(te_sample_03_rhi_stress SHADERS ${_shaders})
  target_link_options(te_sample_03_rhi_stress PRIVATE
    -u Java_com_google_androidgamesdk_GameActivity_initializeNativeCode)
endif()
