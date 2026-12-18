// te::ui: uib tu pak (fixture cooker --ui/--font), layout Yoga + dp, chu FreeType, binding, list ao hoa, su kien tap,
// ve offscreen Vulkan.
#include <te/platform/platform.h>
#include <te/resource/asset_views.h>
#include <te/resource/resource.h>
#include <te/rhi/rhi.h>
#include <te/ui/ui.h>

#include <doctest/doctest.h>

#include <cstdio>
#include <cstring>

using namespace te;
using namespace te::ui;

namespace {

bool groundPak(char* path, usize n) {
    std::snprintf(path, n, "%s/cooked_test/ground_spawns/ground.pak", TE_TEST_BINARY_DIR);
    if (!platform::fileExists(path)) {
        MESSAGE("bo qua: chua co ", path, " (chay ctest te_cooker_ground_spawns truoc)");
        return false;
    }
    return true;
}

struct Fixture {
    resource::ResourceSystem res;
    UiSystem ui;
    ScreenHandle screen;
    bool ok = false;
    Fixture(rhi::Device* dev, f32 dp = 0.0f) {
        char path[512];
        if (!groundPak(path, sizeof(path))) return;
        resource::ResourceConfig rc;
        REQUIRE(res.init(rc));
        REQUIRE(res.mountPak(path) >= 0);
        UiConfig cfg;
        cfg.dpScale = dp;
        REQUIRE(ui.init(dev, &res, cfg));
        REQUIRE(ui.loadFontAsset("fonts/default").isValid());
        screen = ui.openAsset("ui/test");
        REQUIRE(screen.isValid());
        ok = true;
    }
    ~Fixture() {
        ui.shutdown();
        if (res.isInitialized()) res.shutdown();
    }
};

} // namespace

TEST_CASE("ui: uib + font tu ground.pak (fixture cooker --ui --font)") {
    char path[512];
    if (!groundPak(path, sizeof(path))) return;
    resource::ResourceSystem res;
    resource::ResourceConfig rc;
    REQUIRE(res.init(rc));
    REQUIRE(res.mountPak(path) >= 0);
    Vector<u8> blob;
    REQUIRE(res.loadBlob(resource::makeAssetId("ui/test"), blob, resource::AssetType::UiLayout));
    const resource::UiLayoutView v = resource::UiLayoutView::parse(blob.span());
    REQUIRE(v.valid());
    CHECK(std::strcmp(v.name(), "test") == 0);
    CHECK(v.nodes().size() == 15);
    CHECK(v.bindings().size() == 5);
    const Span<const resource::UiNodeData> n = v.nodes();
    CHECK(n[0].parent == resource::kUiNoNode); // Screen -> Panel 100%
    CHECK(n[0].width.unit == resource::UiUnit_Percent);
    CHECK(n[2].backgroundColor == 0xFF0000FFu); // #FF0000 -> RGBA8 (R byte thap, A = 255)
    CHECK(n[2].width.value == 50.0f);
    // Button: hit test + chu "Di" (@str/go) can giua; List: template + ao hoa
    u32 buttons = 0, lists = 0, templates = 0;
    for (const resource::UiNodeData& d : n) {
        if (d.type == static_cast<u8>(resource::UiNodeType::Button)) {
            ++buttons;
            CHECK((d.flags & resource::UiNodeFlag_HitTest) != 0);
            CHECK(std::strcmp(v.string(d.textOffset), "Di") == 0);
            CHECK(std::strcmp(v.string(d.onTapOffset), "OnGo") == 0);
        }
        if (d.type == static_cast<u8>(resource::UiNodeType::List)) {
            ++lists;
            CHECK(d.templateNode != resource::kUiNoNode);
            CHECK((n[d.templateNode].flags & resource::UiNodeFlag_Template) != 0);
            CHECK(n[d.templateNode].height.value == 40.0f);
        }
        if (d.flags & resource::UiNodeFlag_Template) ++templates;
    }
    CHECK(buttons == 1);
    CHECK(lists == 1);
    CHECK(templates == 1);
    u32 inputs = 0;
    for (const resource::UiNodeData& d : n) {
        if (d.type != static_cast<u8>(resource::UiNodeType::Input)) continue;
        ++inputs;
        CHECK((d.flags & resource::UiNodeFlag_HitTest) != 0);
        CHECK(std::strcmp(v.string(d.textOffset), "Di") == 0); // placeholder @str/go
        CHECK(std::strcmp(v.string(d.onTapOffset), "OnChat") == 0);
        CHECK(std::strcmp(v.string(d.onItemTapOffset), "OnTyping") == 0);
        CHECK(d.maxLength == 12);
    }
    CHECK(inputs == 1);
    // texture UI RGBA8 + font
    Vector<u8> tex;
    REQUIRE(res.loadBlob(resource::makeAssetId("ui/icon"), tex, resource::AssetType::Texture));
    const resource::TextureView tv = resource::TextureView::parse(tex.span());
    REQUIRE(tv.valid());
    CHECK(tv.header->width == 8);
    const bool rgba8 = tv.header->format == static_cast<u8>(rhi::Format::RGBA8_UNORM) || tv.header->format == static_cast<u8>(rhi::Format::RGBA8_SRGB);
    CHECK(rgba8);
    Vector<u8> font;
    REQUIRE(res.loadBlob(resource::makeAssetId("fonts/default"), font, resource::AssetType::Font));
    const resource::FontView fv = resource::FontView::parse(font.span());
    REQUIRE(fv.valid());
    CHECK(fv.data().size() > 100000);
    CHECK(std::strcmp(fv.name(), "NotoSans-Regular") == 0);
    res.shutdown();
}

TEST_CASE("ui: layout Yoga + dp scale + binding (headless)") {
    Fixture f(nullptr);
    if (!f.ok) return;
    UiSystem& ui = f.ui;
    ui.update(0.0f, 1280, 720);
    CHECK(ui.dpScale() == doctest::Approx(1.0f));
    const u32 left = ui.find(f.screen, "left"), right = ui.find(f.screen, "right"), title = ui.find(f.screen, "title");
    REQUIRE(left != kUiNoWidget);
    REQUIRE(right != kUiNoWidget);
    REQUIRE(title != kUiNoWidget);
    UiRect r;
    REQUIRE(ui.widgetRect(f.screen, left, r));
    CHECK(r.x == doctest::Approx(0.0f));
    CHECK(r.w == doctest::Approx(640.0f));
    CHECK(r.h == doctest::Approx(720.0f));
    REQUIRE(ui.widgetRect(f.screen, right, r));
    CHECK(r.x == doctest::Approx(640.0f));
    CHECK(r.w == doctest::Approx(640.0f));
    // chu: binding hud.info -> title; rect theo do chu (padding 10 cua cot)
    CHECK(std::strcmp(ui.widgetText(f.screen, title), "") == 0);
    CHECK(ui.set(f.screen, "hud.info", "Xin chào TEngine"));
    CHECK(std::strcmp(ui.widgetText(f.screen, title), "Xin chào TEngine") == 0);
    ui.update(0.0f, 1280, 720);
    REQUIRE(ui.widgetRect(f.screen, title, r));
    CHECK(r.x == doctest::Approx(650.0f));
    CHECK(r.y == doctest::Approx(10.0f));
    CHECK(r.h > 18.0f);
    CHECK(r.w > 100.0f);
    const f32 titleW = r.w;
    // visible binding (mac dinh hien) -> an -> hien
    const u32 status = ui.find(f.screen, "status");
    REQUIRE(status != kUiNoWidget);
    REQUIRE(ui.widgetRect(f.screen, status, r));
    CHECK(r.w > 0.0f);
    CHECK(ui.set(f.screen, "hud.showStatus", false));
    ui.update(0.0f, 1280, 720);
    REQUIRE(ui.widgetRect(f.screen, status, r));
    CHECK(r.w == doctest::Approx(0.0f));
    CHECK(ui.set(f.screen, "hud.showStatus", true));
    ui.update(0.0f, 1280, 720);
    REQUIRE(ui.widgetRect(f.screen, status, r));
    CHECK(r.w > 0.0f);
    // so -> chuoi
    CHECK(ui.set(f.screen, "hud.info", 42.0));
    CHECK(std::strcmp(ui.widgetText(f.screen, title), "42") == 0);
    // 1920x1080: dp 1.5 -> rect x1.5, chu to theo
    ui.set(f.screen, "hud.info", "Xin chào TEngine");
    ui.update(0.0f, 1920, 1080);
    CHECK(ui.dpScale() == doctest::Approx(1.5f));
    REQUIRE(ui.widgetRect(f.screen, left, r));
    CHECK(r.w == doctest::Approx(960.0f));
    REQUIRE(ui.widgetRect(f.screen, title, r));
    CHECK(r.x == doctest::Approx(975.0f));
    CHECK(r.w == doctest::Approx(titleW * 1.5f).epsilon(0.08));
    CHECK(ui.stats().widgets >= 14);
}

TEST_CASE("ui: chu FreeType: do, xuong dong, tieng Viet") {
    Fixture f(nullptr, 1.0f);
    if (!f.ok) return;
    UiSystem& ui = f.ui;
    u32 lines = 0;
    f32 h = 0.0f;
    const f32 w1 = ui.measureText("Xin chào", 20.0f, -1.0f, lines, &h);
    CHECK(lines == 1);
    CHECK(w1 > 60.0f);
    CHECK(h > 20.0f);
    const f32 w2 = ui.measureText("Xin chào thế giới tiên hiệp", 20.0f, -1.0f, lines);
    CHECK(w2 > w1 * 2.0f);
    // xuong dong theo khoang trang
    const f32 w3 = ui.measureText("Xin chào thế giới tiên hiệp", 20.0f, w2 * 0.5f + 1.0f, lines, &h);
    CHECK(lines >= 2);
    CHECK(w3 <= w2 * 0.5f + 1.0f);
    CHECK(h >= 2.0f * 20.0f);
    // CJK ngat theo tung ky tu (font khong co CJK -> glyph '?' nhung quy tac ngat van ap dung)
    const f32 w8 = ui.measureText("天龙八部天龙八部", 20.0f, -1.0f, lines);
    ui.measureText("天龙八部天龙八部", 20.0f, w8 * 0.5f + 1.0f, lines);
    CHECK(lines >= 2);
    // chu rong gap doi khi size gap doi
    const f32 w4 = ui.measureText("Xin chào", 40.0f, -1.0f, lines);
    CHECK(w4 == doctest::Approx(w1 * 2.0f).epsilon(0.1));
    CHECK(ui.measureText("", 20.0f, -1.0f, lines) == 0.0f);
    CHECK(lines == 1);
}

TEST_CASE("ui: list ao hoa + su kien tap") {
    Fixture f(nullptr, 1.0f);
    if (!f.ok) return;
    UiSystem& ui = f.ui;
    ui.update(0.0f, 1280, 720);
    const u32 list = ui.find(f.screen, "list"), btn = ui.find(f.screen, "btn");
    REQUIRE(list != kUiNoWidget);
    REQUIRE(btn != kUiNoWidget);
    // 1000 item, chi tao hang nhin thay (+1)
    char names[1000][12], dists[1000][8];
    UiField fields[1000][2];
    UiItem items[1000];
    for (u32 i = 0; i < 1000; ++i) {
        std::snprintf(names[i], sizeof(names[i]), "npc %u", i);
        std::snprintf(dists[i], sizeof(dists[i]), "%u m", i * 3);
        fields[i][0] = UiField{"name", names[i]};
        fields[i][1] = UiField{"dist", dists[i]};
        items[i].fields = Span<const UiField>(fields[i], 2);
    }
    CHECK_FALSE(ui.setItems(f.screen, "khong.co", Span<const UiItem>(items, 1000)));
    REQUIRE(ui.setItems(f.screen, "npc.items", Span<const UiItem>(items, 1000)));
    ui.update(0.0f, 1280, 720);
    UiRect lr;
    REQUIRE(ui.widgetRect(f.screen, list, lr));
    CHECK(lr.h > 400.0f);
    const u32 rows = ui.listRowCount(f.screen, list);
    const u32 fit = static_cast<u32>(lr.h / 44.0f) + 2; // 40 + spacing 4
    CHECK(rows > 5);
    CHECK(rows <= fit);
    CHECK(ui.listFirstItem(f.screen, list) == 0);
    CHECK(ui.stats().widgets < 14 + 4 * 40); // khong tao 1000 x 4 widget
    // cuon 10 hang
    CHECK(ui.scrollList(f.screen, list, 440.0f));
    ui.update(0.0f, 1280, 720);
    CHECK(ui.listFirstItem(f.screen, list) == 10);
    CHECK(ui.listRowCount(f.screen, list) == rows);
    // tap hang thu 2 nhin thay (item 11): bam + nha trong list
    const f32 tx = lr.x + 20.0f, ty = lr.y + 44.0f + 10.0f;
    CHECK(ui.pointer(tx, ty, true));
    CHECK(ui.pointer(tx, ty, false));
    UiEvent e;
    REQUIRE(ui.pollEvent(e));
    CHECK(e.type == UiEventType::ItemTap);
    CHECK(e.index == 11);
    CHECK(std::strcmp(e.handler, "OnRow") == 0);
    CHECK(e.widget == list);
    CHECK_FALSE(ui.pollEvent(e));
    // keo trong list = cuon, khong tap
    ui.pointer(tx, ty, true);
    ui.pointer(tx, ty - 50.0f, true);
    ui.pointer(tx, ty - 88.0f, true);
    ui.pointer(tx, ty - 88.0f, false);
    CHECK_FALSE(ui.pollEvent(e));
    ui.update(0.0f, 1280, 720);
    CHECK(ui.listFirstItem(f.screen, list) == 12);
    // cuon banh xe nguoc lai
    ui.wheel(tx, ty, 2.0f);
    ui.update(0.0f, 1280, 720);
    CHECK(ui.listFirstItem(f.screen, list) == 10);
    // nut: tap -> OnGo; tap ngoai nut (panel) khong co su kien nhung UI van giu con tro
    UiRect br;
    REQUIRE(ui.widgetRect(f.screen, btn, br));
    CHECK(ui.pointer(br.x + 5.0f, br.y + 5.0f, true));
    CHECK(ui.pointer(br.x + 5.0f, br.y + 5.0f, false));
    REQUIRE(ui.pollEvent(e));
    CHECK(e.type == UiEventType::Tap);
    CHECK(std::strcmp(e.handler, "OnGo") == 0);
    CHECK(e.widget == btn);
    CHECK(ui.hitTest(100.0f, 100.0f)); // panel do ben trai
    CHECK(ui.pointer(100.0f, 100.0f, true));
    CHECK(ui.pointer(100.0f, 100.0f, false));
    CHECK_FALSE(ui.pollEvent(e));
    CHECK(ui.stats().events == 2);
    // doi item -> hang cap nhat (first giu)
    REQUIRE(ui.setItems(f.screen, "npc.items", Span<const UiItem>(items, 5)));
    ui.update(0.0f, 1280, 720);
    CHECK(ui.listRowCount(f.screen, list) == 5);
    CHECK(ui.listFirstItem(f.screen, list) == 0);
    ui.close(f.screen);
    CHECK_FALSE(ui.valid(f.screen));
    CHECK(ui.stats().screens == 0);
}

TEST_CASE("ui: o nhap Input: focus bang tap, go chu UTF-8, Backspace, maxLength, Enter -> Submit, Esc bo focus") {
    Fixture f(nullptr, 1.0f);
    if (!f.ok) return;
    UiSystem& ui = f.ui;
    ui.update(0.0f, 1280, 720);
    const u32 inp = ui.find(f.screen, "chat"), btn = ui.find(f.screen, "btn");
    REQUIRE(inp != kUiNoWidget);
    CHECK_FALSE(ui.focused());
    CHECK_FALSE(ui.textInput("abc")); // chua focus -> bo
    CHECK(std::strcmp(ui.widgetText(f.screen, inp), "") == 0); // gia tri rong (placeholder nam trong uib)
    UiRect r;
    REQUIRE(ui.widgetRect(f.screen, inp, r));
    CHECK(r.h == 32.0f);
    CHECK(ui.pointer(r.x + 5.0f, r.y + 5.0f, true));
    CHECK(ui.pointer(r.x + 5.0f, r.y + 5.0f, false));
    CHECK(ui.focused());
    UiEvent e;
    CHECK_FALSE(ui.pollEvent(e)); // tap vao o nhap = focus, khong phai Tap
    CHECK(ui.textInput("xin "));
    CHECK(ui.textInput("ch\xC3\xA0o\n")); // "chào" + xuong dong (bo)
    CHECK(std::strcmp(ui.focusedText(), "xin ch\xC3\xA0o") == 0);
    REQUIRE(ui.pollEvent(e));
    CHECK(e.type == UiEventType::Change);
    CHECK(std::strcmp(e.handler, "OnTyping") == 0);
    CHECK(std::strcmp(e.text, "xin ") == 0);
    REQUIRE(ui.pollEvent(e));
    CHECK(std::strcmp(e.text, "xin ch\xC3\xA0o") == 0);
    CHECK(ui.key(UiKey::Backspace)); // xoa 'o'
    CHECK(std::strcmp(ui.focusedText(), "xin ch\xC3\xA0") == 0);
    CHECK(ui.key(UiKey::Backspace)); // xoa ca 2 byte cua 'à'
    CHECK(std::strcmp(ui.focusedText(), "xin ch") == 0);
    REQUIRE(ui.pollEvent(e));
    REQUIRE(ui.pollEvent(e));
    CHECK(ui.textInput("abcdefghijklmnop")); // maxLength 12 byte -> cat
    CHECK(std::strlen(ui.focusedText()) == 12);
    REQUIRE(ui.pollEvent(e));
    CHECK(ui.key(UiKey::Enter));
    REQUIRE(ui.pollEvent(e));
    CHECK(e.type == UiEventType::Submit);
    CHECK(std::strcmp(e.handler, "OnChat") == 0);
    CHECK(std::strcmp(e.text, "xin chabcdef") == 0);
    CHECK(ui.focused()); // Enter giu focus (script tu xoa chu / bo focus)
    CHECK(ui.setInputText(f.screen, inp, ""));
    CHECK(std::strcmp(ui.widgetText(f.screen, inp), "") == 0);
    CHECK_FALSE(ui.pollEvent(e)); // dat gia tri khong phat Change
    CHECK(ui.key(UiKey::Escape));
    CHECK_FALSE(ui.focused());
    CHECK_FALSE(ui.key(UiKey::Enter));
    // tap nut: giu focus (nut "Gui" doc duoc chu); tap panel trong: bo focus
    CHECK(ui.focus(f.screen, inp));
    CHECK_FALSE(ui.focus(f.screen, btn)); // khong phai Input
    UiRect br;
    REQUIRE(ui.widgetRect(f.screen, btn, br));
    ui.pointer(br.x + 5.0f, br.y + 5.0f, true);
    ui.pointer(br.x + 5.0f, br.y + 5.0f, false);
    CHECK(ui.focused());
    REQUIRE(ui.pollEvent(e));
    CHECK(e.type == UiEventType::Tap);
    ui.pointer(100.0f, 100.0f, true);
    ui.pointer(100.0f, 100.0f, false);
    CHECK_FALSE(ui.focused());
    // dong man hinh -> het focus
    CHECK(ui.focus(f.screen, inp));
    ui.close(f.screen);
    CHECK_FALSE(ui.focused());
    CHECK(std::strcmp(ui.focusedText(), "") == 0);
}

TEST_CASE("ui: ve offscreen Vulkan (panel + chu + anh)") {
    using namespace rhi;
    DeviceDesc dd;
    dd.backend = Backend::Vulkan;
    dd.width = dd.height = 256;
    if (!isBackendCompiled(Backend::Vulkan)) {
        MESSAGE("bo qua: khong co backend Vulkan");
        return;
    }
    Device* dev = createDevice(dd);
    if (!dev) {
        MESSAGE("bo qua: khong tao duoc device Vulkan headless");
        return;
    }
    {
        Fixture f(dev, 1.0f);
        if (!f.ok) {
            destroyDevice(dev);
            return;
        }
        UiSystem& ui = f.ui;
        TextureDesc td;
        td.format = dev->caps().swapchainFormat;
        if (td.format == Format::Undefined) td.format = Format::BGRA8_UNORM;
        td.width = td.height = 256;
        td.usage = TextureUsage::RenderTarget | TextureUsage::TransferSrc;
        const TextureHandle rt = dev->createTexture(td);
        REQUIRE(rt.isValid());
        ui.set(f.screen, "hud.info", "ABCDEFGH");
        ui.update(0.0f, 256, 256);
        REQUIRE(dev->beginFrame());
        {
            CommandList* cmd = dev->beginCommandList();
            ColorAttachment ca;
            ca.texture = rt;
            ca.load = LoadOp::Clear;
            ca.clear.color[0] = ca.clear.color[1] = ca.clear.color[2] = 0.0f;
            ca.clear.color[3] = 1.0f;
            RenderPassDesc rp;
            rp.colors = Span<const ColorAttachment>(&ca, 1);
            rp.width = rp.height = 256;
            cmd->beginRenderPass(rp);
            cmd->endRenderPass();
            CommandList* lists[] = {cmd};
            dev->submit(Span<CommandList* const>(lists, 1));
        }
        renderer::SceneRenderTarget srt;
        srt.color = rt;
        srt.width = srt.height = 256;
        srt.preRotation = float4x4::identity();
        ui.render(srt);
        CHECK(ui.stats().draws >= 3); // panel mau + nen 9-slice/anh + chu
        CHECK(ui.stats().draws <= 10); // + o nhap (nen mau + placeholder)
        CHECK(ui.stats().vertices > 6);
        CHECK(ui.stats().glyphs >= 8);
        Vector<u8> px(systemAllocator(), MemTag::Ui);
        u32 w = 0, h = 0;
        REQUIRE(dev->readbackTexture(rt, px, w, h)); // trong frame (sau submit)
        REQUIRE(w == 256);
        auto at = [&](u32 x, u32 y, u32 c) { return px[(static_cast<usize>(y) * w + x) * 4 + c]; };
        // nua trai do
        CHECK(at(30, 128, 0) > 200);
        CHECK(at(30, 128, 1) < 40);
        CHECK(at(100, 200, 0) > 200);
        // nua phai: nen panel 9-slice (vien trang mo tren den) -> khong den hoan toan
        u32 lit = 0, white = 0;
        for (u32 y = 0; y < 256; ++y) {
            for (u32 x = 128; x < 256; ++x) {
                if (at(x, y, 0) > 40 || at(x, y, 1) > 40 || at(x, y, 2) > 40) ++lit;
                if (at(x, y, 0) > 180 && at(x, y, 1) > 180 && at(x, y, 2) > 180) ++white;
            }
        }
        CHECK(lit > 2000);
        CHECK(white > 50); // chu trang "ABCDEFGH" + vien panel
        // nut xanh (#00FF00) trong toolbar
        u32 green = 0;
        for (u32 y = 0; y < 256; ++y) {
            for (u32 x = 128; x < 256; ++x) {
                if (at(x, y, 1) > 200 && at(x, y, 0) < 60 && at(x, y, 2) < 60) ++green;
            }
        }
        CHECK(green > 200);
        dev->endFrame();
        dev->waitIdle();
        ui.shutdown();
        dev->destroyTexture(rt);
    }
    destroyDevice(dev);
}
