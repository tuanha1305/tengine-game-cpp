#version 450
// UI (te::ui): vertex (pos px, uv, mau RGBA8). transform = xoay man hinh x ortho(px). Khong depth.
layout(location = 0) in vec2 inPos;
layout(location = 1) in vec2 inUv;
layout(location = 2) in vec4 inColor;

layout(set = 0, binding = 0) uniform UiData {
    mat4 transform;
    vec4 params; // x = 1: texture la mask R8 (chu)
} ui;

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColor;

void main() {
    gl_Position = ui.transform * vec4(inPos, 0.0, 1.0);
    vUv = inUv;
    vColor = inColor;
}
