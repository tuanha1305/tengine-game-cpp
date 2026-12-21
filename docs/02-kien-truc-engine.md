# 02. Kiến trúc engine

> Tên engine: **TEngine**. Phạm vi: *engine client* cho MMORPG 3D mobile + bộ tool offline. Server không nằm trong tài liệu này, nhưng vài module (math, navmesh, net protocol, ECS) được thiết kế để dùng lại phía server.
> Các quyết định có đánh dấu **[REF]** được điều chỉnh theo khảo sát base nội dung tham chiếu ở [06-tai-nguyen-tham-chieu.md](06-tai-nguyen-tham-chieu.md).

---

## 1. Nguyên tắc thiết kế (bắt buộc tuân thủ)

1. **Ngân sách trước, feature sau.** Mọi hệ thống có ngân sách bộ nhớ và thời gian khai báo tường minh (xem [04](04-ngan-sach-bo-nho-hieu-nang.md)). Feature nào không fit ngân sách tier Low thì phải tắt được bằng cấu hình.
2. **Data-oriented.** Dữ liệu nóng nằm trong mảng liên tục (SoA khi cần), không cây con trỏ. Entity = id, component = dữ liệu thuần, logic nằm trong system.
3. **Handle, không pointer.** Mọi tài nguyên (texture, mesh, buffer, pipeline, entity, asset) tham chiếu bằng handle 32-bit (index + generation). Cho phép defragment, streaming, hot-reload, phát hiện use-after-free.
4. **Không cấp phát heap trong frame loop** ở steady state. Dùng frame arena (reset mỗi frame), pool, ring buffer. `operator new` toàn cục bị tag và đếm; CI fail nếu số alloc/frame vượt ngưỡng.
5. **Không exception, không RTTI**, không `std::shared_ptr` trong runtime, hạn chế `std::string`/`std::map`/`std::function` trong hot path. Có container riêng (`Vector`, `HashMap`, `FixedString`, `Span`) nhận allocator.
6. **Mọi I/O đều async.** Không block main/render thread vì file, mạng hay compile pipeline.
7. **Hai luồng chính + worker pool.** Main (simulation) và Render tách biệt, giao tiếp bằng dữ liệu double-buffer bất biến. Worker pool chạy job graph.
8. **Tile-based GPU first.** Render pass khai báo load/store tường minh; không đọc lại framebuffer giữa pass trừ khi có chủ đích; depth & RT trung gian memoryless khi có thể.
9. **Offline > runtime.** Mọi thứ có thể tính trước (shader, LOD, lightmap, navmesh, atlas, bytecode Luau, visibility) đều được cook offline; runtime chỉ load và chạy.
10. **Tách engine / game framework / game.** Engine không biết "tiên hiệp" là gì. Game framework biết MMO là gì. Game (Luau + data) biết tiên hiệp là gì.
11. **Desktop là first-class dev target.** Windows (Vulkan) và macOS (Metal) chạy cùng runtime để tool, editor, test, CI nhanh. Không có tính năng chỉ chạy trên device.
12. **Deterministic nơi cần.** Logic gameplay dự đoán (prediction) dùng fixed-point hoặc float có kiểm soát để khớp server.

---

## 2. Sơ đồ tầng

```
┌──────────────────────────────────────────────────────────────────────┐
│  GAME (Luau scripts + data)   : quest, skill, UI screens, tiên hiệp   │
├──────────────────────────────────────────────────────────────────────┤
│  GAME FRAMEWORK (C++)         : MMO client stack                      │
│   - NetClient (KCP/TCP, session, protocol FlatBuffers)                │
│   - Replication (snapshot interp, prediction, AOI)                    │
│   - Character/Combat/Inventory data models exposed to Luau            │
│   - Login/Patch/CDN flow, Analytics, Platform services (IAP, push)    │
├──────────────────────────────────────────────────────────────────────┤
│  ENGINE HIGH-LEVEL                                                    │
│   World/Scene (EnTT)  Streaming  Animation(ozz)  Nav(Detour)          │
│   Collision   Particles/VFX   Audio(miniaudio)   UI + Text            │
│   Script runtime (Luau + bindings)   Camera   Input mapping           │
├──────────────────────────────────────────────────────────────────────┤
│  RENDERER                                                             │
│   RenderGraph  Culling(frustum/occlusion/LOD/HLOD)  Material/Shader   │
│   Lighting(clustered forward)  Shadow  Terrain  Sky  Post  Debug draw │
├──────────────────────────────────────────────────────────────────────┤
│  RESOURCE                                                             │
│   AssetRegistry  Pak/VFS  Async loader  Streaming budgets  Hot-reload │
├──────────────────────────────────────────────────────────────────────┤
│  RHI (Render Hardware Interface)                                      │
│   Device  Queue  CommandList  Buffer/Texture/Sampler  Pipeline        │
│   BindGroup  RenderPass  Fence/Semaphore  Query                       │
│   backends: vulkan/   metal/   gles3/                                 │
├──────────────────────────────────────────────────────────────────────┤
│  PLATFORM                                                             │
│   android/ (AGDK: GameActivity, Swappy, Oboe, MemoryAdvice)           │
│   ios/ (UIKit, CAMetalLayer, CADisplayLink)   desktop/ (SDL3)         │
│   Window/Surface  Input  FileSystem  Time  Thread  Net socket  Sensors│
├──────────────────────────────────────────────────────────────────────┤
│  FOUNDATION (core)                                                    │
│   Memory(allocators, tags)  Containers  Math(SIMD)  Handle/Pool       │
│   Job system  Log/Assert  Hash  Reflection(codegen)  Serialization    │
│   Profiler hooks(Tracy)  Config/CVar  Event bus  String/UTF-8         │
└──────────────────────────────────────────────────────────────────────┘
          │  dùng chung với TOOLS (desktop only)
          ▼
   tools/cooker (asset compiler)  tools/editor (ImGui)  tools/shaderc(Slang)
```

**Quy tắc phụ thuộc:** chỉ được phụ thuộc xuống dưới. Renderer không include Scene; Scene không include Net; RHI không biết Resource. Vi phạm bị chặn bởi CMake target visibility (`PRIVATE`/`PUBLIC` nghiêm ngặt) và include-what-you-use.

---

## 3. Mô hình luồng & vòng lặp frame

```
 Main thread (Simulation)            Render thread                 Workers (N = big cores)
 ────────────────────────            ─────────────                 ────────────────────────
 poll platform events                wait FrameData[f-1]           jobs: culling, anim sampling,
 net recv → apply snapshots          build RenderGraph             particle sim, nav queries,
 script tick (Luau)                  record command lists          asset decode, mesh upload prep
 fixed-step sim (prediction)         (parallel per pass via jobs)  audio mixing (riêng 1 thread RT)
 animation update (jobs)             submit → present (Swappy)
 extract → FrameData[f]  ──────────▶
 (visible renderables, transforms,
  bones, lights, UI vertices)
```

- **FrameData** là snapshot bất biến (POD, arena-allocated) do main thread sinh ra sau khi extract; render thread chỉ đọc. Có 2 bộ (double buffer); render chậm → main chờ (không cho rơi frame lệch pha > 1).
- **Fixed timestep** cho simulation/prediction (ví dụ 20 Hz khớp tick server; 30 Hz nếu combat yêu cầu), render chạy theo vsync (30/60 Hz theo tier). Interpolation render giữa 2 tick.
- **Job system:** job graph nhỏ, mỗi job ≥ ~20 µs; `parallel_for` với grain tự động. Worker pin vào big core; trên máy 8 core (4+4) thường dùng 3 worker + main + render. Có "thermal governor": khi hệ điều hành báo throttling (Android `ThermalStatus`, iOS `ProcessInfo.thermalState`) → giảm render scale/anim rate trước, giảm worker sau.

---

## 4. Các module chi tiết

### 4.1 `core/` (Foundation)

| Thành phần | Thiết kế |
|---|---|
| `memory/` | `IAllocator` interface tối giản (`alloc(size, align)`, `free`, `realloc`). Impl: `SystemAllocator` (mimalloc), `LinearAllocator` (frame arena), `PoolAllocator`, `StackAllocator`, `TlsfAllocator` (cho GPU memory sub-allocation & asset heap). Mọi allocator nhận `MemTag` (enum theo hệ thống) để thống kê. |
| `containers/` | `Vector<T, Alloc>`, `FixedVector<T,N>`, `HashMap` (open addressing, robin hood), `SlotMap<T>` (handle+generation), `RingBuffer`, `Span`, `BitSet`, `IntrusiveList`. |
| `math/` | `float2/3/4`, `quat`, `float3x4` (affine, 48 byte, dùng cho transform/bone), `float4x4`, `AABB`, `OBB`, `Sphere`, `Plane`, `Frustum`, SIMD NEON/SSE. Có `fixed32` cho logic deterministic. |
| `jobs/` | `JobSystem::run(job, deps...)`, `parallel_for`, `Counter` wait. Không fiber (giữ đơn giản & ít stack memory trên mobile). |
| `handle/` | `Handle<T>` 32-bit (20 bit index, 12 bit gen) → tối đa 1M object/loại. |
| `log/`, `assert/` | Log theo channel & level, ring buffer trong RAM để gửi kèm crash report. `TE_ASSERT` chỉ debug/dev. *Đã làm:* ring 128 dòng × 160 ký tự (`copyRecentLog`), **crash report** `te/core/crash.h` (`crash::install`: Windows SEH filter, POSIX sigaction SIGSEGV/BUS/FPE/ILL/ABRT/TRAP trên sigaltstack → file text: lý do, địa chỉ, backtrace module+offset (`CaptureStackBackTrace` / `backtrace` / `_Unwind_Backtrace` + `dladdr`), 16 breadcrumb, log gần nhất, rồi trả handler mặc định để OS vẫn tạo tombstone/minidump; `takePendingReport` lần chạy sau; không tự upload), **analytics hook** `te/core/analytics.h` (`emit(event, fields)` → sink app gắn hoặc file JSON Lines `setFileSink`; viewer phát `session_start`, `crash_report`, `zone_load`, `frame_stats`/600 frame). Chưa: Crashpad/Crashlytics thật, symbolize online. |
| `reflection/` | Metadata sinh bằng **codegen** (script Python/Clang-based `tools/reflect`) từ `TE_REFLECT()` macro → dùng cho serialization, Luau binding, editor inspector. Không RTTI. |
| `serialization/` | Binary POD blob (versioned, memcpy) cho runtime; JSON (yyjson) cho config/tool. |
| `config/` | CVar hệ thống: mọi tham số tier/quality là CVar, override được từ file, server, console debug. *Đã làm:* `te/core/cvar.h` (cờ `CVar_Tier`), preset tier `te/renderer/quality.h` (`applyQualityTier(Low/Mid/High)` ghi r.shadow, r.msaa, r.anisotropy, r.terrainDetail, r.cellBudget, r.renderScale, r.renderMaxPixels, r.viewDistance, r.hlodScale, r.shadowStaticPcf, r.trilinear, r.lodBias, r.terrainFarDist; `suggestQualityTier` theo RAM + backend + tên GPU yếu `isLowTierGpu` (Adreno 5xx/61x, Mali-G5x/T, PowerVR GE8)). **Governor** `QualityGovernor` (cùng file): mỗi frame nhận ms GPU (timestamp) hoặc CPU, RSS, nhiệt (`platform::queryThermalStatus`: Android AThermal qua dlopen, API 30+) → ghi `r.dynamicScale` 0,5..1 (nhân vào `ScreenBlit::renderScale(w,h)`, sàn chung 0,35) để giữ `r.governorTargetMs` (33,3): vượt 5 % → hạ 0,08 mỗi 20 frame, dưới 80 % đủ 90 frame → tăng 0,04 đến trần nhiệt (Moderate 0,9 / Severe 0,8 / Critical 0,7 / Emergency 0,6); RSS vượt ngân sách → `r.cellBudget` 4 + cờ `memoryPressure` (viewer gọi `trim`), về dưới 85 % → trả lại; tắt `r.governor 0`. `r.pipelineWarmup`: pipeline chính/skinned/prepass/bóng tạo sẵn lúc material lên GPU (`stats().pipelinesWarm`). |
| `event/` | Event queue theo type id, không `std::function`. |
| `string/` | `StringView`, `FixedString<N>`, `StringId` (hash 64-bit FNV/xxHash, có bảng reverse ở dev build). |

### 4.2 `platform/`

Interface thuần ảo nhỏ + impl theo platform. Những gì thuộc về platform:

- App lifecycle (pause/resume/low-memory/surface lost) → engine có state machine rõ ràng; **surface lost/recreate** trên Android là ca thường gặp, RHI phải tái tạo swapchain mà không mất tài nguyên.
- Input: touch (multi-touch, gesture tối thiểu), gamepad (AGDK GameController), bàn phím (desktop), IME text input (GameTextInput / UITextField ẩn).
- File system: APK asset / OBB / Play Asset Delivery; iOS bundle / ODR; thư mục cache & persistent; `mmap` khi có thể.
- Time: monotonic ns; vsync callback (CADisplayLink / Choreographer qua Swappy).
- Thread: tạo, đặt tên, affinity (Android), priority (iOS QoS).
- Net socket: UDP/TCP non-blocking, phát hiện đổi mạng (WiFi↔4G) để reconnect.
- Memory signals: Android Memory Advice + `onTrimMemory`; iOS `didReceiveMemoryWarning`, `os_proc_available_memory()`.
- Thermal: `PowerManager.ThermalStatus` / `thermalState`.
- Device info: GPU name/driver (để áp blacklist/whitelist backend), RAM tổng, tier gợi ý.

### 4.3 `rhi/` (Render Hardware Interface)

API kiểu Metal/WebGPU: **explicit nhưng không quá thấp**; không expose barrier thô cho người dùng (backend tự suy ra từ RenderGraph usage).

```cpp
// Phác thảo API (không phải code cuối)
struct Device {
  BufferHandle   createBuffer(const BufferDesc&);
  TextureHandle  createTexture(const TextureDesc&);   // có cờ Memoryless/Transient
  SamplerHandle  createSampler(const SamplerDesc&);
  ShaderHandle   createShader(Span<const u8> blob);    // SPIR-V / MSL lib / ESSL
  PipelineHandle createRenderPipeline(const RenderPipelineDesc&);  // cache theo hash
  PipelineHandle createComputePipeline(const ComputePipelineDesc&); // GLES3.0: không hỗ trợ
  BindGroupLayoutHandle createBindGroupLayout(const BindGroupLayoutDesc&);
  BindGroupHandle createBindGroup(const BindGroupDesc&);          // persistent hoặc transient/frame
  CommandList*   beginCommandList(QueueType);
  void           submit(Span<CommandList*>, Fence*);
  void           present(Swapchain&);
  DeviceCaps     caps;   // astc, etc2, compute, maxTextureSize, subpassInput, memoryless, ...
};
struct CommandList {
  void beginRenderPass(const RenderPassDesc&);   // color[i].load/store, depth.load/store, memoryless OK
  void nextSubpass();                            // Vulkan subpass / Metal tile shading / GLES: fallback 2 pass
  void setPipeline(PipelineHandle);
  void setBindGroup(u32 set, BindGroupHandle, Span<u32> dynamicOffsets);
  void setVertexBuffer(u32 slot, BufferHandle, u64 offset);
  void setIndexBuffer(BufferHandle, IndexFormat, u64 offset);
  void draw / drawIndexed / drawIndexedIndirect / drawIndexedInstanced(...);
  void dispatch(...);
  void endRenderPass();
  void copyBufferToTexture / copyBuffer(...);
  void pushDebugGroup / popDebugGroup(...);
  void writeTimestamp(u32 index);        // moc GPU (Vulkan); Device::gpuTimestamps() tra ns cua frame da xong
};
```

Điểm thiết kế quan trọng:

- **Bind model 4 set:** set0 = per-frame (camera, time, lights cluster), set1 = per-pass, set2 = per-material (texture + uniform), set3 = per-draw (dynamic offset vào ring buffer transform/bone). GLES3 mô phỏng bằng UBO binding point + texture unit mapping do SPIRV-Cross reflect.
- **Pipeline cache** 2 tầng: hash desc → handle trong RAM; Vulkan `VkPipelineCache` + Metal binary archive lưu disk, **warm-up lúc loading screen** từ danh sách pipeline đã thu ở offline/QA (tránh hitch khi compile lần đầu — Vulkan driver vẫn compile SPIR-V → ISA runtime).
- **Transient resource**: texture có cờ `Transient` được RenderGraph alias bộ nhớ (Vulkan: 1 `VkDeviceMemory` heap TLSF; Metal: `MTLHeap`; GLES: không alias).
- **Upload**: staging ring buffer per frame (Vulkan/Metal) + copy queue nếu có; GLES: `glBufferSubData` theo lô tại đầu frame.
- **Device loss / surface recreate**: tất cả object RHI là handle → tái tạo trong suốt với layer trên.
- **GLES3.0 backend là tập con**: không compute, không subpass thật (dùng `GL_EXT_shader_framebuffer_fetch` nếu có, nếu không fallback 2 pass), không indirect draw, không SSBO (dùng UBO 16 KB + texture buffer). Renderer phải có đường đi cho `caps.compute == false`.
- **Validation**: dev build bật Vulkan validation layer / Metal API validation; có backend `null` để chạy unit test headless.

### 4.4 `renderer/`

Xem chi tiết kỹ thuật ở [03-rendering-mobile.md](03-rendering-mobile.md). Về kiến trúc:

- **RenderGraph** (frame graph): pass khai báo input/output resource, graph tự sắp xếp, cull pass không dùng, suy ra barrier/layout, alias transient, gộp pass liên tiếp cùng attachment thành **subpass** khi backend cho phép (quan trọng trên TBDR).
- **RenderWorld**: dữ liệu render tách khỏi ECS: mảng `Renderable {meshHandle, materialHandle, transformIdx, bounds, lodGroup, flags}`, `Light[]`, `Decal[]`, `ParticleEmitterGPU[]`. Main thread extract → FrameData.
- **Culling pipeline (jobs):** frustum (SIMD, AABB SoA) → occlusion (software rasterizer độ phân giải thấp theo kiểu Masked Occlusion Culling, hoặc precomputed PVS theo world cell cho tier Low) → LOD select theo screen-size → HLOD cho xa.
- **Batching:** sort key 64-bit (pass | pipeline | material | depth); **GPU instancing** tự động với mesh+material giống nhau; transform/bone vào ring buffer dynamic offset. Mục tiêu: ≤ 300 draw call tier Low.
- **Material system:** `MaterialTemplate` (Slang module + tham số + state) cook offline thành danh sách pipeline permutation hữu hạn (`FeatureBits`: skinned, instanced, alphaTest, lightmap, fog, shadowRecv…). `MaterialInstance` = tham số + texture handle. **Không có shader graph runtime.**
- **Shader permutation** được **giới hạn tường minh** trong manifest; cooker báo lỗi nếu vượt N (ví dụ 2.000 pipeline toàn game).
- **Shadow / light bake** *(đã làm, roadmap 54):* pass depth-only `scene_shadow` trước pass chính (atlas D32 `r.shadowRes`² × cascade, ortho theo `SceneLighting::lightDir`, snap texel, UBO dynamic offset mỗi cascade, alpha test theo material); tier qua CVar `r.shadow` 0 blob (đĩa mờ dưới chân skin) / 1 CSM 1 cascade chỉ caster động / 2 CSM 2 cascade + caster tĩnh gần; **bóng tĩnh** từ asset `LightBake` (cooker bake, RG8 depth16, PCF 2×2 trong shader) và **probe SH L1** (ambient lên/xuống theo instance, skin lấy mỗi frame) cùng đi qua set0 (UBO + 2 texture + 2 sampler). Chi tiết docs/03 §3–4, cooker README "Bake ánh sáng".
- **Môi trường zone + lightmap Unity (cầu nối lacduong)** *(đã làm, asset v14):* zone cook từ `--lacmap` mang asset **`ZoneEnv`** (`env/<zone>`: profile theo giờ/mưa, lịch 4 mốc, sương RenderSettings, texture trời; `SceneHeader::environment`), mesh có **uv1** (`MeshFlag_HasUv1`) + `SceneRenderable::lightmapST` theo instance, material cờ `Lightmap/LightmapMask/Glow/Wind/Backdrop/Skybox/TwoSidedLit/LightmapSpecular`. `renderer::evalZoneEnv` (`zone_env.h`) → `SceneLighting::envMode`: shader dùng công thức của game gốc (bake lightmap, ambient phẳng theo profile, sương Unity exp2 + hệ số aerial, không tonemap), vật không lightmap vẫn qua probe + bóng. Lớp núi nền và panorama trời là renderable `Sky` (backdrop cố định trong world, skybox theo camera). *Asset v15:* cờ `NightBake/NightMask` (trang lightmap đêm trong `layerTextures[0..1]`, shader trộn `mix(bake, .36 + lit·1,55, night)`), `WaterDepth/WaterBed` (nước `FX/Water_WithColorDepth`: 2 normal map sóng + **bed depth** 1024² raster offline trong cooker, `MaterialHeader` thêm `extra2..5` → 288 B; shader độ sâu/fresnel/bọt bờ như demo, phản chiếu cubemap sRGB trong `layerTextures[3]` hoặc haze). `EventBake` tra atlas 3×2 theo nhóm của hai profile sự kiện. Viewer hỗ trợ mưa, tuyết, cát và sương mù. `ScreenBlit::renderPost` ghép bloom, LUT theo profile và vignette khi bật `r.bloom`. Chi tiết cooker README “Cầu nối lacduong-threejs”.
- **Ngân sách skin** *(đã làm, roadmap 74):* CVar `r.maxSkins` (tier Low 48 / Mid 96 / High 0 = không giới hạn): mỗi frame `SceneRenderer::selectVisibleSkins` giữ N `SkinInstance` gần camera nhất (`nth_element` theo khoảng cách từ điểm gần nhất của bounds tới camera), số còn lại `hidden`: bỏ skinning (dồn `pendingDt` để clip không lệch khi hiện lại), bỏ cull chính và shadow caster; stat `skinsHidden`. Cộng với anim LOD (`animLodDistance` 40 m giảm nhịp cập nhật, `animFreezeDistance` 150 m đóng băng) để 100 bot trong AOI + đám đông vẫn ≈ 33 ms tier Low.
- **Debug draw & stats** overlay (dev build). *Đã làm (`te/renderer/debug_draw.h`):* `DebugDraw` vẽ chữ 2D (stb_easy_font, scale theo DPI), hình chữ nhật, đường/hộp/vòng tròn/capsule/đường đi 3D vào cùng render target sau pass scene (LoadOp::Load, không depth, 1 vertex buffer CpuToGpu/frame, 2 draw); **debug view** qua CVar `r.debugView` (1 normal, 2 albedo, 3 uv, 4 chỉ ánh sáng, 5 LOD, 6 HLOD proxy, 7 bóng, 8 probe; LOD/HLOD đưa qua `InstanceData.normal[1].w/[2].w`); marker RenderDoc/AGI qua `CommandList::pushDebugGroup` (Vulkan `VK_EXT_debug_utils`, GLES `glPushDebugGroupKHR`). Sample 10: HUD stats (F4), hình debug người chơi (F5), F3 đổi debug view; Android bật sẵn.

### 4.5 `resource/`

- **AssetId** = hash 64 của đường dẫn logic. **AssetRegistry** load từ manifest (danh sách asset, kích thước, hash nội dung, phụ thuộc, pak chứa nó).
- **VFS** (virtual file system): mount nhiều nguồn ưu tiên: `cache/` (đã tải CDN) > `pad/` (Play Asset Delivery / ODR) > `apk/`. Đọc qua `mmap` khi được.
- **Loader async** theo job: đọc → giải nén (zstd/LZ4) → parse (memcpy POD) → "finalize" trên render thread (upload GPU) hoặc main thread (đăng ký ECS). Mỗi loại asset có `IAssetLoader`.
- **Refcount + LRU + budget:** mỗi loại asset có ngân sách byte; khi vượt, evict theo LRU trong số asset refcount = 0; nếu vẫn vượt → yêu cầu streaming system hạ mip/LOD.
- **Streaming texture mip**: texture lưu theo mip chain tách rời (mip nhỏ trong pak chính, mip lớn streaming). Quyết định mip mong muốn từ screen-space feedback đơn giản (khoảng cách + kích thước UV) tính khi culling.
- **Hot-reload** trên desktop (file watcher) cho mọi asset, kể cả shader & Luau; trên device qua lệnh network từ editor.
- **Source class [REF]:** mỗi asset mang `SourceClass {Production, Licensed, Reference}`; pak chứa asset `Reference` bị cooker chặn khỏi build Release/Store (CI fail). Dùng để tách base tham chiếu khỏi nội dung phát hành.
- **Patch/CDN**: manifest versioned; tải diff; verify hash; atomic swap; resumable. Chạy nền trong khi chơi (background download với giới hạn băng thông).

### 4.6 `world/` (Scene, ECS, streaming)

- **EnTT registry** là nguồn sự thật của gameplay. Component cốt lõi: `LocalTransform`, `WorldTransform` (cache), `Parent/Children`, `Bounds`, `MeshRenderer`, `SkinnedMesh`, `Light`, `Camera`, `Collider`, `NavAgent`, `AudioSource`, `ParticleEmitter`, `Script` (Luau ref), `NetReplicated`.
- **Transform system** cập nhật world matrix theo thứ tự depth (mảng đã sort, dirty flag), chạy song song theo subtree gốc. *Đã làm (`te/world/transform.h`):* `Hierarchy` danh sách con liên kết + tag `TransformDirty`; `updateTransforms` gom gốc bẩn (tổ tiên không bẩn) rồi đệ quy cây con; chưa sort theo depth/song song. Entity có `SceneInstance` (scene đã cook) đồng bộ `WorldTransform` → `SceneRenderer::setSceneRoot` trong `WorldSystem::update`; camera là entity (`CameraComponent`) → `SceneCamera`; input qua `InputMap` (hành động ← phím/chuột/cử chỉ chạm). Hỗ trợ đầy đủ **non-uniform scale** (normal matrix inverse-transpose) vì 73% object cảnh tham chiếu có scale ≠ 1 **[REF]**.
- **Spatial index:** loose grid 2 tầng (cell world 64 m × 64 m → sub-cell 8 m) cho query gần (AOI, target selection, audio); BVH tĩnh cho collision static.
- **World = Zone → Cell [REF]:** thế giới gồm nhiều **Zone** (cảnh rời, ~200 m × 200 m trong base tham chiếu, 214 zone). Chuyển zone = loading screen (tải 1 pak/zone: mesh, texture, lightmap, navmesh, collision, spawn, audio bank). Trong zone chia **cell 64 m** (3×3 → 4×4 cell/zone) dùng cho culling, PVS, HLOD và ưu tiên load; **ngân sách cell đã load theo tier** (Low: 3×3, High: 5×5; *đã làm:* CVar `r.cellBudget` 9/25 trong `SceneRenderer::selectCells`, cell ngoài ngân sách vẽ proxy HLOD). Open world liền mạch vẫn hỗ trợ bằng zone lớn nhiều cell với streaming cell theo vòng tròn + hysteresis, nhưng không phải mặc định. *Đã làm (`te/world/zone.h`):* `WorldSystem::loadZone(ZoneDesc)` = mount pak theo manifest (`mountScenePaks`) + entity scene (`SceneInstance` sở hữu, root tuỳ ý) + với zone **chính**: NPC từ bảng spawn (nhóm `npcs` là con của entity zone → zone đặt lệch thì NPC theo), collision/navmesh, bank âm thanh; zone **phụ** (kế bên) chỉ hình học; `unloadZone` gỡ ngược và trả pak; `switchZone` = chuyển cảnh: nạp zone mới làm chính, zone cũ giữ đến khi renderer báo `isSceneReady` rồi `update()` gỡ (không có frame trống; NPC/vật lý/âm thanh đổi sang zone mới ngay vì là đơn lẻ); `ZoneHandle` thế hệ, `zone(h)`, `findZone`, `primaryZone`, `forEachZone`, stats `zones/zoneSwitching`. Chưa: loading screen/UI, giữ trạng thái người chơi khi chuyển, nhiều bộ NPC/vật lý cho zone phụ.
- **Prefab**: cook offline thành blob entity+component; instantiate = memcpy + fixup handle.
- **Level of simulation**: NPC/người chơi xa giảm tần số anim, tắt collision, tắt VFX.
- *Đã làm (`te/world/crowd.h`, roadmap 65):* `Crowd` = đám đông dân thường không mạng: `spawn(world, CrowdDesc{prefabs, count, center, radius, speedMin/Max, idleMin/Max, seed})` tạo nhân vật qua `createCharacter` (CharacterBody + NavAgent + Locomotion, tên `<prefix>_NN`), `update(dt)` máy trạng thái đứng ↔ đi tới điểm ngẫu nhiên trong đĩa qua navmesh (`moveTo`, thử 3 lần), `despawn`, `CrowdStats{members, moving, idle, paths, pathFails, updateMs}`; sample `20_town` dùng 60 người, 16 prefab NPC. Chưa: tránh nhau (crowd avoidance), instancing crowd, lịch sinh hoạt.

### 4.7 `animation/`

- ozz-animation: skeleton + animation nén, sampling job, blending (1D/2D blend tree, additive, layer mask), IK đơn giản (two-bone cho chân/tay), root motion đọc từ server hoặc local.
- Kết quả bone → `float3x4[]` vào ring buffer GPU. Skinning GPU (4 bone/vertex, tier Low 2 bone). **Cap 160 xương/skeleton [REF]** (boss tham chiếu 148 xương; 160 × 48 B = 7,5 KB vừa UBO 16 KB của GLES3); bone LOD gộp xương tóc/vải về cha ở LOD2.
- **Nhân vật modular [REF]:** 1 skeleton thân + N part (body, hair, face, weapon, accessory), mỗi part 1 mesh + 1 material, part có thể có xương phụ. `CharacterAssembler` ghép part theo trang bị, gộp material vào texture array/atlas theo tier để instanced crowd vẫn 1 draw call/LOD.
- **Anim LOD**: 0–15 m full rate, 15–40 m 15 Hz, > 40 m 5 Hz hoặc pose tĩnh; nhân vật ngoài frustum chỉ update root.
- Đám đông (MMO thành phố 100+ người): **instanced skinning** — bone matrices của tất cả nhân vật cùng mesh LOD trong 1 buffer, 1 draw call/LOD/material; trang bị (equipment) ghép qua atlas texture array theo tier.
- Animation events (footstep, hit frame) qua bảng thời gian cook sẵn.

### 4.8 `physics/` & `nav/`

- **Collision core (tự viết, bắt buộc):** capsule controller vs (heightfield terrain + triangle BVH static + AABB dynamic), raycast/spherecast, trigger volume, layer mask. Deterministic (dùng trong prediction).
- **Detour** navmesh: pathfinding, crowd avoidance nhẹ (hoặc tắt), tile streaming theo world cell. Navmesh cook bằng Recast offline, **chia sẻ file với server**.
- **Jolt (module tuỳ chọn, tier Mid+):** ragdoll, vật rơi/phá huỷ trang trí, cloth-lite bằng Jolt soft body giới hạn. Không chạy trên tier Low.
- *Đã làm (`te/physics/`):* `CollisionMesh` (asset `collision/<zone>`: shape mesh duy nhất đỉnh i16 + BVH tam giác, instance + BVH trên; ray + truy vấn hộp), `moveCapsule` (đẩy ra khỏi tam giác, bước bậc qua `stepHeight`, bám nền tia xuống), `nav::NavMesh` (Detour 1 tile/zone, cook Recast trong cooker). Chưa: heightfield riêng (terrain đi qua BVH tam giác), trigger, crowd, tile streaming.

### 4.9 `vfx/` (particles & effects)

- CPU sim theo job (SoA), GPU instancing billboard/mesh/ribbon/trail; emitter mô tả bằng data cook sẵn (curve → texture 1D / bảng LUT).
- **Ngân sách overdraw**: ước lượng pixel fill/frame; khi vượt → giảm số hạt, giảm kích thước, tắt emitter ưu tiên thấp. Particle render ở **half-res** trên tier Low với depth-aware upsample (hoặc không post, chỉ half-res additive).
- Hiệu ứng tiên hiệp (kiếm khí, phi hành, pháp bảo): dựa trên trail/ribbon + mesh VFX với UV scroll/distortion; shader VFX là 1 "ubershader" với flags, không viết riêng từng skill.
- **Đã làm** (`te/vfx/vfx.h`, roadmap Phase 2 + mục 60b): asset `VfxEffect` v13 cook từ XML (`--vfx`) = mảng emitter + **cây node kiểu Effekseer** (`VfxNodeData`: cha–con, bind NotBind/WhenCreating/Always, sinh interval/offset/count/maxGen, vị trí/xoay/scale PVA|Easing|Curve, ring, billboard cố định, lực trường, kill rule, trigger ngoài/cha chết, 4 tham số động, LOD mask, âm thanh), CPU sim theo node (rng riêng → xác định; job theo instance; mỗi hạt cha là emitter cho node con), 5 render mode (billboard/stretched/mesh/trail/ring), LUT màu 8 nấc, flipbook (once/loop/pingpong) + uvScroll, 1 ubershader premultiplied (additive = alpha 0; `|soft| ≥ 1e5` = NoDepth), fill budget → throttle + tắt node ưu tiên thấp, full-res qua overlay hook của SceneRenderer (depth test cứng, biến thể PSO NoDepth) hoặc half-res (depth Sampled, test tay + soft particle, composite 1 pass), binding `te.vfx` (spawn/stop/move/scale/param/target/trigger), âm thanh node qua callback (`setSoundCallback`) → app phát bằng `AudioSystem`. Chưa: GPU sim, distortion, collision mặt, FCurve bezier (chỉ bảng 16 mẫu), importer `.efkproj`, editor preview.

### 4.10 `audio/`

miniaudio engine riêng: voice pool (Low 16 / High 32), 3D panning + distance attenuation, bus (BGM/SFX/UI/Voice) với ducking, streaming Vorbis cho BGM, SFX PCM ngắn giải nén sẵn, chạy trên thread riêng ưu tiên cao. Bank theo world cell / combat context.

*Đã làm (`te/audio/audio.h`):* `AudioSystem` trên miniaudio 0.11 (`ma_engine`, backend hệ điều hành nạp lúc chạy; Apple link framework): 6 bus (`ma_sound_group`, Master là cha), voice pool cố định lấy chỗ theo ưu tiên, mỗi voice = `ma_decoder` đọc thẳng blob Ogg/WAV trong RAM (stb_vorbis) + `ma_sound`, nguồn 3D linear near/far với listener = camera, BGM crossfade, fade-out rồi giải phóng, `setPaused` khi vào nền, `noDevice` + `readPcm` cho test. Asset `AudioClip` (byte gốc + kênh/tần số/số frame) và `AudioBank` theo zone (nhạc, môi trường, nguồn đặt trong cảnh) → `world::WorldSystem::loadZoneAudio/updateAudio`. Chưa: ducking, PCM giải nén sẵn, bank theo cell/combat.

### 4.11 `ui/`

- Retained-mode tree: `Widget` (POD-ish) với layout Yoga, style (9-slice, màu, font), input hit test, anim (tween) chạy C++. Logic ở Luau; **data binding một chiều** từ ViewModel Luau → widget qua bảng binding cook sẵn.
- Render: 1 vertex buffer dynamic, sort theo atlas & clip rect, **1–3 draw call toàn UI**; text atlas động FreeType (RGBA8 → R8 cho mask, MSDF cho chữ scale lớn), batch chữ chung atlas UI.
- **Virtualized list** cho inventory/chat/ranking (chỉ tạo widget nhìn thấy).
- Hỗ trợ safe area (notch), DPI scaling, 2 orientation nếu cần.
- **Layout viết bằng XML** (`Screen/Panel/Row/List/...`, thuộc tính flexbox, `@tex/@str` reference, `{{binding}}`, `onTap="Handler"`), cook offline (pugixml) → `.uib` binary memcpy; runtime không parse XML; hot-reload XML trực tiếp ở dev build. Đặc tả đầy đủ: [07-ui-va-script.md](07-ui-va-script.md).
- *Đã làm (`te/ui/ui.h`):* cooker `--ui` (pugixml → `.uib`: `UiNodeData` DFS + binding + string; `@tex` → texture RGBA8 `ui/<ảnh>`, `@str`, `@tpl`) + `--font` (TTF → `Font`); runtime Yoga 3.2 (dp theo 720p) + FreeType glyph cache R8 1024² + batcher 1 VB/frame gộp theo (texture, clip) + scissor, 9-slice, List ảo hóa (template + pool), view model `set/setItems` giữ qua hot-reload pak, pointer/wheel/hitTest, sự kiện tap → script (`te.ui.*`, hook `ui:<Handler>`); ô nhập `Input` (focus bằng chạm, `textInput/key` từ platform: SDL3 text input desktop, GameTextInput bàn phím ảo Android, placeholder/password/maxLength, Submit/Change → `ui:<Handler>(screen, text)`, Luau `te.ui.value/focus/blur/focused`). Chưa: style/anim, Canvas3D, WorldAnchor, atlas ASTC, codegen binding, hot-reload XML trực tiếp (hiện cook lại → pak hot-reload).

### 4.12 `script/` (Luau)

- 1 VM Luau chính trên main thread; sandbox (tắt `loadstring` runtime, chỉ load bytecode đã ký).
- Binding sinh bằng codegen từ reflection: entity/component accessor, UI, audio, net message, timer, coroutine-based quest script. Tránh tạo userdata cho giá trị nhỏ (`float3` pass qua vector type native của Luau).
- Hot-update: bytecode đóng gói theo module trong pak `scripts_<version>.pak`, tải qua CDN, verify chữ ký Ed25519.
- Giới hạn: budget thời gian script/frame (CVar, mặc định 3 ms tier Low); GC step tuning; profiler hook gửi Tracy.
- *Đã làm (`te/script/script.h`):* Luau 0.750 (VM + Compiler), 1 VM main thread, `luaL_sandbox` + mỗi module 1 thread con có env riêng; bytecode trong asset `Script` (cooker `--script`, pak chung) hoặc biên dịch nguồn tại chỗ (dev) + `watchSource` hot-reload theo mtime/hash; interrupt callback: quá `frameBudgetMs` (CPU thread) → cảnh báo, quá `hardBudgetMs` → ngắt; binding tay `te.*` (log, timer `schedule/every`, sự kiện `on/emit`, CVar, world: entity là số nguyên + `float3` là vector native, audio bus). Chưa: codegen binding từ reflection, chữ ký Ed25519, pak script theo version/CDN, coroutine quest, Tracy hook.

### 4.13 `net/` (trong Game Framework, nhưng transport nằm ở engine)

```
 Luau gameplay ◀──▶ Replication (entity ↔ net id, snapshot interp buffer 100–200 ms,
                   │             prediction own-character + reconciliation, AOI enter/leave)
                   ▼
            Protocol (FlatBuffers schema → codegen C++ & Luau accessor; message id 16-bit;
                      delta compression theo field dirty bits; batching per tick)
                   ▼
            Session (handshake X25519 → XChaCha20-Poly1305, heartbeat, reconnect với resume token,
                     clock sync, bandwidth stats, đổi mạng WiFi↔4G trong suốt)
                   ▼
            Transport: KCP/UDP (chính)  |  TCP (fallback)  |  Loopback (test)   ← engine/net
```

- Nhận gói trên thread net, đẩy vào lock-free queue, main thread tiêu thụ đầu tick.
- Mô phỏng mạng (latency/loss/jitter) có sẵn cho dev build.
- Gameplay là **server-authoritative**; client chỉ dự đoán di chuyển bản thân & phát hiệu ứng tức thì khi bấm skill (với rollback khi server từ chối).

*Đã làm (roadmap 69, `te/net/`):* `platform/socket.h` (UDP/TCP non-blocking, IPv4/6, `randomBytes`); `transport.h`: `IDatagramLink` (`UdpLink`, `LoopbackPipe`, `SimulatedLink` latency/jitter/mất/trùng theo seed) và `ITransport` (`KcpTransport` trên KCP 1.7 — handshake HELLO/ACCEPT(conv)/BYE ngoài KCP, idle timeout; `TcpTransport` khung `[u16 len]`); `session.h`: X25519 ephemeral (+ ghim khoá tĩnh server tuỳ chọn) → BLAKE2b → 2 khoá XChaCha20-Poly1305 (Monocypher, wire-compatible libsodium), counter chống lặp, ping/pong (RTT, lệch đồng hồ server), DISCONNECT; `net.h` `NetSystem` (thread net 5 ms, hàng đợi mutex, KCP thất bại → TCP fallback, `NetSimConfig`); `server.h` `NetServer` dev (UDP + TCP cùng cổng, 1 Session/peer); `protocol.h` + `tools/protocol/protogen.py` (schema `.tep` → C++ + Luau `buffer`, thay FlatBuffers). Chưa: reconnect/resume token, lock-free queue, delta compression.

*Đã làm (roadmap 70, `framework/`):* `replication.h` `ReplicationClient` (bộ đệm 150 ms, nội suy 2 mẫu / ngoại suy ≤ 200 ms, dự đoán nhân vật mình + đối chiếu theo `ackInputTick`, spawn/despawn theo AOI qua `IReplicationListener` — app tạo entity thật); `mmo_client.h` `MmoClient` (connect → Login → EnterZone → InZone, reconnect backoff, `sendMoveInput/Chat/CastSkill`) + `MmoClientGame`; `patch.h` (manifest BLAKE2b, `PatchJob` tải theo khúc từ `IPatchSource`, resume `.part`, thay file nguyên tử; HTTP CDN cắm qua cùng interface); `dev_server.h` `DevServer` (server dev authoritative tối giản: AOI bằng `world::SpatialGrid` 100 m, snapshot 20 Hz, kẹp tốc độ, bot, skill/chat) + tool `te_devserver`. Viewer `--server host:port`. Chưa: delta/dirty bits, interest theo cell, lag compensation, server thật.

*Đã làm (roadmap 71, `framework/combat.h` + `script_glue.cpp`):* combat loop data-driven: `SkillTable` (cooldown/tầm/niệm/damage/VFX) dùng chung client–server, `CombatClient` (target lock, kiểm tra cục bộ → `C2S_CastSkill` → `S2C_SkillResult`, pending/trễ, cooldown đồng bộ với server), `ICombatListener` + sự kiện Luau; glue `te.net.*`/`te.combat.*` cắm qua `ScriptConfig::registerExtra` (framework không nằm trong `te_script`), `ScriptSystem::emitArgs` cho chuỗi; viewer vẽ vòng mục tiêu, số damage, VFX từ `scripts/combat.luau`. Chưa: buff/debuff, combo theo clip event, lag compensation.

*Đã làm (roadmap 74, `dev_server.h` + `mmo_client.h`):* `DevServer` nhiều zone + **phó bản instance**: `Peer/DevEntity::{zoneId, instanceId}`, AOI (`sendInterest`) lọc theo (zone, instance) và báo `removed` cho entity khác zone; `C2S_EnterZone` khi đã InZone = đổi zone: zone phó bản → `enterDungeon` (dời tới `dungeonSpawnPos` bám địa hình `dungeonWorld`, hồi HP, sinh boss `EntityKind::Boss`, `instanceId` = peer), zone thành → `leaveDungeon` (huỷ entity của instance); boss AI `updateBoss` (ngoài aggro đứng im → đuổi → đánh mỗi `bossAttackSec`, báo bằng `S2C_SkillResult` skill 0), chết → `S2C_Chat` kênh 2 "Hệ thống", `dungeonCleared` (vào lại = instance mới); ngắt kết nối huỷ instance; thống kê `dungeons/zoneChanges/bossKills/bossHits`. Client `MmoClient::enterZone(zoneId)` (InZone → EnteringZone → `S2C_ZoneReady`, `zoneId()`), `ReplicationClient::reset` despawn toàn bộ khi đổi zone; app đổi map cục bộ (`WorldSystem::switchZone`) rồi mới gửi `EnterZone`. Chưa: party chung instance, persistence, interest theo cell, lag compensation.

### 4.14 Tools (desktop)

| Tool | Mục đích |
|---|---|
| `cooker` | Pipeline asset headless, incremental (hash input → cache), song song, sinh pak + manifest theo platform/tier; CI chạy được. Các bước: import (glTF/FBX/PNG/OGG), **khử trùng lặp texture/mesh theo hash [REF]**, mesh optimize/quantize/LOD (meshoptimizer), texture (ASTC/ETC2 encoder: astcenc, etc2comp; pad non-pow2), **gộp material + atlas theo zone [REF]**, **phân loại material theo quy ước tên → template [REF]**, ép single-sided trừ lớp lá/vải/fx, sinh primitive thủ tục, lightmap bake (xem 03), navmesh (Recast), shader (Slang → SPIR-V → SPIRV-Cross), Luau compile, zone/cell split, HLOD gộp, PVS, pak theo zone. Chi tiết 14 bước tối ưu ở tài liệu 06 §7. |
| `unity_extract` | **[REF]** Tool Python (UnityPy) đọc UnityFS gốc → AnimationClip → glTF animation / ozz raw, retarget về skeleton GLB. Chỉ dùng cho base tham chiếu; không nằm trong pipeline production. |
| `editor` | Ứng dụng desktop chạy **cùng runtime engine** + ImGui: đặt object vào world cell, chỉnh material, preview VFX, UI layout, play-in-editor kết nối server dev, device remote (gửi lệnh/hot-reload sang điện thoại). Không cần "to" như Unity; ưu tiên pipeline data-driven. *Đã làm (roadmap 64, `editor/` + `tools/editor/te_editor`, [tools/editor/README.md](../tools/editor/README.md)):* thư viện `te::editor` (Dear ImGui 1.92 qua CPM, chỉ desktop + `TE_BUILD_TOOLS`) gồm `ImGuiRhiRenderer` (vẽ ImGui qua RHI: shader `editor.vert/frag`, VB/IB theo slot frame, giao thức texture 1.92, pre-rotation) và `EditorHost` nhận `EditorContext` (con trỏ hệ thống + callback) từ app; `te_editor` = viewer sample 10 + `TE_EDITOR`. Panel: Hierarchy, Inspector (transform/xoá), Đặt object (click xuống đất → `SceneInstance`, bảng `placements` text `te/framework/placements.h`), Material (`SceneRenderer::setMaterialParams` đổi UBO tại chỗ), CVar, Play (`DevServer` trong tiến trình + `MmoClient` + skill), Thiết bị (`RemoteServer` `te/framework/remote.h`: thiết bị nối TCP 7790, gửi stat/log, nhận `cvar/goto/script/reload/hud/stat/ping`), Thống kê, Log. Input qua `Window::setEventHook` (ImGui giữ chuột/phím thì app không nhận). Chưa: gizmo, undo, preview VFX/UI, lưu material ra asset, docking. |
| `shaderc` | Wrapper Slang + SPIRV-Cross + sinh reflection & permutation report. |
| `profiler tools` | Tracy server, script phân tích size report pak/APK, memory report theo tag. *Đã làm:* `tools/scripts/size_report.py <build-dir> [--max-so-mb N]` (bảng Markdown binary/lib/pak lớn nhất, ghi `$GITHUB_STEP_SUMMARY`, lỗi khi vượt ngưỡng; CI chạy sau mỗi build, Android .so ngưỡng 48 MB debug). |

---

## 5. Quality tiers (ví dụ cấu hình ban đầu)

| | Low | Mid | High |
|---|---|---|---|
| Thiết bị mẫu | Helio G85 / SD 680 / Mali-G52 / Adreno 610, 3–4 GB; iPhone 8–X | SD 7xx / Dimensity 8xx / 6 GB; iPhone 11–12 | SD 8 Gen+ / Dimensity 9xxx / 8 GB+; iPhone 13+ |
| Backend | GLES3 hoặc Vulkan 1.1 (whitelist) | Vulkan 1.1 / Metal | Vulkan 1.1–1.3 / Metal |
| Render scale / FPS (CVar `r.renderScale`: scene vẽ vào texture nhỏ, `ScreenBlit` phóng lên swapchain, UI/HUD độ phân giải thật) | 0.7 (≈720p) / 30 | 0.85 / 30–60 | 1.0 / 60 |
| Tầm nhìn / HLOD (CVar `r.viewDistance` cắt vật ngoài tầm, sương che; `r.hlodScale` nhân khoảng cách chuyển cell sang proxy) | 220 m / 0.5 | 400 m / 0.75 | không giới hạn / 1 |
| Ngân sách pixel scene (`r.renderMaxPixels`, kẹp thêm vào render scale, không dưới 0,5) | 640 000 (2400×1080 → 1200×540; 1280×720 giữ 0,7) | 1 600 000 | không giới hạn |
| Lọc texture / bóng tĩnh / LOD (`r.trilinear`, `r.shadowStaticPcf`, `r.lodBias`) | bilinear / 1 tap / ×2 | trilinear / PCF 2×2 / ×1.3 | trilinear / PCF 2×2 / ×1 |
| Terrain xa chỉ lớp trội, 1 tap (`r.terrainFarDist`) | 60 m | 120 m | tắt |
| Alpha test (lá cây): depth prepass 1 tap + màu depth EQUAL (`r.alphaPrepass`, tắt khi MSAA) | bật | bật (MSAA 2× → A2C) | A2C |
| Bóng | Blob/projected cho nhân vật chính, không CSM | 1 cascade 1024 | 2 cascade 2048 |
| Đèn động | 0–2 (vertex) | Clustered ≤ 16 | Clustered ≤ 64 |
| MSAA (CVar `r.msaa`, alpha test → alpha-to-coverage) | Off | 2× (resolve trong tile) | 4× |
| Nhân vật trên màn | 20 full + 30 instanced | 40 + 60 | 80 + 120 |
| Skin vẽ tối đa (`r.maxSkins`, giữ gần camera nhất; anim LOD 40 m / đóng băng 150 m) | 48 | 96 | không giới hạn |
| Cell streaming | 3×3 | 5×5 | 5×5 + HLOD xa |
| Post | Tonemap+LUT gộp trong pass chính | + bloom half-res | + bloom, color grading, vignette |
| Physics Jolt | Off | Ragdoll 4 | Ragdoll 8 + debris |
| Texture max | 1024, mip bias +1 | 2048 | 2048/4096 |

Tier chọn tự động từ device info + benchmark 2 giây lúc chạy lần đầu, người chơi override được; **engine tự hạ 1 bậc** nếu Memory Advice báo "red" hoặc thermal "severe" liên tục.

---

## 6. Cấu trúc thư mục & CMake

```
engine-3d/
├─ CMakeLists.txt            # project(TEngine), options TE_RHI_VULKAN/METAL/GLES3, TE_BUILD_TOOLS
├─ CMakePresets.json         # windows-vulkan, macos-metal, android-arm64, ios-arm64, ci-*
├─ cmake/                    # toolchains, CPM.cmake, warnings.cmake, codegen.cmake
├─ third_party/              # CPM/submodule: entt, ozz, meshoptimizer, mimalloc, zstd, lz4,
│                            #   miniaudio, freetype, yoga, luau, kcp, monocypher (thay libsodium), protogen (thay flatbuffers),
│                            #   recastnavigation, jolt(optional), tracy, doctest, yyjson, cgltf,
│                            #   SPIRV-Cross, slang(tools only), astcenc(tools), imgui(tools)
├─ engine/
│  ├─ core/        → target te_core
│  ├─ platform/    → te_platform (android|ios|desktop sub-targets)
│  ├─ rhi/         → te_rhi + te_rhi_vulkan | te_rhi_metal | te_rhi_gles3 | te_rhi_null
│  ├─ renderer/    → te_renderer
│  ├─ resource/    → te_resource
│  ├─ world/       → te_world
│  ├─ animation/   → te_animation
│  ├─ physics/     → te_collision, te_nav, te_jolt(optional)
│  ├─ vfx/         → te_vfx
│  ├─ audio/       → te_audio
│  ├─ ui/          → te_ui
│  ├─ script/      → te_script
│  └─ net/         → te_net (transport, session, crypto)
├─ framework/                # te_framework: MMO client stack, replication, login/patch flow
├─ game/                     # game data + Luau; dự án thật có thể tách repo riêng
├─ tools/
│  ├─ cooker/  ├─ editor/  ├─ shaderc/  ├─ reflect/ (codegen)  └─ scripts/ (size report, ci)
├─ shaders/                  # .slang modules (lib/, materials/, passes/)
├─ tests/                    # doctest unit + render tests (null/vulkan headless, so sánh ảnh)
├─ platforms/
│  ├─ android/               # Gradle project, GameActivity, prefab AGDK, manifest
│  ├─ ios/                   # Xcode project sinh từ CMake + Info.plist, LaunchScreen
│  └─ desktop/               # main.cpp SDL3 host
└─ docs/
```

Quy ước CMake:

- Mỗi module là 1 `add_library(te_xxx STATIC)` với `target_link_libraries` chỉ **xuống dưới**; include public chỉ trong `include/te/xxx/`.
- `TE_ENABLE_PROFILER`, `TE_ENABLE_ASSERTS`, `TE_ENABLE_VALIDATION`, `TE_ENABLE_HOTRELOAD` là option; release device build tắt hết → giảm binary.
- Android: `platforms/android/app/build.gradle` gọi CMake với `-DANDROID_STL=c++_static`, `ANDROID_PLATFORM=android-26` (Android 8.0), ABI `arm64-v8a` (+ `armeabi-v7a` chỉ nếu số liệu Play Console cho thấy cần; năm 2026 phần lớn không cần).
- iOS: `cmake -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0`.
- LTO + `-Oz` cho một số module lạnh (UI logic, net), `-O2` cho hot (render, anim, math); `-ffunction-sections -fdata-sections -Wl,--gc-sections`; symbol strip + upload symbols lên crash server.

---

## 7. Coding conventions tóm tắt

- `snake_case` cho file/hàm, `PascalCase` cho type, `m_` member, `g_` global (hạn chế), `k` constant. `u8/u16/u32/u64/i32/f32` typedef.
- Header tối giản, forward declare, không `<iostream>`; unity build theo module để giảm thời gian compile.
- Mọi public API của module có `TE_API` macro (chuẩn bị cho shared lib trên desktop tool).
- Mọi hệ thống có `init(const Config&)`, `shutdown()`, `tick(...)` và `getStats()`; stats hiện lên overlay và xuất Tracy.
- Không `#ifdef PLATFORM` trong module cao hơn `platform/` và `rhi/`.

---

## 8. Giao diện giữa Engine và Game Framework (tóm tắt)

```cpp
class IGame {               // framework implement; engine gọi
  virtual void onInit(Engine&)                       = 0;
  virtual void onFixedUpdate(f32 dt)                 = 0;  // sim tick
  virtual void onUpdate(f32 dt, f32 alpha)           = 0;  // mỗi frame
  virtual void onExtract(FrameData&)                 = 0;  // bổ sung dữ liệu render tuỳ game
  virtual void onLowMemory(MemoryPressure level)     = 0;
  virtual void onAppEvent(AppEvent)                  = 0;  // pause/resume/surface
};
```

Engine cung cấp `Engine` facade: `world()`, `renderer()`, `resources()`, `audio()`, `ui()`, `script()`, `net()`, `jobs()`, `cvars()`. Framework đăng ký thêm Luau API cho game.

---

## 9. Rủi ro kiến trúc & biện pháp

| Rủi ro | Biện pháp |
|---|---|
| RHI 3 backend tốn công, GLES3 lỗi driver | Viết Vulkan trước (desktop + Android), Metal thứ 2, GLES3 cuối & tối giản; blacklist driver theo tên GPU; test farm sớm. |
| Shader permutation bùng nổ | Giới hạn permutation trong manifest; ubershader với branch uniform thay vì permutation khi chi phí thấp; pipeline cache warm-up. |
| Memory leak/fragmentation trên máy 3–4 GB | Allocator tag + budget + CI test chạy 2 giờ soak trên device; TLSF cho GPU & asset heap; không heap alloc/frame. |
| Thermal throttling sau 10–15 phút | Governor động (scale, FPS cap, anim rate); đo nhiệt trong QA; mặc định 30 FPS tier Low/Mid. |
| Hot-update script bị store từ chối | Script không tải code đổi mục đích; ký bytecode; không dùng JIT. |
| Team nhỏ, phạm vi lớn | Roadmap theo vertical slice (xem [05](05-roadmap.md)); mua/dùng OSS mọi thứ không phải lợi thế cạnh tranh. |
