te_add_module(physics
  SOURCES src/physics.cpp
  HEADERS include/te/physics/physics.h
  PUBLIC_DEPS te::core te::world
)
