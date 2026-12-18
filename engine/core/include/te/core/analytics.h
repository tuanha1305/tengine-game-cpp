#pragma once
// Analytics hook (roadmap Phase 3): engine/game phat su kien ten + truong (int/float/chuoi); sink do app gan (Firebase,
// server rieng, file). Khong co sink -> chi dem (va TE_LOG_DEBUG). File sink san co: JSON Lines append, de upload sau.
// Engine khong gui mang; khong thu thap gi ngoai cac truong app dua vao.
#include <te/core/containers/span.h>
#include <te/core/types.h>

namespace te::analytics {

struct Field {
    enum class Kind : u8 { Int, Float, Str };
    const char* key = "";
    Kind kind = Kind::Int;
    i64 i = 0;
    f64 f = 0.0;
    const char* s = "";
};
inline Field fieldInt(const char* key, i64 v) noexcept { Field f; f.key = key; f.kind = Field::Kind::Int; f.i = v; return f; }
inline Field fieldFloat(const char* key, f64 v) noexcept { Field f; f.key = key; f.kind = Field::Kind::Float; f.f = v; return f; }
inline Field fieldStr(const char* key, const char* v) noexcept { Field f; f.key = key; f.kind = Field::Kind::Str; f.s = v ? v : ""; return f; }

using Sink = void (*)(const char* event, Span<const Field> fields, void* user);
// Sink tuy app (null = bo). Goi tren thread phat su kien (main); sink tu lo hang doi/mang.
TE_API void setSink(Sink sink, void* user) noexcept;
// File JSON Lines: {"t":<ms epoch>,"session":<id>,"event":"...", "k":v,...}\n (append). nullptr = tat. false = khong mo duoc.
TE_API bool setFileSink(const char* path);
TE_API void setSessionId(u64 id) noexcept;
TE_API u64 sessionId() noexcept;
TE_API void emit(const char* event, Span<const Field> fields = {});
TE_API u64 eventCount() noexcept;
// Ghi 1 su kien thanh JSON (1 dong, khong '\n'); tra ve so ky tu (cat neu qua cap).
TE_API usize formatJson(const char* event, Span<const Field> fields, u64 session, u64 timeMs, char* out, usize cap) noexcept;

} // namespace te::analytics
