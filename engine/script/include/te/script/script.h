#pragma once
// Module script: Luau VM, binding codegen, hot-update bytecode (docs/02 §4.12)
// Skeleton: interface se duoc mo rong theo docs/02. Phu thuoc cho phep: te::core te::world te::ui
#include <te/core/types.h>

namespace te::script {

struct ScriptConfig {
    u32 reserved = 0;
};

struct ScriptStats {
    u64 updates = 0;
};

class ScriptSystem {
public:
    ScriptSystem() = default;
    ~ScriptSystem();
    TE_NONCOPYABLE(ScriptSystem);

    bool init(const ScriptConfig& cfg);
    void shutdown();
    void update(f32 dt);
    bool isInitialized() const noexcept { return m_initialized; }
    const ScriptStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "script"; }

private:
    ScriptConfig m_config;
    ScriptStats m_stats;
    bool m_initialized = false;
};

} // namespace te::script
