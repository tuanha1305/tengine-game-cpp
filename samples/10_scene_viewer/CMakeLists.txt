include_directories(${CMAKE_SOURCE_DIR}/samples/common)
set(_srcs viewer_app.cpp viewer_character.cpp viewer_app.h)
if(TE_HOST_DESKTOP)
  te_add_executable(sample_10_scene_viewer SOURCES main.cpp ${_srcs}
    DEPS te::framework te::world te::script te::vfx te::renderer te::resource te::rhi te::platform Luau.VM FOLDER "samples")
elseif(TE_PLATFORM_ANDROID AND TE_ANDROID_GAMEACTIVITY)
  # APK flavor "viewer" (platforms/android): pak nap tu assets (thu muc cooked/ cua repo).
  add_library(te_sample_10_scene_viewer SHARED main_android.cpp ${_srcs})
  target_link_libraries(te_sample_10_scene_viewer PRIVATE te::compiler_flags te::platform_defs te::framework te::world te::script te::vfx te::renderer
    te::resource te::rhi te::platform Luau.VM android)
  target_link_options(te_sample_10_scene_viewer PRIVATE
    -u Java_com_google_androidgamesdk_GameActivity_initializeNativeCode)
endif()
