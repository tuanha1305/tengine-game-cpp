// DebugDraw: ve chu + hinh chu nhat 2D va duong 3D vao texture offscreen tren device headless (Vulkan), doc lai pixel.
#include <te/renderer/debug_draw.h>
#include <te/rhi/rhi.h>

#include <doctest/doctest.h>

using namespace te;
using namespace te::rhi;
using namespace te::renderer;

TEST_CASE("renderer debug draw: chu + hinh 2D/3D offscreen") {
    DeviceDesc dd;
    dd.backend = Backend::Vulkan;
    dd.width = dd.height = 128;
    if (!isBackendCompiled(Backend::Vulkan)) {
        MESSAGE("bo qua: khong co backend Vulkan");
        return;
    }
    Device* dev = createDevice(dd);
    if (!dev) {
        MESSAGE("bo qua: khong tao duoc device Vulkan headless (khong co GPU?)");
        return;
    }
    TextureDesc td;
    td.format = dev->caps().swapchainFormat; // pipeline DebugDraw khop format swapchain
    if (td.format == Format::Undefined) td.format = Format::BGRA8_UNORM;
    td.width = td.height = 128;
    td.usage = TextureUsage::RenderTarget | TextureUsage::TransferSrc;
    td.debugName = "debug_rt";
    const TextureHandle rt = dev->createTexture(td);
    REQUIRE(rt.isValid());

    DebugDraw dbg;
    REQUIRE(dbg.init(dev, 2, 4096));
    CHECK(DebugDraw::textWidth("ABC", 1.0f) > 10.0f);
    CHECK(DebugDraw::textWidth("ABC", 2.0f) == doctest::Approx(DebugDraw::textWidth("ABC", 1.0f) * 2.0f));

    REQUIRE(dev->beginFrame());
    { // xoa nen den
        CommandList* cmd = dev->beginCommandList();
        ColorAttachment ca;
        ca.texture = rt;
        ca.load = LoadOp::Clear;
        ca.clear.color[0] = ca.clear.color[1] = ca.clear.color[2] = 0.0f;
        ca.clear.color[3] = 1.0f;
        RenderPassDesc rp;
        rp.colors = Span<const ColorAttachment>(&ca, 1);
        rp.width = rp.height = 128;
        cmd->beginRenderPass(rp);
        cmd->endRenderPass();
        CommandList* lists[] = {cmd};
        dev->submit(Span<CommandList* const>(lists, 1));
    }
    // 2D: hinh chu nhat do (8..40, 8..24); chu trang lon o (8, 64); 3D: duong xanh ngang qua tam nhin
    dbg.rect(8.0f, 8.0f, 32.0f, 16.0f, DebugDraw::rgba(255, 0, 0));
    dbg.text(8.0f, 64.0f, 3.0f, DebugDraw::rgba(255, 255, 255), "HELLO");
    SceneCamera cam;
    cam.position = float3(0.0f, 0.0f, 5.0f);
    cam.view = float4x4::lookAt(cam.position, float3(0.0f), float3::unitY());
    cam.proj = float4x4::perspectiveReverseZInfinite(radians(60.0f), 1.0f, 0.1f);
    dbg.line(float3(-10.0f, 0.0f, 0.0f), float3(10.0f, 0.0f, 0.0f), DebugDraw::rgba(0, 255, 0));
    SceneRenderTarget srt;
    srt.color = rt;
    srt.width = srt.height = 128;
    srt.preRotation = float4x4::identity();
    dbg.render(srt, cam);
    CHECK(dbg.stats().draws == 2);
    CHECK(dbg.stats().lineVertices == 2);
    CHECK(dbg.stats().vertices > 2);

    Vector<u8> px(systemAllocator(), MemTag::Renderer);
    u32 w = 0, h = 0;
    REQUIRE(dev->readbackTexture(rt, px, w, h));
    REQUIRE(w == 128);
    REQUIRE(h == 128);
    auto at = [&](u32 x, u32 y, u32 c) { return px[(static_cast<usize>(y) * w + x) * 4 + c]; };
    // hinh chu nhat do
    CHECK(at(20, 16, 0) > 200);
    CHECK(at(20, 16, 1) < 40);
    // goc phai tren con nen den
    CHECK(at(120, 4, 0) < 20);
    CHECK(at(120, 4, 1) < 20);
    // chu trang: co pixel trang trong vung (8..100, 64..100)
    u32 whiteCount = 0;
    for (u32 y = 64; y < 100; ++y) {
        for (u32 x = 8; x < 100; ++x) {
            if (at(x, y, 0) > 200 && at(x, y, 1) > 200 && at(x, y, 2) > 200) ++whiteCount;
        }
    }
    CHECK(whiteCount > 20);
    // duong 3D xanh: hang giua man hinh (y = 64) co pixel xanh
    u32 greenCount = 0;
    for (u32 x = 0; x < 128; ++x) {
        for (u32 y = 62; y < 67; ++y) {
            if (at(x, y, 1) > 200 && at(x, y, 0) < 60) ++greenCount;
        }
    }
    CHECK(greenCount > 32);
    dev->endFrame();
    dev->waitIdle();
    dbg.shutdown();
    dev->destroyTexture(rt);
    destroyDevice(dev);
}
