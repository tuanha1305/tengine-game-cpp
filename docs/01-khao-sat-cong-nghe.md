# 01. Khảo sát công nghệ & quyết định stack

> Mục tiêu: engine 3D cho MMORPG tiên hiệp trên Android/iOS, **nhẹ**, chạy được trên máy yếu (3–4 GB RAM, GPU Mali-G5x / Adreno 6xx, iPhone A11+). Codebase C++20 + CMake.
> Tài liệu này ghi lại kết quả khảo sát (12/2026) và **lý do** của từng lựa chọn. Kiến trúc chi tiết xem [02-kien-truc-engine.md](02-kien-truc-engine.md). Base nội dung tham chiếu (Tân Thiên Long 3D) khảo sát ở [06-tai-nguyen-tham-chieu.md](06-tai-nguyen-tham-chieu.md).

---

## 1. Bối cảnh thị trường thiết bị (số liệu 2025–2026)

| Yếu tố | Thực tế | Hệ quả thiết kế |
|---|---|---|
| Vulkan trên Android (dashboard Google, 11/2025) | Không có Vulkan **8.9%**, Vulkan 1.0.3 **3.8%**, 1.1 **60.5%**, 1.3 **26.2%**, 1.4 0.6% | Vulkan 1.1 là baseline. Vẫn cần GLES 3.0 fallback cho ~12% máy (1.0.3 driver cũ thường tệ hơn GLES). |
| Android Vulkan Profile | AVP 2021 ≈ 95.5%, AVP 2022 ≈ 86.5%, AVP 2025 ≈ 80% thiết bị | Viết backend Vulkan theo **AVP 2021/2022** (không dùng dynamic rendering / descriptor indexing bắt buộc). |
| GLES tương lai | Google giữ GLES nhưng không phát triển thêm; Android 16+ chip mới dùng ANGLE (GLES trên Vulkan), Android 17 mở rộng | Backend GLES phải **đơn giản, ít feature** (chỉ là fallback), không đầu tư tối ưu sâu. |
| RAM máy phổ thông | Google ép 2–3 GB (và 4 GB từ Android 16) sang Android Go; khủng hoảng giá RAM 2026 khiến máy giá rẻ **quay lại 4 GB** | Tier Low = **3–4 GB RAM**, không phải 2 GB. Vẫn phải chạy được trên Android Go. |
| Giới hạn RAM per-app (Android 17) | Hệ điều hành nén trang vào zRAM khi vượt ngưỡng → jank, vượt tiếp → kill (`MemoryLimiter:AnonSwap`) | Phải có **ngân sách bộ nhớ cứng theo tier** + Memory Advice API + tự giảm chất lượng khi gần ngưỡng. |
| iOS | Metal only (GLES đã deprecated); iPhone 3 GB RAM (X/XR/11) jetsam ≈ 1.3–1.4 GB | Backend Metal native, không MoltenVK (tiết kiệm ~10 MB binary và overhead). |
| Nén texture | ASTC có trên mọi GPU chạy GLES 3.1/Vulkan; ETC2 trên mọi GLES 3.0 | **ASTC** mặc định, ETC2 chỉ cho tier Low-GLES. Không dùng Basis transcode runtime (tốn CPU/RAM lúc load). |

---

## 2. Có nên dùng engine sẵn không?

| Engine | Ưu | Nhược với bài toán này |
|---|---|---|
| Unity | Hệ sinh thái, Genshin/nhiều MMO dùng | Binary + runtime ~ 40–60 MB, GC C# gây spike trên máy yếu, license per-install, không kiểm soát bộ nhớ sâu. |
| Unreal 4/5 | Chất lượng hình ảnh, Lineage2M/MIR4/Ni no Kuni dùng | Rất nặng (APK trống ~ 90 MB+), memory floor cao (~500 MB), team phải rất giỏi UE để thu nhỏ. |
| Godot 4 | Mã nguồn mở MIT, C++ | Renderer mobile chưa tối ưu cho MMO, scripting GDScript, kiến trúc không thiết kế cho streaming thế giới lớn. |
| Cocos Creator 3.x | Phổ biến ở thị trường Trung/Việt, nhẹ | Runtime JS/TS, 3D còn yếu cho open world, khó tối ưu sâu. |
| O3DE / Flax / Wicked | C++, mã nguồn mở | Nhắm desktop/console, memory floor lớn, mobile là thứ yếu. |

**Kết luận:** tự xây engine *gọn* (không phải engine tổng quát), dùng thư viện mã nguồn mở cho từng mảng không phải core-competency. Lý do chính: kiểm soát tuyệt đối **bộ nhớ, kích thước gói, hot-update nội dung bằng script, và chi phí license** khi game có hàng triệu lượt cài.

---

## 3. Bài học từ các MMO/open-world mobile

- **Genshin Impact (miHoYo, Unity tuỳ biến sâu):** forward rendering, NPR/toon shading (rẻ hơn PBR đầy đủ), LOD gắt, render scale động. Tiên hiệp cũng hợp phong cách NPR → lợi thế lớn về chi phí shading.
- **Black Desert Mobile (Pearl Abyss, engine riêng):** cho thấy engine in-house trên mobile khả thi và là lợi thế cạnh tranh về tối ưu.
- **Lineage 2 Mobile (Samsung GameDev case study):** chuyển GLES → Vulkan giảm CPU overhead đáng kể nhờ command buffer; xác nhận Vulkan là đường chính.
- **RuneScape Mobile (Jagex):** tách game thread / render thread **tăng hơn 2× FPS** trong nhiều trường hợp → kiến trúc đa luồng là bắt buộc ngay từ đầu.
- **Ember (open-world streaming mobile):** lightmap cho vật tĩnh, vertex lighting cho vật động, flare thay bloom → các kỹ thuật "cũ" vẫn là vũ khí tốt nhất cho máy yếu.
- **Unity SEED team:** "trên mobile chúng tôi không CPU-bound mà **memory-bound**" → thiết kế từ ngân sách bộ nhớ đi ra, không phải từ feature đi vào.

---

## 4. Khảo sát theo từng lớp & quyết định

### 4.1 Graphics API / RHI (Render Hardware Interface)

| Lựa chọn | Nhận xét |
|---|---|
| **bgfx** | Rất trưởng thành, Minecraft Bedrock dùng trên máy Android cực yếu. Backend GLES 2/3.1, Vulkan, Metal. Nhược: mô hình "view" không cho kiểm soát render pass/subpass & memoryless attachment theo kiểu TBDR; không compute trên GLES 3.0; API kiểu immediate làm khó render graph. |
| Diligent Engine | API hiện đại kiểu PSO/barrier, có GLES3/Vulkan/Metal. Nặng hơn, framework hơn là thư viện; Metal là module riêng. |
| The Forge | Nhiều platform, có Swappy; nhưng là framework toàn bộ, release chậm (bản gần nhất tìm thấy 4/2024). |
| SDL3 GPU | Vulkan/Metal/D3D12, **không có GLES** → không phủ tier Low. |
| wgpu-native / Dawn | WebGPU style rất gọn, nhưng binary lớn, GLES backend của Dawn yếu, không kiểm soát được tile memory. |
| **RHI tự viết** | Kiểm soát tuyệt đối render pass (load/store, memoryless, subpass), descriptor layout, memory aliasing; ~4–6k LOC/backend. Tốn 2–3 tháng cho 2 người có kinh nghiệm. |

**Quyết định:** **RHI tự viết, API kiểu WebGPU/Metal** (BindGroup, PipelineState, RenderPass tường minh với load/store action), 3 backend: **Vulkan 1.1 (Android chính + Windows dev)**, **Metal (iOS + macOS dev)**, **GLES 3.0 (fallback Android)**.
Lý do: trên GPU tile-based (toàn bộ mobile), việc khai báo đúng `DONT_CARE`/memoryless cho depth và render target trung gian tiết kiệm **hàng trăm MB/s băng thông và nhiệt**; bgfx không expose đủ. Nếu team < 2 graphics programmer, phương án dự phòng là bọc bgfx sau cùng một interface RHI (interface được thiết kế để điều này khả thi).

### 4.2 Ngôn ngữ shader

| Lựa chọn | Nhận xét |
|---|---|
| GLSL + glslang | Phổ biến, nhưng không có module/generics, khó quản lý permutation. |
| HLSL + DXC + SPIRV-Cross | Tốt, nhưng DXC nặng; HLSL semantics lệch Vulkan ở vài điểm. |
| **Slang (Khronos, từ 11/2024)** | Module, generics, interface → kiểm soát permutation bằng code thay vì `#ifdef`. Xuất SPIR-V ổn định; MSL native còn "experimental"; GLSL ES không được xác nhận là target chính thức. |

**Quyết định:** **Slang → SPIR-V** (offline). Vulkan dùng trực tiếp; **SPIRV-Cross** dịch SPIR-V → **MSL** và **ESSL 3.00**. Reflection từ SPIRV-Cross sinh bind layout tự động. Toàn bộ compile **offline** trong asset cooker; runtime không có shader compiler (tiết kiệm ~3–5 MB binary và thời gian load). Nếu Slang gây rắc rối, đổi front-end sang HLSL/DXC mà không ảnh hưởng runtime.

### 4.3 Platform layer

| Lựa chọn | Nhận xét |
|---|---|
| SDL3 | Tốt cho desktop; trên mobile khó tích hợp IME, IAP, push, lifecycle Android chuẩn. |
| **Android Game Development Kit (AGDK)** | `GameActivity` 4.4.x (lifecycle + input + text input), **Frame Pacing (Swappy)** cho Vulkan/GLES, **Oboe** audio, **Memory Advice** (beta), Performance Tuner. Chính chủ Google, prefab/CMake sẵn. |
| iOS native | UIKit + `CAMetalLayer` + `CADisplayLink`, không có lựa chọn khác. |

**Quyết định:** Platform layer **tự viết mỏng**: Android dùng **AGDK (GameActivity + Swappy + Oboe + Memory Advice)**; iOS dùng UIKit/Metal native; desktop host (Windows/macOS) dùng **SDL3** chỉ cho cửa sổ/input khi chạy tool & editor.

### 4.4 ECS / scene

| Lựa chọn | Nhận xét |
|---|---|
| **EnTT** | Header-only, sparse-set, cực nhanh với iteration & tạo/huỷ lẻ; Minecraft Bedrock dùng. Nhỏ, không phụ thuộc. |
| flecs | Archetype, quan hệ (parent/child, prefab) rất mạnh, C API; nhưng footprint lớn hơn, tạo entity lẻ chậm hơn. |

**Quyết định:** **EnTT** cho client (nhẹ, dễ bake vào budget). Hierarchy/transform tự viết (component `Parent` + mảng `Children` theo thứ tự). Có thể cân nhắc flecs cho **server** sau này vì quan hệ/prefab tiện cho gameplay.

### 4.5 Animation

**Quyết định:** **ozz-animation** (SoA SIMD, runtime nhỏ, dữ liệu nén, dùng trên mobile nhiều năm). Skinning trên GPU; animation LOD (giảm tần số update theo khoảng cách); với đám đông xa dùng **instanced skinning qua bone texture** hoặc vertex-animation-texture.

### 4.6 Physics & Navigation

| Lựa chọn | Nhận xét |
|---|---|
| **Jolt 5.7** | NEON/FP16 trên ARM64, v5.6 giảm 70% bộ nhớ, samples chạy iOS/Android. Deterministic, multi-thread. |
| Bullet | Cũ, chậm, nhiều cấp phát. |
| PhysX 5 | Mạnh nhưng nặng cho mobile. |
| **Recast/Detour** | Chuẩn de-facto cho navmesh, dùng chung client/server. |

**Quyết định:** MMO là **server-authoritative**, client chủ yếu cần: capsule vs heightfield/navmesh, raycast chọn mục tiêu, trigger. → Core bắt buộc: **Recast/Detour** + bộ collision đơn giản tự viết (capsule/heightfield/AABB tree). **Jolt là module tuỳ chọn** cho ragdoll, vật thể rơi, cloth-lite; tier Low tắt hoàn toàn.

### 4.7 Audio

**Quyết định:** **miniaudio** (single header, Oboe/AAudio backend trên Android, CoreAudio trên iOS) + mixer riêng có voice limit theo tier, streaming Vorbis/Opus cho BGM, PCM 16-bit ngắn cho SFX. FMOD/Wwise để sau nếu có ngân sách license.

### 4.8 UI & chữ

| Lựa chọn | Nhận xét |
|---|---|
| Dear ImGui | Chỉ cho debug/tool. |
| RmlUi | HTML/CSS-like, khá nặng cho runtime mobile. |
| NoesisGUI | XAML đẹp, nhưng trả phí & binary lớn. |
| **Tự viết retained-mode UI + Yoga layout** | MMO UI rất nhiều (inventory, skill, chat, guild…), cần batching 1–3 draw call toàn UI, atlas, 9-slice, scroll ảo (virtualized list). |

**Quyết định:** UI tự viết (retained), **layout mô tả bằng XML** (cú pháp gần Android layout/XAML, thuộc tính flexbox) cook offline sang binary `.uib`, logic bằng Luau với data binding; layout **Yoga** (flexbox), text **FreeType** + atlas động (glyph cache) hoặc MSDF cho font UI; **HarfBuzz** bật khi cần Thái/Ả Rập (tiếng Việt NFC không cần shaping phức tạp). Parser XML offline: pugixml. ImGui chỉ cho dev build. Đặc tả: [07-ui-va-script.md](07-ui-va-script.md).

### 4.9 Scripting (gameplay + hot-update)

| Lựa chọn | Nhận xét |
|---|---|
| Lua 5.4 | Dễ nhúng, chậm nhất khi interpret. |
| LuaJIT | Trên iOS **không được JIT**, chỉ interpreter; bảo trì chậm. |
| **Luau (Roblox)** | Nhanh hơn Lua 5.4 (~1.5–2× interpret), gradual typing, sandbox, bytecode compile offline, không cần JIT → đồng nhất iOS/Android. |

**Quyết định:** **Luau**. Binding tự sinh (codegen từ reflection) thay vì sol2 để kiểm soát cấp phát. Toàn bộ logic UI, quest, skill effect script, state machine chiến đấu phía client viết bằng Luau; engine core & hot-path (render, anim, net) là C++. Hot-update bytecode qua CDN (tuân thủ App Store 3.3.2: script không đổi mục đích app).

### 4.10 Networking

| Lựa chọn | Nhận xét |
|---|---|
| TCP | Luôn qua được mạng di động; head-of-line blocking. |
| **KCP** (ARQ trên UDP) | Rất phổ biến trong MMO mobile châu Á, độ trễ thấp, overhead 24 byte/packet, kiểm soát được RTO. |
| ENet | Tốt, 10 byte overhead, nhưng ít dùng cho MMO lớn. |
| GameNetworkingSockets | Nặng (protobuf, OpenSSL), nhắm desktop Steam. |

**Quyết định:** Transport trừu tượng (`INetTransport`) với 2 impl: **KCP/UDP** (chính) và **TCP** (fallback khi UDP bị chặn). Mã hoá: **libsodium** (XChaCha20-Poly1305, handshake X25519). Serialization: **FlatBuffers** (zero-copy, không cấp phát khi đọc) cho gói realtime; HTTP (login, CDN manifest) dùng **libcurl + mbedTLS** hoặc API hệ điều hành (NSURLSession / Cronet) để giảm binary.

*Cập nhật khi làm (roadmap 69):* mã hoá dùng **Monocypher** thay libsodium (cùng X25519 + XChaCha20-Poly1305 + BLAKE2b, tương thích wire với server libsodium; 1 file C, không cần build system riêng trên Android/iOS). Serialization dùng **codegen riêng** (`tools/protocol/protogen.py`, schema `.tep` → C++ + Luau `buffer`) thay FlatBuffers: gói MMO nhỏ (< 1 KB), không cần zero-copy; tránh phụ thuộc `flatc` và runtime Lua của FlatBuffers (chậm, không dùng `buffer`). Có thể đổi lại nếu server team yêu cầu FlatBuffers.

### 4.11 Asset format & nén

| Hạng mục | Quyết định |
|---|---|
| Interchange | **glTF 2.0** (cgltf) + FBX qua tool offline → **định dạng binary riêng** (`.mesh`, `.tex`, `.anim`, `.mat`, `.scene`) load bằng memcpy/mmap. Base tham chiếu đã ở dạng GLB (PNG nhúng, float32, không extension) → import trực tiếp bằng cgltf, không cần FBX SDK ở giai đoạn đầu. |
| Mesh | **meshoptimizer**: vertex cache/overdraw/fetch, quantization (pos 16-bit, normal oct 8/16-bit, UV half), simplification sinh LOD tự động, mesh compression khi tải CDN. |
| Texture | **KTX2** container; **ASTC** (6×6 albedo, 4×4 normal/UI, 8×8 lightmap/phụ); **ETC2** cho tier Low-GLES. Game tham chiếu ship ETC2_RGBA8 53% / ETC_RGB4 45%, texture chủ yếu ≤ 512² → xác nhận hướng này; mip streaming lùi sang Phase 4. |
| Nén gói | **zstd** (level cao offline, dictionary theo loại asset) cho CDN; **LZ4** cho đọc runtime nếu cần giải nén nhanh. |
| Patch | zstd `--patch-from` cho diff nhị phân theo file. |
| Container | Pak file riêng, index hash → offset; nhiều pak nhỏ theo vùng/world cell. |

### 4.12 Memory, job system, profiling

| Hạng mục | Quyết định |
|---|---|
| Allocator | **mimalloc** (hoặc rpmalloc) làm global; **arena/linear/pool/stack allocator** cho mọi hệ thống nóng; mọi cấp phát qua tag để đo theo hệ thống. |
| Job system | Tự viết thread-pool + fiber-less job graph (hoặc **enkiTS**). Số worker = số core lớn (big), không chiếm hết little core để tránh throttling. |
| Profiling | **Tracy** (CPU/GPU/memory zones), Android GPU Inspector, Xcode Metal Debugger, RenderDoc (Android Vulkan), Perfetto. |
| Crash | Breakpad/Crashpad hoặc Firebase Crashlytics NDK. |

### 4.13 Math

**Quyết định:** thư viện math nội bộ nhỏ (~2k LOC: `float2/3/4`, `quat`, `float4x4`, `AABB`, `Frustum`, SIMD NEON/SSE), layout SoA ở nơi cần. GLM chỉ dùng trong tool offline (thời gian compile và template bloat ảnh hưởng binary).

### 4.14 Build, dependency, test

| Hạng mục | Quyết định |
|---|---|
| Ngôn ngữ | **C++20**, `-fno-exceptions -fno-rtti`, Clang trên mọi platform (NDK r27+, Xcode 16+, clang-cl trên Windows). |
| Build | **CMake ≥ 3.28 + Ninja**; Android qua Gradle `externalNativeBuild`; iOS qua CMake Xcode generator; presets `CMakePresets.json`. |
| Dependencies | **CPM.cmake** hoặc git submodule pin version (tránh vcpkg trên CI Android/iOS vì toolchain phức tạp). |
| Test | **doctest**, chạy trên desktop host + device farm (Firebase Test Lab). |
| CI | GitHub Actions: build Windows/macOS/Android/iOS, unit test, asset cook, size report. |
| Format/lint | clang-format, clang-tidy, include-what-you-use. |

---

## 5. Bảng tổng hợp stack

| Lớp | Lựa chọn | Thay thế dự phòng |
|---|---|---|
| Graphics backend | RHI tự viết: Vulkan 1.1 / Metal / GLES 3.0 | bgfx bọc sau interface RHI |
| Shader | Slang → SPIR-V → SPIRV-Cross (MSL, ESSL) | HLSL + DXC |
| Platform | AGDK (GameActivity, Swappy, Oboe, Memory Advice) / UIKit / SDL3 desktop | — |
| ECS | EnTT | flecs |
| Animation | ozz-animation | — |
| Physics / Nav | Collision đơn giản tự viết + Recast/Detour; Jolt tuỳ chọn | — |
| Audio | miniaudio | FMOD / Wwise |
| UI | Tự viết, layout XML → `.uib`, Yoga + FreeType (+HarfBuzz) | RmlUi |
| Script | Luau | Lua 5.4 |
| Net | KCP/UDP + TCP fallback, libsodium, FlatBuffers | ENet |
| Asset | glTF → binary riêng, meshoptimizer, KTX2/ASTC, zstd | — |
| Memory / Job / Prof | mimalloc + allocators riêng, job system riêng, Tracy | enkiTS |
| Build | C++20, CMake + Ninja, CPM.cmake, doctest | — |

---

## 6. Nguồn tham khảo

- Android Vulkan dashboard & Android Vulkan Profiles: https://developer.android.com/about/dashboards , https://developer.android.com/ndk/guides/graphics/android-vulkan-profile
- Vulkan on Android (Vulkanised 2026): https://vulkan.org/user/pages/09.events/vulkanised-2026/1200-Ian-Elliot-Vulkan%20on%20Android.pptx.pdf
- Android 16 Vulkan requirement (Android Authority): https://www.androidauthority.com/android-16-host-image-copy-3541523
- Google minimum RAM / Android Go (GSMArena): https://www.gsmarena.com/here_are_googles_new_minimum_ram_and_storage_requirements_for_android_phones-news-67387.php
- Android 17 per-app memory limits: https://android-developers.googleblog.com/2026/08/app-broader-memory-limits.html
- RAM shortage & máy 4 GB 2026: https://9to5google.com/2026/07/07/android-phones-downgrades-cheap-devices-ramageddon/
- AGDK release notes: https://developer.android.com/games/agdk/release-notes ; Frame Pacing: https://developer.android.com/games/sdk/frame-pacing
- Slang / Khronos: https://www.khronos.org/news/cn/khronos-group-slang-initiative-nvidia , https://docs.vulkan.org/guide/latest/slang.html
- bgfx: https://bkaradzic.github.io/bgfx/overview.html ; Diligent: https://github.com/DiligentGraphics/DiligentEngine ; The Forge: https://github.com/ConfettiFX/The-Forge
- So sánh backend 2026: https://www.pistack.xyz/posts/2026-09-28-bgfx-vs-diligent-engine-vs-magnum-cpp-rendering-backends/
- SDL3 GPU: https://wiki.libsdl.org/SDL3/CategoryGPU
- Luau performance: https://luau.org/performance
- Jolt Physics releases: https://github.com/jrouwe/JoltPhysics/releases
- ECS benchmark: https://github.com/abeimler/ecs_benchmark
- Unity texture format per platform: https://docs.unity3d.com/Manual/texture-choose-format-by-platform.html
- Lineage 2 Mobile GLES→Vulkan (Samsung): https://developer.samsung.com/galaxy-gamedev/gamedev-blog/l2m.html
- RuneScape mobile render thread: https://developer.samsung.com/galaxy-gamedev/blog/en/2021/11/15/optimizing-mobile-game-performance-runescape
- Ember streaming open world mobile: https://gamedeveloper.com/programming/the-technology-of-ember---streaming-open-world-on-mobile
- Unity SEED "memory bound": https://unity.com/blog/seed-unity-rendering-performance
