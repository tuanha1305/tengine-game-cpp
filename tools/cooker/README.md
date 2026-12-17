# tools/cooker — te_cooker

Pipeline asset offline (docs/02 §4.14, docs/06 §7). Phase 1 lát 1: **glTF/GLB → pak**.

```
te_cooker --input <file.glb|thu muc> [--output cooked] [--name <pak>] [--platform android|ios|desktop]
          [--tier low|mid|high|all] [--source-class production|licensed|reference] [--release]
          [--max-texture N] [--no-lod] [--zstd N] [--verbose] [--threads N]
          [--texture-format auto|rgba8|astc4x4|astc6x6|astc8x8] [--astc-quality fastest|fast|medium|thorough]
          [--overrides <file>] [--texture-dir <dir>]
```

Mỗi file glTF → 1 asset `scenes/<stem>`; tất cả vào `<output>/<name>.pak`. `--tier low` ép `--max-texture 512`.
`--source-class reference` + `--release` bị từ chối (docs/06 §0); pak ghi `sourceClass` để runtime kiểm tra lại.

## Các bước

| Bước | File | Việc làm |
|---|---|---|
| Import | `import_gltf.cpp` (cgltf) | Node DFS cha-trước-con, local matrix; primitive tam giác: pos/normal/uv0/color0/joints0/weights0, index; material: baseColor texture/factor, alphaMode, doubleSided; image nhúng hoặc uri. |
| Texture | `cook_texture.cpp` (stb_image, astcenc) | Giải mã RGBA8, hash pixel (khử trùng lặp qua nhiều file), thống kê alpha (coverage = tỉ lệ pixel alpha ≥ 128), downscale box ≤ `--max-texture`, mip chain đến 1×1, mã hóa `--texture-format` (xem dưới) → `TextureHeader`. |
| Material | `cook_material.cpp` | Phân loại theo **tên** (bảng dưới) + alpha texture → template; opaque ép single-sided; `MaterialHeader` (template, baseColor, cutoff, texture id, cờ 2 mặt / không ghi depth / `AlphaTest` cho trời có alpha / `Splat` + 4 texture lớp + tiling). |
| Override | `cook_overrides.cpp` | File `--overrides` (xem dưới): theo **tên node** gán texture/template/màu/lớp splat hoặc `skip`, cho dữ liệu GLB thiếu material (Unity Terrain, nước, skybox). Texture tìm trong `--texture-dir` (mặc định `<glb>/../textures/<stem>`). |
| Mesh | `cook_mesh.cpp` (meshoptimizer) | Sinh normal nếu thiếu, remap đỉnh trùng, optimize vertex cache → overdraw → fetch, LOD simplify 50/25/10 % (lock border; chỉ mesh ≥ 2k tri, skinned ≥ 3k), quantize: pos `i16x4` snorm theo AABB (dequant = offset/scale trong header), normal oct `i16x2`, uv `f16x2`, color `u8x4`, joints `u8x4` + weights `u8x4` (tổng 255) → `MeshHeader`; index u16 (u32 nếu > 65535 đỉnh). Khử trùng mesh theo hash blob. |
| Scene | `cook_scene.cpp` | World transform mỗi node, `SceneRenderable {node, flags, mesh, material, worldBounds}`; material lớp trời (dome/panorama/billboard, xem bảng) hoặc object quá lớn (> 4 000 đơn vị) gắn cờ `Sky`: renderer vẽ theo camera ở độ sâu vô cực, không tính vào bounds cảnh. |
| Pak | `te/resource/pak.h` | Entry zstd (bỏ nén nếu không nhỏ hơn), căn 16 byte, table + string table cuối file, hash nội dung từng entry. |

## Định dạng texture (`--texture-format`)

`auto` (mặc định) = `astc6x6` cho `--platform android|ios`, `rgba8` cho `desktop`. ASTC 6×6 = 3,56 bpp (RGBA8 32 bpp):
`008_SZ` 65,6 MB RGBA8+mip → **7,5 MB**, pak 25 → 9 MB; encode ~1 s (12 thread, `medium`). Texture **màu** (albedo) mã hóa
profile `LDR_SRGB` + alpha weight (giữ biên alpha cho lá/lưới) → format `*_SRGB`; texture **dữ liệu** (control map splat)
mã hóa `LDR` linear, **không** alpha weight (kênh A là trọng số, alpha weight làm RGB sụp về 0) → `*_UNORM`.
Thư viện astcenc luôn biên dịch -O2 kể cả build Debug (Debug chậm ~10×). ETC2 chưa làm: mọi GPU Android GLES3.1+/Vulkan
và iOS A8+ trong tầm ngắm đều có ASTC LDR; chỉ thêm khi gặp thiết bị thật không có.

Runtime desktop (`TE_ASTC_DECODE=ON` mặc định trên desktop): GPU PC không có ASTC (NVIDIA/AMD/Intel Vulkan) → `SceneRenderer`
giải nén bằng astcenc sang RGBA8 khi nạp (dev dùng chung 1 pak với mobile; VRAM ×9). GLES desktop NVIDIA tự giả lập ASTC
nên nạp thẳng. Mobile build không kéo astcenc vào binary.

## Phân loại material theo tên (pinyin base tham chiếu + tiếng Anh)

| Template | Dấu hiệu | Ghi chú |
|---|---|---|
| `additive` | `lizi`, `liuguang`, `daoguang`, `huo`, `fire`, `lightning`, `glow` | hai mặt, không ghi depth |
| `additive` + `Sky` | `star`, `milky`, `galaxy`, `xingkong` | billboard sao (nền đen = trong suốt), lớp trời |
| `alpha_blend` + `Sky` | `sun*`, `moon*`, `taiyang`, `yueliang` | billboard mặt trời/trăng, lớp trời |
| `alpha_blend` | `smoke`, `yan`, `wu`, `shui`/`water`, `boli`/`glass`, `touming`, `yun`/`cloud`, glTF BLEND, alpha coverage < 25 % (không phải lá) | hai mặt, không ghi depth, sort xa→gần |
| `unlit` + `Sky` | `sky`, `tiankong`, `skybox` | dome/panorama; texture có alpha → cờ `AlphaTest` (vòng núi `XSZ_sky01` nửa trên trong suốt) |
| `opaque` (bỏ qua alpha) | `dimian`, `dizhuan`, `ground`, `floor`, `terrain`, `road`, `qiang`/`wall`, `pingtai`, `taizi`, `shiban`, `stone`, `rock`, `wa_` | kênh alpha là mask, không phải trong suốt |
| `alpha_test` | glTF MASK hoặc texture có alpha với coverage < 99,5 % | hai mặt (lá, lưới, cờ) |
| `opaque` | còn lại | single-sided |

Bảng này là **quy ước đặt tên của pipeline** (docs/06 §6.5); team art đặt tên theo đó, không phải hack một lần.

## File override theo node (`--overrides`)

Mỗi dòng: `node <tên node, được có dấu cách> key=value ... | skip`; `#` là chú thích. Key: `texture=` (file trong `--texture-dir`),
`template=opaque|alpha_test|alpha_blend|additive|unlit`, `color=r,g,b,a`, `layers=a,b,c,d` (4 texture lớp terrain, texture chính
là **control map** RGBA: mỗi kênh = trọng số một lớp), `tiling=x,y,z,w` (số lần lặp UV mỗi lớp). Node bị override nhận material
riêng `<node>_override` (mesh dùng chung được clone). Ví dụ `overrides/008_SZ.txt`: terrain `SZ` = splat 4 lớp từ `SZ_133.png`,
`FXWater01` = alpha_blend màu nước, bỏ `SkyCube` (scale 50 000, không texture) và `Sun/Moon/Star/MilkyWay` (quad 5 000 đơn vị đặt ở
gốc, vị trí do script ngày-đêm của game đặt lúc chạy; chờ hệ ngày-đêm).

## Chưa làm (theo docs/06 §7)

ETC2 (chỉ khi cần), pad non-pow2, gộp material + atlas theo zone, primitive Unity mặc định,
cắt cell 64 m + HLOD + PVS, skeleton/animation, pak theo zone + manifest phụ thuộc, incremental cache, chạy song song.
