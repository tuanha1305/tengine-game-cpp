// Golden test cho backend GPU that (Vulkan, Metal): device headless, ve tam giac vao texture offscreen,
// doc ve CPU va kiem tra pixel. Khong co GPU (CI Windows) -> bo qua, khong fail.
// Tam giac NDC (-1,-1) (1,-1) (-1,1) -> nua duoi-trai anh (Y clip len tren, hang 0 cua anh o tren).
#include <doctest/doctest.h>
#include <te/rhi/rhi.h>

#include "compiled/test_solid_frag.msl.h"
#include "compiled/test_solid_frag.spv.h"
#include "compiled/test_solid_vert.msl.h"
#include "compiled/test_solid_vert.spv.h"

#include <cstring>

using namespace te;
using namespace te::rhi;

namespace {

struct Vtx {
    f32 x, y;
    f32 r, g, b, a;
};

Span<const u8> blobFor(Backend b, Span<const u8> spv, Span<const u8> msl) { return b == Backend::Metal ? msl : spv; }

void runGolden(Backend backend) {
    DeviceDesc dd;
    dd.backend = backend;
    dd.width = 64;
    dd.height = 64;
    Device* dev = createDevice(dd); // khong surface -> headless
    if (!dev) {
        MESSAGE("bo qua golden test: khong tao duoc device ", backendName(backend), " (khong co GPU?)");
        return;
    }
    INFO("backend ", doctest::String(backendName(backend)), " GPU ", doctest::String(dev->caps().gpuName));

    const Vtx verts[3] = {{-1, -1, 1, 0, 0, 1}, {1, -1, 1, 0, 0, 1}, {-1, 1, 1, 0, 0, 1}};
    BufferDesc vbd;
    vbd.size = sizeof(verts);
    vbd.usage = BufferUsage::Vertex | BufferUsage::TransferDst;
    BufferHandle vb = dev->createBuffer(vbd, Span<const u8>(reinterpret_cast<const u8*>(verts), sizeof(verts)));
    REQUIRE(vb.isValid());

    TextureDesc td;
    td.format = Format::RGBA8_UNORM;
    td.width = td.height = 64;
    td.usage = TextureUsage::RenderTarget | TextureUsage::TransferSrc;
    td.debugName = "golden_rt";
    TextureHandle rt = dev->createTexture(td);
    REQUIRE(rt.isValid());

    ShaderDesc vsd;
    vsd.stage = ShaderStage::Vertex;
    vsd.bytecode = blobFor(backend, Span<const u8>(k_test_solid_vert_spv, k_test_solid_vert_spv_size),
                           Span<const u8>(k_test_solid_vert_msl, k_test_solid_vert_msl_size));
    vsd.debugName = "test_solid.vert";
    ShaderDesc fsd;
    fsd.stage = ShaderStage::Fragment;
    fsd.bytecode = blobFor(backend, Span<const u8>(k_test_solid_frag_spv, k_test_solid_frag_spv_size),
                           Span<const u8>(k_test_solid_frag_msl, k_test_solid_frag_msl_size));
    fsd.debugName = "test_solid.frag";
    ShaderHandle vs = dev->createShader(vsd);
    ShaderHandle fs = dev->createShader(fsd);
    REQUIRE(vs.isValid());
    REQUIRE(fs.isValid());

    const VertexBinding bindings[] = {{static_cast<u32>(sizeof(Vtx)), false}};
    const VertexAttribute attrs[] = {{0, 0, Format::RG32_FLOAT, 0}, {1, 0, Format::RGBA32_FLOAT, 8}};
    ColorTargetState ct;
    ct.format = Format::RGBA8_UNORM;
    RenderPipelineDesc pd;
    pd.vertex = vs;
    pd.fragment = fs;
    pd.vertexBindings = Span<const VertexBinding>(bindings, 1);
    pd.vertexAttributes = Span<const VertexAttribute>(attrs, 2);
    pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
    pd.cullMode = CullMode::None;
    pd.debugName = "golden_pso";
    PipelineHandle pso = dev->createRenderPipeline(pd);
    REQUIRE(pso.isValid());

    REQUIRE(dev->beginFrame());
    CommandList* cmd = dev->beginCommandList();
    ColorAttachment ca;
    ca.texture = rt;
    ca.load = LoadOp::Clear;
    ca.store = StoreOp::Store;
    ca.clear.color[0] = 0.0f;
    ca.clear.color[1] = 0.0f;
    ca.clear.color[2] = 1.0f;
    ca.clear.color[3] = 1.0f;
    RenderPassDesc rp;
    rp.colors = Span<const ColorAttachment>(&ca, 1);
    rp.width = rp.height = 64;
    cmd->beginRenderPass(rp);
    cmd->setPipeline(pso);
    cmd->setVertexBuffer(0, vb);
    cmd->draw(3);
    cmd->endRenderPass();
    CommandList* lists[] = {cmd};
    dev->submit(Span<CommandList* const>(lists, 1));
    CHECK(dev->stats().drawCalls == 1);

    Vector<u8> px(systemAllocator(), MemTag::Game);
    u32 w = 0, h = 0;
    REQUIRE(dev->readbackTexture(rt, px, w, h));
    dev->endFrame();
    REQUIRE(w == 64);
    REQUIRE(h == 64);
    REQUIRE(px.size() == 64u * 64u * 4u);
    auto pixel = [&](u32 x, u32 y) { return &px[(static_cast<usize>(y) * w + x) * 4]; };
    const u8* bl = pixel(8, 56);  // duoi-trai: trong tam giac -> do
    const u8* tr = pixel(56, 8);  // tren-phai: ngoai -> xanh (clear)


    CHECK(bl[0] > 200);
    CHECK(bl[1] < 40);
    CHECK(bl[2] < 40);
    CHECK(tr[0] < 40);
    CHECK(tr[2] > 200);
    CHECK(bl[3] == 255);

    dev->destroyPipeline(pso);
    dev->destroyShader(vs);
    dev->destroyShader(fs);
    dev->destroyTexture(rt);
    dev->destroyBuffer(vb);
    destroyDevice(dev);
}

} // namespace

TEST_CASE("rhi golden: tam giac offscreen tren backend GPU") {
    bool any = false;
    const Backend backends[] = {Backend::Metal, Backend::Vulkan};
    for (Backend b : backends) {
        if (isBackendCompiled(b)) {
            any = true;
            SUBCASE(backendName(b)) { runGolden(b); }
        }
    }
    if (!any) {
        MESSAGE("khong co backend GPU nao duoc compile");
    }
}
