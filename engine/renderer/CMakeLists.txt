te_add_module(renderer
  SOURCES src/renderer.cpp src/scene_renderer.cpp src/debug_draw.cpp src/debug_font.cpp src/quality.cpp
  HEADERS include/te/renderer/renderer.h include/te/renderer/scene_renderer.h include/te/renderer/debug_draw.h include/te/renderer/quality.h
  PUBLIC_DEPS te::core te::rhi te::resource te::animation
  PRIVATE_DEPS te_stb
)
te_add_spirv_shaders(te_renderer SHADERS ${CMAKE_SOURCE_DIR}/shaders/scene.vert ${CMAKE_SOURCE_DIR}/shaders/scene_skinned.vert ${CMAKE_SOURCE_DIR}/shaders/scene.frag ${CMAKE_SOURCE_DIR}/shaders/debug.vert ${CMAKE_SOURCE_DIR}/shaders/debug.frag
  ${CMAKE_SOURCE_DIR}/shaders/shadow.vert ${CMAKE_SOURCE_DIR}/shaders/shadow_skinned.vert ${CMAKE_SOURCE_DIR}/shaders/shadow.frag
  ${CMAKE_SOURCE_DIR}/shaders/blob.vert ${CMAKE_SOURCE_DIR}/shaders/blob.frag)
