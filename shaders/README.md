# shaders/

Slang modules (docs/03 §10):

- `lib/` — common, brdf_mobile, npr, skin, fog
- `materials/` — material template (feature bits khai báo tường minh)
- `passes/` — shadow, main (subpass opaque/sky/transparent/composite), bloom, ui

Compile offline bằng `tools/shaderc`; permutation giới hạn trong manifest.
