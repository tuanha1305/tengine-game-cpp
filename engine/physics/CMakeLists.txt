te_add_module(physics
  SOURCES src/physics.cpp src/collision_mesh.cpp src/character_controller.cpp src/navmesh.cpp
  HEADERS include/te/physics/physics.h include/te/physics/collision_mesh.h include/te/physics/character_controller.h
          include/te/physics/navmesh.h
  PUBLIC_DEPS te::core te::resource
  PRIVATE_DEPS Detour
)
