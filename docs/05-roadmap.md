# 05. Roadmap & tổ chức

> Nguyên tắc: **vertical slice sớm trên máy Low thật**. Không có giai đoạn nào kết thúc mà chưa chạy trên điện thoại.

---

## 1. Phase 0 — Nền móng (tuần 1–8)

Mục tiêu: tam giác → mesh xoay có texture trên **Windows (Vulkan), Android (Vulkan + GLES3), iOS (Metal)** từ cùng codebase; CI xanh.

Trạng thái 2026-12-17: Windows Vulkan + GLES3 ✅, Android Vulkan + GLES3 (MuMu) ✅, macOS/iOS Metal compile + golden test CI ✅ (chưa có sample chạy trên máy Apple thật).

- [x] Repo, CMake presets, CPM, clang-format/tidy, GitHub Actions 5 platform build (`ci.yml`: Windows + Linux + Android mỗi push; `ci-apple.yml`: macOS + iOS theo path/chạy tay/lịch tuần vì runner Apple tính ×10 phút).
- [x] `core/`: allocators + tag, containers, math (test doctest), handle/SlotMap, job system, log, CVar. (Tracy hook: chưa.)
- [x] `platform/`: desktop SDL3 host (`Window`: event, input, Vulkan surface). [x] Android GameActivity + touch (`touchEvents()`) + lifecycle surface recreate + **Swappy** frame pacing (prefab `games-frame-pacing` 2.1.3, bật qua `TE_ANDROID_SWAPPY`; `DeviceDesc::framePacing/targetFrameNs`, `Device::setTargetFrameNs()`, `caps.framePacing`; MuMu: 60 fps → 16.9 ms, mục tiêu 30 fps → 33.33 ms đúng). [ ] iOS UIKit + CAMetalLayer.
- [x] `rhi/`: interface + `null` backend + **Vulkan** backend (volk + VMA; swapchain + recreate, render pass/framebuffer cache, pipeline, bind group + dynamic offset, 2–3 frame in flight, xoá trễ theo fence, validation layer, chạy headless không surface). **Pipeline cache file** (`DeviceDesc::pipelineCachePath`, nạp lúc tạo device, tự lưu 120 frame sau khi có pipeline mới + lúc huỷ; MuMu: ~50 KB) và **Android pre-rotation** (`preTransform = currentTransform`, swapchain theo hướng vật lý 1080×1920, backend xoay viewport/scissor, app nhân `surfaceRotationMatrix(dev->surfaceTransform())` vào projection, depth theo `swapchainSize()`, readback tự xoay về hướng cửa sổ; kiểm tra MuMu 2026-12-17 screencap trùng desktop). [ ] upload ring async.
- [x] **Metal** backend (`engine/rhi/src/metal`, Objective-C++ ARC): CAMetalLayer swapchain, render pass explicit + memoryless, bind group → slot Metal theo bảng binding trong blob MSL, 2–3 frame in flight (semaphore), headless + `readbackTexture`. Viết không có Mac; đã compile macOS + iOS và pass golden test trên CI macOS (GPU "Apple Paravirtual device", 2026-12-17). [ ] host iOS (UIKit + CAMetalLayer) và sample chạy trên iPhone thật; MTLHeap cho transient; binary archive.
- [x] **GLES3** backend tối thiểu (`engine/rhi/src/gles3`, ES 3.0, header Khronos vendored, load hàm qua `getProcAddress`/EGL): swapchain = default framebuffer (depth 24 của cửa sổ, depth attachment gắn vào pass swapchain bị bỏ qua), render pass → FBO cache, UBO binding point + texture unit map theo **tên** do `te_spv2glsl` đặt (`te_u<set>_<binding>`, `te_c<set>_<binding>`, `te_t.._s..`), dynamic offset = `glBindBufferRange`, buffer có bản sao CPU để map, `te_flipY` uniform đảo Y khi vẽ vào FBO để readback khớp Vulkan/Metal, indirect fallback đọc args CPU, không MSAA/compute/SSBO/base-instance (`caps` báo). Golden test pass trên NVIDIA ES 3.2 (desktop, `TE_BACKEND=gles3`) và 3 sample chạy MuMu (`setprop debug.tengine.backend gles3`; stress dynamic 9.3 ms vs Vulkan 8.2 ms). [ ] map-range thay vì upload cả buffer, `EXT_shader_framebuffer_fetch`, timestamp (`EXT_disjoint_timer_query`).
- [x] Shader Phase 0: GLSL → SPIR-V (glslang) → `te_spv2msl` (SPIRV-Cross) ra blob MSL + bảng binding, `te_spv2glsl` ra GLSL ES 3.00 (đổi tên resource theo set/binding, chèn `te_flipY`); `te_add_spirv_shaders` sinh `shaders/compiled/<name>.{spv,msl,glsl}.h` (commit). [ ] `shaderc` đầy đủ: Slang → SPIR-V → SPIRV-Cross (MSL/ESSL) + reflection JSON.
- [x] Golden test `tests/test_rhi_golden.cpp`: device headless mỗi backend GPU (Vulkan: RTX 3060 local, lavapipe trên CI Linux; Metal: CI macOS), vẽ tam giác offscreen, readback, kiểm tra pixel + hướng Y. Không có GPU → bỏ qua.
- [x] Sample `01_triangle` chạy Windows (GCC + MSVC, RTX 3060) và Android (APK GameActivity, MuMu Player; máy thật: issue #1). RHI có `readbackSwapchain` để chụp ảnh/golden test.
- [x] Sample `02_textured_mesh` (index buffer, texture + sampler qua staging, depth reverse-Z transient, 4 bind set, dynamic UBO) chạy Windows + Android (MuMu).
- [x] Sample `03_rhi_stress` (10k cube, 3 mode: dynamic UBO 1 draw/object, instanced, indirect) chạy Windows + Android (MuMu). Baseline CPU bên dưới. [ ] Chạy trên máy Low thật (issue #1), đo GPU ms (cần timestamp query trong RHI), macOS/iOS khi có Metal.

Baseline `03_rhi_stress` 10 000 object, vsync tắt, trung bình sau 30 frame warmup (`update` = ghi 10k transform CPU, `record` = ghi command list → submit):

| Máy | Build | dynamic (10k draw) | instanced (1 draw) | indirect (10k lệnh) |
|---|---|---|---|---|
| RTX 3060, Win11, GCC 16 | Release | frame 0.79 ms, update 0.40, record 0.33 | frame 0.49 ms, record 0.01 | frame 0.49 ms, record 0.01 |
| RTX 3060, Win11, MSVC 14.51 | Debug | frame 8.96 ms, update 7.28, record 1.41 | frame 7.05 ms | frame 7.30 ms |
| MuMu Player (x86_64, NVIDIA passthrough, 1920×1080) | Debug NDK | frame 8.2 ms, update 4.3, record 1.25 | frame 5.2 ms, record 0.15 | frame 5.2 ms, record 0.15 |

Nhận xét: trên driver desktop 10k draw với dynamic offset chỉ tốn ~0.3 ms CPU, chi phí lớn nhất là update transform (sẽ đưa vào job system + SIMD). Số MuMu **không** đại diện cho mobile (CPU x86 dịch ARM, GPU desktop); con số quyết định RHI-vs-bgfx phải đo trên máy Low thật.

**Deliverable:** số liệu draw call/ms trên 1 máy Low thật; quyết định cuối cùng giữ RHI tự viết hay chuyển bgfx (điểm quyết định có chủ đích, trước khi đầu tư renderer).

## 2. Phase 1 — Asset & renderer lõi (tuần 9–20)

Lát 1 (2026-12-17, desktop): **cook `008_SZ` → pak → `SceneRenderer` vẽ**. Kết quả trên RTX 3060: 1 303 renderable, cull CPU 0,25 ms, record 0,1 ms, toàn cảnh nhìn thấy = 193 draw call (instancing theo mesh+material+LOD), 729k tri; pak 24,7 MB với RGBA8; **ASTC 6×6 (mặc định android/ios): texture 7,5 MB, pak 9,0 MB**, encode ~1 s. Chạy được cả Vulkan và GLES3 (`TE_BACKEND=gles3`).

- [~] `cooker` (`tools/cooker`, xem README ở đó): [x] glTF import (cgltf; **base tham chiếu GLB làm bộ test**, xem [06](06-tai-nguyen-tham-chieu.md) §8), [x] khử trùng lặp texture theo hash pixel + mesh theo hash blob, [x] meshoptimizer (remap, vertex cache/overdraw/fetch, quantize pos i16/normal oct/uv f16 = 16 B/đỉnh, LOD 4 cấp simplify cho mesh ≥ 2k tri), [x] mip chain + downscale theo `--max-texture`/tier, [x] phân loại material theo tên + alpha texture → template (opaque/alpha_test/alpha_blend/additive/unlit) + lớp trời (`Sky`), ép single-sided, [x] override theo tên node (`--overrides`: texture/template/màu/`skip`), [x] material terrain splat (control map RGBA + 4 lớp + tiling), [x] source class `Reference` (chặn `--release`; runtime từ chối mount khi `TE_ALLOW_REFERENCE_ASSETS=OFF`), [x] pak zstd + table + string table (`te/resource/asset_format.h`). [x] ASTC 4×4/6×6/8×8 qua astcenc (`--texture-format`, auto theo platform; albedo sRGB + alpha weight, control map linear không alpha weight), [ ] ETC2 (chỉ khi gặp GPU không ASTC), [ ] pad non-pow2, [x] gộp material cùng shader class → atlas 2048² (buddy-pack pow2, remap UV) + merge mesh tĩnh theo (material, ô 128 m) với mesh dùng ≤ 4 lần (`008_SZ`: 78 → 25 material, 185 → 99 draw toàn cảnh / 64 góc đi bộ; bảng trong `tools/cooker/README.md`), [ ] primitive Unity mặc định, [x] cell split 64 m + HLOD (bảng `SceneCell`, proxy mỗi ô: bake + atlas HLOD 1024² pre-tile UV tiling + simplify 25 %; `008_SZ`: 21 ô, 38 proxy ← 1100 instance 769k → 203k tri; viewer orbit 99 → 53 draw / 716k → 232k tri với `--hlod-scale 0.5`), [ ] PVS/HLOD nhiều cấp, [ ] incremental cache + song song, [x] manifest/phụ thuộc (`--input` lặp lại, 1 pak/zone + pak chung + `<name>.manifest`; `--single-pak` gộp 1 pak), [ ] skeleton/skin (joints/weights đã giữ trong vertex).
- [~] `resource/`: [x] `PakFile`/`PakWriter`, `ResourceSystem::mountPak` (pak sau ghi đè pak trước), registry `HashMap<AssetId>`, `loadBlob` đồng bộ, view `TextureView/MeshView/MaterialView/SceneView`, [x] **async loader theo job**: `requestLoad → LoadHandle` (slot cố định `maxAsyncLoads`, trả `Busy` khi hết), worker của `JobSystem` giải nén zstd thẳng từ byte pak (`PakFile::decodeEntry` thread-safe), main thread `loadState/takeBlob/releaseLoad`, `waitLoads` để đồng bộ; không có `JobSystem` thì hoàn tất ngay trên thread gọi (test, tool). [x] refcount + budget/LRU (đặt ở cache GPU của `SceneRenderer`, nơi bộ nhớ thực sự nằm; `ResourceSystem` chỉ trung chuyển blob), [x] **mmap/stream pak**: `PakOpenMode` Mapped (mặc định: `mapFileRead`, worker giải nén thẳng từ trang map rồi `releaseMappedPages` → RSS không tích lũy; pak chỉ giữ table + string trong heap) / Stream (`readFileAt` = pread theo entry vào scratch của slot, không giữ gì) / Memory (copy, test + fallback); `mountPakFromFile(FileHandle, offset, size)` cho pak nằm trong APK (`AAsset_openFileDescriptor64`, APK để `noCompress "pak"`) → không copy 14 MB vào heap (MuMu: `.apk mmap` PSS 7 MB, native heap 10,8 MB; desktop RSS mapped = stream = 173 MB, memory 187 MB). `platform`: `FileHandle/openFileRead/readFileAt/mapFileRead/releaseMappedPages/queryProcessResidentBytes` (Win32 + POSIX). [x] ưu tiên nạp theo khoảng cách (ở `SceneRenderer`, xem dòng renderer), [x] **pak theo zone + manifest** (`te/resource/manifest.h`): `PakSetWriter` (cooker) chia asset theo zone từ phụ thuộc tính từ blob (scene → mesh/material → texture): `<zone>.pak` mỗi scene, `<base>_shared.pak` cho asset ≥ 2 zone dùng (hoặc không zone nào), `<base>.manifest` (bảng pak + size + hash table, bảng asset → pak, bảng scene → pak cần); `ResourceSystem::loadManifest` / `mountScenePaks(scene)` (mount pak còn thiếu, kiểm tra hash khớp manifest, đếm zone dùng) / `unmountScenePaks` (pak về 0 zone → `unmountPak`: hoãn tới `update()` nếu còn job đọc; registry dựng lại theo thứ tự mount, slot pak dùng lại) / `findManifestAsset` (asset có nhưng chưa mount → log rõ pak); `setPakOpener` cho pak trong APK (fd + offset). `008_SZ` + `018_JY`: `008_SZ.pak` 14,1 MB + `018_JY.pak` 0,5 MB + `zones_shared.pak` 0,1 MB (15 asset) + manifest 12 KB; viewer `--manifest`: mount 2 pak cho zone 1, thêm zone 2 → 3 pak, gỡ zone 1 → 2 pak, map 14,7 → 0,6 MB. [x] **hot-reload** (`TE_ENABLE_HOTRELOAD`, desktop dev): `ResourceConfig::hotReload` → `update()` poll dấu vân file (size + mtime + `contentHash` đọc từ header, vì mtime NTFS thô ~15 ms) của pak mở từ đường dẫn và manifest mỗi `hotReloadIntervalSec`; đổi và ổn định qua 2 lần poll, không còn job đọc → `reloadPak` (mở lại cùng slot, so `contentHash` từng entry → nhật ký `changesSince(serial)`: id đổi/thêm/bỏ, manifest đọc lại giữ slot theo tên pak); `SceneRenderer::update()` đọc nhật ký → bỏ mục cache cũ khỏi index (material dùng texture đổi cũng bỏ; còn ref thì chết khi về 0), load đang bay đánh dấu `stale` (kết quả về thì bỏ + yêu cầu lại), scene dùng asset đổi (hoặc chính scene đổi) nạp lại tại chỗ giữ `SceneHandle`. Cooker ghi pak/manifest qua `platform::writeFileAtomic` (tmp + đổi tên; Win32 xóa + đổi tên, pak mở share write/delete) nên cook lại được khi viewer đang map pak. Viewer `--hot-reload`: cook lại 2 zone với `--hlod-ratio 0.5` khi đang chạy → 4 file đổi được nhận sau ~1 s, scene nạp lại không khựng đáng kể.
- [~] `renderer/`: [x] `SceneRenderer`: nạp scene → GPU (upload staging ngoài pass), frustum cull CPU, chọn LOD theo kích thước màn hình, sort key 64-bit (class | material | mesh | lod; blend xa→gần), gộp instance (instance buffer per-frame, 96 B/instance: world×dequant + normal matrix), 1 pass forward opaque → alpha test → unlit → blend, shader `scene.vert/frag` (half-lambert + hemisphere ambient, alpha test qua material UBO, splat 4 lớp, xuất sRGB), [x] texture nén ASTC nạp thẳng; GPU không ASTC (PC) → giải nén phần mềm astcenc sang RGBA8 (`TE_ASTC_DECODE`, desktop dev), [x] lớp trời: renderable `Sky` dịch theo camera, `z = 0` (xa vô cực reverse-Z), không ghi depth, vẽ sau opaque theo thứ tự dome → alpha test → blend → additive. [x] **nạp scene async** (`requestScene` → header scene đọc ngay (bounds có ngay), mesh/material/texture giải nén trên worker, ASTC decode phần mềm cũng trên worker, `update()` (render() tự gọi) tạo GPU theo ngân sách `uploadBudgetBytesPerFrame` (8 MB, luôn ≥ 1 mục/frame) và tối đa `maxLoadsInFlight` blob tạm; renderable hiện dần khi mesh + material (và texture của nó) sẵn sàng; `isSceneReady()`/`stats().loadDone/loadTotal/loadMs`; `loadScene` = request + `waitScene`; `008_SZ` RTX 3060 Vulkan: sẵn sàng sau 24 frame / 0,44 s không khựng, 12 frame tạo GPU; đồng bộ 0,49 s; GLES3 7 frame / 0,12 s), [x] **nhiều scene + cache GPU refcount/LRU**: `addScene/removeScene(SceneHandle)` (zone hiện tại + zone kế cùng lúc), mesh/material/texture trùng id dùng chung (scene giữ 1 ref/asset, material giữ ref texture, asset đang nạp giữ "waiter" để không bị xoá trước khi scene kịp dùng), về 0 ref → danh sách LRU (FIFO theo lúc thả), `gpuBudgetBytes` xoá cũ nhất sau mỗi `update()`/`removeScene` cho đến dưới ngân sách (đang dùng không bao giờ xoá, cảnh báo 1 lần), `trim(keepBytes)`; `stats().gpuUnusedBytes/evictions/scenes`; demo `--scene2 018_JY --budget-mb 40` (thêm zone ở frame 60, gỡ zone đầu ở frame 120 → 119 mục bị xoá, cache 87 → 37 MB), [x] **cell/HLOD**: scene v2 có bảng `SceneCell` → mỗi ô giữ dải renderable chi tiết + dải proxy; theo khoảng cách camera → hộp ô so với `hlodDistance × hlodDistanceScale` (hysteresis 1,15): xa chỉ vẽ proxy (không nạp chi tiết), vào gần nạp chi tiết async (proxy giữ đến khi đủ), ra xa thả ref về LRU; frustum cull theo khối ô; `stats().cells/cellsDetail/cellsLoading/hlodVisible`; `cfg.hlod=false` tắt (luôn chi tiết, bỏ proxy); test null device `test_renderer_scene.cpp`, [x] **ưu tiên nạp theo khoảng cách** (`loadPriorityByDistance`): mỗi update, asset đang chờ nhận ưu tiên = khoảng cách camera → hộp gần nhất của record cần nó (+64 m nếu ngoài frustum; proxy của ô đang chi tiết xếp cuối), texture thừa kế từ material; hàng `requestLoad`, hàng giải nén ASTC và hàng tạo GPU (ngân sách 8 MB/frame) đều sort theo ưu tiên; `stats().loadNearReady/loadNearMs` = mọi record trong `loadNearDistance` (40 m) đã hiện. `008_SZ` orbit: vật gần sẵn sàng sau 5–7 frame thay vì 11–16 (Vulkan PC), 4 thay vì 7–8 (GLES3); đi bộ 11–12 / 12–14 (trong 40 m gần như cả zone). Kèm: giải nén ASTC phần mềm song song thật (context astcenc `thread_local`, trước đây mutex toàn cục → tuần tự) và mip ≥ 512 chia theo dải hàng block cho nhiều worker → tổng thời gian nạp PC Vulkan 0,42 → 0,25 s (25 → 13 frame). [ ] RenderGraph, RenderWorld tách ECS, culling SIMD/job, material template manifest, clustered forward, NPR/PBR-lite đầy đủ, fog, ngày-đêm (billboard Sun/Moon/Star), tonemap+LUT subpass.
- [ ] `world/`: EnTT, transform hierarchy, prefab blob, camera, input mapping.
- [~] Terrain: [x] splat 4 lớp trên mesh terrain (material `Splat`), [ ] CDLOD, [ ] nước đơn giản (hiện alpha_blend màu phẳng).
- [ ] Debug overlay stats, debug views, RenderDoc/AGI markers.
- [~] `world/` Zone → Cell: [x] cắt cell 64 m + bounds + HLOD trong cooker/renderer (`SceneCell`), [x] load zone qua manifest (`mountScenePaks` ở `resource/`; sample 10 demo mount/gỡ theo zone), [ ] module `world/` bọc lại (Zone struct, chuyển cảnh), [ ] PVS đơn giản.
- [~] Sample `10_scene_viewer`: [x] desktop load zone `008_SZ` (340k đỉnh, 75 material trước cook; sau cook: 183 mesh duy nhất, 78 material, 187 draw call toàn cảnh, 4 pipeline), [x] trời + terrain đúng qua `overrides/008_SZ.txt`, [x] chế độ đi bộ (F1) để soi tỉ lệ người chơi, [x] nạp async mặc định (`JobSystem` auto worker; `--sync` để so sánh; log "san sang sau N frame"), [x] demo streaming zone (`--pak` nhiều pak, `--scene2`, `--budget-mb`), [x] Android (flavor `viewer`, pak trong APK assets qua `AAssetManager` → `mountPakFromMemory`; MuMu Vulkan + GLES3 16,7 ms/frame vsync, nạp 0,3–0,6 s, ASTC native; chi tiết `platforms/android/README.md`), [x] touch Android (`platform::TouchGesture`: 1 ngón xoay, 2 ngón pinch zoom + pan, chạm = tự xoay, chạm đôi = orbit ↔ đi bộ; `AndroidHost::touchEvents()`), [x] ≤ 30 material (25), [x] cell/HLOD (`--hlod-scale`, `--no-hlod`; ô xa chỉ vẽ proxy, chi tiết nạp khi vào tầm và thả về LRU khi ra xa), [~] ≤ 60 draw call tĩnh: 61 góc đi bộ / 53 toàn cảnh với HLOD 64 m (64 / 96 với 128 m; phần còn lại là mesh instanced gần camera), [ ] 30 FPS máy Low; stress `047_QHL` (173k tri tĩnh). Ghi chú base: mesh đất `SZ`/`FXWater01` trong GLB không có material (Unity Terrain không export) → override splat/nước; `SkyCube` (scale 50000) và billboard `Sun/Moon/Star/MilkyWay` (quad 5000 ở gốc, vị trí do script game đặt) bị bỏ qua override cho đến khi có hệ ngày-đêm.

## 3. Phase 2 — Nhân vật, thế giới, UI, script (tuần 21–34)

- [ ] Tool `unity_extract` (UnityPy): trích AnimationClip từ UnityFS tham chiếu → retarget → ozz; bộ clip chuẩn (đứng/chạy/tấn công 1–3/trúng đòn/chết/nghỉ).
- [ ] `animation/` ozz: blend tree, layer, anim LOD, GPU skinning, cap 160 xương, bone LOD; `CharacterAssembler` nhân vật modular (thân/tóc/mặt/vũ khí); instanced crowd 100 × `npc_10yingwei`; stress `boss_dongkulong` (27k tri, 148 xương).
- [ ] Shadow (blob / CSM theo tier), lightmap baker + probe SH trong cooker.
- [ ] World cell streaming + HLOD + PVS cook, ngân sách cell theo tier; soak test memory.
- [ ] Collision core + Recast/Detour + capsule controller; click-to-move.
- [ ] `vfx/` particles + ubershader + half-res pass + fill budget.
- [ ] `ui/` retained + Yoga + FreeType + atlas + virtualized list; `script/` Luau VM + codegen binding + hot-reload desktop.
- [ ] `audio/` miniaudio bus/voice pool.
- [ ] Editor ImGui v0: đặt object, chỉnh material, play-in-editor, device remote.
- [ ] Sample `20_town`: thành phố 1 cell, 60 nhân vật, UI inventory/chat, NPC đối thoại Luau, 30 FPS máy Low, ≤ 600 MB.

## 4. Phase 3 — MMO vertical slice (tuần 35–48)

- [ ] `net/`: KCP + TCP transport, session crypto libsodium, FlatBuffers protocol codegen (C++/Luau), network simulator.
- [ ] `framework/`: replication (snapshot interp, prediction/reconciliation), AOI, login/patch/CDN flow, server dev tối giản (hoặc tích hợp server thật của team).
- [ ] Combat loop: skill cast → server → hiệu ứng, damage number, target lock, cooldown — đều bằng Luau + data.
- [ ] Quality tier auto-detect + governor (memory/thermal), dynamic resolution, pipeline warm-up list.
- [ ] Crash report (Crashpad/Crashlytics), analytics hook, size report CI.
- [ ] **Vertical slice:** 2 cell thế giới mở + 1 phó bản, 100 người chơi bot trong AOI, 30 FPS Redmi 9 / iPhone 8, 2 giờ không crash, ≤ 600 MB.

## 5. Phase 4 — Hoàn thiện & mở rộng (tuần 49+)

- Tối ưu theo profile máy thật (test farm), GLES3 driver blacklist, Jolt module tier Mid+, bloom/MSAA tier High.
- Editor v1 cho team nội dung; pipeline artist (Blender/Maya exporter → glTF chuẩn).
- Tool: memory/size dashboard, replay/record network, automated UI test.
- Nghiên cứu sau: Vulkan 1.3 dynamic rendering path, GPU-driven culling tier High, time-of-day đầy đủ.

---

## 6. Đội ngũ gợi ý (tối thiểu để kịp roadmap)

| Vai trò | Số | Phase tập trung |
|---|---|---|
| Engine/graphics (RHI, renderer, shader) | 2 | 0–2 |
| Engine core/tools (core, resource, cooker, editor, build/CI) | 1–2 | 0–2 |
| Gameplay/framework (ECS, anim, nav, UI, Luau binding) | 1–2 | 2–3 |
| Network client (+ phối hợp server) | 1 | 3 |
| Technical artist (pipeline, material, VFX, budget) | 1 | 1–4 |
| QA device/perf (test farm, soak, số liệu) | 1 | 1–4 |

Nếu team nhỏ hơn: cắt Metal backend ở Phase 0 (iOS đi sau 1 phase), dùng bgfx thay RHI, bỏ editor (data-driven bằng Blender + JSON).

---

## 7. Mốc quyết định (decision gates)

| Thời điểm | Câu hỏi | Dữ liệu cần |
|---|---|---|
| Cuối Phase 0 | Giữ RHI tự viết hay bgfx? | ms/draw call, thời gian đã tốn, số bug driver gặp |
| Cuối Phase 1 | NPR hay PBR làm chuẩn art? | GPU ms per shading model trên máy Low, feedback art (base tham chiếu chỉ có baseColor + lightmap → nghiêng NPR/lambert) |
| Đầu Phase 2 | Trích animation từ UnityFS có đủ chất lượng để test không, hay làm clip test bằng Mixamo/tự dựng? | Tỷ lệ clip retarget thành công trên 50 clip mẫu |
| Giữa Phase 2 | Có cần `armeabi-v7a`? ETC2 pak riêng? | Play Console device reach dự kiến thị trường mục tiêu |
| Cuối Phase 3 | Ship 30 FPS hay cho phép 60 FPS tier Mid? | Nhiệt/pin đo thực tế 1 giờ |
