// Test ScreenBlit (render scale): ve mau do vao texture nguon 32x32 (format swapchain), ScreenBlit phong len RT 64x64,
// doc lai -> 4 goc + tam phai do. Headless Vulkan/Metal/GLES3 nhu golden test; bo qua neu khong co GPU.
#include <doctest/doctest.h>
#include <te/core/cvar.h>
#include <te/core/math/mat.h>
#include <te/renderer/upscale.h>
#include <te/rhi/rhi.h>
#if defined(TE_HAS_WINDOW)
#include <te/platform/window.h>
#endif

using namespace te;
using namespace te::rhi;

namespace {

void runBlit(Backend backend, const float4x4& preRotation, bool rotated) {
    DeviceDesc dd;
    dd.backend = backend;
    dd.width = 64;
    dd.height = 64;
#if defined(TE_HAS_WINDOW)
    platform::Window glWindow;
    if (backend == Backend::Gles3) {
        platform::WindowDesc wd;
        wd.title = "blit";
        wd.width = wd.height = 64;
        wd.vulkan = false;
        wd.gles = true;
        wd.hidden = true;
        if (!glWindow.create(wd) || !glWindow.createGlContext()) {
            MESSAGE("bo qua test blit gles3: khong tao duoc context ES 3.0");
            return;
        }
        dd.glGetProcAddress = &platform::Window::glGetProcAddress;
    }
#else
    if (backend == Backend::Gles3) {
        MESSAGE("bo qua test blit gles3: khong co host cua so");
        return;
    }
#endif
    Device* dev = createDevice(dd);
    if (!dev) {
        MESSAGE("bo qua test blit: khong tao duoc device ", backendName(backend));
        return;
    }
    INFO("backend ", doctest::String(backendName(backend)), " GPU ", doctest::String(dev->caps().gpuName));

    renderer::ScreenBlit blit;
    REQUIRE(blit.init(dev));

    // Nguon 32x32 clear do -> dich 64x64 phai do khap noi (4 goc + tam), ke ca khi quad xoay 90 do.
    TextureDesc sd;
    sd.format = dev->caps().swapchainFormat;
    sd.width = sd.height = 32;
    sd.usage = TextureUsage::RenderTarget | TextureUsage::Sampled;
    TextureHandle src = dev->createTexture(sd);
    REQUIRE(src.isValid());
    TextureDesc td;
    td.format = dev->caps().swapchainFormat;
    td.width = td.height = 64;
    td.usage = TextureUsage::RenderTarget | TextureUsage::TransferSrc;
    TextureHandle dst = dev->createTexture(td);
    REQUIRE(dst.isValid());

    REQUIRE(dev->beginFrame());
    CommandList* cmd = dev->beginCommandList();
    {
        ColorAttachment ca;
        ca.texture = src;
        ca.load = LoadOp::Clear;
        ca.store = StoreOp::Store;
        ca.clear.color[0] = 1.0f;
        ca.clear.color[1] = 0.0f;
        ca.clear.color[2] = 0.0f;
        ca.clear.color[3] = 1.0f;
        RenderPassDesc rp;
        rp.colors = Span<const ColorAttachment>(&ca, 1);
        rp.width = rp.height = 32;
        cmd->beginRenderPass(rp);
        cmd->endRenderPass();
    }
    blit.render(cmd, src, dst, 64, 64, preRotation);
    CommandList* lists[] = {cmd};
    dev->submit(Span<CommandList* const>(lists, 1));
    CHECK(dev->stats().drawCalls == 1);

    Vector<u8> px(systemAllocator(), MemTag::Game);
    u32 w = 0, h = 0;
    REQUIRE(dev->readbackTexture(dst, px, w, h));
    dev->endFrame();
    REQUIRE(w == 64);
    REQUIRE(h == 64);
    REQUIRE(px.size() == 64u * 64u * 4u);
    const u32 pts[5][2] = {{1, 1}, {62, 1}, {1, 62}, {62, 62}, {32, 32}};
    for (const auto& pt : pts) {
        const u8* p = &px[(static_cast<usize>(pt[1]) * w + pt[0]) * 4];
        INFO("pixel ", pt[0], ",", pt[1], (rotated ? " (xoay 90)" : ""));
        CHECK(p[0] > 240);
        CHECK(p[1] < 16);
        CHECK(p[2] < 16);
    }

    dev->waitIdle();
    blit.shutdown();
    dev->destroyTexture(src);
    dev->destroyTexture(dst);
    destroyDevice(dev);
}

} // namespace

TEST_CASE("renderer: render scale (CVar r.renderScale + ScreenBlit::scaled)") {
    CVar* cv = CVarRegistry::find("r.renderScale");
    REQUIRE(cv != nullptr);
    const f32 saved = cv->asFloat();
    cv->setFromString("0.7");
    CHECK(renderer::ScreenBlit::renderScale() == doctest::Approx(0.7f));
    CHECK(renderer::ScreenBlit::scaled(2400, 0.7f) == 1680);
    CHECK(renderer::ScreenBlit::scaled(1080, 0.7f) == 756);
    CHECK(renderer::ScreenBlit::scaled(1, 0.5f) == 1); // toi thieu 1
    cv->setFromString("0.1");                           // kep duoi 0.5
    CHECK(renderer::ScreenBlit::renderScale() == doctest::Approx(0.5f));
    cv->setFromString("3");                             // kep tren 1
    CHECK(renderer::ScreenBlit::renderScale() == doctest::Approx(1.0f));
    CHECK(renderer::ScreenBlit::scaled(2400, 1.0f) == 2400);
    // r.renderMaxPixels: kep them theo so pixel man hinh (Low 921600 tren 2400x1080 -> ~0.596; man nho hon khong doi)
    CVar* cvPx = CVarRegistry::find("r.renderMaxPixels");
    REQUIRE(cvPx != nullptr);
    const i32 savedPx = cvPx->asInt();
    cv->setFromString("0.7");
    cvPx->setInt(921600);
    CHECK(renderer::ScreenBlit::renderScale(2400, 1080) == doctest::Approx(0.5963f).epsilon(0.01));
    CHECK(renderer::ScreenBlit::renderScale(1280, 720) == doctest::Approx(0.7f));
    cvPx->setInt(100);
    CHECK(renderer::ScreenBlit::renderScale(2400, 1080) == doctest::Approx(0.5f)); // khong duoi 0.5
    cvPx->setInt(0);
    CHECK(renderer::ScreenBlit::renderScale(2400, 1080) == doctest::Approx(0.7f));
    cvPx->setInt(savedPx);
    cv->setFloat(saved);
}

TEST_CASE("renderer: ScreenBlit phong texture len RT tren backend GPU") {
    const Backend backends[] = {Backend::Metal, Backend::Vulkan, Backend::Gles3};
    for (Backend b : backends) {
        if (isBackendCompiled(b)) {
            SUBCASE(backendName(b)) {
                runBlit(b, float4x4::identity(), false);
                // Pre-rotation 90 do (Android Vulkan man hinh doc): quad xoay, mau van phu kin dich.
                runBlit(b, surfaceRotationMatrix(SurfaceTransform::Rotate90), true);
            }
        }
    }
}
