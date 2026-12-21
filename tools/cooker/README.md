# tools/cooker — te_cooker

Pipeline asset offline (docs/02 §4.14, docs/06 §7). Phase 1 lát 1: **glTF/GLB → pak**.

```
te_cooker --input <file.glb|thu muc> [--output cooked] [--name <pak>] [--platform android|ios|desktop]
          [--tier low|mid|high|all] [--source-class production|licensed|reference] [--release]
          [--max-texture N] [--no-lod] [--zstd N] [--verbose] [--threads N] [--cache <dir>] [--no-cache]
          [--texture-format auto|rgba8|astc4x4|astc6x6|astc8x8] [--astc-quality fastest|fast|medium|thorough]
          [--overrides <file>] [--texture-dir <dir>]
          [--no-atlas] [--atlas-size N] [--merge N] [--merge-cell N]
          [--cell N] [--hlod-dist N] [--hlod-ratio R] [--hlod-tex N] [--no-hlod] [--single-pak]
          [--lacmap <maps/<zone>.json>]   (zone từ bộ dữ liệu lacduong-threejs, xem mục "Cầu nối lacduong")
```

`--input` lặp lại được (file hoặc thư mục). Mỗi file glTF → 1 asset `scenes/<stem>` = 1 zone → `<output>/<stem>.pak`;
asset mà ≥ 2 zone dùng (texture/mesh trùng hash) hoặc không zone nào dùng → `<output>/<name>_shared.pak`; luôn kèm
`<output>/<name>.manifest` (bảng pak + hash, asset → pak, scene → pak cần; xem `te/resource/manifest.h`). 1 zone →
chỉ `<stem>.pak`. `--single-pak` gộp hết vào `<name>.pak`. `--tier low` ép `--max-texture 512`.
`--source-class reference` + `--release` bị từ chối (docs/06 §0); pak ghi `sourceClass` để runtime kiểm tra lại.

## Các bước

| Bước | File | Việc làm |
|---|---|---|
| Import | `import_gltf.cpp` (cgltf) | Node DFS cha-trước-con, local matrix; primitive tam giác: pos/normal/uv0/color0/joints0/weights0, index; material: baseColor texture/factor, alphaMode, doubleSided; image nhúng hoặc uri. |
| Texture | `cook_texture.cpp` (stb_image, astcenc) | Giải mã RGBA8, hash pixel (khử trùng lặp qua nhiều file), thống kê alpha (coverage = tỉ lệ pixel alpha ≥ 128), downscale box ≤ `--max-texture`, mip chain đến 1×1, mã hóa `--texture-format` (xem dưới) → `TextureHeader`. |
| Atlas | `cook_atlas.cpp` | Gộp material cùng shader class (template, 2 mặt, ghi depth, cutoff) có texture pow2 ≤ `--max-texture` và UV trong [0,1] vào trang `--atlas-size` (2048²): buddy-pack pow2 (tile nằm ở bội số kích thước nên mip chain không trộn texel giữa tile), nhân `baseColor` vào pixel, remap UV (inset ½ texel). Material/texture cũ không còn primitive tham chiếu bị bỏ. Không atlas: splat, trời, skinned, UV tiling, texture không pow2. |
| Cell/HLOD | `cook_hlod.cpp` | Chia renderable tĩnh theo ô `--cell` m (64) trên XZ theo tâm bounds (node quá lớn > 2,5 ô, skinned, splat, trời → cell Global luôn hiện). Mỗi ô dựng proxy HLOD: bake world-space mọi primitive tĩnh của ô, atlas riêng (`hlod_atlas`, trang `--hlod-tex`×4 = 1024², tile ≤ `--hlod-tex` 256, gộp luôn 2 mặt/cutoff, material UV tiling được **lặp sẵn** vào tile theo vùng UV rồi remap về [0,1]), gộp theo material còn lại, simplify meshopt về `--hlod-ratio` (0,25; fallback sloppy), 1 mesh `hlod/<cx>_<cz>/<mat>` + node gốc. Scene ghi bảng `SceneCell` (bounds, dải renderable chi tiết + dải proxy, `hlodDistance` = `--hlod-dist`, mặc định 2 ô). Runtime: cell xa hơn `hlodDistance` chỉ vẽ proxy và không nạp chi tiết. |
| Merge | `cook_merge.cpp` | Mesh tĩnh (opaque/alpha_test/unlit, không skin, không splat/trời) mà mesh được ≤ `--merge N` node dùng: bake world transform (vị trí, normal matrix, đảo winding khi det < 0) và gộp theo (material, ô `--merge-cell` m) thành 1 primitive + 1 node gốc mới. Mesh dùng nhiều lần giữ nguyên để instancing (tiết kiệm bộ nhớ). |
| Material | `cook_material.cpp` | Phân loại theo **tên** (bảng dưới) + alpha texture → template; opaque ép single-sided; `MaterialHeader` (template, baseColor, cutoff, texture id, cờ 2 mặt / không ghi depth / `AlphaTest` cho trời có alpha / `Splat` + 4 texture lớp + tiling). |
| Override | `cook_overrides.cpp` | File `--overrides` (xem dưới): theo **tên node** gán texture/template/màu/lớp splat hoặc `skip`, cho dữ liệu GLB thiếu material (Unity Terrain, nước, skybox). Texture tìm trong `--texture-dir` (mặc định `<glb>/../textures/<stem>`). |
| Mesh | `cook_mesh.cpp` (meshoptimizer) | Sinh normal nếu thiếu, remap đỉnh trùng, optimize vertex cache → overdraw → fetch, LOD simplify 50/25/10 % (lock border; chỉ mesh ≥ 2k tri, skinned ≥ 3k), quantize: pos `i16x4` snorm theo AABB (dequant = offset/scale trong header), normal oct `i16x2`, uv `f16x2`, color `u8x4`, joints `u8x4` + weights `u8x4` (tổng 255) → `MeshHeader`; index u16 (u32 nếu > 65535 đỉnh). Khử trùng mesh theo hash blob. |
| Scene | `cook_scene.cpp` | World transform mỗi node, `SceneRenderable {node, flags, mesh, material, worldBounds}`; material lớp trời (dome/panorama/billboard, xem bảng) hoặc object quá lớn (> 4 000 đơn vị) gắn cờ `Sky`: renderer vẽ theo camera ở độ sâu vô cực, không tính vào bounds cảnh. |
| Pak | `te/resource/pak.h` | Entry zstd (bỏ nén nếu không nhỏ hơn; nén song song theo `--threads`, byte ra giống hệt tuần tự), căn 16 byte, table + string table cuối file, hash nội dung từng entry. |
| Cache | `cook_cache.cpp` | Cache cook tăng dần (xem mục dưới): texture đã nén + mesh đã tối ưu lưu theo key hash, lần cook sau chỉ đọc file. |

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

## Gộp material + mesh (`--merge`, `--atlas-size`)

`008_SZ` (ASTC 6×6, đo trên RTX 3060, 1280×720):

| Cấu hình | Material | Texture | Draw toàn cảnh (orbit) | Draw góc đi bộ | Tri góc đi bộ | VB |
|---|---|---|---|---|---|---|
| không atlas, không merge | 78 | 74 | 185 | 86 | 199k | 4,2 MB |
| atlas, `--merge 0` | 25 | 22 | 185 | 86 | 199k | 4,2 MB |
| atlas, `--merge 4 --merge-cell 64` | 25 | 22 | 125 | 70 | 212k | 6,2 MB |
| **atlas, `--merge 4 --merge-cell 128` (mặc định)** | 25 | 22 | **99** | **64** | 253k | 6,2 MB |
| atlas, `--merge 4 --merge-cell 0` | 25 | 22 | 79 | 59 | 355k | 6,2 MB |
| atlas, `--merge 8 --merge-cell 128` | 25 | 22 | 85 | 56 | 320k | 8,8 MB |

Atlas: 3 trang 2048² ← 56 material (đầy 69 %), texture 7,5 → 9,7 MB (chỗ trống trong trang). Atlas không giảm draw call
(draw gộp theo mesh) nhưng giảm số material/bind group và là điều kiện để merge. Draw còn lại chủ yếu là mesh instanced
(tre, cây, đèn… dùng 9+ lần). Ô nhỏ cull tốt hơn (ít tri) nhưng nhiều draw hơn; ô 128 m là điểm cân bằng cho zone ~470 m.
Giới hạn hiện tại: bleed nhẹ ở mip xa tại mép tile.

## Cell + HLOD (`--cell`, `--hlod-dist`, `--hlod-ratio`, `--hlod-tex`, `--hlod-levels`)

`008_SZ` cook mặc định (`--cell 64`, HLOD cách 128 m): 21 ô + Global (29 node), 38 proxy ← 1100 instance,
769k → 203k tri, atlas HLOD 2 trang 1024² (14 material), pak 9,0 → 14,2 MB (proxy + atlas HLOD). Viewer
(`--hlod-scale S` nhân `hlodDistance`; `--no-hlod` luôn chi tiết), RTX 3060 1280×720, frame 120:

| Cấu hình | Draw toàn cảnh (orbit) | Tri orbit | Ô chi tiết orbit | Draw góc đi bộ | Tri đi bộ | Ô chi tiết đi bộ |
|---|---|---|---|---|---|---|
| `--no-hlod` | 99 | 716k | – | 64 | 253k | – |
| `--hlod-scale 1` (128 m) | 96 | 415k | 7/21 | 64 | 249k | 18/21 |
| `--hlod-scale 0.5` (64 m) | **53** | **232k** | 1/21 | **61** | 208k | 9/21 |

Zone 474 m nhỏ so với 128 m nên orbit vẫn chạm 7 ô chi tiết; với zone lớn (hoặc `--hlod-dist 64`) phần xa chỉ còn
1–2 draw/ô. Chi tiết ô ngoài tầm không nạp GPU (vb 9,6 MB khi đi bộ quanh thành vs 4,5 MB khi đứng xa) và được thả
về LRU khi ra xa quá 1,15× ngưỡng. Proxy chấp nhận lỗi hình 5 % bounds và texture 256²; cây/tre mỏng bị dày lên ở xa.

**HLOD nhiều mức** (`--hlod-levels N`, mặc định 2): mức k gộp 2×2 ô của mức k−1 thành ô nhóm (cạnh 128 m, 256 m…),
proxy nhóm = gộp proxy con theo material rồi simplify tiếp 50 % (`SceneCell.level/parent`), `hlodDistance` gấp đôi
mỗi mức (256 m cho mức 2). Runtime: ô nhóm xa hơn ngưỡng → vẽ proxy nhóm, mọi ô con bị che (không vẽ, không nạp,
proxy con thả về LRU); proxy của ô không bị che luôn giữ sẵn nên chuyển mức không thủng (cha vẫn vẽ proxy khi con
chưa nạp đủ). `008_SZ`: 21 ô → 7 ô nhóm, 13 proxy nhóm 100k tri, pak 14,2 → 15,5 MB.

**PVS theo ô** (`--no-pvs`, `--pvs-rays N`, mặc định 256): occluder = tam giác tĩnh opaque/unlit (không trời, không
skin, không alpha test/blend; terrain nằm trong Global cũng tính) dựng BVH; mỗi cặp ô bắn 256 đoạn thẳng (điểm nhìn ở
tầm mắt ≤ 4 m trên đáy hộp ô A → điểm bất kỳ trong hộp B, nửa số tia đảo chiều), không bị chắn → thấy; ô lân cận 3×3
luôn thấy nhau; ô nhóm = OR của con. Lưu bitset `SceneHeader.pvsOffset/pvsStride`. Runtime: camera trong ô lưới của ô
i (và trong tầm cao của ô, bay lên thì bỏ PVS) → ô j bit 0 không vẽ; không thấy từ i lẫn 8 ô lân cận → không nạp chi
tiết. `008_SZ` thung lũng mở: 195/210 cặp thấy nhau (93 %), 1,2 s cook 390k tam giác; `018_JY` 8/10.

| Cấu hình (sau HLOD 2 mức + PVS) | Draw orbit | Tri orbit | Ô che / nhóm | Draw đi bộ | Tri đi bộ | PVS loại |
|---|---|---|---|---|---|---|
| `--hlod-scale 1` (128/256 m) | 92 | 339k | 3 / 7 | 63 | 248k | 1 |
| `--hlod-scale 0.5` (64/128 m) | **39** | **174k** | 13 / 7 | **60** | 208k | 1 |

Chưa làm: tách proxy theo chiều cao, cell streaming từ pak (hiện cả zone trong 1 pak), PVS cho camera bay/chiều cao
nhiều tầng.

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
`template=opaque|alpha_test|alpha_blend|additive|unlit|water`, `color=r,g,b,a`, `layers=a,b,c,d` (4 texture lớp terrain, texture chính
là **control map** RGBA: mỗi kênh = trọng số một lớp), `tiling=x,y,z,w` (splat: số lần lặp UV mỗi lớp; water: x = chu kỳ sóng/m, y = tốc độ, z = biên độ m, mặc định 0,12/0,8/0,6). Node bị override nhận material
riêng `<node>_override` (mesh dùng chung được clone). Ví dụ `overrides/008_SZ.txt`: terrain `SZ` = splat 4 lớp từ `SZ_133.png`,
`FXWater01` = `water` (nước đơn giản: sóng value noise theo world XZ + thời gian → pháp tuyến, Fresnel Schlick trộn màu trời hemisphere, specular mặt trời, `color.a` = độ đục; blend, không ghi depth, hai mặt), bỏ `SkyCube` (scale 50 000, không texture) và `Sun/Moon/Star/MilkyWay` (quad 5 000 đơn vị đặt ở
gốc, vị trí do script ngày-đêm của game đặt lúc chạy; chờ hệ ngày-đêm).

## Pak theo zone + manifest

```
te_cooker --input .../008_SZ.glb --input .../018_JY.glb --name zones --output cooked --source-class reference --overrides overrides/008_SZ.txt
→ cooked/008_SZ.pak (14,1 MB, 181 asset)  cooked/018_JY.pak (0,5 MB, 33)  cooked/zones_shared.pak (0,1 MB, 15)  cooked/zones.manifest (12 KB)
```

Phụ thuộc tính từ blob đã cook (scene → mesh/material, material → texture), không cần cooker báo. Runtime:
`ResourceSystem::loadManifest` rồi `mountScenePaks(scene)` mount đúng pak zone cần (kiểm tra hash khớp manifest),
`unmountScenePaks` gỡ pak không zone nào dùng (hoãn nếu còn job đọc). Override theo tên node áp cho mọi file đầu vào
(node không có thì cảnh báo). Chưa: dictionary zstd theo loại, patch/diff manifest, pak theo tier.

## Hot-reload (desktop dev)

Mọi file cooker ghi (`.pak`, `.manifest`) đi qua `platform::writeFileAtomic`: ghi `<file>.tmp` rồi đổi tên vào chỗ
(Win32: xóa + đổi tên, handle đang map vẫn đọc bản cũ; pak mở với share write/delete), nên có thể cook lại ngay khi viewer
đang chạy. Viewer `--hot-reload` (`ResourceConfig::hotReload`): `ResourceSystem::update()` poll size + mtime + `contentHash` header của pak + manifest
mỗi 0,5 s, đổi và ổn định qua 2 lần poll (không còn job đọc) → mở lại pak cùng slot, so `contentHash` từng entry →
nhật ký asset đổi/thêm/bỏ; `SceneRenderer` bỏ mục cache cũ (material dùng texture đổi cũng bỏ), đánh dấu load đang bay là
cũ (bỏ kết quả, yêu cầu lại) và nạp lại scene dùng chúng tại chỗ (giữ `SceneHandle`). Chỉ build `TE_ENABLE_HOTRELOAD`.

## Skeleton / skin + animation (`--anim-fps`)

Node có `skin` → asset **Skeleton** `skeletons/<zone>/<tên skin>` (`cook_skeleton.cpp`): joint sắp lại theo thứ tự node
(cha trước con; skin Unity thường đặt con trước cha → mesh skinned remap index joint trong vertex), `parent` = joint tổ
tiên gần nhất (node không phải joint ở giữa được gộp vào bind pose cục bộ), bind pose TRS + inverse bind từ glTF,
`nameHash` = fnv1a64 tên joint (clip map theo tên → dùng chung clip giữa nhân vật cùng rig). **Node tổ tiên của joint có
clip điều khiển** (vd `Bip01` của rig Biped: hướng đứng + root motion; `tools/unity_extract` dựng lại node này) → cả chuỗi
tổ tiên của joint đó thành joint không trọng số (inverse bind = inverse(world)), để chuyển động áp đúng và phần tĩnh
không mất; tổ tiên không có clip vẫn gộp vào bind cục bộ. Tối đa 160 joint (palette 160 × 48 B = 7,5 KB, vừa UBO 16 KB
GLES3; boss 148 xương + 3 tổ tiên = 151). Mesh skinned giữ joints u8 ×4 + weights u8n ×4 (24 B/đỉnh) và
`MeshHeader::skinRadius` (khoảng cách lớn nhất đỉnh → joint ảnh hưởng mạnh nhất, đo trong không gian joint = inverse
bind × đỉnh nên không phụ thuộc tư thế node trong GLB; renderer tính bounds theo joint). Bounds renderable skinned trong
scene = joint ở bind pose ± skinRadius (GLB tham chiếu có đỉnh mesh-space nằm dọc Z nhưng skeleton đã dựng đứng).
Renderable skinned (`SceneRenderableFlag_Skinned`, `SceneRenderable::skeleton`) luôn Global, bỏ transform node mesh
(theo glTF: đỉnh bind pose nằm trong không gian gốc scene).

Mỗi `animation` glTF → asset **Animation** `animations/<zone>/<tên clip>`: lấy mẫu đều `--anim-fps` (mặc định 30),
mỗi node có kênh → 1 track (`jointNameHash`, rotation 4 × snorm16/frame, translation/scale float3/frame chỉ khi có kênh);
linear/step/cubic đều ra giá trị tại mẫu. Fox (24 joint, 3 clip 5,3 s) → 31 KB. Runtime: `te/animation/skeleton.h`
(bind pose, sample + nlerp giữa 2 frame, blend, model, palette), `SceneRenderer::playAnimation(scene, clip)` (blend 0,25 s
khi đổi clip), shader `scene_skinned.vert` (4 bone/đỉnh, set 2 = palette dynamic offset, 1 draw/skin instance).

Base tham chiếu: 3.460 GLB có skin + inverse bind nhưng **không có clip**; `tools/unity_extract` (README ở đó) lấy clip
đã giải mã từ `lacduong-threejs`, dựng lại cây prefab (`Bip01`…) và ghi animation vào GLB → cook như Fox
(`--source-class reference`). Đã chạy: `npc_10yingwei` 22 joint/6 clip, `npc_duanyu1year` 64 joint/31 clip,
`boss_dongkulong` 151 joint/2 clip. Fixture test: `tests/assets/gltf/`, `tests/assets/clips/` (ctest `te_cooker_fox`,
`te_unity_extract_inject`, `te_cooker_rigged_anim`).

## Bảng spawn NPC theo zone (`--spawns`)

`--spawns <file>` (lặp lại được) đọc file text của `tools/unity_extract/export_spawns.py` (`zone <tên>` + mỗi dòng
`npc scene=<scene prefab> x= z= yaw=<độ quanh +Y> scale= clip=<idle|none> [y=] [static=1] [quest=start,kiểu,end,kiểu] prefab= uid= name=<phần còn lại>`)
→ asset **SpawnTable** `spawns/<zone>` (`cook_spawns.cpp`, `SpawnHeader/SpawnEntry` 64 B: vị trí, yaw radian, id scene
`scenes/<scene>`, id clip `animations/<scene>/<clip>`, scale, cờ `Grounded/Static`, tên UTF-8, uid, điều kiện nhiệm vụ
`questStart/startMode/questEnd/endMode`). Zone trùng tên scene
đang cook → **đo nền**: lưới XZ 4 m các tam giác tĩnh opaque (không sky/alpha/skin) của zone, ray thẳng xuống tại (x, z):
nền = cao nhất trong tam giác terrain (material `splat`), không có terrain → thấp nhất; sàn/bậc thềm (không terrain) cao hơn
nền ≤ 2,5 m → lấy sàn (mái cao hơn bị bỏ). Không trúng gì → giữ y trong file (cảnh báo). Zone không có trong `--input` →
ghi bảng không đo nền. `008_SZ`: 132 NPC (tất cả có điều kiện nhiệm vụ), 390k tam giác, ~0,1 s, 100 % trúng nền.

`PakSetWriter` coi scene mà bảng spawn tham chiếu là **prefab** (không phải zone): nó, clip và mesh/material/skeleton của nó
đi vào pak của zone đặt nó (hoặc pak chung nếu nhiều zone dùng); manifest không liệt kê prefab là zone. Runtime:
`world::NpcSpawner` (`te/world/npc_spawner.h`) đọc bảng → `SceneRenderer::addScene(scene, root)` với
`root = translate × rotY(yaw) × scale`, phát clip vòng; renderer có **anim LOD** (`animLodDistance` 40 m: lấy mẫu mỗi 3 frame,
`animFreezeDistance` 150 m: đứng yên). **Điều kiện nhiệm vụ**: `world::spawnVisible(entry, NpcQuestSource*)` chuyển từ
`lacduong mission-state.js present()` (kiểu vào 1–7 theo trạng thái quest start: đã nộp / đang làm / xong chưa nộp / quest
chính; kiểu ra 1–8 theo quest end); nguồn `NpcQuestSource` mode `None` (không gì cả → NPC có điều kiện ẩn), `Query`
(callback game/Lua), `Window` (viewer: coi quest mở đã nộp, quest đóng chưa đụng), `All`. Fixture:
`tests/assets/gltf/ground.glb` + `tests/assets/spawns/ground.txt` (ctest `te_cooker_ground_spawns`, 1 NPC có `quest=`).
NPC nhiều part (thân + vũ khí/tóc/thú cưỡi, part cứng gắn xương, mô hình tĩnh xoay, texture theo prefab) được
`inject_clips.py --part/--part-bone/--root-transform/--texture` ghép thành 1 GLB trước khi cook. Chưa làm: NPC kiểu người
chơi (thân `close_*` không có trong `resource3d`), điểm navigation.

## Collision + navmesh theo zone (`cook_physics.cpp`)

Mỗi zone (scene không có skin) mặc định cook thêm 2 asset từ tam giác **gốc** (trước atlas/merge) của material opaque /
alpha_test, không sky, không skin; instance (node) có cạnh dài nhất < 0,5 m bị bỏ (đồ vật nhỏ), terrain `splat` luôn giữ:

- **`collision/<zone>`** (`AssetType::Collision`, `CollisionHeader`): shape = mesh duy nhất (đỉnh i16 chuẩn hoá trong hộp
  shape 8 B, chỉ số u32, BVH tam giác lá ≤ 8) + instance (world, inverse, hộp thế giới, layer `Static|Terrain`) + BVH
  instance lá ≤ 4. Runtime `physics::CollisionMesh` (`te/physics/collision_mesh.h`): `raycast` (t theo đơn vị dir, 2 mặt),
  `queryTriangles(hộp)` cho capsule controller (`moveCapsule`). `buildCollisionMesh` nằm trong module physics nên test và
  cooker dùng chung.
- **`navmesh/<zone>`** (`AssetType::NavMesh`, `NavMeshHeader` + 1 tile `dtCreateNavMeshData`): Recast với ô `--nav-cell`
  0,3 m, cao ô 0,2 m, agent `--nav-agent R,H,CLIMB,SLOPE` mặc định 0,4 / 1,8 / 0,5 / 45°; tam giác đi được = |pháp tuyến.y|
  ≥ cos(dốc) (2 mặt), lọc ledge/low-height chuẩn, erode theo bán kính, region watershed, contour 1,3 ô, ≤ 6 đỉnh/poly,
  detail 6 ô / 1 ô cao. Giới hạn 1 tile: < 65535 đỉnh/poly (zone lớn hơn → tăng `--nav-cell`). Runtime `nav::NavMesh`
  (`te/physics/navmesh.h`).

`--no-collision` / `--no-navmesh` tắt. `PakSetWriter` xếp 2 asset vào pak của zone như bảng spawn. `008_SZ`: collision 162
shape / 163k tam giác / 1205 instance (48 bỏ vì nhỏ) 6,5 MB (0,2 s); navmesh 1001×1061 ô ← 788k tam giác (có instance) →
3577 poly / 7372 đỉnh, 581 KB (1,9 s). Fixture `ground.glb`: ctest `te_cooker_ground_physics` (1 shape 6 tam giác, 16 poly;
sàn y = 1 là đảo riêng vì cao hơn `CLIMB`), `test_physics.cpp` đọc pak này qua fixture ctest `ground_pak`.

## Bake ánh sáng theo zone (`cook_light.cpp`, `cook_bvh.h`)

Mỗi zone (scene không skin, rộng ≥ 20 m) mặc định cook thêm **`light/<zone>`** (`AssetType::LightBake`, `LightBakeHeader` 192 B; `SceneHeader::lightBake` của scene trỏ tới) từ tam giác **gốc** opaque / alpha_test / unlit, không sky, không skin (BVH `TriBvh` trong `cook_bvh.h` dùng chung với PVS; alpha_test: tia chạm đọc alpha texture tại UV điểm chạm, qua `alphaCutoff` mới tính):

- **Bản đồ bóng mặt trời tĩnh:** chiếu ortho theo `--sun X,Y,Z` (hướng tới mặt trời, mặc định `0.4,1,0.3` = `SceneLighting::lightDir`), mỗi texel 1 tia từ phía mặt trời, texel `--bake-texel` 0,5 m, cạnh tối đa `--bake-max` 2048 (vượt → texel ×2). Lưu depth 16 bit RG8 (hi, lo), 65535 = trời; `sunViewProj` + `depthBias` (1,5 texel theo chiều sâu) trong header để shader so sánh. Hàng 0 = ndc y +1.
- **Probe SH L1 RGB:** lưới XZ bước `--probe-spacing` 8 m phủ hộp zone; mỗi probe tia xuống tìm mặt nằm ngang **thấp nhất** (|n.y| > 0,3: dưới mái/trong nhà), đặt cao 1,2 m, không có đất → `skyVisibility = -1`; `--bake-rays` 64 tia Fibonacci: không chạm = trời radiance 1 (xuống = 0,35), chạm = albedo trung bình material (baseColor × trung bình texture, ^2.2) × 0,35; `skyVisibility` = tỉ lệ tia nửa cầu trên không chạm. 12 hệ số (L00, L1-1 y, L10 z, L11 x) × RGB; `LightBakeView::evalSh` cho ambient = E/π (trời đều 1 → 1).

`--no-bake` tắt. Song song theo `--threads`. `008_SZ`: bóng 870×820 (67 % sáng, 0,6 s) + probe 38×40 (1054 có đất, 0,2 s), 800k tam giác, 1,5 MB. Fixture `ground.glb`: 112×105 + 25 probe, `test_light.cpp` kiểm tra dưới mái tối / probe dưới mái skyVis 0,63 và vẽ offscreen Vulkan. Chưa: lightmap texture, bounce nhiều lần, probe nhiều tầng.

## Bank âm thanh theo zone (`--audio`, `cook_audio.cpp`)

`--audio <file.txt>` (lặp lại được; `tools/unity_extract/export_audio.py` sinh từ catalog lacduong): dòng `zone <tên>`,
`music file=...`, `ambient file=...`, `source id= x= y= z= near= far= volume= pitch= loop= auto= file= name=...`.
Đường dẫn file tương đối với file txt; chỉ Ogg Vorbis / WAV. Mỗi file → asset `AudioClip` `audio/<zone>/<stem>`
(byte giữ nguyên, metadata kênh/tần số/số frame đọc bằng decoder miniaudio → file hỏng bị báo ngay; cờ `Stream` cho
nhạc/môi trường ≥ 10 s), bank → `AudioBank` `audio/<zone>`; `PakSetWriter` xếp cả hai vào pak của zone. Không cần
import scene (cook độc lập). `008_SZ`: 1 bank, 3 clip 1,1 MB, 6 nguồn đặt, 22 ms. Fixture: `tests/assets/audio/ground.txt`
+ `beep.wav` (sine tự sinh) trong ctest `te_cooker_ground_spawns`; `test_audio.cpp` đọc lại bank từ `ground.pak`.

## Script Luau (`--script`, `cook_script.cpp`)

`--script <file.luau | thư mục>` (lặp lại được): biên dịch bằng `luau_compile` (tối ưu 1, debug 1) → asset `Script`
`scripts/<stem>` (bytecode + FNV-1a hash nguồn + tên) trong pak chung (`<base>_shared.pak`), không gắn zone. Lỗi cú pháp
→ log `[ERROR]` kèm dòng và tính vào `script: ... N loi` (cook vẫn tiếp tục file khác, exit code khác 0). Sample 10 tự nạp
module `scripts/viewer` (`samples/10_scene_viewer/scripts/viewer.luau`); fixture `tests/assets/scripts/hello.luau` trong
ctest `te_cooker_ground_spawns`, `test_script.cpp` đọc lại bytecode từ `ground_shared.pak`.

## UI XML → `.uib` + font (`--ui`, `--font`, `cook_ui.cpp`)

`--ui <file.xml | thư mục>` (lặp lại được; thư mục: mọi `*.xml`, file gốc `<Template>` chỉ dùng khi được tham chiếu) →
asset `UiLayout` `ui/<stem>` (docs/07 §2–3): cây widget flatten DFS thành `UiNodeData` (216 B/node, dp), bảng binding
`{{đường.dẫn}}` (Text/Visible/Image/Items/Color/Opacity) và bảng string; runtime không parse XML. Phần tử: `Screen`
(gốc, `name`, `layer`), `Panel`/`Column`/`Row`, `Image` (`src`, `slice`, `tint`), `Text` (`text`, `font`, `size`, `color`,
`align`, `valign`, `maxLines`, `ellipsis`), `Button` (`onTap`, chữ căn giữa), `List` (`items`, `itemTemplate="@tpl/<tên>"`,
`spacing`, `orientation`, `virtualized`, `onItemTap`), `Input` (ô nhập: `placeholder` (`@str` được), `maxLength` (0 = 255), `password`, `onSubmit`, `onChange`; cờ HitTest + Clip, 1 dòng), `Spacer`, `Template` (`height`/`width` cố định = kích thước hàng).
Thuộc tính layout dùng tên Yoga (`width/height/min*/max*` px|%|auto, `flexGrow/Shrink/Basis`, `flexDirection`,
`justifyContent`, `alignItems/Self`, `flexWrap`, `position`, `left/top/right/bottom`, `margin*`, `padding*`, `gap`,
`aspectRatio`, `display`), chung `id`, `visible`, `opacity`, `clip`, `hitTest`, `background` (`#RRGGBB[AA]` hoặc `@tex/`).
`@tex/<tên>` → `<thư mục>/<tên>.png|jpg|tga|bmp` → asset Texture `ui/<tên>` RGBA8 1 mip (mọi platform, chưa ASTC);
`@str/<khóa>` → `<thư mục>/strings.txt` (`khóa=giá trị`); thiếu → cảnh báo + đếm `thieu`. `--font <ttf|otf>` → asset `Font`
`fonts/<stem>` (byte giữ nguyên, FreeType đọc từ bộ nhớ); `--font` đầu tiên thêm `fonts/default` (sample 10 nạp tên này). Font UI chính thức: `assets/fonts/UTM-Cafeta.ttf` (UTM Việt hoá, chỉ miễn phí dùng cá nhân, xem `UTM-Cafeta-README.txt`); `NotoSans-Regular.ttf` (OFL) chỉ cho test/CI.
Cả hai không gắn zone → pak chung. Sample 10: `samples/10_scene_viewer/ui/` (viewer.xml + panel/btn/row.png + strings.txt);
fixture `tests/assets/ui/` trong ctest `te_cooker_ground_spawns`, `test_ui.cpp` đọc lại.

## VFX XML → `VfxEffect` (`--vfx`, `cook_vfx.cpp`)

`--vfx <file.xml | thư mục>` (lặp lại được) → asset `VfxEffect` `vfx/<stem>` (v13: header 64 B + mảng `VfxEmitterData`
208 B + mảng `VfxNodeData` 512 B (cây node kiểu Effekseer, `nodesOffset`) + bảng curve 16 mẫu (`curvesOffset`), ≤ 16 node/XML).
`<Effect name>` chứa `<Emitter>` (hoặc `<Node>`) với: `mode` (billboard|stretched|mesh|trail|ring), `blend`
(additive|alpha), `shape` (point|sphere|cone|box|circle) + `radius`/`extents`/`shell`, `texture="@tex/<ảnh>"` → Texture
`vfx/<ảnh>` RGBA8 đủ mip, `mesh="<file.glb>"` (tương đối thư mục XML, primitive đầu, không skin) → Mesh `vfx/mesh/<stem>`,
`max`, `rate`, `burst`, `burstTime`, `duration`, `delay`, `life="a,b"`, `speed`, `size`, `sizeEnd`, `rotation`, `direction`,
`angle`/`spread`, `gravity`, `drag`, `stretch`, `inherit`, `soft`, `uvScroll`, `trailLife`, `trailStep`, `flipbook="CxR@fps"`,
`color="#RRGGBB[AA] > ..."` (≤ 8 mốc → LUT 8 nấc), cờ `loop`/`local`/`upright`/`randomRotation`/`prewarm`, `priority` (0–255,
< 128 bị tắt trước khi vượt ngân sách fill). Cooker tính `boundsRadius` (shape + speed·life + gravity + size), `duration` (0 nếu
có emitter lặp) và `fillCost` ước lượng. Không gắn zone → pak chung. Sample 10: `samples/10_scene_viewer/vfx/` (campfire,
lingqi, swordqi, shockwave, hoacau + dot/glow/smoke/spark.png + ring.glb); fixture `tests/assets/vfx/` (`test.xml` kiểu cũ,
`tree.xml` cây node) trong ctest `te_cooker_ground_spawns`.

**Cây node (v13, tham khảo Effekseer, `parseNode`)** — mọi thuộc tính dưới đây tuỳ chọn trên cùng `<Emitter>`; XML cũ không
đổi gì vẫn cook ra cùng hành vi (node gốc, sinh theo `rate`/`burst`, bám `local`):
- **Cha–con**: `<Emitter>` lồng trong `<Emitter>` (hoặc `parent="tên"` đã khai báo trước) → node con, mỗi *hạt* cha là một
  "emitter" riêng cho node con (Effekseer). `bind`/`bindPos`/`bindRot`/`bindScale` = `none` (theo gốc instance) | `create`
  (lấy khung cha lúc sinh; mặc định) | `always` (bám cha liên tục; mặc định khi `local="true"`). `removeOnParent` (chết theo
  cha), `removeOnChildren` (cha sống tới khi con sinh xong và chết hết). Tối đa 8 con/node, 16 node/hiệu ứng.
- **Sinh kiểu Effekseer** (thay `rate`/`burst` khi có một trong các attr): `interval="a[,b]"` (giây giữa 2 lần, 0 = 1 lần),
  `offset="a[,b]"` (trễ lần đầu), `count="a[,b]"` (hạt mỗi lần), `maxGen` (số lần, 0 = vô hạn). `life="inf"` = hạt sống tới
  khi bị kill/stop.
- **Vị trí/xoay/scale** (`pos*`, `rot*` độ, `scale*` hệ số nhân `size`): giá trị `pos="x,y,z"` hoặc ngẫu nhiên
  `"x,y,z~x,y,z"`; `posVel`/`posAcc` → PVA (tích phân); `posEnd` + `posEase` (linear|inQuad|outQuad|inOutQuad|inCubic|
  outCubic|inOutCubic|inQuart|outQuart|inOutQuart|inBack|outBack|inOutBack|outBounce|inOutSine) → easing đầu→cuối;
  `posCurve="t:x,y,z;t:x,y,z;..."` → bảng 16 mẫu (nội suy tuyến tính, cộng vào gốc). `uniformScale="true"` = 1 số ngẫu nhiên
  cho cả 3 trục. Không có attr → kiểu cũ (`speed`/`direction`, `rotation`, `size`→`sizeEnd`).
- **Vẽ**: `billboard="billboard|y|fixed"` (fixed = mặt phẳng XY của node, xoay theo `rot`); `mode="ring"` + `ringSegments`
  (3–64), `ringInner` (0–1 bán kính trong), `ringCenter` (vị trí vòng giữa 0–1), `ringAngle="a,b"` (độ), `ringColors="#trong >
  #giữa > #ngoài"`, `ringUvRadial`; `trailWidth="đầu,giữa,đuôi"`; `uvRect="x,y,w,h"`; `flipLoop="once|loop|pingpong"`;
  `fadeIn`/`fadeOut` (giây); `depthOffset` (m về phía camera); `noDepth` (không depth test); `pivot="x,y"` (−0,5..0,5);
  `lod="low,mid,high"` (node chỉ sinh ở tier liệt kê).
- **Lực trường** (≤ 2 `<Force>` con): `type="gravity|wind|drag|vortex|turbulence|attract"`, `power`, `center`, `axis`/`dir`,
  `min`/`max` (suy giảm theo khoảng cách tới `center`, instance space), `freq` (turbulence), `control` (attract lái vận tốc);
  attract dùng `te.vfx.target` của instance nếu có.
- **Kill rule** (`<Kill type="plane" y=.../>`, `type="box" min max`, `type="sphere" center radius`, `inside="true"` giết bên
  trong thay vì ngoài; instance space).
- **Trigger**: `start="trigger1..4|parentDie"` (chờ `te.vfx.trigger(id, k)` / sinh 1 lượt `count` hạt tại khung cha đúng lúc
  cha chết), `stopOn`, `killOn`.
- **Tham số động** `dyn="target:param,..."` (target = scale|speed|life|rate|alpha|length; param 0–3 của instance, đặt bằng
  `te.vfx.param`); `aim="true"` xoay trục phát (`direction`) về `te.vfx.target` và ghi khoảng cách tới mục tiêu vào param 3.
- **Âm thanh**: `sound="audio/<zone>/<tên>"` (+ `soundVolume="a,b"`, `soundPitch="a,b"`, `soundOnce`) → `VfxSoundEvent`
  cho app (viewer phát qua `AudioSystem`, spatial tại hạt).
Cooker in `N node (M con, K curve)`; `boundsRadius` cộng thêm quãng PVA/easing và ×1,5 khi có node con.

## Cache cook tăng dần + song song (`--cache`, `--no-cache`, `--threads`)

`cook_cache.cpp`: mỗi kết quả tốn thời gian được lưu 1 file `<key>.tcc` (header magic/version/key/size/hash + blob) trong `--cache <dir>` (mặc định `<output>/.cook_cache`; `--no-cache` tắt):

| Kết quả | Key | Giá trị |
|---|---|---|
| Texture đã nén (`TextureEncoder::encode`, cả UI/VFX) | hash pixel + kích thước sau downscale + sRGB + định dạng + chất lượng ASTC + `kAssetVersion` | blob `TextureHeader` + mip |
| Mesh đã tối ưu (`cookMeshCached`) | hash toàn bộ pos/normal/uv/color/joints/weights/index + LOD on/off + chế độ LOD + skin (joint pos, inverse bind, remap) + `kAssetVersion` | meta (tri LOD0, gen normal) + blob `MeshHeader` |

Key không phụ thuộc tên file/node nên đổi override, spawn, bake… vẫn hit; đổi thuật toán cook mà không đổi `kAssetVersion` thì tăng `kCookCacheVersion` (`cook_cache.h`). File hỏng/khác phiên bản → cook lại + cảnh báo. Mesh cook chạy song song mọi primitive (`--threads`, mặc định số core) rồi dedupe/ghi pak tuần tự; zstd của pak cũng nén song song. Kết quả pak **giống hệt từng byte** dù có/không cache, 1 hay N thread.

`008_SZ` + NPC + UI/VFX, platform android, 12 thread (RTX 3060 máy dev):

| | Lần 1 (cache rỗng) | Lần 2 (cache đầy) |
|---|---|---|
| Tổng | 18,4 s (trước khi sửa 19,4 s) | **9,6 s** |
| zstd pak (29 MB) | 3,5 s → 1,2 s (song song) | 1,3 s |
| cook mesh 243 primitive | 0,54 s (song song) | 0,10 s (243 hit) |
| texture 108 unique | nén ASTC | 108 hit (36 MB cache) |

Phần còn lại của lần 2 (~9 s) là decode PNG + atlas/merge/HLOD + collision/navmesh/bake (đã song song theo `--threads` ở PVS/bake); cache cho navmesh/bake theo hash tam giác là bước tiếp theo nếu cần.

## Nhân vật modular

Dùng `--character <file.xml>` cho mỗi nhân vật. Thêm GLB thân và từng món bằng các đối số `--input` riêng.
`characters/<name>` chứa scene thân, tối đa 32 lựa chọn trang bị và 7 trạng thái.
Các prefab, clip và tài nguyên hình học của chúng đi theo pak chung giữa các zone.
Cooker v16 lưu một mẫu cho kênh TRS có mọi mẫu giống nhau sau lượng tử hoá. Runtime đọc được cả pak v15.

Để xuất XML từ GLB có animation và công thức JSON, chạy
`python tools/unity_extract/export_character.py --driver hero.glb --recipe hero.json --out hero.xml`.
Xem [fixture](../../tests/assets/clips/character.json). Tên clip trong JSON khớp tên animation glTF.
Có thể thêm `eventsFrom` trỏ tới JSON clip, đường dẫn tương đối so với công thức, và `eventMap`
ở cấp gốc ánh xạ tên callback sang đối tượng `{"type":"effect","asset":"vfx/spark"}`.
Mỗi motion có tối đa 12 event theo thứ tự phase trong [0,1), tính từ `time` giây hoặc `phase`.
Các loại gồm `footstep`, `sound`, `effect`, `impact`. Các state gồm `idle` (bắt buộc), `walk`,
`run`, `attack`, `skill`, `hit`, `death`. Dùng `mask` để chọn nhánh xương, `additive` để cộng
chuyển động tương đối với bind pose, `rootMotion` để tách dịch chuyển gốc, `speed` cho tốc độ và `fade` theo giây.

Các slot gồm `body`, `head`, `face`, `hair`, `clothes`, `weapon`, `accessory`. Tên món phải duy nhất.
Mỗi slot có tối đa một món `initial`. Part có `socket` bám theo khớp đó, nhận offset `x/y/z`, góc
`pitch/yaw/roll` theo độ và `scale` dương. Part skinned bỏ `socket` để ghép theo tên xương của thân.
Dùng `--source-class reference` với dữ liệu tham chiếu và chỉ lưu kết quả ở thư mục build nội bộ.

## Cầu nối lacduong-threejs (`--lacmap`, `import_lacmap.cpp`, `json_lite.cpp`)

GLB xuất từ MuMu không có UV2/lightmap/cờ shader nên zone vẽ khác hẳn game gốc. `--lacmap <…/assets/maps/<zone>.json>`
(lặp lại được, thay cho `--input` của zone đó) đọc **thẳng bộ dữ liệu đã bóc của trình xem three.js** (`pipeline/maps.py`,
chỉ đọc, không ghi vào dự án đó): `<zone>.json` + `<zone>.bin` (attribute pos/nor/uv/uv2, index u32, draw = (attribute,
dải index, material, trang lightmap, instance[16 ma trận cột + 4 lightmap ST])), `tex/`, `environment/<zone>.json`
(profile giờ/mưa, lịch, Directional light), `environment/backdrops.json` (RenderSettings sương/ambient, lớp núi nền,
khí hậu theo slot, `specular` của gạch lát sàn), `environment/textures.json` + `environment/<id>.png` hoặc `../survey/<id>.png` (panorama trời và LUT),
`cutouts.json`, `sky.json`. Cùng khung toạ độ với GLB (bảng spawn `--spawns` dùng chung được).

| Dữ liệu demo | Thành asset TEngine |
|---|---|
| draw × instance | 1 mesh/draw (uv0 theo `st` + lật v đúng như `tile()`, **uv1 = uv2 thô**), 1 node/instance với `SceneRenderable::lightmapST` (merge/HLOD **nướng ST vào uv1**, mesh dùng nhiều lần giữ instancing + attribute ST theo instance) |
| material solid | `materials/<zone>/<tên>[@pN]` theo (material, trang lightmap): opaque hoặc alpha_test (`cutouts.opaque[shader]` không có **và** (`cutouts.values[mid]` ∥ `wind` ∥ tên khớp regex cây/cỏ/hoa/dây… của demo) → cutoff `values[mid]` hoặc 0,36), 2 mặt, cờ `Lightmap`/`LightmapMask` (trang `lights[page]`/`groups[0].pages`), `Wind` (VS lắc), `Glow` (`_Mask` phát sáng đêm), `LightmapSpecular` (`backdrops.specular[mid]`: pass gạch sàn của game gốc tính trong gamma, `layerTiling` = hướng đèn chính + gloss, `extra` = màu lobe) |
| material ground | `Splat` (control linear + 4 lớp, tiling = `st[i].x`, `TwoSidedLit`), uv0 = (u, v) thô |
| material water | template `water`, `baseColor` = màu sRGB → linear của demo; `water/profiles.json` kind `depth` (`FX/Water_WithColorDepth`) → cờ **`WaterDepth`**: `layerTextures[0..1]` = 2 normal map sóng (`a`/`b`, linear), `layerTiling`/`extra` = ST sóng (xy scale, zw tốc độ), `extra2` = `bump`, `extra3` = `optical`, `extra4` = `reflection` + cao độ bed; **bed depth**: importer raster terrain + apron nhìn từ trên xuống trong khung `edge.xz` (1024², RG hi/lo depth16, `ImportedImage::raw` → RGBA8 không nén) → `layerTextures[2]` + cờ `WaterBed`, `extra5` = khung bed (như `groundDepth()` của demo nhưng offline) |
| `water/<zone>.json` → `cube.prefix` | `WaterCube` dùng `layerTextures[3]` cho atlas sRGB 3×2. Cooker đọc sáu ảnh vuông cùng kích thước `water/<prefix>-0..5.png` theo thứ tự +X, −X, +Y, −Y, +Z, −Z. Shader lấy hướng phản xạ theo pháp tuyến sóng với `bump.z`, đảo X và kẹp nửa texel ở biên. Thiếu mặt hoặc dùng pak cũ thì phản xạ theo haze |
| `environment.groups[1].pages` (bake đêm) | cờ **`NightBake`**/`NightMask`: `layerTextures[0..1]` = trang lightmap/mask đêm cùng page; shader `other = .36 + lit·1,55 (+ .115·mask)`, `bake = mix(bake, other, night)` (SECOND_BAKE của demo) |
| `mode=event` | `EventBake` lưu 3–6 nhóm trong atlas 3×2 cho lightmap và mask. `--event A` chọn slot môi trường, `--event A,B,T` trộn hai slot với T từ 0 đến 1. Shader tra ô theo `profiles[slot].group` trước khi tính ánh sáng và specular. Trang thiếu nhóm hoặc hơn 6 nhóm dùng nhóm 0 |
| `edge` (apron) | mesh viền terrain, albedo = lớp đất 0 sampled theo `xz × 0,18`, `TwoSidedLit`, 2 mặt |
| `backdrops.scenes[zone].layers` (kind mountains) | mesh xyz/uv/rgba(màu đỉnh) × ma trận lớp, material alpha_blend `Backdrop` + sky (độ sâu vô cực, **không** theo camera), texture linear nhân trong gamma rồi EOTF, tint = `mountains` của khí hậu |
| `sky.json` SkyCube + panorama DAY | material unlit `Skybox` (sky, theo camera, scale 1000, uv.y = clamp(.88 + (v − .5)·4,5), cuộn U theo thời gian, trộn haze ở chân trời) |
| environment + backdrops | **`env/<zone>`** (`AssetType::ZoneEnv`, header 160 B + `ZoneEnvProfile` 128 B/slot: sun, haze (linear), mountains, sương High/Low, texture trời) ← `SceneHeader::environment`; cờ `Cycle`/`Fog`/`RainSupported`/`SnowSupported`/`Event`, lịch 4 mốc + slot, `sunDir` = −forward Directional light mạnh nhất (bake bóng tĩnh dùng hướng này) |

Ảnh lightmap/mask/glow/control/nền trời/sóng nước cook **linear** (`ImportedImage::linear`), albedo sRGB; bed depth giữ RGBA8 thô (`raw`). Atlas bỏ material có glow/specular/backdrop/skybox/nước sâu và tách nhóm theo trang lightmap (ngày + đêm) + wind + 2 mặt. Runtime: `renderer::evalZoneEnv` (`te/renderer/zone_env.h`) đánh giá blob theo giờ/thời tiết/tier/khoảng cách camera → `SceneLighting` chế độ env (công thức `map-environment.js`/`map-render.js`: ambient palette 4 khung giờ, sun × 0,57, mặt trời quay theo giờ quanh hướng gốc, sương Unity exp2 với hệ số "aerial" khi camera trên cao, **không tonemap**); shader: `albedo × (0,60 + lightmap·0,86 + 0,115·mask) × (ambient + sun·(0,28 + 0,72·n·l))`, vật không lightmap dùng probe + bóng như cũ.

### Kiểm tra trong viewer

- Để giữ hướng camera khi đo màu, dùng `--eye x,y,z --target x,y,z --fov 45 --no-player`. Space bật lại tự xoay.
  Đặt `--hour 10 --tier high` và tắt HUD, UI khi so với ảnh demo. HLOD có UV1 dùng `meshopt_SimplifyPrune`
  để giữ đường biên lightmap. Ngưỡng sai số tương đối là 1% khi cook High hoặc desktop All, 5% cho Low, Mid và
  mobile All. Mức 1% giữ thêm chi tiết mái và cây với chi phí nhiều tam giác hơn.
  Lớp núi alpha blend dùng unlit, thay tint bằng màu khí hậu, lặp ngang và kẹp dọc.
  Các tấm hiệu ứng đèn và sương (`MIST_CARD`) dùng alpha bằng 0,18 × alpha gốc × kênh đỏ tuyến tính.
- `--hour-speed G` chạy G giờ trong game mỗi giây. `--weather clear|rain|snow|sand|fog` chọn thời tiết.
  Cook thêm `--vfx samples/10_scene_viewer/vfx` để có hạt mưa, tuyết và cát bám camera tại `lerp(camera, target, .45)`.
  Tuyết phủ bề mặt theo độ dốc. Mưa dùng slot 12–15, tuyết dùng slot 16–19 nếu zone hỗ trợ.
- `r.bloom` (Mid/High) bật bloom, vignette và LUT nếu có. Bloom lấy vùng sáng trên 0,71 ở 1/4 kích thước mỗi chiều,
  ghép 17 mẫu với hệ số `.34 + night·.72`. Khi `environment.lut` bật, mỗi profile có thể tham chiếu bảng màu
  32³ dạng ảnh RGBA8 UNORM 1024×32. Shader trộn hai bảng theo thời điểm trước vignette.
  Trọng số grade là 0,19 khi trời quang và 0,08 khi có thời tiết khác. Thiếu một trong hai bảng thì bỏ qua grade.
  `ZoneEnvProfile` dùng lại hai trường dự phòng cho `bakeGroup` và `lut`, vẫn 128 byte. Cook lại để có dữ liệu mới.

Trên `008_SZ`, cooker đọc 177 draw, 1.253 instance, 78 material, 64 bake đêm, 1 nước sâu có cubemap và 90 ảnh
kể cả atlas và bed. Zone này tắt LUT. Có thể thử LUT trên `004_XWD` lúc `--hour 14`, hoặc thử 5 nhóm bake của
`160_JG` với `--event 1,3,0.5`. Dữ liệu tham chiếu nằm ngoài repo. Fixture tổng hợp `tests/assets/lacmap/` do
`make_fixture.py` sinh cho `te_cooker_lacmap` và `test_zone_env.cpp` kiểm tra cả texel bed, thứ tự mặt cube và LUT.

Các giới hạn còn lại gồm đèn phụ của LightMapSpecular, đèn cục bộ, lớp mây cuộn/dome/cap, các kind nước
`cube`, `paint`, `gradient`, `frozen` và đổi panorama skybox theo giờ. Phản xạ cubemap hiện áp dụng cho kind `depth`.

## Chưa làm (theo docs/06 §7)

ASTC cho texture UI/VFX, baker lightmap riêng (zone bắc cầu từ lacduong dùng thẳng lightmap Unity qua `--lacmap`; GLB thường mới có bóng tĩnh + probe), nén clip (ozz) + clip từ UnityFS, instanced skinning, cache cho navmesh/bake, dictionary zstd, patch manifest.
Đã quyết **không làm**: ETC2 (mọi máy trong min-spec — Adreno 5xx+, Mali-G5x/T8xx, PowerVR GE8 — có ASTC LDR cả Vulkan lẫn GLES3; máy không ASTC dùng pak `--texture-format rgba8`), pad non-pow2 (Vulkan/GLES3 hỗ trợ NPOT + mip đầy đủ; atlas chỉ nhận texture pow2, texture NPOT giữ nguyên với cờ `NonPow2`), primitive Unity mặc định (GLB xuất từ MuMu/lacduong không còn node thiếu mesh — quét 213 level: 0 node — nên không có gì để sinh; nếu editor cần Cube/Sphere sẽ làm trong editor).
