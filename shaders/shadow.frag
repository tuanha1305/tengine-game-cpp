#version 450
#extension GL_GOOGLE_include_directive : require
// Pass bong: khong color target; chi discard theo alpha test cua material (set1 nhu scene.frag).
layout(set = 1, binding = 0) uniform texture2D uBaseColor;
layout(set = 1, binding = 1) uniform sampler uSampler;
#include "scene_material.glsl"

layout(location = 0) in vec2 vUv;

void main() {
    if (material.params.x > 0.0) {
        float a = (material.params.z > 0.5 ? 1.0 : texture(sampler2D(uBaseColor, uSampler), vUv).a) * material.baseColor.a;
        if (a < material.params.x) {
            discard;
        }
    }
}
