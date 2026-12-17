te_add_module(ui
  SOURCES src/ui.cpp
  HEADERS include/te/ui/ui.h
  PUBLIC_DEPS te::core te::renderer te::resource
)
