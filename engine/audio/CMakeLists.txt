te_add_module(audio
  SOURCES src/audio.cpp src/miniaudio_impl.cpp
  HEADERS include/te/audio/audio.h src/miniaudio_config.h
  PUBLIC_DEPS te::core te::platform te::resource
  PRIVATE_DEPS te_miniaudio
)
# miniaudio + stb_vorbis: ma nguon ben thu 3, tat warning cho rieng TU implementation
set_source_files_properties(src/miniaudio_impl.cpp PROPERTIES COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>")
# iOS: miniaudio keo AVFoundation (Objective-C, AVAudioSession) vao TU implementation -> phai bien dich nhu Objective-C++
if(TE_PLATFORM_IOS)
  set_source_files_properties(src/miniaudio_impl.cpp PROPERTIES LANGUAGE OBJCXX)
endif()
