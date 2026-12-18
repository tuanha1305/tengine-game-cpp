#pragma once
// Boc stb_easy_font (1 TU rieng, tat warning): sinh quad cho chuoi ASCII.
#include <te/core/types.h>

namespace te::renderer::detail {

// Ghi quad (4 dinh x 16 B: x, y, z, color RGBA8) vao buf; tra ve so quad. Toa do goc (x, y), scale 1.
int fontPrint(float x, float y, const char* text, void* buf, int bufSize);
// Chieu rong (px) cua chuoi o scale 1.
int fontWidth(const char* text);

} // namespace te::renderer::detail
