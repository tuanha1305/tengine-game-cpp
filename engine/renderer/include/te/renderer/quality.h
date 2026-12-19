#pragma once
// Quality tier (docs/02 §4.1, §9 bang tier; docs/04): preset ghi de moi CVar co co CVar_Tier (r.shadow, r.msaa,
// r.cellBudget...). App goi applyQualityTier() truoc khi init renderer (sampler/anisotropy doc luc init; cac CVar khac doc
// moi frame). Khong co tier "tu dong" trong engine: suggestQualityTier() chi goi y theo RAM + backend, game quyet dinh.
#include <te/core/types.h>
#include <te/platform/platform.h>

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
// Tier da apply lan cuoi (mac dinh High khi chua goi applyQualityTier): module khac (vfx lodMask) doc.
TE_API QualityTier appliedQualityTier() noexcept;
// Goi y: RAM <= 4.5 GiB (may 4 GB) hoac backend GLES3 -> Low; <= 6.5 GiB (may 6 GB) -> Mid; con lai High. 0 = khong biet -> Mid.
// caps.gpuName (neu co): GPU yeu da biet (Adreno 5xx/61x, Mali-G5x/T8xx, PowerVR GE8xxx) -> Low du RAM nhieu.
TE_API QualityTier suggestQualityTier(u64 totalRamBytes, const rhi::DeviceCaps& caps) noexcept;
// true neu ten GPU thuoc nhom yeu (tier Low) theo bang trong quality.cpp.
TE_API bool isLowTierGpu(const char* gpuName) noexcept;

// --- Governor: do phan giai dong + ap luc nhiet/bo nho (roadmap Phase 3) ---
// Moi frame nhan thoi gian frame (GPU neu co timestamp, khong thi CPU wall), RSS va trang thai nhiet; ghi CVar
// r.dynamicScale (0.5..1, nhan vao ty le scene cua ScreenBlit::renderScale(w,h)) de giu muc tieu r.governorTargetMs:
// vuot muc tieu -> ha tung buoc (stepDown), on dinh duoi 80 % muc tieu du upFrames -> tang lai den tran; tran = 1 x he so
// nhiet (Moderate 0,9, Severe 0,8, Critical 0,7, Emergency+ 0,6). Bo nho: RSS vuot memoryBudgetBytes -> r.cellBudget = 4
// (2x2 cell chi tiet) va co memoryPressure (app nen trim cache); ve duoi 85 % ngan sach -> tra lai. Tat: r.governor 0.
struct GovernorConfig {
    f32 targetMs = 0.0f;        // 0 = CVar r.governorTargetMs (mac dinh 33.3)
    f32 minScale = 0.5f;
    f32 stepDown = 0.08f;
    f32 stepUp = 0.04f;
    u32 settleFrames = 20;      // sau moi lan doi, cho bay nhieu frame moi xet tiep (mau do tre, target tao lai)
    u32 upFrames = 90;          // so frame lien tiep duoi 80 % muc tieu de tang
    u32 warmupFrames = 120;     // bo qua frame dau (nap scene, tao pipeline: ms cao gia tao)
    u64 memoryBudgetBytes = 0;  // 0 = khong xet bo nho
};

struct GovernorStats {
    f32 scale = 1.0f;           // r.dynamicScale hien tai
    f32 msAvg = 0.0f;           // EMA thoi gian frame dung de quyet dinh
    f32 thermalCap = 1.0f;
    platform::ThermalStatus thermal = platform::ThermalStatus::Unknown;
    bool memoryPressure = false;
    bool enabled = false;
    u32 downs = 0, ups = 0, memoryTrims = 0, frames = 0;
};

class QualityGovernor {
public:
    TE_API void init(const GovernorConfig& cfg);
    // Tra r.dynamicScale = 1, r.cellBudget ve gia tri truoc khi ep.
    TE_API void reset();
    // frameMs = CPU wall; gpuMs = tong GPU frame (0 = khong co -> dung frameMs); rssBytes 0 = khong biet.
    // true = da doi r.dynamicScale hoac r.cellBudget frame nay.
    TE_API bool update(f32 frameMs, f32 gpuMs, u64 rssBytes, platform::ThermalStatus thermal);
    const GovernorStats& stats() const noexcept { return m_stats; }
    TE_API static f32 thermalScaleCap(platform::ThermalStatus s) noexcept;

private:
    GovernorConfig m_cfg;
    GovernorStats m_stats;
    u32 m_sinceChange = 0;
    u32 m_lowStreak = 0;
    i32 m_cellBudgetSaved = -1; // r.cellBudget truoc khi ep (-1 = chua ep)
};

} // namespace te::renderer
