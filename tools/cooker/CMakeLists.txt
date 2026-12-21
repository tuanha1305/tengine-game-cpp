te_add_executable(te_cooker
  SOURCES main.cpp cook_character.h cook_character.cpp cook_types.h import_gltf.h import_gltf.cpp import_lacmap.h import_lacmap.cpp json_lite.h json_lite.cpp cook_texture.h cook_texture.cpp
          cook_mesh.h cook_mesh.cpp cook_material.h cook_material.cpp cook_scene.h cook_scene.cpp cook_overrides.h cook_overrides.cpp
          cook_atlas.h cook_atlas.cpp cook_merge.h cook_merge.cpp cook_hlod.h cook_hlod.cpp cook_pvs.h cook_pvs.cpp cook_skeleton.h cook_skeleton.cpp cook_spawns.h cook_spawns.cpp cook_physics.h cook_physics.cpp cook_audio.h cook_audio.cpp cook_script.h cook_script.cpp cook_ui.h cook_ui.cpp cook_vfx.h cook_vfx.cpp cook_bvh.h cook_light.h cook_light.cpp cook_cache.h cook_cache.cpp
          third_party_impl.cpp
  DEPS te::core te::platform te::resource te::rhi te::physics te::audio Luau.Compiler pugixml-static te_cgltf te_stb meshoptimizer te_astcenc Recast Detour
  FOLDER "tools")
