#pragma once
// UI XML -> .uib (docs/07 §2-3): pugixml parse, flatten cay widget (Screen/Panel/Row/Column/Image/Text/Button/List/
// Spacer/Template) sang mang UiNodeData DFS + bang binding {{duong.dan}} + bang string -> asset UiLayout "ui/<stem>".
// @tex/<ten> -> file <thu muc>/<ten>.png -> asset Texture "ui/<ten>" (RGBA8, 1 mip). @str/<key> -> <thu muc>/strings.txt.
// @tpl/<ten> -> <Template name="ten"> trong cung file hoac <thu muc>/<ten>.xml. --font <ttf> -> asset Font "fonts/<stem>"
// (--font dau tien them "fonts/default").
#include "cook_texture.h"
#include "cook_types.h"

#include <te/resource/manifest.h>

#include <string>

namespace te::cook {

struct UiCookStats {
    u32 screens = 0, nodes = 0, bindings = 0, templates = 0, textures = 0, fonts = 0, missing = 0, errors = 0;
    u64 bytes = 0;
    f64 ms = 0.0;
};

// path = file .xml hoac thu muc (quet 1 cap; file goc <Template> chi dung khi duoc tham chieu). false = co loi.
bool cookUi(const std::string& path, resource::PakSetWriter& pak, TextureEncoder& rgba8, UiCookStats& stats);
// file TTF/OTF -> Font "fonts/<stem>"; makeDefault: them "fonts/default".
bool cookFont(const std::string& path, resource::PakSetWriter& pak, bool makeDefault, UiCookStats& stats);

} // namespace te::cook
