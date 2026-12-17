# tools/shaderc

Phase 0: `te_spv2msl` — SPIR-V → MSL bằng SPIRV-Cross, đóng gói blob (`te/rhi/shader_blob.h`): header + bảng
`(set, binding) → slot Metal` + mã nguồn MSL. Backend Metal đọc bảng này để map bind group sang
`[[buffer/texture/sampler(n)]]`; vertex buffer của RHI nằm ở `[[buffer(30 - slot)]]`. Được gọi tự động trong
`te_add_spirv_shaders` (cmake/TeShaders.cmake), sinh `shaders/compiled/<name>.msl.h` (commit).

Phase 1: wrapper **Slang → SPIR-V → SPIRV-Cross (MSL, ESSL 3.00)** + reflection JSON + báo cáo permutation
(docs/01 §4.2). Runtime không có shader compiler.
