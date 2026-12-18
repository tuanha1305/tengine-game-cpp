#pragma once
// Module script (docs/02 §4.12): 1 VM Luau tren main thread, sandbox (global chi doc, moi module 1 thread/env rieng),
// module = bytecode (asset "scripts/<ten>", cook offline) hoac ma nguon (desktop/test, hot-reload theo mtime).
// Binding "te" viet tay theo bang (chua codegen): te.log/warn/time/on/schedule/every/cancel, te.cvar, te.world.*, te.audio.*,
// te.ui.* (open/close/set/setItems/find/text/visible/scroll; su kien tap -> te.on("ui:<Handler>", fn(screen, index))).
// Gia tri nho: float3 = vector native cua Luau (vector.create), entity = so nguyen (id EnTT), khong userdata.
// Phu thuoc cho phep: te::core te::world te::ui
#include <te/core/containers/span.h>
#include <te/core/containers/vector.h>
#include <te/core/types.h>

struct lua_State;

namespace te::audio {
class AudioSystem;
}
namespace te::ui {
class UiSystem;
}
namespace te::vfx {
class VfxSystem;
}
namespace te::world {
class WorldSystem;
}

namespace te::script {

struct ScriptConfig {
    f32 frameBudgetMs = 3.0f; // ngan sach mem: 1 lan goi dung qua -> canh bao (toi da 1 log/frame, dem budgetWarnings); 0 = tat
    f32 hardBudgetMs = 20.0f; // ngan sach cung: vuot -> ngat (luaL_error, dem budgetBreaks) chong vong lap vo han; 0 = tat.
                              // Hieu luc = max(hardBudgetMs, frameBudgetMs). Do bang thoi gian CPU cua thread (POSIX).
    u32 gcStepKb = 64;        // lua_gc(LUA_GCSTEP) moi update
    bool sandbox = true;      // luaL_sandbox: global/thu vien chuan chi doc
    bool openLibs = true;
    // Tang tren (framework/game) dang ky them thu vien Luau (vd te.net, te.combat) truoc khi sandbox khoa global.
    using RegisterFn = void (*)(lua_State* L, void* user);
    RegisterFn registerExtra = nullptr;
    void* registerExtraUser = nullptr;
};

// Doi so cho emitArgs: so, chuoi (copy khi goi), bool.
struct ScriptArg {
    enum class Kind : u8 { Number = 0, String, Bool };
    Kind kind = Kind::Number;
    f64 number = 0.0;
    const char* str = nullptr;
    static ScriptArg num(f64 v) {
        ScriptArg a;
        a.number = v;
        return a;
    }
    static ScriptArg string(const char* s) {
        ScriptArg a;
        a.kind = Kind::String;
        a.str = s;
        return a;
    }
    static ScriptArg boolean(bool v) {
        ScriptArg a;
        a.kind = Kind::Bool;
        a.number = v ? 1.0 : 0.0;
        return a;
    }
};

struct ScriptStats {
    u64 updates = 0;
    u32 modules = 0;       // module dang nap
    u32 errors = 0;        // loi bien dich/chay (log)
    u32 reloads = 0;       // hot-reload thanh cong
    u32 timers = 0;        // timer dang cho
    u32 hooks = 0;         // callback te.on dang dang ky
    u32 budgetWarnings = 0; // lan goi vuot frameBudgetMs (canh bao)
    u32 budgetBreaks = 0;   // lan ngat vi qua hardBudgetMs
    f32 updateMs = 0.0f;   // thoi gian script trong update() cuoi
    u32 memoryKb = 0;      // bo nho VM (lua_gc COUNT)
};

// Bien dich ma nguon Luau -> bytecode (cooker/desktop). false = loi cu phap (thong diep trong outError).
TE_API bool compileSource(const char* source, usize size, Vector<u8>& outBytecode, char* outError, usize errorSize,
                          int optimizationLevel = 1, int debugLevel = 1);
TE_API u64 hashSource(const char* source, usize size);

struct ModuleHandle {
    u32 value = 0;
    bool isValid() const noexcept { return value != 0; }
};

class ScriptSystem {
public:
    ScriptSystem() = default;
    ~ScriptSystem();
    TE_NONCOPYABLE(ScriptSystem);

    TE_API bool init(const ScriptConfig& cfg);
    TE_API void shutdown();
    // Chay timer den han, goi hook "update"(dt), buoc GC. dt giay.
    TE_API void update(f32 dt);
    bool isInitialized() const noexcept { return m_L != nullptr; }
    const ScriptStats& stats() const noexcept { return m_stats; }
    static const char* moduleName() noexcept { return "script"; }

    // Binding tuy chon (goi truoc khi nap module): te.world.* / te.audio.* chi co khi attach.
    TE_API void attachWorld(world::WorldSystem* w);
    TE_API void attachAudio(audio::AudioSystem* a);
    TE_API void attachUi(ui::UiSystem* u); // te.ui.* + su kien tap -> hook "ui:<handler>"(screen, index)
    TE_API void attachVfx(vfx::VfxSystem* v); // te.vfx.spawn/stop/move/alive/count

    // Module: moi module 1 thread Luau voi env rieng (sandboxthread); chay lai = go module cu (hook/timer cua no bi huy).
    // runSource bien dich tai cho (dev); runBytecode cho bytecode da cook; loadModuleBlob cho asset "scripts/<ten>".
    TE_API ModuleHandle runSource(const char* name, const char* source, usize size = 0);
    TE_API ModuleHandle runBytecode(const char* name, Span<const u8> bytecode);
    TE_API ModuleHandle loadModuleBlob(Span<const u8> assetBlob);
    TE_API void unloadModule(ModuleHandle m);
    TE_API bool moduleValid(ModuleHandle m) const noexcept;
    // Hot-reload (desktop dev): nap file nguon, roi moi update() kiem tra mtime (pollSec) -> nap lai, goi hook "reload".
    TE_API ModuleHandle watchSource(const char* name, const char* path, f32 pollSec = 0.5f);
    // Goi ham global cua module (vd "onClick") voi toi da 4 so; false = khong co ham / loi (da log).
    TE_API bool callFunction(ModuleHandle m, const char* function, Span<const f64> args = {});
    // Goi hook te.on(<event>) cua moi module voi 1 so (vd "update"(dt), "click"(x)). Tra ve so hook da goi.
    TE_API u32 emit(const char* event, f64 arg0 = 0.0, f64 arg1 = 0.0);
    // Nhu emit nhung so doi so tuy y (so/chuoi/bool), vd su kien mang "net:chat"(from, text, channel).
    TE_API u32 emitArgs(const char* event, Span<const ScriptArg> args);
    // Chuoi loi cuoi (de test/HUD).
    const char* lastError() const noexcept { return m_lastError; }

    lua_State* state() const noexcept { return m_L; }

private:
    struct Impl;
    struct Module;
    friend struct Impl;
    static void* luaAlloc(void* ud, void* ptr, usize osize, usize nsize);
    static void luaInterrupt(lua_State* L, int gc);
    ModuleHandle runLoaded(const char* name, Span<const u8> bytecode, const char* sourcePath, u64 sourceHash, u32 reuseSlot);
    bool reloadModule(u32 slot);
    void registerBindings(lua_State* L);
    void setError(const char* ctx, const char* msg);

    lua_State* m_L = nullptr;
    Impl* m_impl = nullptr;
    ScriptConfig m_config;
    ScriptStats m_stats;
    world::WorldSystem* m_world = nullptr;
    audio::AudioSystem* m_audio = nullptr;
    ui::UiSystem* m_ui = nullptr;
    vfx::VfxSystem* m_vfx = nullptr;
    char m_lastError[512] = "";
};

} // namespace te::script
