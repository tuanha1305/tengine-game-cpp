te_add_executable(sample_04_net_echo SOURCES main.cpp DEPS te::net FOLDER "samples")
target_include_directories(sample_04_net_echo PRIVATE ${CMAKE_SOURCE_DIR}) # game/protocol/gen/protocol.h
