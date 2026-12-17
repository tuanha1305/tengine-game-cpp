te_add_module(world
  SOURCES src/world.cpp
  HEADERS include/te/world/world.h
  PUBLIC_DEPS te::core te::resource te::renderer
)
