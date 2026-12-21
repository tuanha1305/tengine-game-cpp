te_add_module(animation
  SOURCES src/controller.cpp src/animation.cpp src/skeleton.cpp
  HEADERS include/te/animation/controller.h include/te/animation/animation.h include/te/animation/skeleton.h
  PUBLIC_DEPS te::core te::resource
)
