#include <te/renderer/quality.h>

#include <te/core/cvar.h>
#include <te/core/log.h>
#include <te/rhi/rhi.h>

#include <cstring>

namespace te::renderer {

namespace {
CVarBool g_cvGovernor("r.governor", true, "Governor: do phan giai dong (r.dynamicScale) theo thoi gian frame + nhiet + bo nho");
CVarFloat g_cvGovernorTarget("r.governorTargetMs", 33.3f, "Muc tieu ms/frame cua governor (33.3 = 30 fps)");
CVarFloat g_cvDynamicScale("r.dynamicScale", 1.0f, "He so do phan giai dong (0.5..1) nhan vao r.renderScale; governor ghi, khong chinh tay");

struct TierValue {
    const char* name;
    const char* value[3]; // Low, Mid, High
};
// Bang preset (docs/02 §9): moi dong 1 CVar_Tier. Gia tri High = mac dinh khi dang ky CVar (desktop).
constexpr TierValue kTable[] = {
    {"r.shadow", {"0", "1", "2"}},            // blob / CSM 1 cascade caster dong / CSM 2 cascade + tinh
    {"r.shadowRes", {"512", "1024", "2048"}},
    {"r.shadowDist", {"15", "20", "20"}},
    {"r.shadowDist2", {"40", "60", "60"}},
    {"r.msaa", {"1", "2", "4"}},              // Off / 2x / 4x
    {"r.anisotropy", {"1", "4", "8"}},
    {"r.terrainDetail", {"0", "1", "1"}},
    {"r.cellBudget", {"9", "25", "25"}},      // 3x3 / 5x5 cell chi tiet
    {"r.renderScale", {"0.7", "0.85", "1"}},  // scene nho hon man hinh, UI do phan giai that (ScreenBlit)
    {"r.viewDistance", {"220", "400", "0"}},  // cat vat xa (m); suong che
    {"r.hlodScale", {"0.5", "0.75", "1"}},    // Low: cell chuyen proxy o nua khoang cach
    {"r.shadowStaticPcf", {"0", "1", "1"}},   // Low: bong tinh 1 tap thay vi 4
    {"r.trilinear", {"0", "1", "1"}},         // Low: bilinear
    {"r.terrainFarDist", {"60", "120", "0"}}, // terrain xa chi lop troi (1 tap)
    {"r.lodBias", {"2", "1.3", "1"}},         // Low: LOD mesh xa som gap doi
    {"r.maxSkins", {"48", "96", "0"}},        // nhan vat skin gan camera nhat duoc ve (dam dong / 100 bot AOI, roadmap 74)
    {"r.renderMaxPixels", {"640000", "1600000", "0"}}, // Low <= 0.64 Mpix (2400x1080 -> 1200x540; Adreno 610 ~30 fps), Mid <= ~1.6 Mpix
    {"r.bloom", {"0", "1", "1"}},             // post bloom + vignette (lacduong settings.js: Low khong bloom)
};
} // namespace

const char* qualityTierName(QualityTier t) noexcept {
    switch (t) {
    case QualityTier::Low: return "low";
    case QualityTier::Mid: return "mid";
    default: return "high";
    }
}

bool parseQualityTier(const char* s, QualityTier& out) noexcept {
    if (!s) {
        return false;
    }
    char buf[8] = {};
    for (usize i = 0; i < sizeof(buf) - 1 && s[i]; ++i) {
        buf[i] = static_cast<char>(s[i] >= 'A' && s[i] <= 'Z' ? s[i] + ('a' - 'A') : s[i]);
    }
    if (std::strcmp(buf, "low") == 0) {
        out = QualityTier::Low;
    } else if (std::strcmp(buf, "mid") == 0 || std::strcmp(buf, "medium") == 0) {
        out = QualityTier::Mid;
    } else if (std::strcmp(buf, "high") == 0) {
        out = QualityTier::High;
    } else {
        return false;
    }
    return true;
}

namespace {
QualityTier g_appliedTier = QualityTier::High;
}
QualityTier appliedQualityTier() noexcept { return g_appliedTier; }

u32 applyQualityTier(QualityTier t) {
    const u32 col = static_cast<u32>(t) > 2u ? 2u : static_cast<u32>(t);
    g_appliedTier = static_cast<QualityTier>(col);
    u32 changed = 0;
    for (const TierValue& tv : kTable) {
        CVar* cv = CVarRegistry::find(tv.name);
        if (!cv) {
            continue; // module chua link (vd test khong co renderer)
        }
        if ((cv->flags() & CVar_Tier) == 0) {
            TE_LOG_WARN("renderer", "tier: %s khong co co CVar_Tier", tv.name);
        }
        char cur[32];
        cv->toString(cur, sizeof(cur));
        if (cv->setFromString(tv.value[col])) {
            char now[32];
            cv->toString(now, sizeof(now));
            changed += std::strcmp(cur, now) != 0 ? 1u : 0u;
        }
    }
    TE_LOG_INFO("renderer", "quality tier %s: %u CVar doi", qualityTierName(t), changed);
    return changed;
}

bool isLowTierGpu(const char* gpuName) noexcept {
    if (!gpuName || !gpuName[0]) return false;
    // Adreno 5xx (SD 4xx/6xx cu), Adreno 61x (SD 665/680/685/690), Mali-G5x/G3x/T8xx, PowerVR GE8xxx (Helio G25/G37/P35)
    static const char* const kLow[] = {"Adreno (TM) 5", "Adreno (TM) 61", "Adreno 5", "Adreno 61", "Mali-G31", "Mali-G51",
                                       "Mali-G52", "Mali-G57", "Mali-T", "PowerVR Rogue GE8", "PowerVR GE8", "Mali-400"};
    for (const char* pat : kLow) {
        if (std::strstr(gpuName, pat)) return true;
    }
    return false;
}

QualityTier suggestQualityTier(u64 totalRamBytes, const rhi::DeviceCaps& caps) noexcept {
    if (caps.backend == rhi::Backend::Gles3) {
        return QualityTier::Low; // GLES3 = duong lui cho GPU/driver yeu (docs/02 §9)
    }
    if (isLowTierGpu(caps.gpuName)) {
        return QualityTier::Low;
    }
    if (totalRamBytes == 0) {
        return QualityTier::Mid;
    }
    const u64 gb = 1024ull * 1024ull * 1024ull;
    // May 4 GB bao cao ~3,6 GiB (Redmi Note 11: 3,56 GiB), may 6 GB ~5,5 GiB -> nguong 4,5 / 6,5 GiB
    if (totalRamBytes <= gb * 9 / 2) {
        return QualityTier::Low;
    }
    if (totalRamBytes <= gb * 13 / 2) {
        return QualityTier::Mid;
    }
    return QualityTier::High;
}

// --- Governor ---

f32 QualityGovernor::thermalScaleCap(platform::ThermalStatus st) noexcept {
    using platform::ThermalStatus;
    switch (st) {
    case ThermalStatus::Moderate: return 0.9f;
    case ThermalStatus::Severe: return 0.8f;
    case ThermalStatus::Critical: return 0.7f;
    case ThermalStatus::Emergency:
    case ThermalStatus::Shutdown: return 0.6f;
    default: return 1.0f;
    }
}

void QualityGovernor::init(const GovernorConfig& cfg) {
    m_cfg = cfg;
    if (m_cfg.minScale < 0.5f) m_cfg.minScale = 0.5f;
    if (m_cfg.minScale > 1.0f) m_cfg.minScale = 1.0f;
    m_stats = GovernorStats{};
    m_stats.scale = 1.0f;
    m_sinceChange = 0;
    m_lowStreak = 0;
    m_cellBudgetSaved = -1;
    g_cvDynamicScale.set(1.0f);
}

void QualityGovernor::reset() {
    if (m_cellBudgetSaved >= 0) {
        if (CVar* cb = CVarRegistry::find("r.cellBudget")) cb->setInt(m_cellBudgetSaved);
        m_cellBudgetSaved = -1;
    }
    g_cvDynamicScale.set(1.0f);
    m_stats.scale = 1.0f;
    m_stats.memoryPressure = false;
    m_stats.msAvg = 0.0f;
    m_sinceChange = 0;
    m_lowStreak = 0;
}

bool QualityGovernor::update(f32 frameMs, f32 gpuMs, u64 rssBytes, platform::ThermalStatus thermal) {
    const bool enabled = g_cvGovernor.get();
    if (!enabled) {
        if (m_stats.enabled) reset();
        m_stats.enabled = false;
        return false;
    }
    m_stats.enabled = true;
    ++m_stats.frames;
    const f32 target = m_cfg.targetMs > 0.0f ? m_cfg.targetMs : g_cvGovernorTarget.get();
    const f32 ms = gpuMs > 0.0f ? gpuMs : frameMs;
    if (m_stats.frames <= m_cfg.warmupFrames) {
        m_stats.msAvg = ms; // dang nap: khong quyet dinh, EMA bat dau tu frame on dinh
        m_stats.thermal = thermal;
        m_stats.thermalCap = thermalScaleCap(thermal);
        return false;
    }
    m_stats.msAvg = m_stats.msAvg <= 0.0f ? ms : m_stats.msAvg * 0.9f + ms * 0.1f;
    m_stats.thermal = thermal;
    m_stats.thermalCap = thermalScaleCap(thermal);
    bool changed = false;
    f32 scale = g_cvDynamicScale.get();
    if (scale < m_cfg.minScale) scale = m_cfg.minScale;
    if (scale > 1.0f) scale = 1.0f;
    const f32 cap = m_stats.thermalCap;
    if (scale > cap + 1e-4f) {
        scale = cap; // nhiet: ha ngay, khong doi settle
        changed = true;
        ++m_stats.downs;
        m_sinceChange = 0;
        m_lowStreak = 0;
    } else if (++m_sinceChange >= m_cfg.settleFrames && target > 0.0f) {
        if (m_stats.msAvg > target * 1.05f && scale > m_cfg.minScale + 1e-4f) {
            scale -= m_cfg.stepDown;
            if (scale < m_cfg.minScale) scale = m_cfg.minScale;
            changed = true;
            ++m_stats.downs;
            m_sinceChange = 0;
            m_lowStreak = 0;
        } else if (m_stats.msAvg < target * 0.8f) {
            if (++m_lowStreak >= m_cfg.upFrames && scale < cap - 1e-4f) {
                scale += m_cfg.stepUp;
                if (scale > cap) scale = cap;
                changed = true;
                ++m_stats.ups;
                m_sinceChange = 0;
                m_lowStreak = 0;
            }
        } else {
            m_lowStreak = 0;
        }
    }
    if (changed) {
        scale = static_cast<f32>(static_cast<i32>(scale * 50.0f + 0.5f)) / 50.0f; // buoc 0,02 -> it tao lai target
        g_cvDynamicScale.set(scale);
    }
    m_stats.scale = g_cvDynamicScale.get();
    // Bo nho: ep r.cellBudget khi RSS vuot ngan sach; tra lai khi ve duoi 85 %
    if (m_cfg.memoryBudgetBytes > 0 && rssBytes > 0) {
        CVar* cb = CVarRegistry::find("r.cellBudget");
        if (rssBytes > m_cfg.memoryBudgetBytes && m_cellBudgetSaved < 0 && cb) {
            m_cellBudgetSaved = cb->asInt();
            if (m_cellBudgetSaved == 0 || m_cellBudgetSaved > 4) cb->setInt(4);
            m_stats.memoryPressure = true;
            ++m_stats.memoryTrims;
            changed = true;
        } else if (m_cellBudgetSaved >= 0 && rssBytes < m_cfg.memoryBudgetBytes * 85 / 100 && cb) {
            cb->setInt(m_cellBudgetSaved);
            m_cellBudgetSaved = -1;
            m_stats.memoryPressure = false;
            changed = true;
        }
    }
    return changed;
}

} // namespace te::renderer
