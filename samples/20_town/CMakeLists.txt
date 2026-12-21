# Sample 20_town (roadmap 65): thanh pho 1 cell + dam dong 60 nhan vat + UI tui do/chat/doi thoai Luau. Host dung chung
# voi sample 10 (main.cpp / main_android.cpp + ViewerApp, TE_TOWN=1) + TownApp (town_app.cpp). Cook UI/script:
# te_cooker ... --ui samples/20_town/ui --script samples/20_town/scripts (cung bo pak zones).
set(_viewer ${CMAKE_SOURCE_DIR}/samples/10_scene_viewer)
include_directories(${CMAKE_SOURCE_DIR}/samples/common ${_viewer} ${CMAKE_CURRENT_SOURCE_DIR})
set(_srcs town_app.cpp town_app.h ${_viewer}/viewer_app.cpp ${_viewer}/viewer_character.cpp ${_viewer}/viewer_app.h)
if(TE_HOST_DESKTOP)
  te_add_executable(sample_20_town SOURCES ${_viewer}/main.cpp ${_srcs}
    DEPS te::framework te::world te::script te::vfx te::renderer te::resource te::rhi te::platform Luau.VM FOLDER "samples")
  target_compile_definitions(sample_20_town PRIVATE TE_TOWN=1)
elseif(TE_PLATFORM_ANDROID AND TE_ANDROID_GAMEACTIVITY)
  # APK flavor "town" (platforms/android): cung pak cooked/ voi flavor viewer.
  add_library(te_sample_20_town SHARED ${_viewer}/main_android.cpp ${_srcs})
  target_compile_definitions(te_sample_20_town PRIVATE TE_TOWN=1)
  target_link_libraries(te_sample_20_town PRIVATE te::compiler_flags te::platform_defs te::framework te::world te::script te::vfx te::renderer
    te::resource te::rhi te::platform Luau.VM android)
  target_link_options(te_sample_20_town PRIVATE
    -u Java_com_google_androidgamesdk_GameActivity_initializeNativeCode)
endif()
