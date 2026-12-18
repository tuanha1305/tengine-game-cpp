te_add_module(script
  SOURCES src/script.cpp
  HEADERS include/te/script/script.h
  PUBLIC_DEPS te::core te::world te::ui te::vfx
  PRIVATE_DEPS Luau.VM Luau.Compiler
)
