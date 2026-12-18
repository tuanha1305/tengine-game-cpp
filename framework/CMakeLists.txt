add_library(te_framework STATIC
  src/mmo_client.cpp src/replication.cpp src/patch.cpp src/dev_server.cpp
  include/te/framework/mmo_client.h include/te/framework/replication.h include/te/framework/patch.h
  include/te/framework/dev_server.h)
add_library(te::framework ALIAS te_framework)
target_include_directories(te_framework PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>) # game/protocol/gen/protocol.h
target_link_libraries(te_framework PUBLIC te::runtime te::net te::world PRIVATE te::compiler_flags)
set_target_properties(te_framework PROPERTIES FOLDER "framework")
