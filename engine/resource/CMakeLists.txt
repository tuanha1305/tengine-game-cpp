te_add_module(resource
  SOURCES src/resource.cpp src/pak.cpp src/asset_format.cpp
  HEADERS include/te/resource/resource.h include/te/resource/asset_format.h include/te/resource/asset_views.h
          include/te/resource/pak.h include/te/resource/vertex_packing.h
  PUBLIC_DEPS te::core te::platform
  PRIVATE_DEPS libzstd_static
)
