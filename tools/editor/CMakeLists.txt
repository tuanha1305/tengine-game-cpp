# te_editor: viewer (samples/10_scene_viewer) + te::editor (ImGui) trong 1 exe: cung runtime, cung CLI (--manifest/--scene/
# --server/...), them panel editor va --placements <file>. TE_EDITOR=1 bat nhanh editor trong main.cpp/viewer_app.cpp.
set(_viewer ${CMAKE_SOURCE_DIR}/samples/10_scene_viewer)
te_add_executable(te_editor SOURCES ${_viewer}/main.cpp ${_viewer}/viewer_app.cpp ${_viewer}/viewer_character.cpp ${_viewer}/viewer_app.h
  DEPS te::editor te::framework te::world te::script te::vfx te::renderer te::resource te::rhi te::platform Luau.VM FOLDER "tools")
target_include_directories(te_editor PRIVATE ${CMAKE_SOURCE_DIR}/samples/common)
target_compile_definitions(te_editor PRIVATE TE_EDITOR=1)
