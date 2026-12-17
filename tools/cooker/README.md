# tools/cooker — te_cooker

Pipeline asset offline (docs/02 §4.14, docs/06 §7). Phase 1 lát 1: **glTF/GLB → pak**.

```
te_cooker --input <file.glb|thu muc> [--output cooked] [--name <pak>] [--platform android|ios|desktop]
          [--tier low|mid|high|all] [--source-class production|licensed|reference] [--release]
          [--max-texture N] [--no-lod] [--zstd N] [--verbose]
```

Mỗi file glTF → 1 asset `scenes/<stem>`; tất cả vào `<output>/<name>.pak`. `--tier low` ép `--max-texture 512`.
`--source-class reference` + `--release` bị từ chối (docs/06 §0); pak ghi `sourceClass` để runtime kiểm tra lại.

## Các bước

| Bước | File | Việc làm |
|---|---|---|
| Import | `import_gltf.cpp` (cgltf) | Node DFS cha-trước-con, local matrix; primitive tam giác: pos/normal/uv0/color0/joints0/weights0, index; material: baseColor texture/factor, alphaMode, doubleSided; image nhúng hoặc uri. |
| Texture | `cook_texture.cpp` (stb_image) | Giải mã RGBA8, hash pixel (khử trùng lặp qua nhiều file), thống kê alpha (coverage = tỉ lệ pixel alpha ≥ 128), downscale box ≤ `--max-texture`, mip chain đến 1×1 → `TextureHeader` (`RGBA8_SRGB`). ASTC/ETC2: lát sau. |
| Material | `cook_material.cpp` | Phân loại theo **tên** (bảng dưới) + alpha texture → template; opaque ép single-sided; `MaterialHeader` (template, baseColor, cutoff, texture id, cờ 2 mặt / không ghi depth). |
| Mesh | `cook_mesh.cpp` (meshoptimizer) | Sinh normal nếu thiếu, remap đỉnh trùng, optimize vertex cache → overdraw → fetch, LOD simplify 50/25/10 % (lock border; chỉ mesh ≥ 2k tri, skinned ≥ 3k), quantize: pos `i16x4` snorm theo AABB (dequant = offset/scale trong header), normal oct `i16x2`, uv `f16x2`, color `u8x4`, joints `u8x4` + weights `u8x4` (tổng 255) → `MeshHeader`; index u16 (u32 nếu > 65535 đỉnh). Khử trùng mesh theo hash blob. |
| Scene | `cook_scene.cpp` | World transform mỗi node, `SceneRenderable {node, mesh, material, worldBounds}`; object trời (`unlit`) hoặc quá lớn (> 4 000 đơn vị) gắn cờ `Sky`, không tính vào bounds cảnh. |
| Pak | `te/resource/pak.h` | Entry zstd (bỏ nén nếu không nhỏ hơn), căn 16 byte, table + string table cuối file, hash nội dung từng entry. |

## Phân loại material theo tên (pinyin base tham chiếu + tiếng Anh)

| Template | Dấu hiệu | Ghi chú |
|---|---|---|
| `additive` | `lizi`, `liuguang`, `daoguang`, `huo`, `fire`, `lightning`, `glow`, `star`, `milky` | hai mặt, không ghi depth |
| `alpha_blend` | `smoke`, `yan`, `wu`, `shui`/`water`, `boli`/`glass`, `touming`, `yun`/`cloud`, `sun*`, `moon*`, glTF BLEND, alpha coverage < 25 % (không phải lá) | hai mặt, không ghi depth, sort xa→gần |
| `unlit` | `sky`, `tiankong` | trời |
| `opaque` (bỏ qua alpha) | `dimian`, `dizhuan`, `ground`, `floor`, `terrain`, `road`, `qiang`/`wall`, `pingtai`, `taizi`, `shiban`, `stone`, `rock`, `wa_` | kênh alpha là mask, không phải trong suốt |
| `alpha_test` | glTF MASK hoặc texture có alpha với coverage < 99,5 % | hai mặt (lá, lưới, cờ) |
| `opaque` | còn lại | single-sided |

Bảng này là **quy ước đặt tên của pipeline** (docs/06 §6.5); team art đặt tên theo đó, không phải hack một lần.

## Chưa làm (theo docs/06 §7)

ASTC 6×6/4×4/8×8 + ETC2 (astcenc), pad non-pow2, gộp material + atlas theo zone, primitive Unity mặc định,
cắt cell 64 m + HLOD + PVS, skeleton/animation, pak theo zone + manifest phụ thuộc, incremental cache, chạy song song.
