# 03. Pipeline rendering cho mobile yếu

> Mục tiêu: hình ảnh tiên hiệp "đẹp theo phong cách" (NPR/stylized) với chi phí băng thông & shading thấp nhất; 30 FPS ổn định trên tier Low, 60 FPS tier High.

---

## 1. Hiểu GPU mobile trước khi thiết kế

Mọi GPU mobile (Mali, Adreno, PowerVR, Apple) là **tile-based (TBDR/TBR)**: màn hình chia tile 16×16/32×32, geometry xử lý trước (binning), sau đó mỗi tile shading trong on-chip memory và ghi ra DRAM **một lần** khi kết thúc render pass. Hệ quả:

| Điều rẻ | Điều đắt |
|---|---|
| MSAA (resolve trong tile) | Nhiều render pass đọc lại RT trước (round-trip DRAM) |
| Depth/stencil memoryless | `LOAD` attachment không cần thiết, không `DONT_CARE`/discard |
| Alpha test ít (nhưng vẫn tránh) | Overdraw alpha blend lớn (particle, lá) → fill-rate & băng thông |
| Subpass / framebuffer fetch (đọc pixel hiện tại) | Vertex count quá lớn (binning + vertex shader chạy **2 lần** trên một số GPU) |
| Uniform branch | Texture dependent read, nhiều sample texture lớn không mip |

Băng thông DRAM là nguồn tiêu thụ pin/nhiệt số 1. Mục tiêu: **1 render pass chính** cho cảnh, mọi thứ còn lại là ngoại lệ có lý do.

---

## 2. Tổng quan frame (tier Mid làm chuẩn)

```
[Jobs] Culling + LOD + sort ──▶ FrameData
                                   │
  Pass 0  ShadowMap (1–2 cascade, depth-only, 1024², memoryless không áp dụng – cần store)
  Pass 1  Depth pre-pass  (CHỈ tier High, cho alpha-test/overdraw cao; Low/Mid bỏ)
  Pass 2  MAIN  (1 render pass, N subpass):
          sub 2a Opaque + alpha-test (clustered forward, NPR/PBR-lite)    color RGBA8/R11G11B10, depth D24/D32 memoryless-after
          sub 2b Sky (depth test = equal/far)                              
          sub 2c Transparent + particles (sorted back-to-front, half-res option)
          sub 2d Tonemap + LUT + fog composite + UI (đọc color qua subpass input / framebuffer fetch)
          → store CHỈ swapchain image; color HDR & depth = DONT_CARE / memoryless
  Pass 3  (tuỳ chọn tier Mid+) Bloom: downsample chain half → 1/16 res, upsample, cộng vào 2d
```

Tier Low: bỏ Pass 0 (dùng blob shadow + lightmap), bỏ Pass 3, render ở 0.7 scale rồi scale lên bởi compositor/swapchain (Vulkan: swapchain nhỏ hơn màn hình, Android scaler free; Metal: `drawableSize` nhỏ). UI render **ở độ phân giải native** trong 1 pass riêng chỉ khi render scale < 1 (chữ phải sắc). Chi phí: 1 pass thêm, chấp nhận.

---

## 3. Chiếu sáng

- **Clustered forward** (frustum chia 16×9×16 cluster, light list tính trên CPU job cho tier không compute; compute shader khi có). Mobile ít đèn động nên CPU cluster đủ nhanh (< 0.5 ms cho 64 đèn).
- **Ánh sáng gián tiếp bake offline**: lightmap (ASTC 8×8, 1 kênh HDR encode RGBM/LogLuv) cho vật tĩnh; **light probe SH L1/L2** (grid thưa theo cell, tetrahedral interpolation) cho nhân vật & vật động. Baker: GPU path tracer đơn giản trong cooker (hoặc dùng Embree CPU) — đầu tư 1 lần, hoàn vốn mãi.
- **Shading model:**
  - Nhân vật: **NPR cel-shade 2–3 bậc** + rim light + specular anisotropic cho tóc + outline (inverted hull LOD0, tắt từ LOD1) — rẻ hơn PBR nhiều, hợp phong cách tiên hiệp, và che được độ phân giải thấp.
  - Môi trường: PBR-lite (GGX approx mobile: Filament mobile BRDF, không multi-scatter), 1 reflection probe/cell (ASTC cubemap 128²), fog analytic (height + distance) tính trong vertex.
  - Tier Low: specular chuyển sang Blinn-Phong tính per-vertex + fresnel per-pixel rẻ.
- **Đèn động:** mỗi skill/đèn đuốc là point light bán kính nhỏ; tier Low chỉ 1–2 đèn "quan trọng" tính per-vertex.

*Hiện trạng (roadmap 54):* chưa có baker lightmap riêng (zone bắc cầu từ lacduong qua `--lacmap` dùng thẳng lightmap Unity + ST theo instance, docs/02 §4.4 "Môi trường zone"); cooker bake **probe SH L1 RGB** trên lưới XZ 8 m (probe 1,2 m trên mặt nằm ngang thấp nhất, 64 tia: trời radiance 1, chạm = albedo trung bình × 0,35, kèm skyVisibility) vào asset `LightBake`; renderer đánh giá SH theo hướng lên/xuống **mỗi instance** (vật tĩnh lúc kích hoạt, skin mỗi frame tại chân, nội suy bilinear 4 probe cùng tầng) và nhân vào hemisphere ambient (`skyColor × probeUp`, `groundColor × probeDown`) → dưới mái/trong nhà tối hơn ngoài trời, không cần thay shader. Shading vẫn Lambert wrap + hemisphere (chưa cel-shade/PBR-lite). CVar `r.probes`, debug view 8.

---

## 4. Bóng đổ

| Tier | Kỹ thuật |
|---|---|
| Low | **Blob/projected shadow** cho nhân vật (decal mesh nhỏ hình oval/ hoặc capsule shadow analytic); vật tĩnh dùng bóng trong lightmap. 0 pass thêm. |
| Mid | 1 cascade CSM 1024², bao quanh camera 25 m; PCF 2×2 hardware (sampler compare); **shadow caster chỉ nhân vật & vật động**, vật tĩnh dùng lightmap. |
| High | 2 cascade 2048², khoảng 15 m / 60 m, PCF 3×3 rotated; vật tĩnh gần cũng cast. |

Trick: cache shadow map cascade xa (update mỗi 2–4 frame hoặc khi camera di chuyển > ngưỡng).

*Hiện trạng (roadmap 54):* đúng bảng trên qua CVar `r.shadow` (0 blob / 1 CSM×1 / 2 CSM×2), `r.shadowRes` 1024, `r.shadowDist` 20 m, `r.shadowDist2` 60 m. **Bóng vật tĩnh** không từ lightmap mà từ **bản đồ bóng mặt trời tĩnh bake sẵn** trong cooker (ortho cả zone, texel 0,5 m, depth16 RG8, 870×820 = 1,4 MB cho `008_SZ`), shader so sánh depth với PCF 2×2 thủ công + normal offset 0,8 texel; mọi tier đều dùng (`r.shadowStatic`). CSM: pass depth-only riêng trước pass chính, atlas cascade cạnh nhau, PCF 4 tap × 2×2 phần cứng (`sampler2DShadow`, GLES3 `TEXTURE_COMPARE_MODE`), cull None + normal offset 1,5 texel + bias 0,0005; chọn cascade đầu tiên chứa điểm (chưa fade). sun = min(tĩnh, động), đậm `r.shadowStrength` 0,85. Blob: đĩa alpha 0,6 bán kính ~1,2× skinRadius tại gốc skin, blend sau opaque, depth test không ghi. Chưa: cache cascade xa, PCF rotated, bóng blob cho vật động không skin.

---

## 5. Geometry, LOD, culling

- **Vertex format nén:** position `i16x3` (quantized theo AABB mesh, scale/offset trong per-draw data), normal+tangent **oct-encoded `i8x4`/`i16x2`**, UV `f16x2`, bone index `u8x4`, weight `u8x4` (hoặc 2 bone tier Low). ~16–24 byte/vertex thay vì 48–64.
- **LOD** sinh tự động bằng meshoptimizer (LOD0 100%, LOD1 50%, LOD2 25%, LOD3 10%), chọn theo projected screen size; cross-fade bằng dither 2 frame hoặc không fade (tiên hiệp NPR ít thấy pop).
- **HLOD:** mỗi world cell xa (> 2 vòng cell) là 1 mesh gộp + 1 atlas 1024 ASTC; cell rất xa là impostor billboard 8 hướng.
- **Culling:** frustum SIMD → **Masked software occlusion** (tier Mid+, raster occluder đơn giản 320×180 trên job thread) hoặc **PVS cook sẵn theo cell** (tier Low, 0 CPU runtime). Small-object cull theo screen size. Shadow caster cull riêng theo light frustum.
- **GPU instancing** tự động: nhóm theo mesh LOD + material; cỏ/đá/cây 1 draw call/loại/cell. Indirect draw khi backend hỗ trợ (Vulkan/Metal) để culling kết quả vào buffer; GLES3 fallback vòng CPU.
- **Ngưỡng tier Low:** ≤ 300 draw call, ≤ 300k tam giác/frame (binning cost!), ≤ 60k tam giác nhân vật LOD0 × tối đa 5 nhân vật LOD0 cùng lúc.

---

## 6. Nhân vật & đám đông

- GPU skinning 4 trọng số mỗi đỉnh. Vertex shader đọc `float3x4` theo offset trong UBO set 2 và chỉ số joint gốc của instance. Palette dùng không gian model, áp dụng transform thế giới sau skinning.
- Các instance cùng mesh, LOD và material được gom khi cùng khối palette 160 joint. NPC trùng pose có thể dùng chung cả kết quả CPU và dữ liệu GPU. Các part có material khác vẫn có thể phát sinh draw riêng. Atlas và texture array theo slot chưa triển khai.
- Mặc định Low giữ 48 skin gần nhất, Mid 96, High không giới hạn. Khi đo đầy đủ AOI, đặt `r.maxSkins=0` sau khi áp tier. Xem [số liệu theo actor và cấu hình thử nghiệm](08-nhan-vat.md#đo-hiệu-năng).
- Outline, mô phỏng tóc/vải và ưu tiên hiển thị theo tổ đội còn ở mức thiết kế.

---

## 7. Terrain, nước, trời

- **Terrain:** chunked quadtree LOD (CDLOD/geomorph), heightmap R16 per cell, **splat 4 lớp** (1 control texture RGBA8 + texture array albedo/normal ASTC), triplanar tắt tier Low; grass qua instancing với LOD khoảng cách & fade. Heightfield dùng chung cho collision.
- **Nước:** 1 mesh phẳng, normal scroll 2 lớp, fresnel, soft edge dùng depth (cần đọc depth → tier Mid+ qua subpass input; tier Low không soft edge), phản chiếu dùng reflection probe/cube, không planar reflection.
- **Trời:** skybox ASTC cubemap hoặc gradient procedural 3 màu + mặt trời/mây billboard; time-of-day bằng blend 2 cubemap + LUT. Vẽ **sau opaque** với depth test để tiết kiệm fill.

---

## 8. Transparent, particles, overdraw

- Sort back-to-front theo bucket; particle additive gộp 1 ubershader với flags uniform (soft particle chỉ tier Mid+).
- **Half-res particle pass** (tier Low/Mid): render hạt vào RT half-res RGBA8 (transient, memoryless không được vì cần composite — chấp nhận 1 store/1 load nhỏ 0.25 pixel count) rồi composite. Bật khi ước lượng fill > ngưỡng, tắt khi ít hạt để tránh pass thừa.
- Ngân sách fill: tổng pixel alpha-blend/frame ≤ 2× màn hình tier Low. VFX tool hiển thị "chi phí" cho artist.
- Hiện trạng (`te::vfx`): fill ước lượng trên CPU khi build quad (Σ diện tích chiếu, kẹp 1 màn/hạt), throttle rate về budget/fill, emitter `priority < 128` ngừng sinh khi > 1.5× budget; half-res tự bật khi fill > 0.6× budget và tắt < 0.3× (hysteresis), soft particle chỉ ở half-res (có depth sampled); full-res vẽ trong pass chính để không phải store depth.

---

## 9. Post-processing

Gộp vào subpass cuối: **tonemap (ACES fitted / custom stylized) + color LUT 3D 16³ (hoặc 2D strip) + vignette + fog composite + dither**. Bloom chỉ tier Mid+ (chain half → 1/16, 5 pass nhỏ nhưng mỗi pass rất ít pixel). Không TAA (ghosting + chi phí motion vector); AA = MSAA 2×/4× tier Mid/High, FXAA rẻ tier Low nếu cần (gộp subpass cuối).

*Hiện trạng:* (zone có asset `ZoneEnv` **tắt tonemap** và dùng luật sương Unity exp2 của game gốc với hệ số aerial, docs/02 §4.4) **tonemap ACES fitted** (`SceneLighting::exposure`, `r.tonemap`) và **sương khoảng cách** exp (`fogColor/fogDensity/fogStart`, `r.fog`, không áp cho unlit/trời) làm ngay trong `scene.frag` của pass chính; **bloom + vignette** (CVar `r.bloom`, tier Mid/High; Low tắt): scene vẽ offscreen rồi `ScreenBlit::renderPost` 2 pass (bright > 0,71 linear vào RT 1/4 cạnh 3×3 tap; ghép 17 tap + power `.34 + night·.72` + vignette 4,5 %, theo `post.js` của lacduong, LDR nên yếu hơn demo HDR); chưa có subpass composite, LUT grade, dither; terrain splat 2 tap/lớp chống lặp + biến thiên macro (`r.terrainDetail`). **AA = MSAA 4× mặc định** (`r.msaa` 1/2/4/8 kẹp theo GPU, tier Low đặt 1 hoặc 2): pass chính vẽ vào color + depth MSAA `Transient` rồi resolve ra swapchain ngay trong pass (Vulkan/Metal resolve attachment, GLES3 `glBlitFramebuffer`), không store màu MSAA; material alpha test dùng **alpha-to-coverage** với alpha làm sắc theo `fwidth` quanh cutoff (không răng cưa, không mờ khi mip nhỏ). Sampler material lọc dị hướng `r.anisotropy` (8 desktop, 4 Android).

Dynamic resolution: đo GPU time (timestamp query) EMA; nếu > 90% budget 3 frame → giảm scale 5%; nếu < 70% trong 2 giây → tăng. Giới hạn [0.6, 1.0].

---

## 10. Vật liệu & shader

- Slang module: `lib/common.slang`, `lib/brdf_mobile.slang`, `lib/npr.slang`, `lib/skin.slang`, `lib/fog.slang`, `materials/*.slang`, `passes/*.slang`.
- `MaterialTemplate` khai báo **feature bits** được phép → cooker liệt kê permutation cần (từ asset thật sự dùng, không phải tổ hợp toàn bộ). Mục tiêu < 500 pipeline hay dùng, < 2.000 tổng.
- Precision: `half` mặc định trong fragment (Mali/Adreno/Apple nhanh gấp đôi), `float` cho position/depth/UV lớn. Slang cho phép `half` tường minh; SPIRV-Cross → `mediump` trên ESSL.
- Uniform: per-material UBO ≤ 256 byte; texture tối đa 4–6 sampler/material tier Low.
- Debug view: albedo, normal, overdraw heat, mip level, LOD color, cluster light count, shadow cascade.

---

## 11. GLES 3.0 backend: giới hạn phải chấp nhận

| Thiếu | Fallback |
|---|---|
| Compute | Cluster light CPU; skinning vẫn vertex shader; particle CPU. |
| Subpass input | `GL_EXT_shader_framebuffer_fetch` (Adreno/Apple/PowerVR có; Mali thường có `ARM_shader_framebuffer_fetch`) → nếu không: tonemap gộp vào từng material (uber flag) và bỏ post. |
| Indirect draw / SSBO | Vòng CPU + UBO 16 KB (≤ 256 bone/UBO → chia batch). |
| Memoryless | `glInvalidateFramebuffer` sau pass → gần tương đương về băng thông. |
| Texture array ASTC | Có (GLES3 có array; ASTC qua `GL_KHR_texture_compression_astc_ldr`, nếu không → ETC2). |
| sampler2DShadow | Có. |
| Pipeline object | Mô phỏng: cache program + state diff; `glGetProgramBinary` lưu disk để cắt thời gian link. |

---

## 12. Những gì cố ý **không** làm

Deferred shading đầy đủ, TAA, SSAO/SSR, virtual texturing, GPU-driven mesh shader, ray tracing, cloth/hair simulation vật lý, volumetric fog/cloud. Mỗi thứ có thể thêm sau cho tier High nếu có số liệu thiết bị ủng hộ, nhưng không nằm trong lõi.
