#version 450
// Golden test RHI: tam giac mau phang, khong uniform. Kiem tra clip space (Y len) giong nhau giua cac backend.
layout(location = 0) in vec2 inPos;
layout(location = 1) in vec4 inColor;
layout(location = 0) out vec4 vColor;
void main() {
    gl_Position = vec4(inPos, 0.5, 1.0);
    vColor = inColor;
}
