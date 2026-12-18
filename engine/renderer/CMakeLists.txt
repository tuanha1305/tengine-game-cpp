te_add_module(renderer
  SOURCES src/renderer.cpp src/scene_renderer.cpp
  HEADERS include/te/renderer/renderer.h include/te/renderer/scene_renderer.h
  PUBLIC_DEPS te::core te::rhi te::resource te::animation
)
te_add_spirv_shaders(te_renderer SHADERS ${CMAKE_SOURCE_DIR}/shaders/scene.vert ${CMAKE_SOURCE_DIR}/shaders/scene_skinned.vert ${CMAKE_SOURCE_DIR}/shaders/scene.frag)
