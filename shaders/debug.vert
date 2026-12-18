#version 450
// Debug overlay: vertex (pos, mau RGBA8). 2D: pos.xy = pixel man hinh (goc trai tren), transform = xoay man hinh x
// ortho; 3D: pos = world, transform = viewProj. Khong depth.
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec4 inColor;

layout(set = 0, binding = 0) uniform DebugData {
    mat4 transform;
} dbg;

layout(location = 0) out vec4 vColor;

void main() {
    gl_Position = dbg.transform * vec4(inPos, 1.0);
    vColor = inColor;
}
