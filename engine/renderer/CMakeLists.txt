te_add_module(renderer
  SOURCES src/renderer.cpp
  HEADERS include/te/renderer/renderer.h
  PUBLIC_DEPS te::core te::rhi te::resource
)
