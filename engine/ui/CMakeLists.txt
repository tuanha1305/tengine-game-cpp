te_add_module(ui
  SOURCES src/ui.cpp
  HEADERS include/te/ui/ui.h
  PUBLIC_DEPS te::core te::renderer te::resource
  PRIVATE_DEPS yogacore freetype
)
te_add_spirv_shaders(te_ui SHADERS ${CMAKE_SOURCE_DIR}/shaders/ui.vert ${CMAKE_SOURCE_DIR}/shaders/ui.frag)
