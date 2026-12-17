te_add_module(runtime
  SOURCES src/engine.cpp
  HEADERS include/te/runtime/engine.h
  PUBLIC_DEPS te::core te::platform te::rhi te::resource te::renderer te::world te::animation
              te::physics te::vfx te::audio te::ui te::script te::net
)
