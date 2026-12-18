te_add_module(animation
  SOURCES src/animation.cpp src/skeleton.cpp
  HEADERS include/te/animation/animation.h include/te/animation/skeleton.h
  PUBLIC_DEPS te::core te::resource
)
