# tools/shaderc

Phase 0: `te_spv2msl` — SPIR-V → MSL bằng SPIRV-Cross, đóng gói blob (`te/rhi/shader_blob.h`): header + bảng
`(set, binding) → slot Metal` + mã nguồn MSL. Backend Metal đọc bảng này để map bind group sang
`[[buffer/texture/sampler(n)]]`; vertex buffer của RHI nằm ở `[[buffer(30 - slot)]]`. Được gọi tự động trong
`te_add_spirv_shaders` (cmake/TeShaders.cmake), sinh `shaders/compiled/<name>.msl.h` (commit).

`te_spv2glsl` — SPIR-V → GLSL ES 3.00 (SPIRV-Cross `CompilerGLSL`, es, version 300) cho backend GLES3, ghi text kết thúc NUL
→ `shaders/compiled/<name>.glsl.h`. GLES không có set/binding nên tool **đổi tên** resource để backend map sau khi link
bằng `glGetUniformBlockIndex`/`glGetUniformLocation`:

| SPIR-V | Tên GLSL |
|---|---|
| uniform block set S binding B | block `te_uS_B`, instance `te_uS_B_i` |
| combined sampler2D set S binding B | `te_cS_B` |
| texture2D (S,B) + sampler (SS,SB) tách rời | `te_tS_B_sSS_SB` (SPIRV-Cross `build_combined_image_samplers`) |

Vertex shader được chèn `uniform highp float te_flipY;` và `gl_Position.y *= te_flipY;` (backend đặt −1 khi vẽ vào FBO,
+1 khi vẽ default framebuffer) cùng `gl_Position.z = 2*z - w` để giữ depth [0,1] reverse-Z. Từ chối SSBO, storage image,
subpass input, push constant (RHI không dùng trên GLES3).

Phase 1: wrapper **Slang → SPIR-V → SPIRV-Cross (MSL, ESSL 3.00)** + reflection JSON + báo cáo permutation
(docs/01 §4.2). Runtime không có shader compiler.
