# TEngine (repo: tengine-game-cpp)

Engine 3D C++20/CMake cho MMORPG tiên hiệp trên Android/iOS, nhắm máy yếu (3–4 GB RAM).

Base nội dung tham chiếu: `D:\tengine-unity\TEngine\resource3d` (không commit, chỉ dùng nội bộ để benchmark và đặt ngân sách; xem tài liệu 06).

## Tài liệu thiết kế

| # | Tài liệu | Nội dung |
|---|---|---|
| 01 | [Khảo sát công nghệ & quyết định stack](docs/01-khao-sat-cong-nghe.md) | Thị trường thiết bị 2025–26, so sánh engine/thư viện từng lớp, stack đã chọn và phương án dự phòng |
| 02 | [Kiến trúc engine](docs/02-kien-truc-engine.md) | Nguyên tắc, sơ đồ tầng, luồng frame, từng module, quality tiers, cấu trúc thư mục & CMake |
| 03 | [Pipeline rendering mobile](docs/03-rendering-mobile.md) | Tile-based GPU, 1-pass forward + subpass, NPR, shadow/LOD/crowd/terrain theo tier, giới hạn GLES3 |
| 04 | [Ngân sách bộ nhớ & hiệu năng](docs/04-ngan-sach-bo-nho-hieu-nang.md) | Test matrix, budget RAM/frame/nội dung/dung lượng/pin/mạng và cơ chế thực thi |
| 05 | [Roadmap](docs/05-roadmap.md) | 5 phase theo vertical slice, đội ngũ, mốc quyết định |
| 06 | [Tài nguyên tham chiếu](docs/06-tai-nguyen-tham-chieu.md) | Khảo sát base Tân Thiên Long 3D (13 GB, 12k GLB, 214 cảnh): thống kê, ranh giới sử dụng, 14 bước tối ưu cooker, bộ test |
| 07 | [UI (XML) & Script (Luau)](docs/07-ui-va-script.md) | Schema XML layout, pipeline XML → `.uib`, runtime UI + batcher, API Luau, data binding, ngân sách UI |
| 08 | [Nhân vật, animation và trang bị](docs/08-nhan-vat.md) | Cook prefab, hotkey, Luau, cách đo và số liệu thực trên Redmi Note 11 |

## Stack tóm tắt

RHI tự viết (Vulkan 1.1 / Metal / GLES 3.0) · Slang → SPIR-V → SPIRV-Cross · AGDK (GameActivity + Swappy) · EnTT · te_animation · Recast/Detour (+ Jolt tuỳ chọn) · miniaudio · UI riêng + Yoga + FreeType · Luau · KCP/TCP + libsodium + FlatBuffers · meshoptimizer · KTX2/ASTC · zstd · mimalloc · Tracy · doctest.

## Build

Yêu cầu: CMake ≥ 3.28, Ninja, compiler C++20 (MSVC 2022+, Clang 16+, GCC 13+). Dependency lấy qua CPM
(`cmake/CPM.cmake` đã vendor), cache tại `.cpm_cache/`.

```
cmake --preset windows-gcc-debug      # hoặc windows-msvc, linux-clang-debug, macos-debug
cmake --build --preset windows-gcc-debug
ctest --preset windows-gcc-debug
./build/windows-gcc-debug/samples/00_headless/sample_00_headless 300
./build/windows-gcc-debug/samples/01_triangle/sample_01_triangle          # Vulkan + SDL3, tam giác xoay
./build/windows-gcc-debug/samples/02_textured_mesh/sample_02_textured_mesh # cube texture + depth; thêm `90 --screenshot out.ppm` để chụp GPU readback
./build/windows-gcc-release/samples/03_rhi_stress/sample_03_rhi_stress     # benchmark 10k draw: --objects N --mode dynamic|instanced|indirect|all --vsync
./build/windows-gcc-debug/samples/04_net_echo/sample_04_net_echo --latency 80 --loss 5  # server dev + client KCP/XChaCha20 cùng process, mô phỏng mạng; --mode server/client chạy 2 máy
./build/windows-gcc-debug/tools/devserver/te_devserver --port 7788 --bots 100 --aoi 100 --spawn -143,50,133 --manifest cooked/zones.manifest --zone 008_SZ --dungeon-zone 018_JY  # server dev MMO (AOI, snapshot 20 Hz, skill, phó bản instance + boss); viewer nối bằng --server 127.0.0.1:7788 (Tab đổi mục tiêu, 1/2/3 kỹ năng, scripts/combat.luau)
./build/windows-gcc-debug/samples/20_town/sample_20_town --manifest cooked/zones.manifest --scene 008_SZ --crowd 60  # thị trấn: 60 dân đi lại (world::Crowd), UI túi đồ/chat có ô nhập, NPC đối thoại Luau (samples/20_town); thêm --server 127.0.0.1:7788 --autoplay = vertical slice (100 bot, đổi thành↔phó bản + đánh boss tự động)
./build/windows-gcc-debug/tools/editor/te_editor --manifest cooked/zones.manifest --scene 008_SZ --placements cooked/008_SZ.teplace  # editor ImGui = viewer + panel (F10): đặt object, material, CVar, play-in-editor, thiết bị remote cổng 7790 (viewer khác/điện thoại nối --remote host:7790)
```

Lần configure đầu kéo SDL3, Vulkan-Headers, volk, VMA, glslang, SPIRV-Cross qua git (vài phút). Không cần
Vulkan SDK: loader lấy từ driver, validation layer chỉ bật được khi đã cài SDK. Shader GLSL trong `shaders/`
được glslang biên dịch ra SPIR-V rồi `te_spv2msl` (SPIRV-Cross) ra MSL và `te_spv2glsl` ra GLSL ES 3.00; kết quả là
`shaders/compiled/*.{spv,msl,glsl}.h` (commit, để build Android/iOS không cần tool). Sample tự chọn backend: Metal trên
macOS, Vulkan nơi khác (`te::rhi::defaultBackend()`); đặt biến môi trường `TE_BACKEND=gles3|vulkan|metal|null` để ép
backend khác (GLES3 trên desktop chạy qua context ES 3.0 của SDL, driver NVIDIA/Mesa/ANGLE đều hỗ trợ). Pipeline cache
Vulkan lưu `te_pipeline_cache.bin` cạnh file chạy.

Android: `ANDROID_NDK_HOME=... cmake --preset android-arm64` (chỉ thư viện). APK sample (01/02/03 và scene viewer 10 với pak trong assets): xem [platforms/android](platforms/android/README.md).
iOS (trên macOS): `cmake --preset ios-arm64`.

### Cook asset & xem cảnh (Phase 1)

```bash
# glTF/GLB -> pak (texture ASTC 6x6 + mip, mesh quantize + LOD, material theo tên, zstd). Asset tham chiếu: --source-class reference
build/windows-gcc-debug/tools/cooker/te_cooker --input <file.glb|thu muc> --output cooked --source-class reference \
    [--overrides tools/cooker/overrides/<ten>.txt]   # terrain splat / nước / bỏ node, khi GLB thiếu material
build/windows-gcc-debug/samples/10_scene_viewer/sample_10_scene_viewer --pak cooked/<ten>.pak --scene <ten>   # --walk, --sync, --frames N, --screenshot x.ppm, --pak b.pak --scene2 <zone2> --budget-mb N (streaming + cache LRU), --hlod-scale S / --no-hlod (cell/HLOD 2 mức + PVS), --pak-mode mapped|stream|memory (mặc định mmap), --no-priority / --near-dist N (ưu tiên nạp theo khoảng cách), --manifest cooked/zones.manifest (bộ pak theo zone), --hot-reload (cook lại trong lúc chạy → asset đổi tự nạp lại), --anim <clip>|none / --anim-speed S / F2 đổi clip (scene skinned; mặc định phát clip đầu trong pak), --dist-scale S, --no-npc (bỏ bảng spawn `spawns/<zone>`), --target x,y,z (tâm nhìn ban đầu, soi NPC)
```

Định dạng asset runtime: `engine/resource/include/te/resource/asset_format.h`; pipeline cooker: [tools/cooker](tools/cooker/README.md); editor: [tools/editor](tools/editor/README.md).
Pak ASTC chạy được trên PC không có ASTC nhờ giải nén phần mềm (`-DTE_ASTC_DECODE=ON`, mặc định trên desktop).
`cooked/` và `*.pak` nằm trong `.gitignore`; pak có `sourceClass = Reference` bị runtime từ chối khi build với
`-DTE_ALLOW_REFERENCE_ASSETS=OFF` (build ship) và cooker từ chối `--release`.

## Cấu trúc

```
engine/   core platform rhi resource renderer world animation physics vfx audio ui script net runtime
framework/  MMO client stack (IGame), replication, patch, server dev, combat, remote, placements   editor/  te::editor (ImGui qua RHI + panel)
tools/      cooker devserver editor shaderc reflect unity_extract
samples/    00_headless 01_triangle 02_textured_mesh 03_rhi_stress 10_scene_viewer 20_town common/   tests/   doctest (+ golden GPU)
shaders/    GLSL (Phase 0) + compiled/ (.spv.h + .msl.h + .glsl.h)   platforms/ android ios desktop
```

Quy tắc phụ thuộc giữa module: chỉ đi xuống (xem `docs/02-kien-truc-engine.md` §2); `te_add_module()` trong
`cmake/TeModule.cmake` ép `PUBLIC_DEPS`. Không exception, không RTTI, mọi cấp phát qua `IAllocator` + `MemTag`.
