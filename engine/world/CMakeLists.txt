te_add_module(world
  SOURCES src/world.cpp src/npc_spawner.cpp
  HEADERS include/te/world/world.h include/te/world/npc_spawner.h
  PUBLIC_DEPS te::core te::resource te::renderer
)
