#version 450
// Tam giac phu man hinh (3 dinh, khong vertex buffer): ghep RT half-res VFX len swapchain.
layout(location = 0) out vec2 vUv;
void main() {
    vec2 p = vec2((gl_VertexIndex & 1) * 4.0 - 1.0, (gl_VertexIndex & 2) * 2.0 - 1.0);
    gl_Position = vec4(p, 0.0, 1.0);
    // Texture hang 0 = tren (quy uoc chung cac backend) -> lat v so voi NDC Y-up.
    vUv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
}
