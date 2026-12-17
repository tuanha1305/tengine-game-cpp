#pragma once
// Module ui: retained UI + Yoga layout + FreeType text atlas, batching (docs/02 §4.11)
// Skeleton: interface se duoc mo rong theo docs/02. Phu thuoc cho phep: te::core te::renderer te::resource
#include <te/core/types.h>

namespace te::ui {

struct UiConfig {
    u32 reserved = 0;
};

struct UiStats {
    u64 updates = 0;
};

class UiSystem {
public:
    UiSystem() = default;
    ~UiSystem();
    TE_NONCOPYABLE(UiSystem);

    bool init(const UiConfig& cfg);
    void shutdown();
    void update(f32 dt);
    bool isInitialized() const noexcept { return m_initialized; }
    const UiStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "ui"; }

private:
    UiConfig m_config;
    UiStats m_stats;
    bool m_initialized = false;
};

} // namespace te::ui
