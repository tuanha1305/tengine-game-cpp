te_add_module(vfx
  SOURCES src/vfx.cpp
  HEADERS include/te/vfx/vfx.h
  PUBLIC_DEPS te::core te::renderer te::world
)
