add_library(te_framework STATIC
  src/mmo_client.cpp src/replication.cpp src/patch.cpp src/dev_server.cpp src/combat.cpp src/script_glue.cpp src/remote.cpp src/placements.cpp
  include/te/framework/mmo_client.h include/te/framework/replication.h include/te/framework/patch.h
  include/te/framework/dev_server.h include/te/framework/combat.h include/te/framework/remote.h
  include/te/framework/placements.h)
add_library(te::framework ALIAS te_framework)
target_include_directories(te_framework PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>) # game/protocol/gen/protocol.h
target_link_libraries(te_framework PUBLIC te::runtime te::net te::world PRIVATE te::compiler_flags Luau.VM) # Luau.VM: header lua.h cho te.net/te.combat
set_target_properties(te_framework PROPERTIES FOLDER "framework")
