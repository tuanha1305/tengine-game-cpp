te_add_module(net
  SOURCES src/net.cpp
  HEADERS include/te/net/net.h
  PUBLIC_DEPS te::core te::platform
)
