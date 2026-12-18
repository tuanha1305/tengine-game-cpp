#include <te/ui/ui.h>

#include "compiled/ui_frag.glsl.h"
#include "compiled/ui_frag.msl.h"
#include "compiled/ui_frag.spv.h"
#include "compiled/ui_vert.glsl.h"
#include "compiled/ui_vert.msl.h"
#include "compiled/ui_vert.spv.h"

#include <te/core/log.h>
#include <te/core/math/math.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include <yoga/Yoga.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace te::ui {

using namespace rhi;
using resource::AssetId;
using resource::kInvalidAssetId;
using resource::kUiNoNode;
using resource::UiBindAttr;
using resource::UiNodeData;
using resource::UiNodeType;

namespace {

constexpr u32 kMaxFonts = 8;
constexpr f32 kDragSlopPx = 8.0f;
constexpr u32 kAtlasPad = 1;

Span<const u8> pickBlob(Backend b, Span<const u8> spv, Span<const u8> msl, Span<const u8> glsl) {
    return b == Backend::Metal ? msl : b == Backend::Gles3 ? glsl : spv;
}

struct UiUbo {
    float4x4 transform;
    float4 params; // x = 1: mask (alpha = tex.r)
};

struct Vertex {
    f32 x, y, u, v;
    u32 color;
};

// UTF-8 -> codepoint; tra ve so byte da doc (>= 1).
u32 decodeUtf8(const char* s, usize len, u32& cp) {
    const u8 c = static_cast<u8>(s[0]);
    if (c < 0x80) {
        cp = c;
        return 1;
    }
    u32 n = 0;
    if ((c & 0xE0) == 0xC0) {
        cp = c & 0x1Fu;
        n = 1;
    } else if ((c & 0xF0) == 0xE0) {
        cp = c & 0x0Fu;
        n = 2;
    } else if ((c & 0xF8) == 0xF0) {
        cp = c & 0x07u;
        n = 3;
    } else {
        cp = 0xFFFD;
        return 1;
    }
    if (n >= len) {
        cp = 0xFFFD;
        return 1;
    }
    for (u32 i = 1; i <= n; ++i) {
        const u8 cc = static_cast<u8>(s[i]);
        if ((cc & 0xC0) != 0x80) {
            cp = 0xFFFD;
            return 1;
        }
        cp = (cp << 6) | (cc & 0x3Fu);
    }
    return n + 1;
}

bool isCjk(u32 cp) { return (cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7AF) || (cp >= 0xF900 && cp <= 0xFAFF); }

u32 mulAlpha(u32 rgba, f32 opacity) {
    if (opacity >= 1.0f) return rgba;
    const u32 a = static_cast<u32>(static_cast<f32>(rgba >> 24) * clamp(opacity, 0.0f, 1.0f) + 0.5f);
    return (rgba & 0x00FFFFFFu) | (a << 24);
}

u32 mulColor(u32 a, u32 b) {
    if (b == 0xFFFFFFFFu) return a;
    u32 r = 0;
    for (u32 i = 0; i < 4; ++i) {
        const u32 ca = (a >> (i * 8)) & 0xFFu, cb = (b >> (i * 8)) & 0xFFu;
        r |= ((ca * cb + 127u) / 255u) << (i * 8);
    }
    return r;
}

struct Clip {
    f32 x0, y0, x1, y1;
};
bool clipEmpty(const Clip& c) { return c.x1 <= c.x0 || c.y1 <= c.y0; }
Clip clipIntersect(const Clip& a, const Clip& b) { return Clip{max(a.x0, b.x0), max(a.y0, b.y0), min(a.x1, b.x1), min(a.y1, b.y1)}; }
bool sameClip(const Clip& a, const Clip& b) { return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1; }

} // namespace

// ---------------------------------------------------------------------------
struct UiSystem::Impl {
    struct Glyph {
        u16 x = 0, y = 0, w = 0, h = 0;
        i16 bearingX = 0, bearingY = 0;
        f32 advance = 0.0f;
    };
    struct Font {
        Vector<u8> data{systemAllocator(), MemTag::Ui};
        FT_Face face = nullptr;
        char name[48] = {};
        u32 gen = 1;
        u32 sizePx = 0; // FT_Set_Pixel_Sizes hien tai
    };
    struct SizeMetrics {
        f32 ascender = 0.0f, lineHeight = 0.0f;
    };
    struct TextLine {
        u32 begin = 0, end = 0; // byte
        f32 width = 0.0f;
        bool ellipsis = false;
    };
    struct Widget {
        UiNodeData d;
        YGNodeRef yg = nullptr;
        u32 parent = kUiNoWidget, firstChild = kUiNoWidget, nextSibling = kUiNoWidget;
        u32 textOff = 0; // arena
        u32 list = ~0u;  // chi so ListState (type List)
        u32 texImage = ~0u, texBg = ~0u;
        i32 itemIndex = -1; // widget hang/con trong hang (clone tu template)
        u32 rowRoot = kUiNoWidget;
        UiRect rect;
        f32 opacity = 1.0f;
        bool visible = true;
        bool pressed = false;
        bool alive = true;
    };
    struct ListItem {
        u32 fieldBegin = 0, fieldCount = 0;
    };
    struct ListField {
        u64 key = 0;
        u32 valueOff = 0;
    };
    struct ListState {
        u32 widget = kUiNoWidget;
        u16 tplNode = kUiNoNode;
        u32 tplCount = 0; // so node cua cay template (lien tiep)
        f32 itemDp = 0.0f, spacingDp = 0.0f;
        bool horizontal = false;
        Vector<ListItem> items{systemAllocator(), MemTag::Ui};
        Vector<ListField> fields{systemAllocator(), MemTag::Ui};
        f32 scroll = 0.0f; // px
        i32 first = 0;     // item cua hang dau
        Vector<u32> rows{systemAllocator(), MemTag::Ui}; // widget goc hang; rows[k] = item first + k
        Vector<u32> pool{systemAllocator(), MemTag::Ui};
        bool dirty = true;
    };
    struct Binding {
        u64 pathHash = 0; // ca duong dan ("hud.fps"); template: "item.name"
        u32 pathOff = 0;
        u32 node = 0;
        UiBindAttr attr = UiBindAttr::Text;
        bool item = false; // trong template, "item.*"
        u64 fieldKey = 0;  // hash "name"
    };
    struct VmValue {
        u8 kind = 0; // 0 chuoi, 1 so, 2 bool
        bool b = false;
        f64 num = 0.0;
        u32 strOff = 0;
    };
    struct Screen {
        bool alive = false;
        u32 gen = 1;
        AssetId asset = kInvalidAssetId;
        char name[48] = {};
        Vector<u8> blob{systemAllocator(), MemTag::Ui};
        Vector<Widget> widgets{systemAllocator(), MemTag::Ui};
        Vector<char> arena{systemAllocator(), MemTag::Ui};
        Vector<Binding> bindings{systemAllocator(), MemTag::Ui};
        Vector<ListState> lists{systemAllocator(), MemTag::Ui};
        HashMap<u64, VmValue> vm{systemAllocator(), MemTag::Ui};
        Vector<char> vmArena{systemAllocator(), MemTag::Ui};
        u32 root = kUiNoWidget;
        u32 nodeCount = 0; // widget tu uib (truoc cac hang clone)
        bool layoutDirty = true;
    };
    struct Texture {
        AssetId id = kInvalidAssetId;
        TextureHandle tex;
        BindGroupHandle group;
        u32 width = 0, height = 0;
        bool failed = false;
    };
    struct Slot {
        BufferHandle vb, ubo;
        BindGroupHandle groupImage, groupMask;
    };
    struct Batch {
        u32 tex = 0;
        bool mask = false;
        Clip clip;
        u32 first = 0, count = 0;
    };
    struct Upload {
        BufferHandle staging;
        TextureHandle tex;
    };

    UiSystem* owner = nullptr;
    UiConfig cfg;
    Device* dev = nullptr;
    resource::ResourceSystem* res = nullptr;
    FT_Library ft = nullptr;
    YGConfigRef ygConfig = nullptr;
    Font fonts[kMaxFonts];
    u32 fontCount = 0;
    HashMap<u64, Glyph> glyphs{systemAllocator(), MemTag::Ui};
    Vector<u8> atlas{systemAllocator(), MemTag::Ui};
    u32 atlasSize = 0, shelfX = 0, shelfY = 0, shelfH = 0;
    bool atlasDirty = false;
    Vector<Screen> screens{systemAllocator(), MemTag::Ui};
    Vector<Texture> textures{systemAllocator(), MemTag::Ui}; // [0] = trang 1x1, [1] = atlas chu
    Vector<Upload> uploads{systemAllocator(), MemTag::Ui};
    Vector<UiEvent> events{systemAllocator(), MemTag::Ui};
    Vector<Vertex> verts{systemAllocator(), MemTag::Ui};
    Vector<Batch> batches{systemAllocator(), MemTag::Ui};
    Vector<TextLine> lineScratch{systemAllocator(), MemTag::Ui};
    u32 width = 0, height = 0;
    u64 changeSerial = 0;
    // GPU
    ShaderHandle vs, fs;
    BindGroupLayoutHandle layoutUbo, layoutTex;
    PipelineHandle pso;
    SamplerHandle sampler;
    Vector<Slot> slots{systemAllocator(), MemTag::Ui};
    u32 slot = 0;
    u64 uboStride = 0;
    // con tro
    bool ptrDown = false, ptrScrolled = false;
    f32 ptrX = 0.0f, ptrY = 0.0f, ptrStartX = 0.0f, ptrStartY = 0.0f, ptrLastX = 0.0f, ptrLastY = 0.0f;
    u32 capScreen = ~0u, capWidget = kUiNoWidget;
    // o Input dang focus (chu go vao day); caretTime de nhay con tro
    u32 focusScreen = ~0u, focusWidget = kUiNoWidget;
    f32 caretTime = 0.0f;
    bool hasFocus() const {
        return focusScreen < screens.size() && screens[focusScreen].alive && focusWidget < screens[focusScreen].widgets.size() &&
               screens[focusScreen].widgets[focusWidget].d.type == static_cast<u8>(UiNodeType::Input);
    }
    void blur() {
        focusScreen = ~0u;
        focusWidget = kUiNoWidget;
    }
    static bool textLike(u8 type) {
        return type == static_cast<u8>(UiNodeType::Text) || type == static_cast<u8>(UiNodeType::Button) || type == static_cast<u8>(UiNodeType::Input);
    }

    f32 dp() const { return owner->m_dp; }

    // --- font ---
    const SizeMetrics metricsFor(u32 font, u32 sizePx) {
        Font& f = fonts[font];
        if (f.sizePx != sizePx) {
            FT_Set_Pixel_Sizes(f.face, 0, sizePx);
            f.sizePx = sizePx;
        }
        SizeMetrics m;
        m.ascender = static_cast<f32>(f.face->size->metrics.ascender) / 64.0f;
        m.lineHeight = static_cast<f32>(f.face->size->metrics.height) / 64.0f;
        return m;
    }
    u32 fontByName(const char* name) const {
        if (name && name[0]) {
            for (u32 i = 0; i < fontCount; ++i) {
                if (std::strcmp(fonts[i].name, name) == 0) return i;
            }
        }
        return 0;
    }
    void resetAtlas() {
        std::memset(atlas.data(), 0, atlas.size());
        shelfX = shelfY = shelfH = 0;
        glyphs.clear();
        atlasDirty = true;
    }
    const Glyph* glyph(u32 font, u32 sizePx, u32 cp) {
        const u64 key = (static_cast<u64>(font) << 56) | (static_cast<u64>(sizePx) << 32) | cp;
        if (const Glyph* g = glyphs.find(key)) return g;
        Font& f = fonts[font];
        if (f.sizePx != sizePx) {
            FT_Set_Pixel_Sizes(f.face, 0, sizePx);
            f.sizePx = sizePx;
        }
        FT_UInt idx = FT_Get_Char_Index(f.face, cp);
        if (idx == 0 && cp != '?') idx = FT_Get_Char_Index(f.face, '?');
        Glyph g;
        if (FT_Load_Glyph(f.face, idx, FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL) != 0) {
            g.advance = static_cast<f32>(sizePx) * 0.5f;
            return &glyphs.insert(key, g);
        }
        const FT_GlyphSlot gs = f.face->glyph;
        g.advance = static_cast<f32>(gs->advance.x) / 64.0f;
        g.bearingX = static_cast<i16>(gs->bitmap_left);
        g.bearingY = static_cast<i16>(gs->bitmap_top);
        const u32 w = gs->bitmap.width, h = gs->bitmap.rows;
        if (w && h && atlasSize) {
            if (w + 2 * kAtlasPad > atlasSize || h + 2 * kAtlasPad > atlasSize) {
                return &glyphs.insert(key, g); // qua to (khong ve)
            }
            if (shelfX + w + 2 * kAtlasPad > atlasSize) {
                shelfX = 0;
                shelfY += shelfH;
                shelfH = 0;
            }
            if (shelfY + h + 2 * kAtlasPad > atlasSize) {
                // day: xoa va bat dau lai (glyph dang dung o frame nay se duoc them lai khi ve)
                ++owner->m_stats.atlasResets;
                TE_LOG_WARN("ui", "glyph atlas %u^2 day -> xoa (lan %u)", atlasSize, owner->m_stats.atlasResets);
                resetAtlas();
                if (f.sizePx != sizePx) {
                    FT_Set_Pixel_Sizes(f.face, 0, sizePx);
                    f.sizePx = sizePx;
                }
                FT_Load_Glyph(f.face, idx, FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL);
            }
            const u32 px = shelfX + kAtlasPad, py = shelfY + kAtlasPad;
            const FT_Bitmap& bm = f.face->glyph->bitmap;
            for (u32 r = 0; r < h; ++r) {
                const u8* src = bm.buffer + static_cast<isize>(r) * bm.pitch;
                std::memcpy(atlas.data() + static_cast<usize>(py + r) * atlasSize + px, src, w);
            }
            g.x = static_cast<u16>(px);
            g.y = static_cast<u16>(py);
            g.w = static_cast<u16>(w);
            g.h = static_cast<u16>(h);
            shelfX += w + 2 * kAtlasPad;
            shelfH = max(shelfH, h + 2 * kAtlasPad);
            atlasDirty = true;
        }
        return &glyphs.insert(key, g);
    }

    // Xep dong: maxWidth px (<= 0: khong xuong dong). Tra ve rong lon nhat.
    f32 layoutText(u32 font, u32 sizePx, const char* text, usize len, f32 maxWidth, u16 maxLines, bool ellipsis,
                   Vector<TextLine>& lines) {
        lines.clear();
        if (!fontCount || !text) return 0.0f;
        f32 maxW = 0.0f;
        usize i = 0;
        u32 lineBegin = 0;
        f32 lineW = 0.0f;
        usize lastBreak = 0; // byte sau khoang trang / sau CJK
        f32 wAtBreak = 0.0f;
        auto pushLine = [&](u32 end, f32 w) {
            TextLine l;
            l.begin = lineBegin;
            l.end = end;
            l.width = w;
            lines.pushBack(l);
            maxW = max(maxW, w);
        };
        while (i < len) {
            u32 cp = 0;
            const u32 n = decodeUtf8(text + i, len - i, cp);
            if (cp == '\n') {
                pushLine(static_cast<u32>(i), lineW);
                i += n;
                lineBegin = static_cast<u32>(i);
                lineW = 0.0f;
                lastBreak = 0;
                if (maxLines && lines.size() >= maxLines) break;
                continue;
            }
            const Glyph* g = glyph(font, sizePx, cp);
            const f32 adv = g->advance;
            if (maxWidth > 0.0f && lineW + adv > maxWidth && i > lineBegin) {
                // xuong dong tai diem ngat gan nhat (neu co), khong thi cat ngay
                u32 end = static_cast<u32>(i);
                f32 w = lineW;
                usize next = i;
                if (lastBreak > lineBegin) {
                    end = static_cast<u32>(lastBreak);
                    w = wAtBreak;
                    next = lastBreak;
                    while (next < len && text[next] == ' ') ++next;
                }
                pushLine(end, w);
                i = next;
                lineBegin = static_cast<u32>(i);
                lineW = 0.0f;
                lastBreak = 0;
                if (maxLines && lines.size() >= maxLines) break;
                continue;
            }
            lineW += adv;
            i += n;
            if (cp == ' ' || isCjk(cp)) {
                lastBreak = i;
                wAtBreak = cp == ' ' ? lineW - adv : lineW;
            }
        }
        if (i >= len && !(maxLines && lines.size() >= maxLines) && (lineBegin < len || lines.empty())) {
            pushLine(static_cast<u32>(len), lineW);
        }
        if (maxLines && lines.size() >= maxLines && i < len && !lines.empty()) {
            TextLine& last = lines[lines.size() - 1];
            if (ellipsis) {
                // bo bot ky tu cuoi cho vua "..."
                const Glyph* dot = glyph(font, sizePx, 0x2026);
                f32 dotW = dot->advance;
                if (dot->w == 0 && dot->h == 0) dotW = glyph(font, sizePx, '.')->advance * 3.0f;
                last.ellipsis = true;
                while (last.end > last.begin && maxWidth > 0.0f && last.width + dotW > maxWidth) {
                    // lui 1 codepoint
                    u32 e = last.end - 1;
                    while (e > last.begin && (static_cast<u8>(text[e]) & 0xC0) == 0x80) --e;
                    u32 cp = 0;
                    decodeUtf8(text + e, last.end - e, cp);
                    last.width -= glyph(font, sizePx, cp)->advance;
                    last.end = e;
                }
                last.width += dotW;
                maxW = max(maxW, last.width);
            }
        }
        return maxW;
    }

    // --- man hinh ---
    u32 screenIndex(ScreenHandle h) const {
        if (!h.value) return ~0u;
        const u32 i = (h.value & 0xFFFFu) - 1, gen = h.value >> 16;
        if (i >= screens.size() || !screens[i].alive || screens[i].gen != gen) return ~0u;
        return i;
    }
    static ScreenHandle handleOf(u32 i, u32 gen) { return ScreenHandle{(gen << 16) | (i + 1)}; }
    u32 arenaAdd(Vector<char>& arena, const char* s, usize len) {
        const u32 off = static_cast<u32>(arena.size());
        if (s >= arena.data() && s < arena.data() + arena.size()) { // chuoi nam trong chinh arena: giu offset qua realloc
            const usize srcOff = static_cast<usize>(s - arena.data());
            arena.reserve(arena.size() + len + 1);
            s = arena.data() + srcOff;
        }
        arena.append(Span<const char>(s, len));
        arena.pushBack('\0');
        return off;
    }
    u32 arenaAdd(Vector<char>& arena, const char* s) { return arenaAdd(arena, s, std::strlen(s)); }

    void applyYogaStyle(Widget& w) {
        const UiNodeData& d = w.d;
        YGNodeRef n = w.yg;
        auto setDim = [&](const resource::UiDim& dim, void (*pt)(YGNodeRef, float), void (*pc)(YGNodeRef, float), void (*au)(YGNodeRef)) {
            if (dim.unit == resource::UiUnit_Point) pt(n, dim.value);
            else if (dim.unit == resource::UiUnit_Percent) pc(n, dim.value);
            else if (dim.unit == resource::UiUnit_Auto && au) au(n);
        };
        setDim(d.width, YGNodeStyleSetWidth, YGNodeStyleSetWidthPercent, YGNodeStyleSetWidthAuto);
        setDim(d.height, YGNodeStyleSetHeight, YGNodeStyleSetHeightPercent, YGNodeStyleSetHeightAuto);
        setDim(d.minWidth, YGNodeStyleSetMinWidth, YGNodeStyleSetMinWidthPercent, nullptr);
        setDim(d.minHeight, YGNodeStyleSetMinHeight, YGNodeStyleSetMinHeightPercent, nullptr);
        setDim(d.maxWidth, YGNodeStyleSetMaxWidth, YGNodeStyleSetMaxWidthPercent, nullptr);
        setDim(d.maxHeight, YGNodeStyleSetMaxHeight, YGNodeStyleSetMaxHeightPercent, nullptr);
        setDim(d.flexBasis, YGNodeStyleSetFlexBasis, YGNodeStyleSetFlexBasisPercent, YGNodeStyleSetFlexBasisAuto);
        YGNodeStyleSetFlexDirection(n, static_cast<YGFlexDirection>(d.flexDirection));
        YGNodeStyleSetJustifyContent(n, static_cast<YGJustify>(d.justify));
        YGNodeStyleSetAlignItems(n, static_cast<YGAlign>(d.alignItems));
        YGNodeStyleSetAlignSelf(n, static_cast<YGAlign>(d.alignSelf));
        YGNodeStyleSetPositionType(n, static_cast<YGPositionType>(d.position));
        YGNodeStyleSetFlexWrap(n, (d.flags & resource::UiNodeFlag_Wrap) ? YGWrapWrap : YGWrapNoWrap);
        YGNodeStyleSetFlexGrow(n, d.flexGrow);
        YGNodeStyleSetFlexShrink(n, d.flexShrink);
        static const YGEdge edges[4] = {YGEdgeLeft, YGEdgeTop, YGEdgeRight, YGEdgeBottom};
        for (u32 e = 0; e < 4; ++e) {
            if (d.margin[e] != 0.0f) YGNodeStyleSetMargin(n, edges[e], d.margin[e]);
            if (d.padding[e] != 0.0f) YGNodeStyleSetPadding(n, edges[e], d.padding[e]);
        }
        auto setPos = [&](const resource::UiDim& dim, YGEdge e) {
            if (dim.unit == resource::UiUnit_Point) YGNodeStyleSetPosition(n, e, dim.value);
            else if (dim.unit == resource::UiUnit_Percent) YGNodeStyleSetPositionPercent(n, e, dim.value);
        };
        setPos(d.left, YGEdgeLeft);
        setPos(d.top, YGEdgeTop);
        setPos(d.right, YGEdgeRight);
        setPos(d.bottom, YGEdgeBottom);
        if (d.gap != 0.0f) YGNodeStyleSetGap(n, YGGutterAll, d.gap);
        if (d.aspectRatio > 0.0f) YGNodeStyleSetAspectRatio(n, d.aspectRatio);
        if (textLike(d.type)) {
            // Button/Input co chu: do theo chu khi khong co kich thuoc
            YGNodeSetMeasureFunc(n, &Impl::measureText);
        }
        YGNodeStyleSetDisplay(n, w.visible ? YGDisplayFlex : YGDisplayNone);
    }

    static YGSize measureText(YGNodeConstRef node, float width, YGMeasureMode widthMode, float height, YGMeasureMode heightMode) {
        TE_UNUSED(height);
        TE_UNUSED(heightMode);
        Impl* im = static_cast<Impl*>(YGConfigGetContext(YGNodeGetConfig(const_cast<YGNodeRef>(node))));
        const u32 packed = static_cast<u32>(reinterpret_cast<uintptr_t>(YGNodeGetContext(node)));
        const u32 si = packed >> 20, wi = packed & 0xFFFFFu;
        YGSize out{0.0f, 0.0f};
        if (!im || si >= im->screens.size() || wi >= im->screens[si].widgets.size() || !im->fontCount) return out;
        Screen& s = im->screens[si];
        Widget& w = s.widgets[wi];
        const f32 dp = im->dp();
        const u32 font = im->fontByName(im->str(s, w.d.fontOffset));
        const u32 sizePx = max(1u, static_cast<u32>(w.d.fontSize * dp + 0.5f));
        const f32 padW = (w.d.padding[0] + w.d.padding[2]) * dp, padH = (w.d.padding[1] + w.d.padding[3]) * dp;
        f32 maxW = -1.0f;
        if (widthMode != YGMeasureModeUndefined && width == width) maxW = max(0.0f, width * dp - padW);
        const char* text = s.arena.data() + w.textOff;
        const f32 tw = im->layoutText(font, sizePx, text, std::strlen(text), maxW, w.d.maxLines,
                                      (w.d.flags & resource::UiNodeFlag_Ellipsis) != 0, im->lineScratch);
        const SizeMetrics m = im->metricsFor(font, sizePx);
        const f32 th = static_cast<f32>(im->lineScratch.size()) * m.lineHeight;
        out.width = (tw + padW) / dp;
        out.height = (th + padH) / dp;
        if (widthMode == YGMeasureModeExactly) out.width = width;
        return out;
    }

    const char* str(const Screen& s, u32 arenaOff) const { return s.arena.data() + arenaOff; }

    u32 textureFor(AssetId id) {
        if (id == kInvalidAssetId) return ~0u;
        for (u32 i = 0; i < textures.size(); ++i) {
            if (textures[i].id == id) return textures[i].failed ? ~0u : i;
        }
        Texture t;
        t.id = id;
        t.failed = true;
        Vector<u8> blob{systemAllocator(), MemTag::Ui};
        if (res && res->loadBlob(id, blob, resource::AssetType::Texture)) {
            const resource::TextureView tv = resource::TextureView::parse(blob.span());
            if (tv.valid()) {
                const resource::TextureHeader& h = *tv.header;
                const Format fmt = static_cast<Format>(h.format);
                if (fmt != Format::RGBA8_UNORM && fmt != Format::RGBA8_SRGB) {
                    TE_LOG_WARN("ui", "texture %016llx: dinh dang %u khong phai RGBA8 (cook UI voi rgba8)",
                                static_cast<unsigned long long>(id), static_cast<unsigned>(h.format));
                } else {
                    t.width = h.width;
                    t.height = h.height;
                    t.failed = false;
                    if (dev) {
                        TextureDesc td;
                        td.width = h.width;
                        td.height = h.height;
                        td.format = Format::RGBA8_UNORM; // UI: khong gamma (mau XML la sRGB, swapchain UNORM)
                        td.usage = TextureUsage::Sampled | TextureUsage::TransferDst;
                        td.debugName = "ui_tex";
                        t.tex = dev->createTexture(td);
                        BufferDesc bd;
                        bd.size = h.mipSize[0];
                        bd.usage = BufferUsage::TransferSrc;
                        bd.memory = MemoryUsage::CpuToGpu;
                        bd.debugName = "ui_tex_staging";
                        Upload up;
                        up.staging = dev->createBuffer(bd, tv.blob.subspan(h.mipOffset[0], h.mipSize[0]));
                        up.tex = t.tex;
                        uploads.pushBack(up);
                        t.group = makeTexGroup(t.tex);
                    }
                }
            }
        } else {
            TE_LOG_WARN("ui", "texture %016llx: khong co trong pak", static_cast<unsigned long long>(id));
        }
        textures.pushBack(t);
        owner->m_stats.textures = static_cast<u32>(textures.size());
        return t.failed ? ~0u : static_cast<u32>(textures.size() - 1);
    }
    BindGroupHandle makeTexGroup(TextureHandle tex) {
        BindGroupEntry e[2];
        e[0].binding = 0;
        e[0].texture = tex;
        e[1].binding = 1;
        e[1].sampler = sampler;
        BindGroupDesc gd;
        gd.layout = layoutTex;
        gd.entries = Span<const BindGroupEntry>(e, 2);
        gd.debugName = "ui_tex_group";
        return dev->createBindGroup(gd);
    }

    // tao widget tu node uib (khong clone)
    void initWidget(Screen& s, u32 si, u32 wi, const UiNodeData& d, const char* text) {
        Widget& w = s.widgets[wi];
        w.d = d;
        w.visible = (d.flags & resource::UiNodeFlag_Visible) != 0;
        w.opacity = d.opacity;
        w.textOff = arenaAdd(s.arena, text);
        w.yg = YGNodeNewWithConfig(ygConfig);
        YGNodeSetContext(w.yg, reinterpret_cast<void*>(static_cast<uintptr_t>((si << 20) | wi)));
        if (d.type == static_cast<u8>(UiNodeType::Template)) w.visible = false;
        applyYogaStyle(w);
        w.texImage = textureFor(d.image);
        w.texBg = textureFor(d.background);
    }
    void attachChild(Screen& s, u32 parent, u32 child) {
        Widget& c = s.widgets[child];
        c.parent = parent;
        if (parent == kUiNoWidget) return;
        Widget& p = s.widgets[parent];
        // noi cuoi danh sach anh em
        if (p.firstChild == kUiNoWidget) {
            p.firstChild = child;
        } else {
            u32 k = p.firstChild;
            while (s.widgets[k].nextSibling != kUiNoWidget) k = s.widgets[k].nextSibling;
            s.widgets[k].nextSibling = child;
        }
        if (p.d.type != static_cast<u8>(UiNodeType::List)) { // hang cua List dat tay
            YGNodeInsertChild(p.yg, c.yg, YGNodeGetChildCount(p.yg));
        }
    }

    bool build(Screen& s, u32 si) {
        const resource::UiLayoutView v = resource::UiLayoutView::parse(s.blob.span());
        if (!v.valid()) return false;
        std::snprintf(s.name, sizeof(s.name), "%s", v.name());
        const Span<const UiNodeData> nodes = v.nodes();
        s.widgets.resize(nodes.size());
        s.arena.clear();
        s.arena.pushBack('\0');
        s.nodeCount = static_cast<u32>(nodes.size());
        for (u32 i = 0; i < nodes.size(); ++i) {
            initWidget(s, si, i, nodes[i], nodes[i].type == static_cast<u8>(UiNodeType::Input) ? "" : v.string(nodes[i].textOffset));
        }
        for (u32 i = 0; i < nodes.size(); ++i) {
            const u16 p = nodes[i].parent;
            if (p != kUiNoNode && p < nodes.size() && p != i) {
                attachChild(s, p, i);
            } else if (!(nodes[i].flags & resource::UiNodeFlag_Template) && s.root == kUiNoWidget) {
                s.root = i;
            }
        }
        if (s.root == kUiNoWidget) return false;
        // binding
        s.bindings.clear();
        for (const resource::UiBindingData& b : v.bindings()) {
            if (b.node >= nodes.size()) continue;
            Binding bd;
            const char* path = v.string(b.pathOffset);
            bd.pathHash = fnv1a64(path);
            bd.pathOff = arenaAdd(s.arena, path);
            bd.node = b.node;
            bd.attr = static_cast<UiBindAttr>(b.attr);
            if (std::strncmp(path, "item.", 5) == 0) {
                bd.item = true;
                bd.fieldKey = fnv1a64(path + 5);
            }
            s.bindings.pushBack(bd);
        }
        // list
        s.lists.clear();
        for (u32 i = 0; i < nodes.size(); ++i) {
            if (nodes[i].type != static_cast<u8>(UiNodeType::List)) continue;
            ListState ls;
            ls.widget = i;
            ls.tplNode = nodes[i].templateNode;
            ls.horizontal = (nodes[i].flags & resource::UiNodeFlag_Horizontal) != 0;
            ls.spacingDp = nodes[i].spacing;
            if (ls.tplNode < nodes.size()) {
                // cay template lien tiep: dem con chau (parent >= tplNode)
                u32 cnt = 1;
                for (u32 k = ls.tplNode + 1; k < nodes.size(); ++k) {
                    const u16 p = nodes[k].parent;
                    if (p == kUiNoNode || p < ls.tplNode || p >= ls.tplNode + cnt) break;
                    ++cnt;
                }
                ls.tplCount = cnt;
                const resource::UiDim& dim = ls.horizontal ? nodes[ls.tplNode].width : nodes[ls.tplNode].height;
                ls.itemDp = dim.unit == resource::UiUnit_Point ? dim.value : 40.0f;
            } else {
                ls.tplNode = kUiNoNode;
            }
            s.widgets[i].list = static_cast<u32>(s.lists.size());
            s.lists.pushBack(static_cast<ListState&&>(ls));
        }
        s.layoutDirty = true;
        // ap gia tri view model da co (hot-reload)
        s.vm.forEach([&](const u64& key, VmValue& val) { applyVm(s, key, val); });
        return true;
    }

    void destroyWidgets(Screen& s) {
        for (u32 i = 0; i < s.widgets.size(); ++i) {
            if (s.widgets[i].yg) YGNodeFree(s.widgets[i].yg);
            s.widgets[i].yg = nullptr;
        }
        s.widgets.clear();
        s.lists.clear();
        s.bindings.clear();
        s.root = kUiNoWidget;
        if (capScreen < screens.size() && &screens[capScreen] == &s) {
            capScreen = ~0u;
            capWidget = kUiNoWidget;
        }
        if (focusScreen < screens.size() && &screens[focusScreen] == &s) blur();
    }

    // --- view model ---
    void applyVm(Screen& s, u64 pathHash, const VmValue& v) {
        char num[32];
        const char* text = v.kind == 0 ? s.vmArena.data() + v.strOff : num;
        if (v.kind == 1) std::snprintf(num, sizeof(num), "%g", v.num);
        if (v.kind == 2) std::snprintf(num, sizeof(num), "%s", v.b ? "true" : "false");
        const bool truthy = v.kind == 2 ? v.b : v.kind == 1 ? v.num != 0.0 : text[0] != '\0' && std::strcmp(text, "false") != 0;
        for (const Binding& b : s.bindings) {
            if (b.item || b.pathHash != pathHash || b.node >= s.widgets.size()) continue;
            Widget& w = s.widgets[b.node];
            switch (b.attr) {
            case UiBindAttr::Text: setWidgetText(s, b.node, text); break;
            case UiBindAttr::Visible: setWidgetVisible(s, b.node, truthy); break;
            case UiBindAttr::Opacity: w.opacity = v.kind == 1 ? static_cast<f32>(v.num) : (truthy ? 1.0f : 0.0f); break;
            case UiBindAttr::Color:
                if (v.kind == 0) w.d.color = parseColor(text, w.d.color);
                break;
            case UiBindAttr::Image:
                if (v.kind == 0) w.texImage = textureFor(resource::makeAssetId(text));
                break;
            case UiBindAttr::Items:
            default: break;
            }
        }
    }
    static u32 parseColor(const char* s, u32 fallback) {
        if (!s || s[0] != '#') return fallback;
        const usize n = std::strlen(s + 1);
        if (n != 6 && n != 8) return fallback;
        u32 v = 0;
        for (usize i = 1; i <= n; ++i) {
            const char c = s[i];
            u32 d;
            if (c >= '0' && c <= '9') d = static_cast<u32>(c - '0');
            else if (c >= 'a' && c <= 'f') d = static_cast<u32>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = static_cast<u32>(c - 'A' + 10);
            else return fallback;
            v = (v << 4) | d;
        }
        if (n == 6) v = (v << 8) | 0xFFu;
        // v = RRGGBBAA -> RGBA8 little-endian (R byte thap)
        return ((v >> 24) & 0xFFu) | (((v >> 16) & 0xFFu) << 8) | (((v >> 8) & 0xFFu) << 16) | ((v & 0xFFu) << 24);
    }
    void setWidgetText(Screen& s, u32 wi, const char* text) {
        Widget& w = s.widgets[wi];
        if (std::strcmp(s.arena.data() + w.textOff, text) == 0) return;
        w.textOff = arenaAdd(s.arena, text);
        if (w.yg) YGNodeMarkDirty(w.yg);
        s.layoutDirty = true;
    }
    void setWidgetVisible(Screen& s, u32 wi, bool vis) {
        Widget& w = s.widgets[wi];
        if (w.visible == vis) return;
        w.visible = vis;
        YGNodeStyleSetDisplay(w.yg, vis ? YGDisplayFlex : YGDisplayNone);
        s.layoutDirty = true;
    }
    VmValue& vmSlot(Screen& s, const char* path) {
        const u64 h = fnv1a64(path);
        return s.vm.getOrCreate(h);
    }

    // vmArena chi them -> gom lai: giu chuoi cua vm va cac list, cap nhat offset
    void compactVmArena(Screen& s) {
        Vector<char> fresh{systemAllocator(), MemTag::Ui};
        fresh.reserve(s.vmArena.size() / 2);
        fresh.pushBack('\0');
        s.vm.forEach([&](const u64&, VmValue& v) {
            if (v.kind == 0) v.strOff = arenaAdd(fresh, s.vmArena.data() + v.strOff);
        });
        for (ListState& ls : s.lists) {
            for (ListField& f : ls.fields) f.valueOff = arenaAdd(fresh, s.vmArena.data() + f.valueOff);
        }
        s.vmArena = static_cast<Vector<char>&&>(fresh);
    }

    // --- list ao hoa ---
    ListState* listByPath(Screen& s, u64 pathHash) {
        for (const Binding& b : s.bindings) {
            if (b.attr == UiBindAttr::Items && b.pathHash == pathHash && b.node < s.widgets.size()) {
                const u32 li = s.widgets[b.node].list;
                if (li < s.lists.size()) return &s.lists[li];
            }
        }
        return nullptr;
    }
    // tao 1 hang = clone cay template; tra ve widget goc hang
    u32 makeRow(Screen& s, u32 si, ListState& ls) {
        if (!ls.pool.empty()) {
            const u32 r = ls.pool[ls.pool.size() - 1];
            ls.pool.popBack();
            return r;
        }
        const u32 base = static_cast<u32>(s.widgets.size());
        s.widgets.resize(base + ls.tplCount);
        for (u32 k = 0; k < ls.tplCount; ++k) {
            const Widget& src = s.widgets[ls.tplNode + k];
            UiNodeData d = src.d;
            d.flags = static_cast<u16>(d.flags & ~static_cast<u16>(resource::UiNodeFlag_Template));
            if (k == 0) d.type = static_cast<u8>(UiNodeType::Panel);
            initWidget(s, si, base + k, d, s.arena.data() + src.textOff);
            s.widgets[base + k].rowRoot = base;
        }
        for (u32 k = 1; k < ls.tplCount; ++k) {
            const u16 p = s.widgets[ls.tplNode + k].d.parent;
            attachChild(s, base + static_cast<u32>(p - ls.tplNode), base + k);
        }
        s.widgets[base].parent = ls.widget;
        // kich thuoc hang: truc cuon co dinh, truc kia theo List
        return base;
    }
    void bindRow(Screen& s, ListState& ls, u32 row, i32 item) {
        for (u32 k = 0; k < ls.tplCount; ++k) {
            s.widgets[row + k].itemIndex = item;
            s.widgets[row + k].visible = (s.widgets[ls.tplNode + k].d.flags & resource::UiNodeFlag_Visible) != 0;
            YGNodeStyleSetDisplay(s.widgets[row + k].yg, s.widgets[row + k].visible ? YGDisplayFlex : YGDisplayNone);
        }
        if (item < 0 || item >= static_cast<i32>(ls.items.size())) return;
        const ListItem& it = ls.items[static_cast<usize>(item)];
        for (const Binding& b : s.bindings) {
            if (!b.item || b.node < ls.tplNode || b.node >= ls.tplNode + ls.tplCount) continue;
            const u32 wi = row + (b.node - ls.tplNode);
            const char* val = "";
            for (u32 f = 0; f < it.fieldCount; ++f) {
                const ListField& lf = ls.fields[it.fieldBegin + f];
                if (lf.key == b.fieldKey) {
                    val = s.vmArena.data() + lf.valueOff;
                    break;
                }
            }
            Widget& w = s.widgets[wi];
            switch (b.attr) {
            case UiBindAttr::Text: setWidgetText(s, wi, val); break;
            case UiBindAttr::Visible: setWidgetVisible(s, wi, val[0] && std::strcmp(val, "false") != 0 && std::strcmp(val, "0") != 0); break;
            case UiBindAttr::Color: w.d.color = parseColor(val, w.d.color); break;
            case UiBindAttr::Opacity: w.opacity = static_cast<f32>(std::atof(val)); break;
            case UiBindAttr::Image: w.texImage = val[0] ? textureFor(resource::makeAssetId(val)) : ~0u; break;
            default: break;
            }
        }
    }
    void updateList(Screen& s, u32 si, ListState& ls) {
        if (ls.tplNode == kUiNoNode || ls.tplCount == 0) return;
        // khong giu tham chieu Widget qua makeRow (s.widgets co the realloc)
        const UiRect listRect = s.widgets[ls.widget].rect;
        const bool listVisible = s.widgets[ls.widget].visible;
        const bool virtualized = (s.widgets[ls.widget].d.flags & resource::UiNodeFlag_Virtualized) != 0;
        const f32 dpv = dp();
        const f32 stride = (ls.itemDp + ls.spacingDp) * dpv;
        const f32 viewLen = ls.horizontal ? listRect.w : listRect.h;
        const f32 content = static_cast<f32>(ls.items.size()) * stride - ls.spacingDp * dpv;
        ls.scroll = clamp(ls.scroll, 0.0f, max(0.0f, content - viewLen));
        i32 first = 0, last = -1;
        if (stride > 0.0f && !ls.items.empty()) {
            first = static_cast<i32>(ls.scroll / stride);
            last = min(static_cast<i32>(ls.items.size()) - 1, static_cast<i32>((ls.scroll + viewLen) / stride));
            if (!virtualized) {
                first = 0;
                last = static_cast<i32>(ls.items.size()) - 1;
            }
        }
        const u32 need = last >= first ? static_cast<u32>(last - first + 1) : 0u;
        const bool rangeChanged = first != ls.first || need != ls.rows.size();
        if (rangeChanged || ls.dirty) {
            // tra het hang ve pool roi lay lai (don gian; pool giu widget)
            for (u32 r : ls.rows) ls.pool.pushBack(r);
            ls.rows.clear();
            for (u32 k = 0; k < need; ++k) {
                const u32 row = makeRow(s, si, ls);
                bindRow(s, ls, row, first + static_cast<i32>(k));
                ls.rows.pushBack(row);
            }
            // hang trong pool: an
            for (u32 r : ls.pool) {
                for (u32 k = 0; k < ls.tplCount; ++k) s.widgets[r + k].visible = false;
            }
            ls.first = first;
            ls.dirty = false;
        }
        // layout tung hang (goc Yoga rieng) + vi tri tuyet doi
        const f32 crossDp = (ls.horizontal ? listRect.h : listRect.w) / dpv;
        for (u32 k = 0; k < ls.rows.size(); ++k) {
            const u32 row = ls.rows[k];
            YGNodeRef rn = s.widgets[row].yg;
            if (ls.horizontal) {
                YGNodeStyleSetWidth(rn, ls.itemDp);
                YGNodeStyleSetHeight(rn, crossDp);
            } else {
                YGNodeStyleSetWidth(rn, crossDp);
                YGNodeStyleSetHeight(rn, ls.itemDp);
            }
            YGNodeCalculateLayout(rn, YGUndefined, YGUndefined, YGDirectionLTR);
            const f32 along = static_cast<f32>(ls.first + static_cast<i32>(k)) * stride - ls.scroll;
            const f32 ox = ls.horizontal ? listRect.x + along : listRect.x;
            const f32 oy = ls.horizontal ? listRect.y : listRect.y + along;
            computeRects(s, row, ox, oy, listVisible && visibleUp(s, ls.widget));
        }
        owner->m_stats.listRows += static_cast<u32>(ls.rows.size());
    }
    bool visibleUp(const Screen& s, u32 wi) const {
        while (wi != kUiNoWidget) {
            if (!s.widgets[wi].visible) return false;
            wi = s.widgets[wi].parent;
        }
        return true;
    }
    // rect tuyet doi (px) tu layout Yoga: goc cha + (left, top) * dp
    void computeRects(Screen& s, u32 wi, f32 ox, f32 oy, bool parentVisible) {
        Widget& w = s.widgets[wi];
        const f32 dpv = dp();
        w.rect.x = ox + YGNodeLayoutGetLeft(w.yg) * dpv;
        w.rect.y = oy + YGNodeLayoutGetTop(w.yg) * dpv;
        w.rect.w = YGNodeLayoutGetWidth(w.yg) * dpv;
        w.rect.h = YGNodeLayoutGetHeight(w.yg) * dpv;
        const bool vis = parentVisible && w.visible;
        if (w.d.type == static_cast<u8>(UiNodeType::List)) return; // hang dat o updateList
        for (u32 c = w.firstChild; c != kUiNoWidget; c = s.widgets[c].nextSibling) computeRects(s, c, w.rect.x, w.rect.y, vis);
    }

    void layoutScreen(Screen& s, u32 si) {
        if (s.root == kUiNoWidget) return;
        const f32 dpv = dp();
        if (s.layoutDirty) {
            YGNodeCalculateLayout(s.widgets[s.root].yg, static_cast<f32>(width) / dpv, static_cast<f32>(height) / dpv, YGDirectionLTR);
            s.layoutDirty = false;
        }
        computeRects(s, s.root, 0.0f, 0.0f, true);
        for (ListState& ls : s.lists) updateList(s, si, ls);
    }

    // --- hit test ---
    bool hittable(const Widget& w) const {
        if (w.d.type == static_cast<u8>(UiNodeType::Template) || w.d.type == static_cast<u8>(UiNodeType::Spacer)) return false;
        return (w.d.flags & resource::UiNodeFlag_HitTest) || w.d.backgroundColor != 0 || w.texBg != ~0u || w.texImage != ~0u;
    }
    bool contains(const UiRect& r, f32 x, f32 y) const { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
    // widget tren cung (ve sau) chua diem; onlyTap: chi widget nhan tap (Button/List)
    void hitWidget(const Screen& s, u32 wi, f32 x, f32 y, bool onlyTap, u32& best) const {
        const Widget& w = s.widgets[wi];
        if (!w.visible) return;
        if (w.d.type == static_cast<u8>(UiNodeType::Template)) return;
        const bool inside = contains(w.rect, x, y);
        if ((w.d.flags & resource::UiNodeFlag_Clip) && !inside) return;
        if (inside && (onlyTap ? (w.d.flags & resource::UiNodeFlag_HitTest) != 0 : hittable(w))) best = wi;
        if (w.d.type == static_cast<u8>(UiNodeType::List)) {
            if (!inside) return;
            const ListState& ls = s.lists[w.list];
            for (u32 r : ls.rows) hitWidget(s, r, x, y, onlyTap, best);
            return;
        }
        for (u32 c = w.firstChild; c != kUiNoWidget; c = s.widgets[c].nextSibling) hitWidget(s, c, x, y, onlyTap, best);
    }
    bool hitAny(f32 x, f32 y, bool onlyTap, u32& si, u32& wi) const {
        si = ~0u;
        wi = kUiNoWidget;
        for (u32 i = 0; i < screens.size(); ++i) {
            const Screen& s = screens[i];
            if (!s.alive || s.root == kUiNoWidget) continue;
            u32 best = kUiNoWidget;
            hitWidget(s, s.root, x, y, onlyTap, best);
            if (best != kUiNoWidget) {
                si = i;
                wi = best;
            }
        }
        return wi != kUiNoWidget;
    }
    u32 listAncestor(const Screen& s, u32 wi) const {
        while (wi != kUiNoWidget) {
            if (s.widgets[wi].d.type == static_cast<u8>(UiNodeType::List)) return wi;
            wi = s.widgets[wi].parent;
        }
        return kUiNoWidget;
    }
    void pushEvent(UiEventType type, u32 si, u32 wi, i32 index, const char* handler, const char* text = nullptr) {
        UiEvent e;
        e.type = type;
        e.screen = handleOf(si, screens[si].gen);
        e.widget = wi;
        e.index = index;
        std::snprintf(e.handler, sizeof(e.handler), "%s", handler ? handler : "");
        if (text) std::snprintf(e.text, sizeof(e.text), "%s", text);
        events.pushBack(e);
        ++owner->m_stats.events;
    }

    // --- ve ---
    void quad(f32 x0, f32 y0, f32 x1, f32 y1, f32 u0, f32 v0, f32 u1, f32 v1, u32 color) {
        if (verts.size() + 6 > cfg.maxVertices) return;
        verts.pushBack(Vertex{x0, y0, u0, v0, color});
        verts.pushBack(Vertex{x1, y0, u1, v0, color});
        verts.pushBack(Vertex{x1, y1, u1, v1, color});
        verts.pushBack(Vertex{x0, y0, u0, v0, color});
        verts.pushBack(Vertex{x1, y1, u1, v1, color});
        verts.pushBack(Vertex{x0, y1, u0, v1, color});
    }
    void batch(u32 tex, bool mask, const Clip& clip) {
        if (!batches.empty()) {
            Batch& b = batches[batches.size() - 1];
            if (b.tex == tex && b.mask == mask && sameClip(b.clip, clip)) {
                b.count = static_cast<u32>(verts.size()) - b.first;
                return;
            }
            b.count = static_cast<u32>(verts.size()) - b.first;
            if (b.count == 0) batches.popBack();
        }
        Batch nb;
        nb.tex = tex;
        nb.mask = mask;
        nb.clip = clip;
        nb.first = static_cast<u32>(verts.size());
        batches.pushBack(nb);
    }
    void closeBatch() {
        if (!batches.empty()) {
            Batch& b = batches[batches.size() - 1];
            b.count = static_cast<u32>(verts.size()) - b.first;
            if (b.count == 0) batches.popBack();
        }
    }
    void drawImage(const UiRect& r, u32 tex, u16 slice, u32 color, const Clip& clip) {
        batch(tex, false, clip);
        const Texture& t = textures[tex];
        if (slice == 0 || t.width == 0 || r.w < 2.0f * slice || r.h < 2.0f * slice) {
            quad(r.x, r.y, r.x + r.w, r.y + r.h, 0.0f, 0.0f, 1.0f, 1.0f, color);
            return;
        }
        const f32 sp = static_cast<f32>(slice) * dp(); // bien tren man hinh (px)
        const f32 su = static_cast<f32>(slice) / static_cast<f32>(t.width), sv = static_cast<f32>(slice) / static_cast<f32>(t.height);
        const f32 xs[4] = {r.x, r.x + sp, r.x + r.w - sp, r.x + r.w};
        const f32 ys[4] = {r.y, r.y + sp, r.y + r.h - sp, r.y + r.h};
        const f32 us[4] = {0.0f, su, 1.0f - su, 1.0f};
        const f32 vs4[4] = {0.0f, sv, 1.0f - sv, 1.0f};
        for (u32 j = 0; j < 3; ++j) {
            for (u32 i = 0; i < 3; ++i) quad(xs[i], ys[j], xs[i + 1], ys[j + 1], us[i], vs4[j], us[i + 1], vs4[j + 1], color);
        }
    }
    // textOverride: ve chuoi khac chu cua widget (placeholder/mat khau). caretX/Y/H: vi tri cuoi chu (con tro Input);
    // chuoi rong + caret -> chi tinh vi tri dau dong, khong ve.
    void drawText(const Screen& s, const Widget& w, const UiRect& r, u32 color, const Clip& clip, const char* textOverride = nullptr,
                  f32* caretX = nullptr, f32* caretY = nullptr, f32* caretH = nullptr) {
        if (!fontCount) return;
        const char* text = textOverride ? textOverride : s.arena.data() + w.textOff;
        if (!text[0] && !caretX) return;
        const f32 dpv = dp();
        const u32 font = fontByName(str(s, w.d.fontOffset));
        const u32 sizePx = max(1u, static_cast<u32>(w.d.fontSize * dpv + 0.5f));
        const f32 padL = w.d.padding[0] * dpv, padT = w.d.padding[1] * dpv, padR = w.d.padding[2] * dpv, padB = w.d.padding[3] * dpv;
        const f32 boxW = r.w - padL - padR, boxH = r.h - padT - padB;
        layoutText(font, sizePx, text, std::strlen(text), boxW > 0.0f ? boxW : -1.0f, w.d.maxLines,
                   (w.d.flags & resource::UiNodeFlag_Ellipsis) != 0, lineScratch);
        const SizeMetrics m = metricsFor(font, sizePx);
        const usize nLines = lineScratch.empty() ? 1u : lineScratch.size();
        const f32 totalH = static_cast<f32>(nLines) * m.lineHeight;
        f32 y = r.y + padT;
        if (w.d.valign == 1) y += (boxH - totalH) * 0.5f;
        else if (w.d.valign == 2) y += boxH - totalH;
        if (caretX) {
            *caretX = floor(r.x + padL + (w.d.textAlign == 1 ? boxW * 0.5f : w.d.textAlign == 2 ? boxW : 0.0f) + 0.5f);
            *caretY = y;
            *caretH = m.lineHeight;
        }
        if (!text[0]) return;
        batch(1, true, clip);
        const f32 inv = 1.0f / static_cast<f32>(atlasSize);
        for (const TextLine& ln : lineScratch) {
            f32 x = r.x + padL;
            if (w.d.textAlign == 1) x += (boxW - ln.width) * 0.5f;
            else if (w.d.textAlign == 2) x += boxW - ln.width;
            x = floor(x + 0.5f);
            const f32 base = floor(y + m.ascender + 0.5f);
            usize i = ln.begin;
            auto put = [&](u32 cp) {
                const Glyph* g = glyph(font, sizePx, cp);
                if (g->w && g->h) {
                    const f32 gx = x + static_cast<f32>(g->bearingX), gy = base - static_cast<f32>(g->bearingY);
                    quad(gx, gy, gx + static_cast<f32>(g->w), gy + static_cast<f32>(g->h), static_cast<f32>(g->x) * inv,
                         static_cast<f32>(g->y) * inv, static_cast<f32>(g->x + g->w) * inv, static_cast<f32>(g->y + g->h) * inv, color);
                    ++owner->m_stats.glyphs;
                }
                x += g->advance;
            };
            while (i < ln.end) {
                u32 cp = 0;
                i += decodeUtf8(text + i, ln.end - i, cp);
                put(cp);
            }
            if (ln.ellipsis) {
                const Glyph* dot = glyph(font, sizePx, 0x2026);
                if (dot->w || dot->h) put(0x2026);
                else {
                    put('.');
                    put('.');
                    put('.');
                }
            }
            if (caretX) {
                *caretX = x;
                *caretY = y;
            }
            y += m.lineHeight;
        }
    }
    void drawWidget(Screen& s, u32 wi, Clip clip, f32 opacity) {
        Widget& w = s.widgets[wi];
        if (!w.visible || w.d.type == static_cast<u8>(UiNodeType::Template)) return;
        opacity *= w.opacity;
        if (opacity <= 0.001f) return;
        const UiRect& r = w.rect;
        if (w.d.flags & resource::UiNodeFlag_Clip) clip = clipIntersect(clip, Clip{r.x, r.y, r.x + r.w, r.y + r.h});
        if (clipEmpty(clip)) return;
        if (r.x + r.w <= clip.x0 || r.y + r.h <= clip.y0 || r.x >= clip.x1 || r.y >= clip.y1) {
            if (w.d.type != static_cast<u8>(UiNodeType::Panel)) return; // panel co the chua con absolute ngoai rect
        }
        ++owner->m_stats.widgetsDrawn;
        u32 tint = mulAlpha(w.d.tint, opacity);
        if (w.pressed) tint = mulColor(tint, 0xFFB0B0B0u);
        if (w.d.backgroundColor) {
            batch(0, false, clip);
            quad(r.x, r.y, r.x + r.w, r.y + r.h, 0.5f, 0.5f, 0.5f, 0.5f, mulColor(mulAlpha(w.d.backgroundColor, opacity), w.pressed ? 0xFFB0B0B0u : 0xFFFFFFFFu));
        }
        if (w.texBg != ~0u) drawImage(r, w.texBg, w.d.slice, tint, clip);
        if (w.d.type == static_cast<u8>(UiNodeType::Image) && w.texImage != ~0u) drawImage(r, w.texImage, w.d.slice, tint, clip);
        if (w.d.type == static_cast<u8>(UiNodeType::Text) || w.d.type == static_cast<u8>(UiNodeType::Button)) {
            drawText(s, w, r, mulAlpha(w.d.color, opacity), clip);
        } else if (w.d.type == static_cast<u8>(UiNodeType::Input)) {
            drawInput(s, wi, r, opacity, clip);
        }
        if (w.d.type == static_cast<u8>(UiNodeType::List)) {
            const Clip lc = clipIntersect(clip, Clip{r.x, r.y, r.x + r.w, r.y + r.h});
            if (clipEmpty(lc)) return;
            for (u32 row : s.lists[w.list].rows) drawWidget(s, row, lc, opacity);
            return;
        }
        for (u32 c = w.firstChild; c != kUiNoWidget; c = s.widgets[c].nextSibling) drawWidget(s, c, clip, opacity);
    }

    // Input: gia tri (hoac placeholder mo khi rong; mat khau -> '*'), con tro nhay 0,6/1 s khi focus.
    void drawInput(const Screen& s, u32 wi, const UiRect& r, f32 opacity, const Clip& clip) {
        const Widget& w = s.widgets[wi];
        const bool foc = focusScreen < screens.size() && &screens[focusScreen] == &s && focusWidget == wi;
        const char* val = s.arena.data() + w.textOff;
        f32 cx = r.x, cy = r.y, ch = r.h;
        if (!val[0]) {
            const resource::UiLayoutView v = resource::UiLayoutView::parse(s.blob.span());
            drawText(s, w, r, mulAlpha(w.d.color, opacity * 0.45f), clip, v.string(w.d.textOffset));
            drawText(s, w, r, 0, clip, "", &cx, &cy, &ch); // chi lay vi tri dau dong
        } else {
            char masked[256];
            const char* shown = val;
            if (w.d.flags & resource::UiNodeFlag_Password) {
                usize n = 0;
                for (const char* p = val; *p && n + 1 < sizeof(masked); ++p) {
                    if ((static_cast<u8>(*p) & 0xC0u) != 0x80u) masked[n++] = '*';
                }
                masked[n] = '\0';
                shown = masked;
            }
            drawText(s, w, r, mulAlpha(w.d.color, opacity), clip, shown, &cx, &cy, &ch);
        }
        if (foc && caretTime - floor(caretTime) < 0.6f) {
            batch(0, false, clip);
            const f32 cw = max(1.0f, floor(dp() + 0.5f));
            quad(cx, cy, cx + cw, cy + ch, 0.5f, 0.5f, 0.5f, 0.5f, mulAlpha(w.d.color, opacity));
        }
    }

    bool initGpu() {
        const DeviceCaps& caps = dev->caps();
        ShaderDesc vsd;
        vsd.stage = ShaderStage::Vertex;
        vsd.bytecode = pickBlob(caps.backend, Span<const u8>(k_ui_vert_spv, k_ui_vert_spv_size), Span<const u8>(k_ui_vert_msl, k_ui_vert_msl_size),
                                Span<const u8>(k_ui_vert_glsl, k_ui_vert_glsl_size));
        vsd.debugName = "ui.vert";
        ShaderDesc fsd;
        fsd.stage = ShaderStage::Fragment;
        fsd.bytecode = pickBlob(caps.backend, Span<const u8>(k_ui_frag_spv, k_ui_frag_spv_size), Span<const u8>(k_ui_frag_msl, k_ui_frag_msl_size),
                                Span<const u8>(k_ui_frag_glsl, k_ui_frag_glsl_size));
        fsd.debugName = "ui.frag";
        vs = dev->createShader(vsd);
        fs = dev->createShader(fsd);
        const u8 vsfs = static_cast<u8>((1u << static_cast<u8>(ShaderStage::Vertex)) | (1u << static_cast<u8>(ShaderStage::Fragment)));
        const BindGroupLayoutEntry le0{0, BindingType::UniformBuffer, 1, vsfs};
        BindGroupLayoutDesc ld;
        ld.entries = Span<const BindGroupLayoutEntry>(&le0, 1);
        ld.debugName = "ui_ubo_layout";
        layoutUbo = dev->createBindGroupLayout(ld);
        const BindGroupLayoutEntry le1[2] = {{0, BindingType::SampledTexture, 1, static_cast<u8>(1u << static_cast<u8>(ShaderStage::Fragment))},
                                             {1, BindingType::Sampler, 1, static_cast<u8>(1u << static_cast<u8>(ShaderStage::Fragment))}};
        ld.entries = Span<const BindGroupLayoutEntry>(le1, 2);
        ld.debugName = "ui_tex_layout";
        layoutTex = dev->createBindGroupLayout(ld);
        SamplerDesc sd;
        sd.minFilter = sd.magFilter = Filter::Linear;
        sd.mipFilter = Filter::Nearest;
        sd.addressU = sd.addressV = sd.addressW = AddressMode::ClampToEdge;
        sampler = dev->createSampler(sd);
        if (!vs.isValid() || !fs.isValid() || !layoutUbo.isValid() || !layoutTex.isValid() || !sampler.isValid()) return false;
        uboStride = alignUp(static_cast<u64>(sizeof(UiUbo)), static_cast<u64>(caps.uniformBufferAlignment));
        slots.resize(cfg.framesInFlight ? cfg.framesInFlight : 1u);
        for (Slot& sl : slots) {
            BufferDesc bd;
            bd.size = static_cast<u64>(cfg.maxVertices) * sizeof(Vertex);
            bd.usage = BufferUsage::Vertex;
            bd.memory = MemoryUsage::CpuToGpu;
            bd.debugName = "ui_vb";
            sl.vb = dev->createBuffer(bd);
            bd.size = uboStride * 2;
            bd.usage = BufferUsage::Uniform;
            bd.debugName = "ui_ubo";
            sl.ubo = dev->createBuffer(bd);
            for (u32 k = 0; k < 2; ++k) {
                BindGroupEntry e;
                e.binding = 0;
                e.buffer = sl.ubo;
                e.bufferOffset = uboStride * k;
                e.bufferRange = sizeof(UiUbo);
                BindGroupDesc gd;
                gd.layout = layoutUbo;
                gd.entries = Span<const BindGroupEntry>(&e, 1);
                gd.debugName = k == 0 ? "ui_image" : "ui_mask";
                (k == 0 ? sl.groupImage : sl.groupMask) = dev->createBindGroup(gd);
            }
            if (!sl.vb.isValid() || !sl.ubo.isValid() || !sl.groupImage.isValid() || !sl.groupMask.isValid()) return false;
        }
        const VertexBinding binding{static_cast<u32>(sizeof(Vertex)), false};
        const VertexAttribute attrs[] = {{0, 0, Format::RG32_FLOAT, 0}, {1, 0, Format::RG32_FLOAT, 8}, {2, 0, Format::RGBA8_UNORM, 16}};
        ColorTargetState ct;
        ct.format = caps.swapchainFormat;
        ct.blendEnable = true;
        ct.srcColor = BlendFactor::SrcAlpha;
        ct.dstColor = BlendFactor::OneMinusSrcAlpha;
        ct.srcAlpha = BlendFactor::One;
        ct.dstAlpha = BlendFactor::OneMinusSrcAlpha;
        const BindGroupLayoutHandle layouts[2] = {layoutUbo, layoutTex};
        RenderPipelineDesc pd;
        pd.vertex = vs;
        pd.fragment = fs;
        pd.vertexBindings = Span<const VertexBinding>(&binding, 1);
        pd.vertexAttributes = Span<const VertexAttribute>(attrs, 3);
        pd.bindGroupLayouts = Span<const BindGroupLayoutHandle>(layouts, 2);
        pd.colorTargets = Span<const ColorTargetState>(&ct, 1);
        pd.depthStencil.format = Format::Undefined;
        pd.depthStencil.depthTest = false;
        pd.depthStencil.depthWrite = false;
        pd.cullMode = CullMode::None;
        pd.topology = PrimitiveTopology::TriangleList;
        pd.debugName = "ui";
        pso = dev->createRenderPipeline(pd);
        if (!pso.isValid()) return false;
        // texture trang + atlas chu
        {
            TextureDesc td;
            td.width = td.height = 1;
            td.format = Format::RGBA8_UNORM;
            td.usage = TextureUsage::Sampled | TextureUsage::TransferDst;
            td.debugName = "ui_white";
            Texture white;
            white.tex = dev->createTexture(td);
            white.width = white.height = 1;
            const u8 px[4] = {255, 255, 255, 255};
            BufferDesc bd;
            bd.size = 4;
            bd.usage = BufferUsage::TransferSrc;
            bd.memory = MemoryUsage::CpuToGpu;
            Upload up;
            up.staging = dev->createBuffer(bd, Span<const u8>(px, 4));
            up.tex = white.tex;
            uploads.pushBack(up);
            white.group = makeTexGroup(white.tex);
            textures[0] = white;
            td.width = td.height = atlasSize;
            td.format = Format::R8_UNORM;
            td.debugName = "ui_glyphs";
            Texture at;
            at.tex = dev->createTexture(td);
            at.width = at.height = atlasSize;
            at.group = makeTexGroup(at.tex);
            textures[1] = at;
            if (!white.tex.isValid() || !at.tex.isValid() || !white.group.isValid() || !at.group.isValid()) return false;
        }
        return true;
    }
    void shutdownGpu() {
        if (!dev) return;
        for (Upload& up : uploads) dev->destroyBuffer(up.staging);
        uploads.clear();
        for (Texture& t : textures) {
            if (t.group.isValid()) dev->destroyBindGroup(t.group);
            if (t.tex.isValid()) dev->destroyTexture(t.tex);
        }
        textures.clear();
        for (Slot& sl : slots) {
            if (sl.groupImage.isValid()) dev->destroyBindGroup(sl.groupImage);
            if (sl.groupMask.isValid()) dev->destroyBindGroup(sl.groupMask);
            if (sl.vb.isValid()) dev->destroyBuffer(sl.vb);
            if (sl.ubo.isValid()) dev->destroyBuffer(sl.ubo);
        }
        slots.clear();
        if (pso.isValid()) dev->destroyPipeline(pso);
        if (sampler.isValid()) dev->destroySampler(sampler);
        if (layoutUbo.isValid()) dev->destroyBindGroupLayout(layoutUbo);
        if (layoutTex.isValid()) dev->destroyBindGroupLayout(layoutTex);
        if (vs.isValid()) dev->destroyShader(vs);
        if (fs.isValid()) dev->destroyShader(fs);
    }
};

// ---------------------------------------------------------------------------
UiSystem::~UiSystem() {
    if (m_impl) shutdown();
}

bool UiSystem::init(Device* dev, resource::ResourceSystem* res, const UiConfig& cfg) {
    TE_ASSERT(!m_impl);
    m_impl = systemAllocator().create<Impl>(MemTag::Ui);
    Impl* im = m_impl;
    im->owner = this;
    im->cfg = cfg;
    im->dev = dev;
    im->res = res;
    im->atlasSize = cfg.glyphAtlasSize ? cfg.glyphAtlasSize : 1024u;
    im->atlas.resize(static_cast<usize>(im->atlasSize) * im->atlasSize);
    std::memset(im->atlas.data(), 0, im->atlas.size());
    im->textures.resize(2);
    if (FT_Init_FreeType(&im->ft) != 0) {
        TE_LOG_ERROR("ui", "FreeType: khong khoi tao duoc");
        shutdown();
        return false;
    }
    im->ygConfig = YGConfigNew();
    YGConfigSetContext(im->ygConfig, im);
    YGConfigSetUseWebDefaults(im->ygConfig, false);
    if (cfg.dpScale > 0.0f) m_dp = cfg.dpScale;
    YGConfigSetPointScaleFactor(im->ygConfig, 0.0f); // lam tron do ta tu lam theo px
    if (res) im->changeSerial = res->changeSerial();
    if (dev && !im->initGpu()) {
        TE_LOG_ERROR("ui", "khong tao duoc tai nguyen GPU");
        shutdown();
        return false;
    }
    im->verts.reserve(4096);
    TE_LOG_INFO("ui", "init: Yoga + FreeType, atlas chu %u^2, %s", im->atlasSize, dev ? "co GPU" : "headless");
    return true;
}

void UiSystem::shutdown() {
    if (!m_impl) return;
    Impl* im = m_impl;
    closeAll();
    im->shutdownGpu();
    for (u32 i = 0; i < im->fontCount; ++i) {
        if (im->fonts[i].face) FT_Done_Face(im->fonts[i].face);
        im->fonts[i].face = nullptr;
    }
    im->fontCount = 0;
    if (im->ygConfig) YGConfigFree(im->ygConfig);
    if (im->ft) FT_Done_FreeType(im->ft);
    systemAllocator().destroy(im, MemTag::Ui);
    m_impl = nullptr;
    TE_LOG_DEBUG("ui", "shutdown");
}

// --- font ---
FontHandle UiSystem::loadFontTtf(Span<const u8> ttf, const char* name) {
    Impl* im = m_impl;
    if (!im || ttf.empty() || im->fontCount >= kMaxFonts) return {};
    Impl::Font& f = im->fonts[im->fontCount];
    f.data.clear();
    f.data.append(ttf);
    if (FT_New_Memory_Face(im->ft, f.data.data(), static_cast<FT_Long>(f.data.size()), 0, &f.face) != 0) {
        TE_LOG_ERROR("ui", "font '%s': FreeType khong doc duoc", name ? name : "?");
        f.face = nullptr;
        return {};
    }
    std::snprintf(f.name, sizeof(f.name), "%s", name ? name : "");
    f.sizePx = 0;
    const u32 idx = im->fontCount++;
    TE_LOG_INFO("ui", "font '%s': %s %s, %ld glyph%s", f.name, f.face->family_name ? f.face->family_name : "?",
                f.face->style_name ? f.face->style_name : "", static_cast<long>(f.face->num_glyphs), idx == 0 ? " (mac dinh)" : "");
    return FontHandle{idx + 1};
}

FontHandle UiSystem::loadFont(Span<const u8> blob) {
    const resource::FontView v = resource::FontView::parse(blob);
    if (!v.valid()) {
        TE_LOG_ERROR("ui", "asset font khong hop le");
        return {};
    }
    return loadFontTtf(v.data(), v.name());
}

FontHandle UiSystem::loadFontAsset(const char* logicalPath) {
    if (!m_impl || !m_impl->res) return {};
    Vector<u8> blob{systemAllocator(), MemTag::Ui};
    if (!m_impl->res->loadBlob(logicalPath, blob, resource::AssetType::Font)) {
        TE_LOG_WARN("ui", "font '%s': khong co trong pak", logicalPath);
        return {};
    }
    return loadFont(blob.span());
}

bool UiSystem::hasFont() const noexcept { return m_impl && m_impl->fontCount > 0; }

f32 UiSystem::measureText(const char* text, f32 fontSizeDp, f32 maxWidthPx, u32& linesOut, f32* heightOut) const {
    linesOut = 0;
    if (!m_impl || !m_impl->fontCount || !text) return 0.0f;
    Impl* im = m_impl;
    const u32 sizePx = max(1u, static_cast<u32>(fontSizeDp * m_dp + 0.5f));
    const f32 w = im->layoutText(0, sizePx, text, std::strlen(text), maxWidthPx, 0, false, im->lineScratch);
    linesOut = static_cast<u32>(im->lineScratch.size());
    if (heightOut) *heightOut = static_cast<f32>(linesOut) * im->metricsFor(0, sizePx).lineHeight;
    return w;
}

// --- man hinh ---
ScreenHandle UiSystem::open(Span<const u8> uib, AssetId asset) {
    Impl* im = m_impl;
    if (!im) return {};
    u32 si = ~0u;
    for (u32 i = 0; i < im->screens.size(); ++i) {
        if (!im->screens[i].alive) {
            si = i;
            break;
        }
    }
    if (si == ~0u) {
        if (im->screens.size() >= im->cfg.maxScreens) {
            TE_LOG_WARN("ui", "qua %u man hinh", im->cfg.maxScreens);
            return {};
        }
        im->screens.pushBack(Impl::Screen{});
        si = static_cast<u32>(im->screens.size() - 1);
    }
    Impl::Screen& s = im->screens[si];
    s.blob.clear();
    s.blob.append(uib);
    s.asset = asset;
    s.vm.clear();
    s.vmArena.clear();
    s.vmArena.pushBack('\0');
    s.root = kUiNoWidget;
    if (!im->build(s, si)) {
        TE_LOG_ERROR("ui", "uib khong hop le (asset %016llx)", static_cast<unsigned long long>(asset));
        im->destroyWidgets(s);
        return {};
    }
    s.alive = true;
    m_stats.screens++;
    TE_LOG_INFO("ui", "mo man hinh '%s': %u node, %u binding, %u list", s.name, s.nodeCount, static_cast<u32>(s.bindings.size()),
                static_cast<u32>(s.lists.size()));
    return Impl::handleOf(si, s.gen);
}

ScreenHandle UiSystem::openAsset(const char* logicalPath) {
    if (!m_impl || !m_impl->res) return {};
    Vector<u8> blob{systemAllocator(), MemTag::Ui};
    const AssetId id = resource::makeAssetId(logicalPath);
    if (!m_impl->res->loadBlob(id, blob, resource::AssetType::UiLayout)) {
        TE_LOG_WARN("ui", "man hinh '%s': khong co trong pak", logicalPath);
        return {};
    }
    return open(blob.span(), id);
}

void UiSystem::close(ScreenHandle h) {
    Impl* im = m_impl;
    const u32 si = im ? im->screenIndex(h) : ~0u;
    if (si == ~0u) return;
    Impl::Screen& s = im->screens[si];
    im->destroyWidgets(s);
    s.alive = false;
    s.gen = (s.gen + 1) & 0xFFFFu;
    if (!s.gen) s.gen = 1;
    s.blob.clear();
    if (m_stats.screens) --m_stats.screens;
}

void UiSystem::closeAll() {
    if (!m_impl) return;
    for (u32 i = 0; i < m_impl->screens.size(); ++i) {
        if (m_impl->screens[i].alive) close(Impl::handleOf(i, m_impl->screens[i].gen));
    }
}

bool UiSystem::valid(ScreenHandle h) const noexcept { return m_impl && m_impl->screenIndex(h) != ~0u; }
const char* UiSystem::screenName(ScreenHandle h) const noexcept {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    return si == ~0u ? "" : m_impl->screens[si].name;
}

// --- view model ---
bool UiSystem::set(ScreenHandle h, const char* path, const char* text) {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    if (si == ~0u || !path) return false;
    Impl::Screen& s = m_impl->screens[si];
    Impl::VmValue& v = m_impl->vmSlot(s, path);
    v.kind = 0;
    v.strOff = m_impl->arenaAdd(s.vmArena, text ? text : "");
    m_impl->applyVm(s, fnv1a64(path), v);
    return true;
}
bool UiSystem::set(ScreenHandle h, const char* path, f64 number) {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    if (si == ~0u || !path) return false;
    Impl::Screen& s = m_impl->screens[si];
    Impl::VmValue& v = m_impl->vmSlot(s, path);
    v.kind = 1;
    v.num = number;
    m_impl->applyVm(s, fnv1a64(path), v);
    return true;
}
bool UiSystem::set(ScreenHandle h, const char* path, bool value) {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    if (si == ~0u || !path) return false;
    Impl::Screen& s = m_impl->screens[si];
    Impl::VmValue& v = m_impl->vmSlot(s, path);
    v.kind = 2;
    v.b = value;
    m_impl->applyVm(s, fnv1a64(path), v);
    return true;
}
bool UiSystem::setItems(ScreenHandle h, const char* path, Span<const UiItem> items) {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    if (si == ~0u || !path) return false;
    Impl::Screen& s = m_impl->screens[si];
    Impl::ListState* ls = m_impl->listByPath(s, fnv1a64(path));
    if (!ls) {
        TE_LOG_WARN("ui", "'%s': khong co List items=\"{{%s}}\"", s.name, path);
        return false;
    }
    if (s.vmArena.size() > (256u << 10)) m_impl->compactVmArena(s);
    ls->items.clear();
    ls->fields.clear();
    for (const UiItem& it : items) {
        Impl::ListItem li;
        li.fieldBegin = static_cast<u32>(ls->fields.size());
        for (const UiField& f : it.fields) {
            Impl::ListField lf;
            lf.key = fnv1a64(f.key ? f.key : "");
            lf.valueOff = m_impl->arenaAdd(s.vmArena, f.value ? f.value : "");
            ls->fields.pushBack(lf);
        }
        li.fieldCount = static_cast<u32>(ls->fields.size()) - li.fieldBegin;
        ls->items.pushBack(li);
    }
    ls->dirty = true;
    return true;
}

// --- widget ---
u32 UiSystem::find(ScreenHandle h, const char* id) const {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    if (si == ~0u || !id) return kUiNoWidget;
    const Impl::Screen& s = m_impl->screens[si];
    const resource::UiLayoutView v = resource::UiLayoutView::parse(s.blob.span());
    for (u32 i = 0; i < s.nodeCount && i < s.widgets.size(); ++i) {
        if (std::strcmp(v.string(s.widgets[i].d.idOffset), id) == 0) return i;
    }
    return kUiNoWidget;
}
bool UiSystem::setText(ScreenHandle h, u32 wi, const char* text) {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    if (si == ~0u || wi >= m_impl->screens[si].widgets.size()) return false;
    m_impl->setWidgetText(m_impl->screens[si], wi, text ? text : "");
    return true;
}
bool UiSystem::setVisible(ScreenHandle h, u32 wi, bool vis) {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    if (si == ~0u || wi >= m_impl->screens[si].widgets.size()) return false;
    m_impl->setWidgetVisible(m_impl->screens[si], wi, vis);
    return true;
}
bool UiSystem::widgetRect(ScreenHandle h, u32 wi, UiRect& out) const {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    if (si == ~0u || wi >= m_impl->screens[si].widgets.size()) return false;
    out = m_impl->screens[si].widgets[wi].rect;
    return true;
}
const char* UiSystem::widgetText(ScreenHandle h, u32 wi) const {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    if (si == ~0u || wi >= m_impl->screens[si].widgets.size()) return "";
    const Impl::Screen& s = m_impl->screens[si];
    return s.arena.data() + s.widgets[wi].textOff;
}
u32 UiSystem::listRowCount(ScreenHandle h, u32 wi) const {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    if (si == ~0u || wi >= m_impl->screens[si].widgets.size()) return 0;
    const u32 li = m_impl->screens[si].widgets[wi].list;
    return li < m_impl->screens[si].lists.size() ? static_cast<u32>(m_impl->screens[si].lists[li].rows.size()) : 0u;
}
i32 UiSystem::listFirstItem(ScreenHandle h, u32 wi) const {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    if (si == ~0u || wi >= m_impl->screens[si].widgets.size()) return -1;
    const u32 li = m_impl->screens[si].widgets[wi].list;
    return li < m_impl->screens[si].lists.size() ? m_impl->screens[si].lists[li].first : -1;
}
bool UiSystem::scrollList(ScreenHandle h, u32 wi, f32 deltaPx) {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    if (si == ~0u || wi >= m_impl->screens[si].widgets.size()) return false;
    const u32 li = m_impl->screens[si].widgets[wi].list;
    if (li >= m_impl->screens[si].lists.size()) return false;
    m_impl->screens[si].lists[li].scroll += deltaPx;
    return true;
}

// --- input ---
bool UiSystem::hitTest(f32 x, f32 y) const {
    u32 si, wi;
    return m_impl && m_impl->hitAny(x, y, false, si, wi);
}

bool UiSystem::pointer(f32 x, f32 y, bool down) {
    Impl* im = m_impl;
    if (!im) return false;
    if (down && !im->ptrDown) { // bam xuong
        im->ptrDown = true;
        im->ptrScrolled = false;
        im->ptrStartX = im->ptrLastX = x;
        im->ptrStartY = im->ptrLastY = y;
        u32 si, wi;
        if (im->hitAny(x, y, true, si, wi)) {
            im->capScreen = si;
            im->capWidget = wi;
            if (im->screens[si].widgets[wi].d.type == static_cast<u8>(UiNodeType::Button)) im->screens[si].widgets[wi].pressed = true;
        } else if (im->hitAny(x, y, false, si, wi)) {
            im->capScreen = si; // tren panel: giu de app khong nhan click
            im->capWidget = kUiNoWidget;
            im->blur();
        } else {
            im->capScreen = ~0u;
            im->capWidget = kUiNoWidget;
            im->blur();
        }
    }
    const bool captured = im->capScreen != ~0u;
    if (down && im->ptrDown && captured) { // keo
        const f32 dx = x - im->ptrLastX, dy = y - im->ptrLastY;
        im->ptrLastX = x;
        im->ptrLastY = y;
        if (!im->ptrScrolled && (te::abs(x - im->ptrStartX) > kDragSlopPx || te::abs(y - im->ptrStartY) > kDragSlopPx)) {
            im->ptrScrolled = true;
            if (im->capWidget != kUiNoWidget) im->screens[im->capScreen].widgets[im->capWidget].pressed = false;
        }
        if (im->ptrScrolled && im->capScreen < im->screens.size() && im->capWidget != kUiNoWidget) {
            Impl::Screen& s = im->screens[im->capScreen];
            const u32 lw = im->listAncestor(s, im->capWidget);
            if (lw != kUiNoWidget) {
                Impl::ListState& ls = s.lists[s.widgets[lw].list];
                ls.scroll -= ls.horizontal ? dx : dy;
            }
        }
    }
    if (!down && im->ptrDown) { // nha
        im->ptrDown = false;
        if (captured && im->capScreen < im->screens.size() && im->capWidget != kUiNoWidget) {
            Impl::Screen& s = im->screens[im->capScreen];
            Impl::Widget& w = s.widgets[im->capWidget];
            w.pressed = false;
            if (!im->ptrScrolled && im->contains(w.rect, x, y)) {
                const resource::UiLayoutView v = resource::UiLayoutView::parse(s.blob.span());
                const u32 lw = im->listAncestor(s, im->capWidget);
                if (w.d.type == static_cast<u8>(UiNodeType::Input)) {
                    im->focusScreen = im->capScreen; // tap vao o nhap = focus (nut khac khong bo focus -> nut "Gui" doc duoc chu)
                    im->focusWidget = im->capWidget;
                    im->caretTime = 0.0f;
                } else if (w.d.type == static_cast<u8>(UiNodeType::Button) && w.itemIndex < 0) {
                    im->pushEvent(UiEventType::Tap, im->capScreen, im->capWidget, -1, v.string(w.d.onTapOffset));
                } else if (lw != kUiNoWidget) {
                    // hang cua List: index theo hang chua diem
                    const Impl::ListState& ls = s.lists[s.widgets[lw].list];
                    i32 idx = w.itemIndex;
                    if (idx < 0) {
                        for (u32 k = 0; k < ls.rows.size(); ++k) {
                            if (im->contains(s.widgets[ls.rows[k]].rect, x, y)) idx = ls.first + static_cast<i32>(k);
                        }
                    }
                    if (idx >= 0) {
                        im->pushEvent(UiEventType::ItemTap, im->capScreen, lw, idx, v.string(s.widgets[lw].d.onItemTapOffset));
                    }
                }
            }
        }
        const bool was = captured;
        im->capScreen = ~0u;
        im->capWidget = kUiNoWidget;
        return was;
    }
    return captured && down;
}

void UiSystem::wheel(f32 x, f32 y, f32 deltaLines) {
    Impl* im = m_impl;
    if (!im || deltaLines == 0.0f) return;
    u32 si, wi;
    if (!im->hitAny(x, y, false, si, wi)) return;
    Impl::Screen& s = im->screens[si];
    const u32 lw = im->listAncestor(s, wi);
    if (lw == kUiNoWidget) return;
    Impl::ListState& ls = s.lists[s.widgets[lw].list];
    ls.scroll -= deltaLines * 40.0f * m_dp;
}

bool UiSystem::pollEvent(UiEvent& out) {
    if (!m_impl || m_impl->events.empty()) return false;
    out = m_impl->events[0];
    m_impl->events.erase(0);
    return true;
}

// --- Input ---
bool UiSystem::focused() const noexcept { return m_impl && m_impl->hasFocus(); }

bool UiSystem::focus(ScreenHandle h, u32 wi) {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    if (si == ~0u || wi >= m_impl->screens[si].widgets.size()) return false;
    if (m_impl->screens[si].widgets[wi].d.type != static_cast<u8>(UiNodeType::Input)) return false;
    m_impl->focusScreen = si;
    m_impl->focusWidget = wi;
    m_impl->caretTime = 0.0f;
    return true;
}

void UiSystem::blur() {
    if (m_impl) m_impl->blur();
}

bool UiSystem::setInputText(ScreenHandle h, u32 wi, const char* text) {
    const u32 si = m_impl ? m_impl->screenIndex(h) : ~0u;
    if (si == ~0u || wi >= m_impl->screens[si].widgets.size()) return false;
    Impl::Screen& s = m_impl->screens[si];
    if (s.widgets[wi].d.type != static_cast<u8>(UiNodeType::Input)) return false;
    m_impl->setWidgetText(s, wi, text ? text : "");
    return true;
}

const char* UiSystem::focusedText() const noexcept {
    if (!m_impl || !m_impl->hasFocus()) return "";
    const Impl::Screen& s = m_impl->screens[m_impl->focusScreen];
    return s.arena.data() + s.widgets[m_impl->focusWidget].textOff;
}

bool UiSystem::setFocusedText(const char* text) {
    Impl* im = m_impl;
    if (!im || !im->hasFocus()) return false;
    Impl::Screen& s = im->screens[im->focusScreen];
    Impl::Widget& w = s.widgets[im->focusWidget];
    const usize maxLen = w.d.maxLength ? w.d.maxLength : 255u;
    char buf[512];
    usize n = 0;
    const char* src = text ? text : "";
    const usize len = std::strlen(src);
    for (usize i = 0; i < len;) { // cat theo ky tu UTF-8 nguyen ven, bo ky tu dieu khien
        u32 cp = 0;
        const usize adv = decodeUtf8(src + i, len - i, cp);
        if (adv == 0) break;
        if (cp >= 0x20 && cp != 0x7F) {
            if (n + adv > maxLen || n + adv > sizeof(buf) - 1) break;
            std::memcpy(buf + n, src + i, adv);
            n += adv;
        }
        i += adv;
    }
    buf[n] = '\0';
    if (std::strcmp(buf, s.arena.data() + w.textOff) == 0) return true;
    im->setWidgetText(s, im->focusWidget, buf);
    im->caretTime = 0.0f;
    const resource::UiLayoutView v = resource::UiLayoutView::parse(s.blob.span());
    if (w.d.onItemTapOffset) im->pushEvent(UiEventType::Change, im->focusScreen, im->focusWidget, -1, v.string(w.d.onItemTapOffset), buf);
    return true;
}

bool UiSystem::textInput(const char* utf8) {
    Impl* im = m_impl;
    if (!im || !utf8 || !im->hasFocus()) return false;
    Impl::Screen& s = im->screens[im->focusScreen];
    Impl::Widget& w = s.widgets[im->focusWidget];
    const char* cur = s.arena.data() + w.textOff;
    const usize maxLen = w.d.maxLength ? w.d.maxLength : 255u;
    char buf[512];
    usize n = std::strlen(cur);
    if (n > sizeof(buf) - 1) n = sizeof(buf) - 1;
    std::memcpy(buf, cur, n);
    const usize inLen = std::strlen(utf8);
    for (usize i = 0; i < inLen;) {
        u32 cp = 0;
        const usize adv = decodeUtf8(utf8 + i, inLen - i, cp);
        if (adv == 0) break;
        if (cp >= 0x20 && cp != 0x7F) { // bo ky tu dieu khien (Enter/Tab di qua key())
            if (n + adv > maxLen || n + adv > sizeof(buf) - 1) break;
            std::memcpy(buf + n, utf8 + i, adv);
            n += adv;
        }
        i += adv;
    }
    buf[n] = '\0';
    if (std::strcmp(buf, cur) == 0) return true;
    im->setWidgetText(s, im->focusWidget, buf);
    im->caretTime = 0.0f;
    const resource::UiLayoutView v = resource::UiLayoutView::parse(s.blob.span());
    if (w.d.onItemTapOffset) im->pushEvent(UiEventType::Change, im->focusScreen, im->focusWidget, -1, v.string(w.d.onItemTapOffset), buf);
    return true;
}

bool UiSystem::key(UiKey k) {
    Impl* im = m_impl;
    if (!im || !im->hasFocus()) return false;
    Impl::Screen& s = im->screens[im->focusScreen];
    Impl::Widget& w = s.widgets[im->focusWidget];
    const char* cur = s.arena.data() + w.textOff;
    const resource::UiLayoutView v = resource::UiLayoutView::parse(s.blob.span());
    switch (k) {
    case UiKey::Backspace: {
        usize n = std::strlen(cur);
        if (n == 0) return true;
        do {
            --n;
        } while (n > 0 && (static_cast<u8>(cur[n]) & 0xC0u) == 0x80u); // lui het byte noi tiep UTF-8
        char buf[512];
        if (n > sizeof(buf) - 1) n = sizeof(buf) - 1;
        std::memcpy(buf, cur, n);
        buf[n] = '\0';
        im->setWidgetText(s, im->focusWidget, buf);
        im->caretTime = 0.0f;
        if (w.d.onItemTapOffset) im->pushEvent(UiEventType::Change, im->focusScreen, im->focusWidget, -1, v.string(w.d.onItemTapOffset), buf);
        return true;
    }
    case UiKey::Enter: im->pushEvent(UiEventType::Submit, im->focusScreen, im->focusWidget, -1, v.string(w.d.onTapOffset), cur); return true;
    case UiKey::Escape: im->blur(); return true;
    }
    return false;
}

// --- frame ---
void UiSystem::update(f32 dt, u32 width, u32 height) {
    Impl* im = m_impl;
    if (!im) return;
    im->caretTime += max(dt, 0.0f);
    if (im->caretTime > 1000.0f) im->caretTime -= 1000.0f;
    Stopwatch sw;
    if (im->cfg.dpScale <= 0.0f && width && height) {
        const f32 s = clamp(min(static_cast<f32>(width) / 1280.0f, static_cast<f32>(height) / 720.0f), 0.5f, 4.0f);
        if (s != m_dp) {
            m_dp = s;
            for (Impl::Screen& sc : im->screens) {
                if (!sc.alive) continue;
                sc.layoutDirty = true;
                for (Impl::Widget& w : sc.widgets) {
                    if (w.yg && Impl::textLike(w.d.type)) YGNodeMarkDirty(w.yg);
                }
            }
        }
    }
    if (width != im->width || height != im->height) {
        im->width = width;
        im->height = height;
        for (Impl::Screen& sc : im->screens) sc.layoutDirty = true;
    }
    // hot-reload: uib doi trong pak
    if (im->res) {
        const Span<const AssetId> ch = im->res->changesSince(im->changeSerial);
        im->changeSerial = im->res->changeSerial();
        for (AssetId id : ch) {
            for (u32 i = 0; i < im->screens.size(); ++i) {
                Impl::Screen& s = im->screens[i];
                if (!s.alive || s.asset != id) continue;
                Vector<u8> blob{systemAllocator(), MemTag::Ui};
                if (!im->res->loadBlob(id, blob, resource::AssetType::UiLayout)) continue;
                im->destroyWidgets(s);
                s.blob.clear();
                s.blob.append(blob.span());
                if (!im->build(s, i)) {
                    TE_LOG_ERROR("ui", "hot-reload '%s': uib khong hop le", s.name);
                    s.alive = false;
                    continue;
                }
                ++m_stats.reloads;
                TE_LOG_INFO("ui", "hot-reload man hinh '%s'", s.name);
            }
        }
    }
    m_stats.widgets = 0;
    m_stats.listRows = 0;
    for (u32 i = 0; i < im->screens.size(); ++i) {
        Impl::Screen& s = im->screens[i];
        if (!s.alive) continue;
        im->layoutScreen(s, i);
        m_stats.widgets += static_cast<u32>(s.widgets.size());
    }
    m_stats.layoutMs = static_cast<f32>(sw.elapsedMs());
}

void UiSystem::render(const renderer::SceneRenderTarget& rt) {
    Impl* im = m_impl;
    if (!im || !im->dev) return;
    Stopwatch sw;
    im->verts.clear();
    im->batches.clear();
    m_stats.widgetsDrawn = 0;
    m_stats.glyphs = 0;
    const Clip full{0.0f, 0.0f, static_cast<f32>(rt.width), static_cast<f32>(rt.height)};
    for (Impl::Screen& s : im->screens) {
        if (!s.alive || s.root == kUiNoWidget) continue;
        im->drawWidget(s, s.root, full, 1.0f);
    }
    im->closeBatch();
    m_stats.buildMs = static_cast<f32>(sw.elapsedMs());
    m_stats.vertices = static_cast<u32>(im->verts.size());
    m_stats.draws = 0;
    m_stats.atlasUsedPct = static_cast<u32>((static_cast<u64>(im->shelfY) * im->atlasSize + static_cast<u64>(im->shelfX) * im->shelfH) * 100u /
                                            (static_cast<u64>(im->atlasSize) * im->atlasSize));
    Device* dev = im->dev;
    if (im->atlasDirty) {
        BufferDesc bd;
        bd.size = im->atlas.size();
        bd.usage = BufferUsage::TransferSrc;
        bd.memory = MemoryUsage::CpuToGpu;
        bd.debugName = "ui_glyph_staging";
        Impl::Upload up;
        up.staging = dev->createBuffer(bd, im->atlas.span());
        up.tex = im->textures[1].tex;
        im->uploads.pushBack(up);
        im->atlasDirty = false;
    }
    if (im->uploads.empty() && im->verts.empty()) return;
    Impl::Slot& sl = im->slots[im->slot];
    im->slot = (im->slot + 1) % static_cast<u32>(im->slots.size());
    if (!im->verts.empty()) {
        void* p = dev->mapBuffer(sl.vb);
        std::memcpy(p, im->verts.data(), im->verts.size() * sizeof(Vertex));
        dev->unmapBuffer(sl.vb);
    }
    {
        const f32 w = static_cast<f32>(rt.width ? rt.width : 1u), h = static_cast<f32>(rt.height ? rt.height : 1u);
        UiUbo u0, u1;
        u0.transform = u1.transform = rt.preRotation * float4x4::orthographic(0.0f, w, h, 0.0f, -1.0f, 1.0f);
        u0.params = float4(0.0f, 0.0f, 0.0f, 0.0f);
        u1.params = float4(1.0f, 0.0f, 0.0f, 0.0f);
        auto* p = static_cast<u8*>(dev->mapBuffer(sl.ubo));
        std::memcpy(p, &u0, sizeof(u0));
        std::memcpy(p + im->uboStride, &u1, sizeof(u1));
        dev->unmapBuffer(sl.ubo);
    }
    CommandList* cmd = dev->beginCommandList();
    cmd->pushDebugGroup("ui");
    for (Impl::Upload& up : im->uploads) {
        cmd->copyBufferToTexture(up.staging, 0, up.tex, 0, 0);
        dev->destroyBuffer(up.staging);
    }
    im->uploads.clear();
    if (!im->verts.empty()) {
        ColorAttachment ca;
        ca.texture = rt.color;
        ca.load = LoadOp::Load;
        ca.store = StoreOp::Store;
        RenderPassDesc rp;
        rp.colors = Span<const ColorAttachment>(&ca, 1);
        rp.width = rt.width;
        rp.height = rt.height;
        rp.debugName = "ui";
        cmd->beginRenderPass(rp);
        cmd->setPipeline(im->pso);
        cmd->setVertexBuffer(0, sl.vb);
        for (const Impl::Batch& b : im->batches) {
            if (!b.count || b.tex >= im->textures.size() || !im->textures[b.tex].group.isValid()) continue;
            const i32 cx = static_cast<i32>(max(0.0f, b.clip.x0)), cy = static_cast<i32>(max(0.0f, b.clip.y0));
            const u32 cw = static_cast<u32>(max(0.0f, min(b.clip.x1, static_cast<f32>(rt.width)) - static_cast<f32>(cx)));
            const u32 chh = static_cast<u32>(max(0.0f, min(b.clip.y1, static_cast<f32>(rt.height)) - static_cast<f32>(cy)));
            if (!cw || !chh) continue;
            cmd->setScissor(cx, cy, cw, chh);
            cmd->setBindGroup(0, b.mask ? sl.groupMask : sl.groupImage);
            cmd->setBindGroup(1, im->textures[b.tex].group);
            cmd->draw(b.count, 1, b.first);
            ++m_stats.draws;
        }
        cmd->setScissor(0, 0, rt.width, rt.height);
        cmd->endRenderPass();
    }
    cmd->popDebugGroup();
    CommandList* lists[] = {cmd};
    dev->submit(Span<CommandList* const>(lists, 1));
}

} // namespace te::ui
