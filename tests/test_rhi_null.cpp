#include <doctest/doctest.h>
#include <te/rhi/rhi.h>

using namespace te;
using namespace te::rhi;

TEST_CASE("rhi null: resource lifetime & stats") {
    DeviceDesc dd;
    dd.backend = Backend::Null;
    Device* dev = createDevice(dd);
    REQUIRE(dev);
    CHECK(dev->caps().backend == Backend::Null);
    CHECK(isBackendCompiled(Backend::Null));

    const u32 texBefore = dev->stats().textures; // swapchain
    BufferDesc bd;
    bd.size = 1024;
    bd.usage = BufferUsage::Vertex | BufferUsage::TransferDst;
    bd.memory = MemoryUsage::CpuToGpu;
    const u8 init[4] = {1, 2, 3, 4};
    BufferHandle buf = dev->createBuffer(bd, Span<const u8>(init, 4));
    REQUIRE(buf.isValid());
    CHECK(dev->stats().buffers == 1);
    CHECK(dev->stats().bufferBytes == 1024);
    u8* mapped = static_cast<u8*>(dev->mapBuffer(buf));
    REQUIRE(mapped);
    CHECK(mapped[2] == 3);
    dev->unmapBuffer(buf);

    TextureDesc td;
    td.width = td.height = 1024;
    td.mipLevels = 11;
    td.format = Format::ASTC_6x6_SRGB;
    TextureHandle tex = dev->createTexture(td);
    REQUIRE(tex.isValid());
    CHECK(dev->stats().textures == texBefore + 1);
    // 1024^2 ASTC6x6 ~ 466 KB, + mips ~ x1.33
    CHECK(dev->stats().textureBytes > 500'000);
    CHECK(dev->stats().textureBytes < 5'000'000);

    dev->destroyTexture(tex);
    dev->destroyBuffer(buf);
    CHECK(dev->stats().buffers == 0);
    CHECK(dev->stats().textures == texBefore);
    CHECK(dev->stats().bufferBytes == 0);
    dev->destroyBuffer(buf); // handle cu: no-op an toan
    destroyDevice(dev);
}

TEST_CASE("rhi null: frame & draw stats") {
    DeviceDesc dd;
    dd.backend = Backend::Null;
    Device* dev = createDevice(dd);
    REQUIRE(dev);
    const u8 blob[4] = {0, 0, 0, 0};
    ShaderDesc sd;
    sd.stage = ShaderStage::Vertex;
    sd.bytecode = Span<const u8>(blob, 4);
    ShaderHandle vs = dev->createShader(sd);
    RenderPipelineDesc pd;
    pd.vertex = vs;
    ColorTargetState ct;
    pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
    PipelineHandle pso = dev->createRenderPipeline(pd);
    REQUIRE(pso.isValid());

    REQUIRE(dev->beginFrame());
    CommandList* cmd = dev->beginCommandList();
    ColorAttachment ca;
    ca.texture = dev->swapchainTexture();
    RenderPassDesc rp;
    rp.colors = Span<const ColorAttachment>(&ca, 1);
    cmd->beginRenderPass(rp);
    cmd->setPipeline(pso);
    cmd->draw(3);
    cmd->drawIndexed(6, 10);
    cmd->endRenderPass();
    CommandList* lists[] = {cmd};
    dev->submit(Span<CommandList* const>(lists, 1));
    dev->endFrame();
    CHECK(dev->stats().drawCalls == 2);
    CHECK(dev->stats().renderPasses == 1);
    REQUIRE(dev->beginFrame());
    CHECK(dev->stats().drawCalls == 0);
    dev->endFrame();

    dev->destroyPipeline(pso);
    dev->destroyShader(vs);
    destroyDevice(dev);
}
