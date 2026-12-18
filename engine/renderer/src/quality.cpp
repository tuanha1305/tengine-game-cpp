#include <te/renderer/quality.h>

#include <te/core/cvar.h>
#include <te/core/log.h>
#include <te/rhi/rhi.h>

#include <cstring>

namespace te::renderer {

namespace {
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

u32 applyQualityTier(QualityTier t) {
    const u32 col = static_cast<u32>(t) > 2u ? 2u : static_cast<u32>(t);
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

QualityTier suggestQualityTier(u64 totalRamBytes, const rhi::DeviceCaps& caps) noexcept {
    if (caps.backend == rhi::Backend::Gles3) {
        return QualityTier::Low; // GLES3 = duong lui cho GPU/driver yeu (docs/02 §9)
    }
    if (totalRamBytes == 0) {
        return QualityTier::Mid;
    }
    const u64 gb = 1024ull * 1024ull * 1024ull;
    if (totalRamBytes <= gb * 7 / 2) {
        return QualityTier::Low;
    }
    if (totalRamBytes <= gb * 6) {
        return QualityTier::Mid;
    }
    return QualityTier::High;
}

} // namespace te::renderer
