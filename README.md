# engine-3d (Tien Engine – tên tạm)

Engine 3D C++20/CMake cho MMORPG tiên hiệp trên Android/iOS, nhắm máy yếu (3–4 GB RAM).

## Tài liệu thiết kế

| # | Tài liệu | Nội dung |
|---|---|---|
| 01 | [Khảo sát công nghệ & quyết định stack](docs/01-khao-sat-cong-nghe.md) | Thị trường thiết bị 2025–26, so sánh engine/thư viện từng lớp, stack đã chọn và phương án dự phòng |
| 02 | [Kiến trúc engine](docs/02-kien-truc-engine.md) | Nguyên tắc, sơ đồ tầng, luồng frame, từng module, quality tiers, cấu trúc thư mục & CMake |
| 03 | [Pipeline rendering mobile](docs/03-rendering-mobile.md) | Tile-based GPU, 1-pass forward + subpass, NPR, shadow/LOD/crowd/terrain theo tier, giới hạn GLES3 |
| 04 | [Ngân sách bộ nhớ & hiệu năng](docs/04-ngan-sach-bo-nho-hieu-nang.md) | Test matrix, budget RAM/frame/nội dung/dung lượng/pin/mạng và cơ chế thực thi |
| 05 | [Roadmap](docs/05-roadmap.md) | 5 phase theo vertical slice, đội ngũ, mốc quyết định |

## Stack tóm tắt

RHI tự viết (Vulkan 1.1 / Metal / GLES 3.0) · Slang → SPIR-V → SPIRV-Cross · AGDK · EnTT · ozz-animation · Recast/Detour (+ Jolt tuỳ chọn) · miniaudio · UI riêng + Yoga + FreeType · Luau · KCP/TCP + libsodium + FlatBuffers · meshoptimizer · KTX2/ASTC · zstd · mimalloc · Tracy · doctest.
