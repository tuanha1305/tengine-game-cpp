te_add_module(audio
  SOURCES src/audio.cpp
  HEADERS include/te/audio/audio.h
  PUBLIC_DEPS te::core te::platform te::resource
)
