#version 450
// UI (te::ui): anh RGBA8 (mau x tex) hoac mask R8 cho chu (alpha x tex.r). Blend alpha thang.
layout(set = 0, binding = 0) uniform UiData {
    mat4 transform;
    vec4 params;
} ui;
layout(set = 1, binding = 0) uniform texture2D uTex;
layout(set = 1, binding = 1) uniform sampler uSampler;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 t = texture(sampler2D(uTex, uSampler), vUv);
    outColor = ui.params.x > 0.5 ? vec4(vColor.rgb, vColor.a * t.r) : vColor * t;
}
