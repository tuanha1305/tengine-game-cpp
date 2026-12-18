#version 450
// Editor (te::editor ImGui): vertex ImDrawVert (pos px logic, uv, mau RGBA8). transform = xoay man hinh x ortho(DisplayPos/Size).
layout(location = 0) in vec2 inPos;
layout(location = 1) in vec2 inUv;
layout(location = 2) in vec4 inColor;

layout(set = 0, binding = 0) uniform EditorData {
    mat4 transform;
} ed;

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColor;

void main() {
    gl_Position = ed.transform * vec4(inPos, 0.0, 1.0);
    vUv = inUv;
    vColor = inColor;
}
