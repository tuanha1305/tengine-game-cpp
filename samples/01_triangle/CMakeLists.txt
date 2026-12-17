if(NOT TE_HOST_DESKTOP)
  return()
endif()
te_add_executable(sample_01_triangle SOURCES main.cpp DEPS te::rhi te::platform FOLDER "samples")
te_add_spirv_shaders(sample_01_triangle SHADERS
  ${CMAKE_SOURCE_DIR}/shaders/triangle.vert
  ${CMAKE_SOURCE_DIR}/shaders/triangle.frag)
