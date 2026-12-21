# 04. Ngân sách bộ nhớ, hiệu năng, dung lượng

> Đây là "hợp đồng" giữa engine, nội dung và gameplay. Mọi hệ thống báo cáo usage theo tag; CI/QA so với bảng này.

---

## 1. Thiết bị mục tiêu (test matrix tối thiểu)

| Tier | Android | iOS |
|---|---|---|
| Low | Redmi 9A/10A (Helio G25/G37, 3–4 GB, PowerVR GE8320 – GLES), Redmi 9 / Realme C-series (Helio G80/G85, Mali-G52, 4 GB), Samsung A1x/A2x (Exynos 850 / SD 680, 4 GB), 1 máy Android Go 3 GB | iPhone 8 / X (A11, 2–3 GB, iOS 16), iPad 7 |
| Mid | SD 695/7xx, Dimensity 700–8100, 6–8 GB (Samsung A5x, Redmi Note 1x, Oppo/Vivo tầm trung) | iPhone 11 / 12 / SE3 (4 GB) |
| High | SD 8 Gen 1–3, Dimensity 9xxx, 8–12 GB | iPhone 13+ / 15 Pro |

Chạy soak test 2 giờ (thành phố đông + boss raid) trên mỗi máy Low mỗi sprint. *Công cụ đã có:* `sample_10_scene_viewer --soak --frames N --no-vsync [--tier low] [--scene2 ...]` (camera đi vòng zone, thêm/gỡ zone 2 theo chu kỳ, log RSS/heap/GPU mỗi 600 frame + tổng kết), Android `setprop debug.tengine.soak 1`; test đơn vị `renderer: soak` (null device) chặn rò rỉ theo vòng trong CI.

---

## 2. Ngân sách bộ nhớ (PSS/ footprint, bao gồm GPU memory trên UMA)

**Nguyên tắc chọn số:** Android 3–4 GB sau hệ điều hành + app nền còn ~1.5–2 GB; Android 17 per-app limit đẩy vào zRAM khi vượt ngưỡng (ngưỡng chưa công bố cụ thể, giả định ≈ 25–30% RAM máy cho máy 4 GB). iOS 3 GB jetsam ≈ 1.3–1.4 GB; mục tiêu dùng ≤ 55% jetsam.

| Hạng mục | Low (3–4 GB) | Mid (6 GB) | High (8 GB+) |
|---|---|---|---|
| **Tổng mục tiêu** | **≤ 600 MB** | **≤ 950 MB** | **≤ 1.4 GB** |
| Hard cap (bắt đầu evict khẩn) | 720 MB | 1.1 GB | 1.6 GB |
| Code + libs (text/data/bss) | 40 MB | 45 MB | 45 MB |
| Texture (GPU) | 180 MB | 320 MB | 520 MB |
| Mesh (vertex/index) | 60 MB | 100 MB | 150 MB |
| Animation data | 25 MB | 40 MB | 60 MB |
| Lightmap/probe/HLOD | 40 MB | 70 MB | 100 MB |
| Render target & swapchain | 35 MB (720p, không MSAA) | 60 MB | 110 MB (1080p+, MSAA 4×) |
| Shader/pipeline cache | 15 MB | 20 MB | 25 MB |
| Audio (bank + stream buffer) | 25 MB | 40 MB | 60 MB |
| UI (atlas, font, widget) | 30 MB | 40 MB | 50 MB |
| Luau VM (heap + bytecode) | 40 MB | 60 MB | 80 MB |
| World/ECS/nav/collision | 30 MB | 45 MB | 60 MB |
| Net buffers + replication | 10 MB | 12 MB | 15 MB |
| Streaming staging / IO buffers | 20 MB | 30 MB | 40 MB |
| Platform/driver overhead (ước) | 50 MB | 60 MB | 80 MB |

Cơ chế thực thi:

1. Mỗi hệ thống có `Budget{soft, hard}` CVar theo tier; usage đo qua allocator tag + RHI memory tracker.
2. **Pressure levels**: Normal → Elevated (≥ 85% soft: dừng prefetch, hạ mip bias +1) → Critical (≥ hard hoặc OS warning: evict LRU, unload cell xa, giảm voice, GC Luau full) → Emergency (OS warning lần 2: hạ tier, xoá cache pipeline RAM).
3. Memory Advice API (Android) & `os_proc_available_memory` (iOS) đọc mỗi 1 s, kết hợp số đo nội bộ.
4. CI: build device chạy kịch bản tự động 20 phút, fail nếu peak > hard cap hoặc tăng trưởng > 2 MB/phút (leak).

---

## 3. Ngân sách thời gian frame

| | Low (30 FPS = 33.3 ms) | Mid (30/60) | High (60 FPS = 16.6 ms) |
|---|---|---|---|
| Main thread tổng | 14 ms | 12 / 9 ms | 7 ms |
| ├ Net apply + replication | 1.5 ms | 1.5 ms | 1 ms |
| ├ Luau script | 3 ms | 3 ms | 2 ms |
| ├ Sim (transform, collision, nav) | 3 ms | 2.5 ms | 1.5 ms |
| ├ Animation (jobs, chờ) | 2.5 ms | 2 ms | 1 ms |
| ├ UI layout/anim | 1.5 ms | 1 ms | 0.5 ms |
| └ Extract | 1.5 ms | 1 ms | 0.5 ms |
| Render thread (record + submit) | 8 ms | 7 / 5 ms | 4 ms |
| Culling (jobs) | 2 ms | 2 ms | 1 ms |
| GPU | 26 ms | 24 / 13 ms | 12 ms |
| Alloc heap/frame (steady) | 0 | 0 | 0 |

Frame pacing dùng Swappy (Android) / `CADisplayLink preferredFrameRateRange` (iOS). Khi miss 3 frame liên tiếp → dynamic resolution; miss liên tục 5 s → hạ 1 tuỳ chọn chất lượng theo thứ tự: bóng → số nhân vật → particles → render scale → đèn động.

### 3.1 Đo thực tế máy Low: Redmi Note 11 (2026-12-18)

Máy: Redmi Note 11 (2201117TG, Snapdragon 680, Adreno 610, 4 GB → tier Low tự chọn), 2400×1080, Android 13, Vulkan 1.1 + GLES 3.2. Zone `008_SZ` (24 cell, 946 renderable, ~310k tri trong khung), bản debug viewer (CPU -O0 nhưng frame bị GPU giới hạn: `gpubusy` 99 %). Công cụ: GPU timestamp theo pass (HUD `GPU ... ms`), `r.drawMask` bisect qua `setprop debug.tengine.cvars`.

| Bước | Vulkan ms/frame | Ghi chú |
|---|---|---|
| Ban đầu (full 2400×1080, MSAA off, blob) | 175–190 | scene pass ≈ toàn bộ; alpha test 46 + opaque 34 + terrain 22 ms = cộng dồn, không có early-Z |
| Render scale 0,7 (1680×756, `ScreenBlit`) + `r.viewDistance` 220 + `r.hlodScale` 0,5 | 101–104 | tuyến tính theo pixel (0,5 → 60 ms) |
| Shader opaque không `discard` + sort gần→xa | 76 | opaque+terrain 56 → 35 ms (LRZ hoạt động) |
| Depth prepass alpha test (1 tap, write mask 0) + màu depth EQUAL | 53 | alpha test 38 → 15 ms |
| Bóng tĩnh 1 tap, bilinear, bỏ tap lớp terrain ≈ 0, bỏ ma trận CSM ở vertex | 50,6 | mỗi thứ 1–2,5 ms |
| `r.renderMaxPixels` 921 600 (scene 1431×644) | 42 | GLES3 38,5 ms; overlay (vfx+blit 1,2 / HUD 0,7 / UI 0,4); `r.lodBias` 2 không đổi (279/292 vật không có LOD: cooker chỉ sinh LOD cho mesh ≥ 2000 tri) |
| `r.renderMaxPixels` 640 000 (scene 1200×540, preset Low) | 33–35 | GLES3 29 ms; GPU scene 29 ms + overlay 2,3 ms; bỏ alpha test còn 29 ms → tán lá ≈ 11 ms |
| **`mediump`** màu/ánh sáng trong `scene_body.glsl` (fp16 trên Adreno) + **LOD mesh ≥ 300 tri** (cooker, trước 2000) + **decimate quad lá cây** (alpha test: giữ 1/2 rồi 1/4 quad) | **27–28** | GLES3 **24** ms; GPU scene 24 ms; LOD trong khung 225/26/41 (trước 292/0/0), 326k → 278k tri; ép LOD0 (`r.lodBias` 0) 29 ms → LOD ≈ 2 ms, mediump ≈ 4–5 ms; bỏ alpha test còn 17,7 ms → tán lá ≈ 6 ms; bỏ terrain 19,2 → terrain ≈ 5 ms; ở 1431×644 là 36,7 ms |
| Terrain xa chỉ lớp trọng số lớn nhất (`r.terrainFarDist` 60 m Low / 120 Mid, 1 tap) | 27,4 | không đo được khác biệt ở góc `008_SZ` (terrain xa ít pixel, đã gần 1 lớp); giữ cho map thoáng; ảnh không đổi (0,1 % pixel) |
| + Nước `template=water` (sóng noise, Fresnel, spec; Low 1 lớp noise) thay alpha_blend phẳng | 28–32 | GPU scene 24,7–24,9 ms (+≈1,5 ms, ao trong khung); GLES3 20,7–25,7 ms (dao động giữa các lần chạy) |
| Governor `r.governorTargetMs` 20 (ép thử; mặc định 33,3 → không đổi gì vì 27 ms) | 25,2 | `r.dynamicScale` 1 → 0,68 sau 4 bước, GPU scene 24,7 → 17,9 ms, GPU tổng 20,2 ms; nhiệt AThermal đọc được ("bình thường"); GLES3 dùng ms/frame CPU |
| Bản Release (`installViewerRelease`, -O2) | 25,5 | GLES3 24 ms; `gpubusy` 99 % → vẫn GPU giới hạn; CPU cull 1,2 → 0,5 ms, record 1,8 → 2,5 ms (nhiễu); RSS 190 MB |

Bài học: trên GPU tile-based, (1) shader có `discard` (dù nhánh không chạy) làm mất LRZ/early-Z cho toàn bộ draw dùng nó → tách biến thể opaque; (2) lá cây alpha test là lớp đắt nhất: prepass depth 1 tap rồi vẽ màu EQUAL; (3) sau khi hết lãng phí, scene pass ≈ 76 ms / 2,6 Mpix + 11 ms hình học → chỉ còn cách giảm pixel (ngân sách pixel theo tier thay vì tỉ lệ cố định: 0,7 trên màn 1080p vẫn là 1,27 Mpix) hoặc giảm chi phí/pixel (fp16, ít tap). Chưa đạt 33 ms: cần thêm mediump, LOD/billboard tán lá, basemap terrain xa.

---

## 4. Ngân sách nội dung (cho artist / TA)

Cột **Tham chiếu TTL3D** là số đo thực tế từ base tham chiếu ([06](06-tai-nguyen-tham-chieu.md)), dùng để kiểm tra ngân sách có thực tế với kiểu nội dung tiên hiệp MMO hay không.

| Hạng mục | Low | High | Tham chiếu TTL3D (đo) |
|---|---|---|---|
| Draw call | ≤ 300 | ≤ 900 | cảnh gộp 188 primitive / 75 material trước tối ưu → cần gộp |
| Tam giác/frame | ≤ 300k | ≤ 1.2M | tĩnh/cảnh median 9,8k, max 173k + nhân vật |
| Nhân vật chính LOD0 (thân + tóc + mặt + phụ kiện) | 10k tri, ≤ 4 part/material, texture 512–1024 ASTC 6×6 | 25k tri, ≤ 6 part, 1024–2048 | part median 2,9k, tóc tới 12k → full ≈ 6–12k |
| NPC/monster LOD0 | 4k | 12k | median 1,5k, p90 4,3k |
| Boss LOD0 | 15k | 30k | max 27k |
| Pet / thú cưỡi LOD0 | 5k | 15k | median 2,5k, p90 7–8k, max 18k |
| Bone/skeleton | ≤ 80 thân (+ tóc/vải ≤ 24) | ≤ 120 | median 27–39, p90 50–66, boss 148 (cap cứng engine 160) |
| Texture/material | ≤ 4 sampler | ≤ 6 | 1 (baseColor) |
| Texture/cảnh (ASTC6×6 + mip) | ≤ 24 MB | ≤ 64 MB | median 1,4 MB, max 15 MB |
| Material/cảnh sau cook | ≤ 30 | ≤ 60 | 35 median, 205 max trước gộp |
| Particle trên màn | ≤ 800, fill ≤ 2× màn hình | ≤ 3.000, ≤ 4× | — |
| Đèn động trong tầm nhìn | ≤ 2 | ≤ 32 | — |
| Zone (cảnh) | ≤ 4×4 cell, ≤ 2.000 placement, ≤ 250k tri tĩnh | ≤ 6×6 cell, ≤ 6.000, ≤ 800k | ~200 m², p90 1.890 placement, max 5.471 |
| Cell 64 m: mesh tĩnh | ≤ 150 instance, ≤ 80k tri sau instancing | ≤ 400, ≤ 300k | — |
| Shadow caster | ≤ 10 nhân vật | ≤ 50 object | — |
| UI texture atlas | 2 × 2048² ASTC 4×4 | 3 × 2048² | 392 non-pow2 icon cần atlas |

---

## 5. Dung lượng gói & tải

| Hạng mục | Mục tiêu |
|---|---|
| Download ban đầu (Play AAB base + install-time PAD / iOS IPA) | ≤ 180 MB: code + UI + tutorial zone + nhân vật khởi đầu |
| Tải nền trước khi vào thành chính | ≤ 400 MB (CDN zstd, resume) |
| Toàn bộ nội dung launch | ≤ 1.8 GB cài đặt (ASTC riêng Android, không ship cả ETC2 trừ khi device cần → tải ETC2 pak theo device). Ước lượng base tham chiếu 213 cảnh + nhân vật sau cook ≈ 1,2–1,6 GB (từ 13 GB nguồn) |
| Patch tuần | ≤ 50 MB (diff zstd theo file) |
| Code native .so/.dylib (arm64, strip, LTO) | ≤ 35 MB (mục tiêu 25 MB) |
| Thời gian khởi động tới màn login (máy Low, lần 2) | ≤ 8 s; cold start lần đầu (pipeline warm-up) ≤ 15 s |
| Thời gian vào cảnh từ loading | ≤ 6 s Low |

---

## 6. Pin & nhiệt

- Mặc định 30 FPS trên Low/Mid; 60 FPS là tuỳ chọn; màn hình chờ/UI tĩnh (chợ, túi đồ, chat) giảm xuống **render on-demand** (chỉ vẽ lại khi có thay đổi, hoặc 10–15 FPS khi có anim UI) — trên MMO người chơi ở menu rất lâu.
- Theo dõi `ThermalStatus`: `moderate` → cap scale 0.85; `severe` → cap 30 FPS + scale 0.7 + tắt bloom/shadow động; `critical` → tier Low.
- Mục tiêu: 1 giờ chơi tiêu thụ ≤ 15% pin trên máy Mid 5.000 mAh ở độ sáng 50%.
- Đo bằng Android Battery Historian / Xcode Energy gauge trong QA mỗi milestone.

---

## 7. Mạng

| Hạng mục | Mục tiêu |
|---|---|
| Băng thông xuống trong thành đông (100 người AOI) | ≤ 20 KB/s trung bình, peak 60 KB/s |
| Băng thông lên | ≤ 4 KB/s |
| Tick server | 10–20 Hz, interp buffer client 100–200 ms thích ứng theo jitter |
| Reconnect sau đổi mạng | ≤ 3 s, không về login |
| Gói realtime | FlatBuffers + delta dirty-bit; MTU an toàn 1.200 byte; KCP window theo RTT |

## 8. Đo nhân vật trên 008_SZ

[Bảng đo ngày 2026-12-21](08-nhan-vat.md#đo-hiệu-năng) tách desktop, Android thật, cấu hình governor và số nhân vật cull, ẩn hoặc thiếu ngân sách. Mục tiêu 30 FPS áp dụng cho 100 nhân vật trong AOI. Số actor vẽ trong camera phụ thuộc hướng nhìn. Báo cáo RSS là mẫu của tiến trình, chưa bao gồm mọi phân bổ ngoài tiến trình của driver.
