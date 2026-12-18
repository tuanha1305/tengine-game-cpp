# te::editor (roadmap 64): Dear ImGui tren RHI + panel editor (hierarchy/inspector/dat object/material/CVar/play-in-editor/
# device remote). Chi desktop + TE_BUILD_TOOLS. App (te_editor = viewer + editor) cung cap EditorContext.
add_library(te_editor_lib STATIC
  src/imgui_rhi.cpp src/editor.cpp
  include/te/editor/imgui_rhi.h include/te/editor/editor.h)
add_library(te::editor ALIAS te_editor_lib)
target_include_directories(te_editor_lib PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(te_editor_lib PUBLIC te::framework te::renderer te::platform te_imgui PRIVATE te::compiler_flags)
te_add_spirv_shaders(te_editor_lib SHADERS ${CMAKE_SOURCE_DIR}/shaders/editor.vert ${CMAKE_SOURCE_DIR}/shaders/editor.frag)
set_target_properties(te_editor_lib PROPERTIES FOLDER "editor")
