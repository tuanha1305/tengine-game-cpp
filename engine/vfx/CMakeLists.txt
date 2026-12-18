te_add_module(vfx
  SOURCES src/vfx.cpp
  HEADERS include/te/vfx/vfx.h
  PUBLIC_DEPS te::core te::renderer te::resource te::world
)
te_add_spirv_shaders(te_vfx SHADERS ${CMAKE_SOURCE_DIR}/shaders/vfx.vert ${CMAKE_SOURCE_DIR}/shaders/vfx_mesh.vert
  ${CMAKE_SOURCE_DIR}/shaders/vfx.frag ${CMAKE_SOURCE_DIR}/shaders/vfx_composite.vert ${CMAKE_SOURCE_DIR}/shaders/vfx_composite.frag)
