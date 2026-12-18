#version 450
// Bong blob: dia toi mo dan ra mep, blend alpha len mau da sRGB.
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    float d = length(vUv);
    float a = (1.0 - smoothstep(0.3, 1.0, d)) * 0.6;
    outColor = vec4(0.0, 0.0, 0.0, a);
}
