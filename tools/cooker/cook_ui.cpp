#include "cook_ui.h"

#include <te/core/log.h>
#include <te/core/time.h>
#include <te/platform/platform.h>
#include <te/resource/asset_views.h>

#include <pugixml.hpp>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace te::cook {

using namespace resource;
namespace fs = std::filesystem;

namespace {

std::string safeStem(const fs::path& p) {
    std::string stem = p.stem().string();
    for (char& c : stem) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) c = '_';
    }
    return stem;
}

bool parseColor(const char* s, u32& out) {
    if (!s || s[0] != '#') return false;
    const usize n = std::strlen(s + 1);
    if (n != 6 && n != 8) return false;
    u32 v = 0;
    for (usize i = 1; i <= n; ++i) {
        const char c = s[i];
        u32 d;
        if (c >= '0' && c <= '9') d = static_cast<u32>(c - '0');
        else if (c >= 'a' && c <= 'f') d = static_cast<u32>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = static_cast<u32>(c - 'A' + 10);
        else return false;
        v = (v << 4) | d;
    }
    if (n == 6) v = (v << 8) | 0xFFu;
    out = ((v >> 24) & 0xFFu) | (((v >> 16) & 0xFFu) << 8) | (((v >> 8) & 0xFFu) << 16) | ((v & 0xFFu) << 24);
    return true;
}

UiDim parseDim(const char* s) {
    UiDim d;
    if (!s || !*s) return d;
    if (std::strcmp(s, "auto") == 0) {
        d.unit = UiUnit_Auto;
        return d;
    }
    char* end = nullptr;
    d.value = std::strtof(s, &end);
    d.unit = (end && *end == '%') ? UiUnit_Percent : UiUnit_Point;
    return d;
}

u8 enumOf(const char* s, const char* const* names, u8 count, u8 def) {
    if (!s) return def;
    for (u8 i = 0; i < count; ++i) {
        if (std::strcmp(s, names[i]) == 0) return i;
    }
    return def;
}

bool isBinding(const char* v, std::string& path) {
    if (!v) return false;
    const usize n = std::strlen(v);
    if (n < 5 || v[0] != '{' || v[1] != '{' || v[n - 1] != '}' || v[n - 2] != '}') return false;
    path.assign(v + 2, n - 4);
    while (!path.empty() && path.front() == ' ') path.erase(path.begin());
    while (!path.empty() && path.back() == ' ') path.pop_back();
    return !path.empty();
}

struct Ctx {
    fs::path dir;
    PakSetWriter* pak = nullptr;
    TextureEncoder* enc = nullptr;
    UiCookStats* stats = nullptr;
    std::map<std::string, AssetId> textures; // @tex -> id (kInvalid = thieu)
    std::map<std::string, std::string> strings; // @str
    bool stringsLoaded = false;
    std::map<std::string, pugi::xml_document*> templateDocs; // file template da mo (giu song)
    std::vector<pugi::xml_document*> docs;

    ~Ctx() {
        for (pugi::xml_document* d : docs) delete d;
    }

    void loadStrings() {
        if (stringsLoaded) return;
        stringsLoaded = true;
        Vector<u8> bytes;
        const std::string p = (dir / "strings.txt").generic_string();
        if (!platform::readFile(p.c_str(), bytes)) return;
        std::string all(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        usize pos = 0;
        while (pos < all.size()) {
            usize nl = all.find('\n', pos);
            if (nl == std::string::npos) nl = all.size();
            std::string line = all.substr(pos, nl - pos);
            pos = nl + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            const usize eq = line.find('=');
            if (eq == std::string::npos) continue;
            strings[line.substr(0, eq)] = line.substr(eq + 1);
        }
    }
    std::string resolveStr(const char* v) {
        if (!v) return "";
        if (std::strncmp(v, "@str/", 5) == 0) {
            loadStrings();
            auto it = strings.find(v + 5);
            if (it != strings.end()) return it->second;
            TE_LOG_WARN("cooker", "  ui: khong co chuoi '%s' trong strings.txt", v + 5);
            ++stats->missing;
            return v + 5;
        }
        return v;
    }
    AssetId resolveTex(const char* v) {
        if (!v || !*v) return kInvalidAssetId;
        std::string name = v;
        if (name.rfind("@tex/", 0) == 0) name = name.substr(5);
        auto it = textures.find(name);
        if (it != textures.end()) return it->second;
        const std::string logical = "ui/" + name;
        const AssetId id = makeAssetId(logical.c_str());
        if (pak->contains(id)) return textures[name] = id; // da cook (file khac)
        ImportedImage img;
        img.name = name;
        Vector<u8> bytes;
        const char* exts[] = {".png", ".jpg", ".tga", ".bmp"};
        bool found = false;
        for (const char* ext : exts) {
            const std::string p = (dir / (name + ext)).generic_string();
            if (platform::readFile(p.c_str(), bytes)) {
                found = true;
                break;
            }
        }
        if (!found) {
            TE_LOG_WARN("cooker", "  ui: thieu anh '%s' (%s/%s.png)", v, dir.generic_string().c_str(), name.c_str());
            ++stats->missing;
            return textures[name] = kInvalidAssetId;
        }
        img.encoded.assign(bytes.data(), bytes.data() + bytes.size());
        DecodedImage dec;
        if (!decodeImage(img, dec)) {
            ++stats->missing;
            return textures[name] = kInvalidAssetId;
        }
        Vector<u8> blob;
        if (enc->encode(dec, true, blob) == 0) {
            ++stats->errors;
            return textures[name] = kInvalidAssetId;
        }
        if (!pak->add(logical.c_str(), AssetType::Texture, blob.span())) {
            TE_LOG_WARN("cooker", "  ui: texture '%s' trung ten", logical.c_str());
        } else {
            ++stats->textures;
            stats->bytes += blob.size();
        }
        return textures[name] = id;
    }
    // template theo ten: trong file hien tai hoac <dir>/<ten>.xml
    pugi::xml_node findTemplate(const pugi::xml_node& screen, const std::string& name) {
        for (pugi::xml_node t = screen.child("Template"); t; t = t.next_sibling("Template")) {
            if (name == t.attribute("name").as_string()) return t;
        }
        auto it = templateDocs.find(name);
        if (it == templateDocs.end()) {
            pugi::xml_document* doc = new pugi::xml_document();
            docs.push_back(doc);
            const std::string p = (dir / (name + ".xml")).generic_string();
            if (!doc->load_file(p.c_str())) {
                TE_LOG_WARN("cooker", "  ui: thieu template '%s' (%s)", name.c_str(), p.c_str());
                ++stats->missing;
                templateDocs[name] = nullptr;
                return pugi::xml_node();
            }
            templateDocs[name] = doc;
            it = templateDocs.find(name);
        }
        return it->second ? it->second->child("Template") : pugi::xml_node();
    }
};

struct Builder {
    Ctx& ctx;
    std::vector<UiNodeData> nodes;
    std::vector<UiBindingData> binds;
    std::string strings = std::string("\0", 1);
    std::map<std::string, u32> strIndex;
    std::map<std::string, u16> templates; // ten -> node goc
    pugi::xml_node screen;
    u32 errors = 0;

    explicit Builder(Ctx& c) : ctx(c) {}

    u32 str(const std::string& s) {
        if (s.empty()) return 0;
        auto it = strIndex.find(s);
        if (it != strIndex.end()) return it->second;
        const u32 off = static_cast<u32>(strings.size());
        strings += s;
        strings.push_back('\0');
        strIndex[s] = off;
        return off;
    }
    void bind(u16 node, UiBindAttr attr, const std::string& path) {
        UiBindingData b;
        b.pathOffset = str(path);
        b.node = node;
        b.attr = static_cast<u8>(attr);
        binds.push_back(b);
    }

    u16 addNode(const pugi::xml_node& x, u16 parent, bool isTemplateRoot) {
        if (nodes.size() >= kUiNoNode - 1) {
            TE_LOG_ERROR("cooker", "  ui: qua %u node", kUiNoNode);
            ++errors;
            return kUiNoNode;
        }
        const u16 idx = static_cast<u16>(nodes.size());
        nodes.push_back(UiNodeData{});
        UiNodeData d;
        d.parent = parent;
        const std::string tag = x.name();
        static const char* const dirNames[] = {"column", "column-reverse", "row", "row-reverse"};
        static const char* const justNames[] = {"flex-start", "center", "flex-end", "space-between", "space-around", "space-evenly"};
        static const char* const alignNames[] = {"auto", "flex-start", "center", "flex-end", "stretch"};
        static const char* const posNames[] = {"static", "relative", "absolute"};
        static const char* const textAlignNames[] = {"left", "center", "right"};
        static const char* const valignNames[] = {"top", "middle", "bottom"};
        if (tag == "Screen") {
            d.type = static_cast<u8>(UiNodeType::Panel);
            d.width.unit = d.height.unit = UiUnit_Percent;
            d.width.value = d.height.value = 100.0f;
        } else if (tag == "Panel" || tag == "Column") {
            d.type = static_cast<u8>(UiNodeType::Panel);
        } else if (tag == "Row") {
            d.type = static_cast<u8>(UiNodeType::Panel);
            d.flexDirection = 2;
        } else if (tag == "Image") {
            d.type = static_cast<u8>(UiNodeType::Image);
        } else if (tag == "Text") {
            d.type = static_cast<u8>(UiNodeType::Text);
        } else if (tag == "Button") {
            d.type = static_cast<u8>(UiNodeType::Button);
            d.flags |= UiNodeFlag_HitTest;
            d.textAlign = 1;
            d.valign = 1;
        } else if (tag == "Input") {
            d.type = static_cast<u8>(UiNodeType::Input);
            d.flags |= UiNodeFlag_HitTest | UiNodeFlag_Clip;
            d.valign = 1;
            d.maxLines = 1;
        } else if (tag == "List") {
            d.type = static_cast<u8>(UiNodeType::List);
            d.flags |= UiNodeFlag_HitTest | UiNodeFlag_Clip | UiNodeFlag_Virtualized;
        } else if (tag == "Spacer") {
            d.type = static_cast<u8>(UiNodeType::Spacer);
            d.flexGrow = 1.0f;
        } else if (tag == "Template") {
            d.type = static_cast<u8>(UiNodeType::Template);
            d.flags |= UiNodeFlag_Template;
        } else {
            TE_LOG_WARN("cooker", "  ui: phan tu '%s' khong biet -> Panel", tag.c_str());
            d.type = static_cast<u8>(UiNodeType::Panel);
        }
        if (isTemplateRoot) d.flags |= UiNodeFlag_Template;
        std::string path;
        for (pugi::xml_attribute a = x.first_attribute(); a; a = a.next_attribute()) {
            const std::string n = a.name();
            const char* v = a.value();
            const bool b = isBinding(v, path);
            if (n == "id") d.idOffset = str(v);
            else if (n == "name" || n == "layer" || n == "script" || n == "style" || n == "safeArea") continue;
            else if (n == "width") d.width = parseDim(v);
            else if (n == "height") d.height = parseDim(v);
            else if (n == "minWidth") d.minWidth = parseDim(v);
            else if (n == "minHeight") d.minHeight = parseDim(v);
            else if (n == "maxWidth") d.maxWidth = parseDim(v);
            else if (n == "maxHeight") d.maxHeight = parseDim(v);
            else if (n == "flexBasis") d.flexBasis = parseDim(v);
            else if (n == "left") d.left = parseDim(v);
            else if (n == "top") d.top = parseDim(v);
            else if (n == "right") d.right = parseDim(v);
            else if (n == "bottom") d.bottom = parseDim(v);
            else if (n == "flexGrow") d.flexGrow = a.as_float();
            else if (n == "flexShrink") d.flexShrink = a.as_float();
            else if (n == "flexDirection") d.flexDirection = enumOf(v, dirNames, 4, d.flexDirection);
            else if (n == "justifyContent") d.justify = enumOf(v, justNames, 6, 0);
            else if (n == "alignItems") d.alignItems = enumOf(v, alignNames, 5, 4);
            else if (n == "alignSelf") d.alignSelf = enumOf(v, alignNames, 5, 0);
            else if (n == "position") d.position = enumOf(v, posNames, 3, 1);
            else if (n == "flexWrap") {
                if (std::strcmp(v, "wrap") == 0) d.flags |= UiNodeFlag_Wrap;
            } else if (n == "margin") d.margin[0] = d.margin[1] = d.margin[2] = d.margin[3] = a.as_float();
            else if (n == "marginHorizontal") d.margin[0] = d.margin[2] = a.as_float();
            else if (n == "marginVertical") d.margin[1] = d.margin[3] = a.as_float();
            else if (n == "marginLeft") d.margin[0] = a.as_float();
            else if (n == "marginTop") d.margin[1] = a.as_float();
            else if (n == "marginRight") d.margin[2] = a.as_float();
            else if (n == "marginBottom") d.margin[3] = a.as_float();
            else if (n == "padding") d.padding[0] = d.padding[1] = d.padding[2] = d.padding[3] = a.as_float();
            else if (n == "paddingHorizontal") d.padding[0] = d.padding[2] = a.as_float();
            else if (n == "paddingVertical") d.padding[1] = d.padding[3] = a.as_float();
            else if (n == "paddingLeft") d.padding[0] = a.as_float();
            else if (n == "paddingTop") d.padding[1] = a.as_float();
            else if (n == "paddingRight") d.padding[2] = a.as_float();
            else if (n == "paddingBottom") d.padding[3] = a.as_float();
            else if (n == "gap") d.gap = a.as_float();
            else if (n == "aspectRatio") d.aspectRatio = a.as_float();
            else if (n == "display") {
                if (std::strcmp(v, "none") == 0) d.flags &= static_cast<u16>(~UiNodeFlag_Visible);
            } else if (n == "visible") {
                if (b) bind(idx, UiBindAttr::Visible, path);
                else if (!a.as_bool(true)) d.flags &= static_cast<u16>(~UiNodeFlag_Visible);
            } else if (n == "opacity") {
                if (b) bind(idx, UiBindAttr::Opacity, path);
                else d.opacity = a.as_float(1.0f);
            } else if (n == "clip") {
                if (a.as_bool()) d.flags |= UiNodeFlag_Clip;
                else d.flags &= static_cast<u16>(~UiNodeFlag_Clip);
            } else if (n == "hitTest") {
                if (a.as_bool()) d.flags |= UiNodeFlag_HitTest;
                else d.flags &= static_cast<u16>(~UiNodeFlag_HitTest);
            } else if (n == "background") {
                u32 c;
                if (parseColor(v, c)) d.backgroundColor = c;
                else d.background = ctx.resolveTex(v);
            } else if (n == "src") {
                if (b) bind(idx, UiBindAttr::Image, path);
                else d.image = ctx.resolveTex(v);
            } else if (n == "slice") d.slice = static_cast<u16>(a.as_uint());
            else if (n == "tint" || n == "pressedTint") {
                u32 c;
                if (n == "tint" && parseColor(v, c)) d.tint = c;
            } else if (n == "color") {
                u32 c;
                if (b) bind(idx, UiBindAttr::Color, path);
                else if (parseColor(v, c)) d.color = c;
            } else if (n == "text") {
                if (b) bind(idx, UiBindAttr::Text, path);
                else d.textOffset = str(ctx.resolveStr(v));
            } else if (n == "font") d.fontOffset = str(v);
            else if (n == "size") d.fontSize = a.as_float(16.0f);
            else if (n == "align") d.textAlign = enumOf(v, textAlignNames, 3, d.textAlign);
            else if (n == "valign") d.valign = enumOf(v, valignNames, 3, d.valign);
            else if (n == "maxLines") d.maxLines = static_cast<u16>(a.as_uint());
            else if (n == "ellipsis") {
                if (a.as_bool()) d.flags |= UiNodeFlag_Ellipsis;
            } else if (n == "onTap") d.onTapOffset = str(v);
            else if (n == "onItemTap") d.onItemTapOffset = str(v);
            else if (n == "placeholder") d.textOffset = str(ctx.resolveStr(v)); // Input: chu mo khi rong
            else if (n == "onSubmit") d.onTapOffset = str(v);                     // Input: Enter / nut gui
            else if (n == "onChange") d.onItemTapOffset = str(v);                 // Input: moi lan chu doi
            else if (n == "maxLength") d.maxLength = static_cast<u16>(a.as_uint());
            else if (n == "password") {
                if (a.as_bool()) d.flags |= UiNodeFlag_Password;
            }
            else if (n == "items") {
                if (b) bind(idx, UiBindAttr::Items, path);
            } else if (n == "spacing") d.spacing = a.as_float();
            else if (n == "orientation") {
                if (std::strcmp(v, "horizontal") == 0) d.flags |= UiNodeFlag_Horizontal;
            } else if (n == "virtualized") {
                if (!a.as_bool(true)) d.flags &= static_cast<u16>(~UiNodeFlag_Virtualized);
            } else if (n == "itemTemplate") {
                std::string tn = v;
                if (tn.rfind("@tpl/", 0) == 0) tn = tn.substr(5);
                d.templateNode = templateRef(tn);
            } else {
                TE_LOG_WARN("cooker", "  ui: thuoc tinh '%s' cua <%s> khong ho tro", n.c_str(), tag.c_str());
            }
        }
        nodes[idx] = d;
        // con (Template trong Screen khong phai con; chi di qua @tpl)
        for (pugi::xml_node c = x.first_child(); c; c = c.next_sibling()) {
            if (c.type() != pugi::node_element) continue;
            if (std::strcmp(c.name(), "Template") == 0) continue;
            if (std::strcmp(c.name(), "Include") == 0) {
                TE_LOG_WARN("cooker", "  ui: <Include> chua ho tro");
                continue;
            }
            addNode(c, idx, false);
        }
        return idx;
    }
    u16 templateRef(const std::string& name) {
        auto it = templates.find(name);
        if (it != templates.end()) return it->second;
        const pugi::xml_node t = ctx.findTemplate(screen, name);
        if (!t) return kUiNoNode;
        templates[name] = kUiNoNode; // chan de quy
        const u16 root = addNode(t, kUiNoNode, true);
        templates[name] = root;
        if (root != kUiNoNode) ++ctx.stats->templates;
        return root;
    }
};

bool cookScreen(Ctx& ctx, const fs::path& file, UiCookStats& stats) {
    pugi::xml_document doc;
    const std::string full = file.generic_string();
    const pugi::xml_parse_result pr = doc.load_file(full.c_str());
    if (!pr) {
        TE_LOG_ERROR("cooker", "  ui '%s': loi XML: %s (offset %u)", full.c_str(), pr.description(), static_cast<u32>(pr.offset));
        ++stats.errors;
        return false;
    }
    const pugi::xml_node screen = doc.child("Screen");
    if (!screen) {
        if (doc.child("Template")) return true; // file template: chi dung khi duoc tham chieu
        TE_LOG_ERROR("cooker", "  ui '%s': khong co <Screen>", full.c_str());
        ++stats.errors;
        return false;
    }
    Builder b(ctx);
    b.screen = screen;
    const u16 root = b.addNode(screen, kUiNoNode, false);
    if (root == kUiNoNode || b.errors) {
        ++stats.errors;
        return false;
    }
    const std::string stem = safeStem(file);
    const char* nameAttr = screen.attribute("name").as_string();
    const u32 nameOff = b.str(nameAttr && nameAttr[0] ? nameAttr : stem.c_str());
    const char* layer = screen.attribute("layer").as_string("hud");
    static const char* const layerNames[] = {"hud", "window", "popup", "toast"};
    UiLayoutHeader h;
    h.header.type = static_cast<u16>(AssetType::UiLayout);
    h.nodeCount = static_cast<u32>(b.nodes.size());
    h.nodesOffset = alignUp(static_cast<u32>(sizeof(UiLayoutHeader)), 16u);
    h.bindingCount = static_cast<u32>(b.binds.size());
    h.bindingsOffset = h.nodesOffset + h.nodeCount * static_cast<u32>(sizeof(UiNodeData));
    h.stringsOffset = h.bindingsOffset + h.bindingCount * static_cast<u32>(sizeof(UiBindingData));
    h.stringsSize = static_cast<u32>(b.strings.size());
    h.nameOffset = nameOff;
    h.layer = enumOf(layer, layerNames, 4, 0);
    h.header.size = alignUp(h.stringsOffset + h.stringsSize, 16u);
    Vector<u8> blob;
    blob.resize(h.header.size, 0);
    std::memcpy(blob.data(), &h, sizeof(h));
    if (h.nodeCount) std::memcpy(blob.data() + h.nodesOffset, b.nodes.data(), h.nodeCount * sizeof(UiNodeData));
    if (h.bindingCount) std::memcpy(blob.data() + h.bindingsOffset, b.binds.data(), h.bindingCount * sizeof(UiBindingData));
    std::memcpy(blob.data() + h.stringsOffset, b.strings.data(), b.strings.size());
    if (!UiLayoutView::parse(blob.span()).valid()) {
        TE_LOG_ERROR("cooker", "  ui '%s': blob tu kiem tra loi", full.c_str());
        ++stats.errors;
        return false;
    }
    const std::string logical = "ui/" + stem;
    if (!ctx.pak->add(logical.c_str(), AssetType::UiLayout, blob.span())) {
        TE_LOG_ERROR("cooker", "  ui '%s': trung ten", logical.c_str());
        ++stats.errors;
        return false;
    }
    ++stats.screens;
    stats.nodes += h.nodeCount;
    stats.bindings += h.bindingCount;
    stats.bytes += blob.size();
    TE_LOG_INFO("cooker", "  ui '%s': %u node, %u binding, %u template, %.1f KB", logical.c_str(), h.nodeCount, h.bindingCount,
                static_cast<u32>(b.templates.size()), static_cast<f64>(blob.size()) / 1e3);
    return true;
}

} // namespace

bool cookUi(const std::string& pathStr, PakSetWriter& pak, TextureEncoder& rgba8, UiCookStats& stats) {
    Stopwatch sw;
    std::error_code ec;
    const fs::path path(pathStr);
    Ctx ctx;
    ctx.pak = &pak;
    ctx.enc = &rgba8;
    ctx.stats = &stats;
    bool ok = true;
    if (fs::is_directory(path, ec)) {
        ctx.dir = path;
        std::vector<fs::path> files;
        for (const auto& e : fs::directory_iterator(path, ec)) {
            if (e.is_regular_file() && e.path().extension() == ".xml") files.push_back(e.path());
        }
        std::sort(files.begin(), files.end());
        for (const auto& f : files) ok = cookScreen(ctx, f, stats) && ok;
    } else {
        ctx.dir = path.parent_path();
        ok = cookScreen(ctx, path, stats);
    }
    stats.ms += sw.elapsedMs();
    return ok;
}

bool cookFont(const std::string& pathStr, PakSetWriter& pak, bool makeDefault, UiCookStats& stats) {
    Stopwatch sw;
    Vector<u8> bytes;
    if (!platform::readFile(pathStr.c_str(), bytes) || bytes.size() < 12) {
        TE_LOG_ERROR("cooker", "  font '%s': khong doc duoc", pathStr.c_str());
        ++stats.errors;
        return false;
    }
    const u32 tag = (static_cast<u32>(bytes[0]) << 24) | (static_cast<u32>(bytes[1]) << 16) | (static_cast<u32>(bytes[2]) << 8) | bytes[3];
    if (tag != 0x00010000u && tag != 0x74727565u /*true*/ && tag != 0x4F54544Fu /*OTTO*/) {
        TE_LOG_ERROR("cooker", "  font '%s': khong phai TTF/OTF", pathStr.c_str());
        ++stats.errors;
        return false;
    }
    const std::string stem = safeStem(fs::path(pathStr));
    FontHeader h;
    h.header.type = static_cast<u16>(AssetType::Font);
    h.dataOffset = alignUp(static_cast<u32>(sizeof(FontHeader)), 16u);
    h.dataSize = static_cast<u32>(bytes.size());
    h.nameOffset = h.dataOffset + h.dataSize;
    h.nameSize = static_cast<u32>(stem.size() + 1);
    h.header.size = alignUp(h.nameOffset + h.nameSize, 16u);
    Vector<u8> blob;
    blob.resize(h.header.size, 0);
    std::memcpy(blob.data(), &h, sizeof(h));
    std::memcpy(blob.data() + h.dataOffset, bytes.data(), bytes.size());
    std::memcpy(blob.data() + h.nameOffset, stem.c_str(), stem.size() + 1);
    const std::string logical = "fonts/" + stem;
    if (!pak.add(logical.c_str(), AssetType::Font, blob.span())) {
        TE_LOG_ERROR("cooker", "  font '%s': trung ten", logical.c_str());
        ++stats.errors;
        return false;
    }
    if (makeDefault && !pak.contains(makeAssetId("fonts/default"))) pak.add("fonts/default", AssetType::Font, blob.span());
    ++stats.fonts;
    stats.bytes += blob.size();
    stats.ms += sw.elapsedMs();
    TE_LOG_INFO("cooker", "  font '%s': %.0f KB%s", logical.c_str(), static_cast<f64>(bytes.size()) / 1e3, makeDefault ? " (fonts/default)" : "");
    return true;
}

} // namespace te::cook
