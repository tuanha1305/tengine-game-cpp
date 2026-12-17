include_directories(${CMAKE_SOURCE_DIR}/samples/common)
set(_srcs viewer_app.cpp viewer_app.h)
if(TE_HOST_DESKTOP)
  te_add_executable(sample_10_scene_viewer SOURCES main.cpp ${_srcs}
    DEPS te::renderer te::resource te::rhi te::platform FOLDER "samples")
endif()
