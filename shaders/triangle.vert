#version 450
// Phase 0 test shader (GLSL -> SPIR-V bang glslang). Slang thay the o Phase 1.
layout(location = 0) in vec2 inPos;
layout(location = 1) in vec4 inColor;

layout(set = 0, binding = 0) uniform FrameData {
    mat4 viewProj;
    vec4 timeParams; // x = time
} frame;

layout(set = 3, binding = 0) uniform ObjectData {
    mat4 model;
} object;

layout(location = 0) out vec4 vColor;

void main() {
    gl_Position = frame.viewProj * object.model * vec4(inPos, 0.0, 1.0);
    vColor = inColor;
}
