te_add_module(resource
  SOURCES src/resource.cpp src/pak.cpp src/manifest.cpp src/asset_format.cpp src/texture_decode.cpp
  HEADERS include/te/resource/character.h include/te/resource/resource.h include/te/resource/asset_format.h include/te/resource/asset_views.h
          include/te/resource/pak.h include/te/resource/manifest.h include/te/resource/vertex_packing.h include/te/resource/texture_decode.h
  PUBLIC_DEPS te::core te::platform
  PRIVATE_DEPS libzstd_static
)
if(TE_ASTC_DECODE)
  target_link_libraries(te_resource PRIVATE te_astcenc)
  target_compile_definitions(te_resource PRIVATE TE_ASTC_DECODE=1)
endif()
