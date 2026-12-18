// Implementation miniaudio + stb_vorbis (1 TU, warning tat qua COMPILE_OPTIONS -w trong CMakeLists).
#include "miniaudio_config.h"

#define STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c"

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#undef STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c"
