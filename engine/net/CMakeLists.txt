te_add_module(net
  SOURCES src/net.cpp src/transport.cpp src/session.cpp src/server.cpp src/crypto.cpp
  HEADERS include/te/net/net.h include/te/net/transport.h include/te/net/session.h include/te/net/protocol.h include/te/net/server.h include/te/net/crypto.h
  PUBLIC_DEPS te::core te::platform
  PRIVATE_DEPS te_kcp te_monocypher
)
