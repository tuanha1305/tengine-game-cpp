te_add_module(world
  SOURCES src/character_assembler.cpp src/world.cpp src/npc_spawner.cpp src/transform.cpp src/camera.cpp src/input_map.cpp src/character.cpp
          src/spatial_grid.cpp src/crowd.cpp
  HEADERS include/te/world/character_assembler.h include/te/world/world.h include/te/world/npc_spawner.h include/te/world/entity.h
          include/te/world/components.h include/te/world/transform.h include/te/world/camera.h
          include/te/world/input_map.h include/te/world/character.h include/te/world/zone.h
          include/te/world/spatial_grid.h include/te/world/crowd.h
  PUBLIC_DEPS te::core te::platform te::resource te::renderer te::physics te::audio EnTT::EnTT
)
