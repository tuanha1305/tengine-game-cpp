#pragma once
// Quality tier (docs/02 §4.1, §9 bang tier; docs/04): preset ghi de moi CVar co co CVar_Tier (r.shadow, r.msaa,
// r.cellBudget...). App goi applyQualityTier() truoc khi init renderer (sampler/anisotropy doc luc init; cac CVar khac doc
// moi frame). Khong co tier "tu dong" trong engine: suggestQualityTier() chi goi y theo RAM + backend, game quyet dinh.
#include <te/core/types.h>

namespace te::rhi {
struct DeviceCaps;
}

namespace te::renderer {

enum class QualityTier : u8 { Low = 0, Mid = 1, High = 2 };

TE_API const char* qualityTierName(QualityTier t) noexcept;
// "low" | "mid" | "high" (khong phan biet hoa thuong); false neu khong khop.
TE_API bool parseQualityTier(const char* s, QualityTier& out) noexcept;
// Ghi preset vao CVar; tra ve so CVar da doi.
TE_API u32 applyQualityTier(QualityTier t);
// Goi y: RAM <= 4.5 GiB (may 4 GB) hoac backend GLES3 -> Low; <= 6.5 GiB (may 6 GB) -> Mid; con lai High. 0 = khong biet -> Mid.
TE_API QualityTier suggestQualityTier(u64 totalRamBytes, const rhi::DeviceCaps& caps) noexcept;

} // namespace te::renderer
