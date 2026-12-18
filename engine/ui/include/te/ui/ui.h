#pragma once
// Module ui (docs/02 §4.11, docs/07): cay widget retained nap tu .uib (XML cook offline), layout Yoga (dp, scale theo
// DPI), chu FreeType (glyph cache R8 atlas), batcher 1 vertex buffer/frame gop theo (texture, clip) -> vai draw call,
// List ao hoa (chi tao widget cho item nhin thay), view model (duong dan -> binding) + su kien tap cho script.
// Toa do input/rect = pixel cua so logic (goc trai tren) truoc pre-rotation; render() tu xoay theo rt.preRotation.
#include <te/core/core.h>
#include <te/renderer/scene_renderer.h>
#include <te/resource/resource.h>
#include <te/rhi/rhi.h>

namespace te::ui {

struct UiConfig {
    u32 framesInFlight = 3;
    u32 maxVertices = 65536;   // dinh/frame (6 dinh moi quad)
    u32 glyphAtlasSize = 1024; // canh atlas R8 (1 MB)
    f32 dpScale = 0.0f;        // 0 = tu tinh min(w/1280, h/720) kep [0.5, 4]
    u32 maxScreens = 16;
};

struct UiStats {
    u32 screens = 0, widgets = 0, widgetsDrawn = 0, draws = 0, vertices = 0, glyphs = 0, textures = 0, listRows = 0;
    u32 events = 0, reloads = 0, atlasResets = 0;
    u32 atlasUsedPct = 0;
    f32 layoutMs = 0.0f, buildMs = 0.0f;
};

struct ScreenHandle {
    u32 value = 0;
    bool isValid() const noexcept { return value != 0; }
};
struct FontHandle {
    u32 value = 0;
    bool isValid() const noexcept { return value != 0; }
};
inline constexpr u32 kUiNoWidget = ~0u;

enum class UiEventType : u8 { Tap = 0, ItemTap, Submit, Change };
struct UiEvent {
    UiEventType type = UiEventType::Tap;
    ScreenHandle screen;
    u32 widget = kUiNoWidget;
    i32 index = -1;        // ItemTap: chi so item trong List
    char handler[32] = {}; // onTap / onItemTap / onSubmit / onChange trong XML
    char text[160] = {};   // Submit / Change: noi dung o Input (UTF-8, cat neu dai)
};
// Phim dieu khien cho o Input dang focus (chu thuong di qua textInput()).
enum class UiKey : u8 { Backspace = 0, Enter, Escape };

// Item cua List: cac truong "item.<key>" ma template binding doc.
struct UiField {
    const char* key = "";
    const char* value = "";
};
struct UiItem {
    Span<const UiField> fields;
};

struct UiRect {
    f32 x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
};

class UiSystem {
public:
    UiSystem() = default;
    ~UiSystem();
    TE_NONCOPYABLE(UiSystem);

    // dev == nullptr: headless (layout + chu + su kien, khong ve; test/tool). res == nullptr: khong nap asset theo ten.
    TE_API bool init(rhi::Device* dev, resource::ResourceSystem* res, const UiConfig& cfg);
    TE_API void shutdown();
    bool isInitialized() const noexcept { return m_impl != nullptr; }
    const UiStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "ui"; }
    f32 dpScale() const noexcept { return m_dp; }

    // --- Font (FreeType). Font dau tien la mac dinh; XML font="<ten>" chon theo ten asset. ---
    TE_API FontHandle loadFont(Span<const u8> fontAssetBlob);                 // blob asset Font (FontView)
    TE_API FontHandle loadFontTtf(Span<const u8> ttfBytes, const char* name); // TTF/OTF tho (test/dev)
    TE_API FontHandle loadFontAsset(const char* logicalPath);                 // "fonts/<ten>" qua ResourceSystem
    TE_API bool hasFont() const noexcept;
    // Do chu: tra ve rong (px) cua dong dai nhat, so dong qua linesOut; maxWidthPx <= 0 = khong xuong dong.
    TE_API f32 measureText(const char* text, f32 fontSizeDp, f32 maxWidthPx, u32& linesOut, f32* heightOut = nullptr) const;

    // --- Man hinh (.uib) ---
    TE_API ScreenHandle open(Span<const u8> uibBlob, resource::AssetId asset = resource::kInvalidAssetId);
    TE_API ScreenHandle openAsset(const char* logicalPath); // "ui/<ten>"; hot-reload khi pak doi (ResourceSystem)
    TE_API void close(ScreenHandle s);
    TE_API void closeAll();
    TE_API bool valid(ScreenHandle s) const noexcept;
    TE_API const char* screenName(ScreenHandle s) const noexcept;

    // --- View model: duong dan trong {{...}} cua XML. Gia tri giu lai qua hot-reload. ---
    TE_API bool set(ScreenHandle s, const char* path, const char* text);
    TE_API bool set(ScreenHandle s, const char* path, f64 number); // Text: "%g"; Opacity: so; Visible: != 0
    TE_API bool set(ScreenHandle s, const char* path, bool value);
    TE_API bool setItems(ScreenHandle s, const char* path, Span<const UiItem> items);

    // --- Widget theo id (chi so trong cay; kUiNoWidget neu khong co) ---
    TE_API u32 find(ScreenHandle s, const char* id) const;
    TE_API bool setText(ScreenHandle s, u32 widget, const char* text);
    TE_API bool setVisible(ScreenHandle s, u32 widget, bool visible);
    TE_API bool widgetRect(ScreenHandle s, u32 widget, UiRect& out) const; // px, sau update()
    TE_API const char* widgetText(ScreenHandle s, u32 widget) const;
    TE_API u32 listRowCount(ScreenHandle s, u32 listWidget) const; // so widget hang dang tao (ao hoa)
    TE_API i32 listFirstItem(ScreenHandle s, u32 listWidget) const;
    TE_API bool scrollList(ScreenHandle s, u32 listWidget, f32 deltaPx);

    // --- Input (px). pointer: goi moi frame co con tro (chuot: down = nut trai; cham: ngon dau). Tra ve true khi UI
    // dang giu con tro (bam xuong tren widget) de app bo qua click/keo. Su kien doc bang pollEvent. ---
    TE_API bool pointer(f32 x, f32 y, bool down);
    TE_API void wheel(f32 x, f32 y, f32 deltaLines);
    // O nhap (Input): tap vao o = focus (host mo ban phim ao khi focused()), chu go vao textInput (UTF-8, bo ky tu dieu
    // khien), Backspace xoa 1 ky tu, Enter -> su kien Submit(onSubmit, text), Escape bo focus. Moi lan chu doi -> Change(onChange).
    TE_API bool textInput(const char* utf8);     // false = khong co o nao focus
    TE_API bool key(UiKey k);                     // false = khong co o nao focus
    TE_API bool focused() const noexcept;         // dang co o Input focus
    TE_API bool focus(ScreenHandle s, u32 inputWidget);
    TE_API void blur();
    TE_API bool setInputText(ScreenHandle s, u32 inputWidget, const char* text); // dat gia tri (khong phat Change)
    TE_API const char* focusedText() const noexcept; // gia tri o dang focus ("" neu khong co)
    TE_API bool setFocusedText(const char* text);    // IME Android: dat toan bo noi dung o dang focus (phat Change)
    TE_API bool hitTest(f32 x, f32 y) const; // tren widget nhin thay (co nen/anh/bat tap)
    TE_API bool pollEvent(UiEvent& out);

    // --- Frame ---
    TE_API void update(f32 dt, u32 width, u32 height);          // layout (dirty), list ao hoa, hot-reload
    TE_API void render(const renderer::SceneRenderTarget& rt); // ve vao rt (LoadOp::Load, khong depth)

private:
    struct Impl;
    friend struct Impl;
    Impl* m_impl = nullptr;
    UiStats m_stats;
    f32 m_dp = 1.0f;
};

} // namespace te::ui
