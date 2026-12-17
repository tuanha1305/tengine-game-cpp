// Sample 01: tam giac xoay qua Vulkan backend + SDL3 window. Kiem tra: swapchain, pipeline,
// vertex buffer, uniform buffer (set0 per-frame, set3 per-draw dynamic offset), resize.
#include <te/core/core.h>
#include <te/platform/platform.h>
#include <te/platform/window.h>
#include <te/rhi/rhi.h>

#include "compiled/triangle_frag.spv.h"
#include "compiled/triangle_vert.spv.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace te;
using namespace te::rhi;

namespace {

struct Vertex {
    float2 pos;
    u8 color[4];
};
struct FrameUbo {
    float4x4 viewProj;
    float4 timeParams;
};
struct ObjectUbo {
    float4x4 model;
};

} // namespace

int main(int argc, char** argv) {
    setLogLevel(LogLevel::Info);
    u64 maxFrames = 0; // 0 = chay den khi dong cua so
    if (argc > 1) {
        maxFrames = static_cast<u64>(std::strtoull(argv[1], nullptr, 10));
    }

    platform::Window window;
    platform::WindowDesc wd;
    wd.title = "TEngine - 01_triangle (Vulkan)";
    if (!window.create(wd)) {
        return 1;
    }

    DeviceDesc dd;
    dd.backend = Backend::Vulkan;
    dd.createSurface = platform::Window::surfaceCreateThunk;
    dd.createSurfaceUser = &window;
    const Span<const char* const> exts = window.vulkanInstanceExtensions();
    dd.instanceExtensions = exts.data();
    dd.instanceExtensionCount = static_cast<u32>(exts.size());
    dd.width = window.pixelWidth();
    dd.height = window.pixelHeight();
    dd.enableValidation = true; // tu tat neu khong co layer
    Device* dev = createDevice(dd);
    if (!dev) {
        TE_LOG_ERROR("sample", "Khong tao duoc Vulkan device");
        return 1;
    }
    const DeviceCaps& caps = dev->caps();
    TE_LOG_INFO("sample", "GPU: %s | %s", caps.gpuName, caps.driverInfo);

    // --- resources ---
    const Vertex verts[3] = {
        {{0.0f, 0.6f}, {255, 60, 60, 255}},
        {{-0.6f, -0.5f}, {60, 255, 60, 255}},
        {{0.6f, -0.5f}, {60, 60, 255, 255}},
    };
    BufferDesc vbd;
    vbd.size = sizeof(verts);
    vbd.usage = BufferUsage::Vertex | BufferUsage::TransferDst;
    vbd.memory = MemoryUsage::GpuOnly; // test duong staging
    vbd.debugName = "triangle_vb";
    BufferHandle vb = dev->createBuffer(vbd, Span<const u8>(reinterpret_cast<const u8*>(verts), sizeof(verts)));

    const u32 align = caps.uniformBufferAlignment;
    const u32 frameUboStride = alignUp(static_cast<u32>(sizeof(FrameUbo)), align);
    const u32 objectUboStride = alignUp(static_cast<u32>(sizeof(ObjectUbo)), align);
    const u32 kObjects = 3;
    BufferDesc ubd;
    ubd.size = static_cast<u64>(frameUboStride) + static_cast<u64>(objectUboStride) * kObjects;
    ubd.usage = BufferUsage::Uniform;
    ubd.memory = MemoryUsage::CpuToGpu;
    ubd.debugName = "ubo_ring";
    // 1 UBO cho moi frame-in-flight (tranh ghi de khi GPU dang doc)
    BufferHandle ubo[2] = {dev->createBuffer(ubd), dev->createBuffer(ubd)};

    ShaderDesc vsd;
    vsd.stage = ShaderStage::Vertex;
    vsd.bytecode = Span<const u8>(k_triangle_vert_spv, k_triangle_vert_spv_size);
    vsd.debugName = "triangle.vert";
    ShaderDesc fsd;
    fsd.stage = ShaderStage::Fragment;
    fsd.bytecode = Span<const u8>(k_triangle_frag_spv, k_triangle_frag_spv_size);
    fsd.debugName = "triangle.frag";
    ShaderHandle vs = dev->createShader(vsd);
    ShaderHandle fs = dev->createShader(fsd);

    constexpr u8 kVertexStage = static_cast<u8>(1u << static_cast<u8>(ShaderStage::Vertex));
    const BindGroupLayoutEntry frameEntries[] = {{0, BindingType::UniformBuffer, 1, kVertexStage}};
    const BindGroupLayoutEntry objectEntries[] = {{0, BindingType::UniformBufferDynamic, 1, kVertexStage}};
    BindGroupLayoutDesc frameLd;
    frameLd.entries = Span<const BindGroupLayoutEntry>(frameEntries, 1);
    frameLd.debugName = "set0_frame";
    BindGroupLayoutDesc objectLd;
    objectLd.entries = Span<const BindGroupLayoutEntry>(objectEntries, 1);
    objectLd.debugName = "set3_object";
    BindGroupLayoutHandle frameLayout = dev->createBindGroupLayout(frameLd);
    BindGroupLayoutHandle emptyLayout = dev->createBindGroupLayout(BindGroupLayoutDesc{});
    BindGroupLayoutHandle objectLayout = dev->createBindGroupLayout(objectLd);

    BindGroupHandle frameGroup[2], objectGroup[2];
    for (u32 i = 0; i < 2; ++i) {
        BindGroupEntry fe;
        fe.binding = 0;
        fe.buffer = ubo[i];
        fe.bufferOffset = 0;
        fe.bufferRange = sizeof(FrameUbo);
        BindGroupDesc fgd;
        fgd.layout = frameLayout;
        fgd.entries = Span<const BindGroupEntry>(&fe, 1);
        frameGroup[i] = dev->createBindGroup(fgd);
        BindGroupEntry oe;
        oe.binding = 0;
        oe.buffer = ubo[i];
        oe.bufferOffset = frameUboStride; // base; dynamic offset cong them
        oe.bufferRange = sizeof(ObjectUbo);
        BindGroupDesc ogd;
        ogd.layout = objectLayout;
        ogd.entries = Span<const BindGroupEntry>(&oe, 1);
        objectGroup[i] = dev->createBindGroup(ogd);
    }

    const VertexBinding bindings[] = {{static_cast<u32>(sizeof(Vertex)), false}};
    const VertexAttribute attrs[] = {{0, 0, Format::RG32_FLOAT, 0}, {1, 0, Format::RGBA8_UNORM, 8}};
    const BindGroupLayoutHandle layouts[] = {frameLayout, emptyLayout, emptyLayout, objectLayout};
    ColorTargetState ct;
    ct.format = caps.swapchainFormat;
    RenderPipelineDesc pd;
    pd.vertex = vs;
    pd.fragment = fs;
    pd.vertexBindings = Span<const VertexBinding>(bindings, 1);
    pd.vertexAttributes = Span<const VertexAttribute>(attrs, 2);
    pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(layouts, 4);
    pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
    pd.depthStencil.format = Format::Undefined;
    pd.depthStencil.depthTest = false;
    pd.depthStencil.depthWrite = false;
    pd.cullMode = CullMode::None;
    pd.debugName = "triangle_pso";
    PipelineHandle pso = dev->createRenderPipeline(pd);
    if (!pso.isValid()) {
        TE_LOG_ERROR("sample", "Khong tao duoc pipeline");
        return 1;
    }

    // --- loop ---
    FrameClock clock;
    clock.start();
    Stopwatch titleSw;
    u32 framesSinceTitle = 0;
    u32 frameSlot = 0;
    while (window.pollEvents()) {
        clock.tick();
        if (window.input().resized) {
            dev->resize(window.pixelWidth(), window.pixelHeight());
        }
        if (window.input().minimized || !dev->beginFrame()) {
            platform::sleepMs(10);
            continue;
        }
        const f32 t = static_cast<f32>(clock.elapsed);
        const f32 aspect = static_cast<f32>(window.pixelWidth()) / static_cast<f32>(window.pixelHeight() ? window.pixelHeight() : 1);

        // Ghi UBO cua slot nay
        u8* mapped = static_cast<u8*>(dev->mapBuffer(ubo[frameSlot]));
        FrameUbo fu;
        fu.viewProj = float4x4::orthographic(-aspect, aspect, -1.0f, 1.0f, -1.0f, 1.0f);
        fu.timeParams = float4(t, 0, 0, 0);
        std::memcpy(mapped, &fu, sizeof(fu));
        for (u32 i = 0; i < kObjects; ++i) {
            ObjectUbo ou;
            const f32 angle = t * (0.6f + 0.3f * static_cast<f32>(i)) + static_cast<f32>(i) * 2.0944f;
            const float3 pos{0.9f * aspect * 0.6f * te::cos(angle), 0.5f * te::sin(angle), 0.0f};
            ou.model = float4x4::trs(pos, quat::fromAxisAngle(float3::unitZ(), angle * 1.5f), float3(0.35f));
            std::memcpy(mapped + frameUboStride + static_cast<usize>(i) * objectUboStride, &ou, sizeof(ou));
        }
        dev->unmapBuffer(ubo[frameSlot]);

        CommandList* cmd = dev->beginCommandList();
        ColorAttachment ca;
        ca.texture = dev->swapchainTexture();
        ca.load = LoadOp::Clear;
        ca.store = StoreOp::Store;
        ca.clear.color[0] = 0.06f;
        ca.clear.color[1] = 0.07f;
        ca.clear.color[2] = 0.10f;
        RenderPassDesc rp;
        rp.colors = Span<const ColorAttachment>(&ca, 1);
        rp.width = window.pixelWidth();
        rp.height = window.pixelHeight();
        rp.debugName = "main";
        cmd->pushDebugGroup("triangle");
        cmd->beginRenderPass(rp);
        cmd->setViewport(0, 0, static_cast<f32>(rp.width), static_cast<f32>(rp.height));
        cmd->setScissor(0, 0, rp.width, rp.height);
        cmd->setPipeline(pso);
        cmd->setBindGroup(0, frameGroup[frameSlot]);
        cmd->setVertexBuffer(0, vb);
        for (u32 i = 0; i < kObjects; ++i) {
            const u32 dyn = i * objectUboStride;
            cmd->setBindGroup(3, objectGroup[frameSlot], Span<const u32>(&dyn, 1));
            cmd->draw(3);
        }
        cmd->endRenderPass();
        cmd->popDebugGroup();
        CommandList* lists[] = {cmd};
        dev->submit(Span<CommandList* const>(lists, 1));
        dev->endFrame();
        frameSlot = (frameSlot + 1) % 2;

        ++framesSinceTitle;
        if (titleSw.elapsedMs() > 500.0) {
            char title[128];
            std::snprintf(title, sizeof(title), "TEngine 01_triangle | %.1f fps | %u draw | %s",
                          static_cast<double>(framesSinceTitle) / (titleSw.elapsedMs() / 1000.0), dev->stats().drawCalls,
                          caps.gpuName);
            window.setTitle(title);
            titleSw.reset();
            framesSinceTitle = 0;
        }
        if (maxFrames && clock.frameIndex >= maxFrames) {
            break;
        }
    }

    dev->waitIdle();
    for (u32 i = 0; i < 2; ++i) {
        dev->destroyBindGroup(frameGroup[i]);
        dev->destroyBindGroup(objectGroup[i]);
        dev->destroyBuffer(ubo[i]);
    }
    dev->destroyPipeline(pso);
    dev->destroyBindGroupLayout(frameLayout);
    dev->destroyBindGroupLayout(emptyLayout);
    dev->destroyBindGroupLayout(objectLayout);
    dev->destroyShader(vs);
    dev->destroyShader(fs);
    dev->destroyBuffer(vb);
    destroyDevice(dev);
    TE_LOG_INFO("sample", "done: %llu frame", static_cast<unsigned long long>(clock.frameIndex));
    return 0;
}
