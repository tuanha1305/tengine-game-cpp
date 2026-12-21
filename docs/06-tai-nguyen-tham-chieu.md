# 06. Khảo sát tài nguyên tham chiếu (`resource3d`)

> Nguồn: `D:\tengine-unity\TEngine\resource3d` — dữ liệu trích xuất từ **Tân Thiên Long 3D** (`com.gs2.ttl3dmb` 1.19.0.0, qua MuMu, ngày 16/12/2026). Đây là **base tham chiếu** cho thiết kế nội dung, pipeline cooker và benchmark engine.
> Khảo sát ngày 17/12/2026 bằng `models.csv`, `textures.csv`, `map/*.csv`, `goc/bundles.csv` và đọc trực tiếp header GLB.

---

## 0. Phạm vi sử dụng & ranh giới

| Được dùng | Không được dùng |
|---|---|
| Dữ liệu **benchmark/test nội bộ** cho engine, cooker, profiler (máy dev & máy test). | Đưa vào bất kỳ build phát hành, store, CDN hay demo công khai. |
| **Chuẩn quy mô** nội dung (poly, xương, texture, số object/cảnh) để đặt ngân sách và viết tool. | Commit vào git (thư mục đã có `.gitignore = *`, giữ nguyên). |
| Học **cấu trúc tổ chức** asset của một MMO tiên hiệp đã vận hành (bundle, scene, biến thể trang phục). | Sao chép thiết kế nghệ thuật, tên, texture vào sản phẩm. |

Cooker sẽ có cờ `--source-class reference` cho mọi asset import từ nguồn này; pak sinh ra mang tag `REF` và **bị chặn** trong build `Release`/`Store` (CI fail nếu có). Nội dung game thật là asset tự sản xuất hoặc có license.

---

## 1. Tổng quan

| Thư mục | Nội dung | Số file | Dung lượng |
|---|---|---|---|
| `map/levels` | 213 cảnh đã gộp mesh tĩnh (GLB, PNG nhúng) | 213 | 3.1 GB |
| `map/objects` | GLB rời theo cảnh (810 từ bundle + 5.267 từ scene) | 6.077 | 3.0 GB |
| `map/static_objects` | 143 GLB, 19.798 object tách từ nhóm tĩnh (trùng với levels) | 143 | 0.24 GB |
| `map/textures` | PNG texture cảnh | 3.889 | 0.7 GB |
| `map/scenes` | Dữ liệu Unity gốc 214 cảnh (`.assets`, `.resS`, refs.json) | ~860 | 1.5 GB |
| `nhan_vat` | Trang phục, tóc, mặt, phụ kiện người chơi | 1.912 GLB | 660 MB |
| `npc` | NPC, quái, boss | 1.440 GLB | 349 MB |
| `pet` | Pet | 548 GLB | 213 MB |
| `thu_cuoi` | Thú cưỡi | 260 GLB | 97 MB |
| `khac` | Hiệu ứng, UI mesh, chưa phân loại | 1.526 GLB | 70 MB |
| `textures` | PNG texture nhân vật/npc/pet… | 9.833 | 1.3 GB |
| `goc` | `UnityFS.zip` 33.147 bundle gốc + `bundles.csv` | 2 | 1.5 GB |
| **Tổng** | 12.119 GLB · 13.722 PNG · 214 cảnh | | **≈ 13 GB** |

GLB sinh bởi exporter riêng ("MuMu local resource export"): glTF 2.0 chuẩn, **không extension**, mọi accessor `float32` (5126), index `uint16` (5123), material `pbrMetallicRoughness` chỉ có `baseColorTexture`, `metallic 0 / roughness 0.85`, **`doubleSided: true` cho tất cả**.

---

## 2. Mesh

| Nhóm | Số GLB | Có skin | Tam giác (median / p90 / max) | Đỉnh median | Xương (median / p90 / max) |
|---|---|---|---|---|---|
| nhan_vat (bộ phận) | 1.912 | 1.416 | 2.9k / 5.8k / 12.0k | 2.7k | 5 / 35 / 83 |
| npc | 1.440 | 979 | 1.5k / 4.3k / 27.1k | 1.4k | 27 / 50 / **148** |
| pet | 548 | 517 | 2.5k / 7.9k / 17.9k | 2.3k | 39 / 66 / 111 |
| thu_cuoi | 260 | 239 | 2.4k / 7.1k / 13.9k | 2.2k | 33 / 56 / 90 |
| map (object từ bundle) | 810 | 179 | 0.9k / 4.2k / 13.2k | 1.1k | 1 / 7 / 56 |
| khac | 1.526 | 130 | 0.1k / 1.0k / 8.2k | 0.1k | 5 / 22 / 63 |

Nhận xét:

- Một **nhân vật người chơi đầy đủ** = thân/trang phục (~3–6k) + tóc (~1–12k, tóc mới rất nặng: `hair_202605mingdong_F_01` 12k tri) + mặt + phụ kiện ≈ **6–12k tam giác**, xương thân ~35–83 + xương tóc/vải riêng (các part có 5–6 xương là phần gắn theo xương thân hoặc có xương động riêng).
- **Boss** `boss_dongkulong` 27k tri / 148 xương là ngoại lệ lớn nhất; cần hỗ trợ ≥ 150 xương/skeleton (bone buffer 150 × 48 B = 7,2 KB, vừa UBO 16 KB).
- Xu hướng rõ: asset các năm 2022–2026 (pet VIP, thú cưỡi mới, tóc mới) nặng gấp 2–4 lần asset gốc → **LOD tự động là bắt buộc**, không thể dựa vào artist làm LOD tay cho 12k mesh.
- Mesh tĩnh cảnh nhỏ (median 0.9k tri), số lượng lớn → bài toán là **draw call & instancing**, không phải poly.
- 2.563 tham chiếu dùng primitive mặc định Unity (Cube/Sphere/Plane…) chưa dựng → cooker phải sinh primitive thủ tục theo tên.

## 3. Texture

| Chỉ số | Giá trị |
|---|---|
| Tổng PNG rời | 13.722 (map 3.889, nhân vật & khác 9.833); thêm **10.418 ảnh nhúng trong GLB** (trùng lặp với PNG rời) |
| Định dạng gốc trong game | **ETC2_RGBA8 53%**, **ETC_RGB4 45%**, RGBA32 1,3% (184), RGB24 39, ETC2_RGB 29, RGB565 3 |
| Kích thước | 512² 32%, 256² 30%, 128² 22%, 64² 7%, **1024² chỉ 3% (412)**, ≥ 2048 chỉ 9 file; 392 non-power-of-two (UI/icon) |
| Tổng pixel | 1.972 MP ≈ RGBA32 7,5 GB · ETC2/ASTC4×4 1,9 GB · **ASTC6×6 0,84 GB** · ASTC8×8 0,47 GB (chưa mip, ×1,33) |
| Texture **theo cảnh** (ASTC6×6 + mip) | median **1,4 MB**, p90 5,6 MB, max 14,9 MB (RGBA32 max 134 MB) |

Nhận xét: game gốc đã chạy trên GLES với ETC/ETC2 và texture nhỏ (chủ yếu ≤ 512) → **ngân sách texture 180 MB tier Low là rộng rãi** cho kiểu nội dung này; không cần streaming mip phức tạp ở giai đoạn đầu (có thể lùi sang Phase 4). Không có normal map / metallic-roughness → shading model gốc gần unlit/lambert + lightmap; phù hợp NPR/PBR-lite đã chọn.

## 4. Cảnh (map)

| Chỉ số | Giá trị |
|---|---|
| Số cảnh | 214 (213 có hình học), **mô hình cảnh rời**, không phải open world liền mạch |
| Kích thước cảnh (ví dụ `047_QHL`) | ≈ 200 m × 220 m × 40 m |
| Node/cảnh (levels) | median 350, p90 1.281, max 2.602 |
| Mesh duy nhất/cảnh | median 54, p90 150, max 340 |
| Material (texture)/cảnh | median 35, p90 78, max 205 |
| Object tĩnh tách rời/cảnh | median 51, p90 394, max 1.714 |
| Tam giác tĩnh/cảnh | median 9,8k, p90 43k, **max 173k** (`047_QHL`) |
| Placement (transform)/cảnh | median 573, p90 1.890, max 5.471; 26% là node rỗng/fx/light/trigger |
| Scale ≠ 1 | **73%** object có scale khác 1 (nhiều non-uniform) |
| GLB cảnh gộp | 25–70 MB mỗi file (PNG nhúng) — ví dụ `008_SZ`: 1.281 node, 174 mesh, 188 primitive, 75 material, 340k đỉnh, 25 MB |

Nhận xét:

- Streaming kiểu **zone (cảnh) + cell bên trong zone**: mỗi cảnh ~200 m vừa 3×3 → 4×4 cell 64 m. Tải nguyên zone khi chuyển cảnh (loading screen), cell chỉ quyết định culling/HLOD/PVS trong zone. Đơn giản hơn open world liền mạch đã thiết kế và vẫn dùng chung hạ tầng cell.
- 75 material/188 primitive trong 1 cảnh → **gộp theo material + atlas** là bước tối ưu quan trọng nhất; mục tiêu ≤ 30 material/cảnh sau cook.
- Trục: Unity → glTF đã đổi dấu X và đảo winding; `placements.csv` là tọa độ Unity cục bộ theo cha, `static_objects.csv` là tọa độ glTF. Importer phải chọn **một** nguồn (khuyến nghị: `levels` GLB + `placements` cho object động/fx) và không nạp trùng `static_objects`.

## 5. Những gì **thiếu** trong base này

| Thiếu | Hậu quả | Hướng xử lý |
|---|---|---|
| **Animation** (GLB `animations = 0`; chỉ có tên clip: `zhanli` đứng, `paobu` chạy, `shiti/daodisiwang` chết, `xiuxian` nghỉ, `shouji` trúng đòn, `gongji1-3` tấn công… 1.017 tên, 6.436 tham chiếu trong 2.931 bundle) | Không test được animation/crowd thật | Đã có sẵn trong `lacduong-threejs` (trình xem three.js cùng thư mục cha): bộ giải mã `pipeline/clips.py`, 2.326 clip JSON, bảng model → clip. TEngine bắc cầu bằng `tools/unity_extract` (ghép clip vào GLB tham chiếu rồi cook như Fox); không dùng UnityPy. Clip là **Generic curve theo tên xương Biped** nên retarget = khớp tên, không cần Humanoid. Lưu ý GLB bỏ node `Bip01` (hướng đứng + root motion) → cooker phải giữ node tổ tiên có animation làm joint. Vị trí NPC theo map (`assets/maps/npc/<map>.json`, không có cao độ) → `export_spawns.py` + cooker `--spawns` đo nền → `spawns/<zone>` (tham chiếu, ngoài repo). Xem roadmap Phase 2. |
| Shader & material thật (chỉ còn baseColor) | Màu/độ trong suốt khác game gốc | Phân loại material theo tiền tố tên (`lizi` hạt, `liuguang` quang, `daoguang` đao quang, `smoke`, `huo` lửa, `wenli` họa tiết, `path`) → gán material template tương ứng của engine. |
| Lightmap, light probe, ánh sáng nướng | Cảnh phẳng | Bake lại bằng baker của cooker (Phase 2) — chính là test case cho baker. |
| VFX/particle definition, logic, UI layout | Không có | Tự làm; `khac/` có mesh fx (quad, ribbon) dùng được để test ubershader VFX. |
| Collision/navmesh | Không có | Sinh từ mesh tĩnh + heightfield bằng Recast (test case cho pipeline nav). |
| Font tiếng Việt | Font gốc GBK Trung | Dùng font Việt riêng (Noto Sans/Be Vietnam Pro). |

---

## 6. Hệ quả cho thiết kế engine (điều chỉnh so với tài liệu 02–04)

1. **World = Zone (cảnh) → Cell.** Thêm khái niệm `Zone` trong `world/`: mỗi zone có bounding, danh sách cell, navmesh, lightmap set, bank audio. Chuyển zone = loading có màn hình; trong zone không có loading. Open world liền mạch vẫn hỗ trợ bằng zone lớn nhiều cell nhưng không còn là mặc định.
2. **Skeleton tối đa 160 xương** (cap cứng), bone buffer per-draw `float3x4[160]`; ozz skeleton hỗ trợ; tier Low giảm bằng bone LOD (gộp xương tóc/vải về cha ở LOD2).
3. **Nhân vật modular**: 1 skeleton thân + N part (body/hair/face/weapon/accessory) mỗi part 1 mesh + 1 material, part có thể có xương phụ. Hệ `CharacterAssembler` ghép part, gộp material vào texture array/atlas theo tier cho instanced crowd.
4. **Non-uniform scale** phải được hỗ trợ đầy đủ trong `float3x4` transform và normal matrix (inverse-transpose) — vì 73% object có scale.
5. **Material classification by name** ở cooker (bảng ánh xạ tiền tố → template) là tính năng của pipeline, không phải hack một lần: team art sau này cũng đặt tên theo quy ước.
6. **Texture streaming mip** hạ ưu tiên (Phase 4), vì texture/cảnh nhỏ; **atlas/merge** nâng ưu tiên (Phase 1).
7. `doubleSided` mặc định của nguồn **không** được giữ: cooker ép single-sided, chỉ giữ double-sided cho material thuộc lớp lá/vải/fx (theo tên hoặc cờ).

---

## 7. Danh sách tối ưu bắt buộc trong cooker (thứ tự ưu tiên)

| # | Tối ưu | Hiện trạng → Mục tiêu | Thư viện |
|---|---|---|---|
| 1 | **Khử trùng lặp texture** theo hash pixel (PNG rời + 10.418 ảnh nhúng + lặp giữa `objects`/`levels`/`static_objects`) | 13.7k + 10.4k ảnh → ước ~9–10k texture duy nhất | xxHash trên pixel đã decode |
| 2 | **Nén ASTC** (6×6 albedo, 4×4 UI/mặt, 8×8 fx/lightmap) + mip chain, KTX2; ETC2 pak riêng cho tier Low-GLES không ASTC | 1,9 GB (ETC2) → **~0,8–1,1 GB ASTC6×6 + mip** toàn bộ nội dung; ~2–8 MB/cảnh | astcenc, etc2comp |
| 3 | Non-pow2 (392) → pad lên pow2 hoặc atlas; RGBA32/RGB24 (223) → nén | — | — |
| 4 | **Quantize vertex**: pos f32→i16 (scale/offset per mesh), normal f32x3→oct i16x2 (hoặc i8x4), uv f32→f16, joints u16→u8 (≤ 256 xương), weights f32→u8n | 32 B/đỉnh (skinned 56 B) → **16 B (skinned 24 B)**; mesh data toàn bộ ~0,6 GB → ~0,25 GB | meshoptimizer |
| 5 | **Vertex cache / overdraw / fetch optimize** + index u16 giữ nguyên | Binning cost mobile giảm 10–30% | meshoptimizer |
| 6 | **LOD tự động** 4 cấp (100/50/25/10%) cho mọi skinned mesh ≥ 3k tri và static ≥ 300 tri (đo Redmi: 279/292 vật trong khung < 2k tri nên ngưỡng 2k vô tác dụng); material alpha test (tán lá, card) không simplify mà **bỏ bớt quad theo hash** (LOD1 ½, LOD2 ¼); mesh trời không LOD; LOD3 nhân vật xa dùng cho crowd instancing | 12k tri tóc → 1,2k ở LOD3 | meshoptimizer simplify (+ attribute lock cho seam) / decimate quad |
| 7 | **Gộp material cảnh**: nhóm primitive cùng shader class → atlas 1024²/2048² ASTC, remap UV; mesh tĩnh cùng material → merge hoặc instancing (nhận diện mesh trùng qua hash geometry + scale) | 75 material/188 prim (`008_SZ`) → **≤ 30 material, ≤ 60 draw call static** | tool riêng + xatlas (nếu cần repack) |
| 8 | **Khử trùng mesh**: 5.267 object từ scene data phần lớn đã có trong `levels` gộp; dùng hash geometry để tham chiếu 1 bản | 3,0 GB `objects` → phần lớn loại bỏ | — |
| 9 | Ép **single-sided**, phân loại double-sided theo tên lớp material | Giảm overdraw/fragment ~15–30% trên cảnh nhiều lá | — |
| 10 | **Cắt cell 64 m** trong zone + bounds + PVS/occluder đơn giản + HLOD (gộp cell xa thành 1 mesh + atlas 512) | Culling theo cell thay vì 1.281 node | — |
| 11 | Sinh **primitive Unity mặc định** (Cube/Sphere/Plane/Cylinder/Quad/Capsule) thủ tục cho 2.563 tham chiếu | — | — |
| 12 | **Animation**: trích clip từ UnityFS → retarget → ozz; nén ozz (quantized, tolerance 1 mm/0,1°), tách clip dùng chung theo skeleton chuẩn (nam/nữ/quái) | 6.436 clip | UnityPy, ozz tools |
| 13 | **Pak theo zone**: 1 pak/zone (mesh+tex+lightmap+nav+collision) + pak chung (nhân vật, UI); zstd level 19 + dictionary theo loại | GLB cảnh 25–70 MB → **~3–8 MB pak/zone** | zstd |
| 14 | Manifest + hash nội dung + phụ thuộc (dựa trên `bundles.csv` làm mẫu: 33k bundle, median 3 phụ thuộc, max 153) | — | — |

Ước lượng sau cook (toàn bộ 213 cảnh + nhân vật): **≈ 1,2–1,6 GB** cài đặt so với 13 GB nguồn — khớp mục tiêu ≤ 1,8 GB trong tài liệu 04.

---

## 8. Bộ test đề xuất cho engine

| Mục đích | Asset |
|---|---|
| Cảnh chuẩn (medium) | `map/levels/008_SZ.glb` — 1.281 node, 174 mesh, 75 material, 340k đỉnh |
| Cảnh nặng nhất | `047_QHL` (173k tri tĩnh), `160_JG`, `208_JS`, `195_YWBOSS_xin` |
| Cảnh nhiều object nhất | cảnh có 1.714 object tĩnh / 5.471 placement (xem `static_objects.csv`, `placements.csv`) |
| Nhân vật đầy đủ | 1 bộ `close_*` + `hair_*` + mặt + vũ khí; tóc nặng `hair_202605mingdong_F_01` (12k) để test LOD |
| Boss stress | `boss_dongkulong` (27k tri, 148 xương) |
| Crowd | 100 × NPC `npc_10yingwei` (1,6k tri) instanced skinning |
| Pet/thú cưỡi | `pet_2022vip04a` (17,9k), `ride_202409mingdonggui` (13,9k) |
| VFX mesh | `khac/models/*` (quad/ribbon), material `lizi/liuguang/daoguang` |
| Texture edge case | 392 non-pow2, 9 texture ≥ 2048, 184 RGBA32 |

Mọi số liệu trong tài liệu 04 có cột "Tham chiếu TTL3D" lấy từ bảng trên.

## 9. Nhân vật modular đã kiểm tra

Đợt kiểm tra ngày 2026-12-21 dùng GLB trong `resource3d/nhan_vat/models`, rig có clip trong `resource3d-anim` và map từ `lacduong-threejs`. Tên xương, trục vũ khí, vật liệu tóc và danh sách animation khác nhau giữa các rig. Khai báo socket và offset theo từng món, chọn clip có thật trên rig và kiểm tra màu tóc vì một số ảnh là mask nhuộm. [Quy trình](08-nhan-vat.md) tách dữ liệu riêng khỏi fixture CI. Không đưa GLB, texture, animation, ảnh chụp hoặc pak tham chiếu lên repository.
