#include <te/script/script.h>

#include <te/audio/audio.h>
#include <te/core/assert.h>
#include <te/core/cvar.h>
#include <te/core/log.h>
#include <te/core/memory/allocator.h>
#include <te/core/time.h>
#include <te/platform/platform.h>
#include <te/resource/asset_views.h>
#include <te/world/character.h>
#include <te/world/world.h>

#include <lua.h>
#include <luacode.h>
#include <lualib.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace te::script {

// ---------------------------------------------------------------------------
// Bien dich / hash
// ---------------------------------------------------------------------------
bool compileSource(const char* source, usize size, Vector<u8>& outBytecode, char* outError, usize errorSize,
                   int optimizationLevel, int debugLevel) {
    if (size == 0) size = std::strlen(source);
    lua_CompileOptions opts{};
    opts.optimizationLevel = optimizationLevel;
    opts.debugLevel = debugLevel;
    usize bcSize = 0;
    char* bc = luau_compile(source, size, &opts, &bcSize);
    if (!bc) {
        if (outError && errorSize) std::snprintf(outError, errorSize, "luau_compile that bai");
        return false;
    }
    // Loi cu phap: bytecode bat dau bang 0 roi thong diep
    if (bcSize == 0 || bc[0] == 0) {
        if (outError && errorSize) std::snprintf(outError, errorSize, "%s", bcSize > 1 ? bc + 1 : "loi bien dich");
        std::free(bc);
        return false;
    }
    outBytecode.resize(bcSize);
    std::memcpy(outBytecode.data(), bc, bcSize);
    std::free(bc);
    if (outError && errorSize) outError[0] = '\0';
    return true;
}

u64 hashSource(const char* source, usize size) {
    u64 h = 14695981039346656037ull;
    for (usize i = 0; i < size; ++i) {
        h ^= static_cast<u8>(source[i]);
        h *= 1099511628211ull;
    }
    return h;
}

// ---------------------------------------------------------------------------
struct ScriptSystem::Module {
    lua_State* thread = nullptr; // thread rieng (env sandbox) cua module
    int threadRef = -1;          // giu thread khoi GC
    u32 gen = 1;
    bool alive = false;
    char name[64] = "";
    char sourcePath[260] = "";   // hot-reload (rong = khong theo doi)
    u64 sourceHash = 0;
    u64 mtime = 0;
    f32 pollSec = 0.5f, pollTimer = 0.0f;
};

struct ScriptSystem::Impl {
    struct Hook {
        u32 module = ~0u;
        int fnRef = -1;
        char event[24] = "";
    };
    struct Timer {
        u32 id = 0;
        u32 module = ~0u;
        int fnRef = -1;
        f32 remaining = 0.0f, interval = 0.0f; // interval > 0: lap
        bool cancelled = false;
    };
    Vector<Module> modules{systemAllocator(), MemTag::Script};
    Vector<Hook> hooks{systemAllocator(), MemTag::Script};
    Vector<Timer> timers{systemAllocator(), MemTag::Script};
    u32 nextTimerId = 1;
    u32 currentModule = ~0u; // module dang chay (de te.on/te.schedule biet chu)
    f64 timeSec = 0.0;
    f32 lastDt = 0.0f;
    Stopwatch budgetWatch;
    bool budgetActive = false;
    f64 budgetExcludeMs = 0.0; // thoi gian trong binding nang cua engine (findPath...) khong tinh vao ngan sach script
    void beginBudget() {
        budgetWatch.reset();
        budgetExcludeMs = 0.0;
        budgetActive = true;
    }
    // Dat quanh loi goi engine ton thoi gian trong binding: do rieng, tru khoi ngan sach.
    struct EngineScope {
        Impl* im;
        Stopwatch sw;
        explicit EngineScope(Impl* i) : im(i) {}
        ~EngineScope() { im->budgetExcludeMs += sw.elapsedMs(); }
    };
    bool budgetBroken = false;
    usize memory = 0;

    static ScriptSystem* self(lua_State* L) { return static_cast<ScriptSystem*>(lua_callbacks(L)->userdata); }
    static Impl* of(lua_State* L) { return self(L)->m_impl; }
    static int l_log(lua_State* L);
    static int l_warn(lua_State* L);
    static int l_time(lua_State* L);
    static int l_dt(lua_State* L);
    static int l_on(lua_State* L);
    static int l_schedule(lua_State* L);
    static int l_every(lua_State* L);
    static int l_cancel(lua_State* L);
    static int l_cvarGet(lua_State* L);
    static int l_cvarSet(lua_State* L);
    static int l_worldPlayer(lua_State* L);
    static int l_worldPosition(lua_State* L);
    static int l_worldMoveTo(lua_State* L);
    static int l_worldYaw(lua_State* L);
    static int l_worldName(lua_State* L);
    static int l_worldFind(lua_State* L);
    static int l_worldSpeed(lua_State* L);
    static int l_worldCount(lua_State* L);
    static int l_audioSetBus(lua_State* L);
    static int l_audioBus(lua_State* L);
    static world::Entity entityArg(lua_State* L, int idx) { return static_cast<world::Entity>(luaL_checkunsigned(L, idx)); }
    static int addTimer(lua_State* L, bool repeat);
};


void* ScriptSystem::luaAlloc(void* ud, void* ptr, usize osize, usize nsize) {
    auto* im = static_cast<Impl*>(ud);
    if (nsize == 0) {
        if (ptr) {
            systemAllocator().free(ptr, osize, MemTag::Script);
            im->memory -= osize;
        }
        return nullptr;
    }
    void* p = ptr ? systemAllocator().realloc(ptr, osize, nsize, 16, MemTag::Script)
                  : systemAllocator().alloc(nsize, 16, MemTag::Script);
    if (p) im->memory += nsize - (ptr ? osize : 0);
    return p;
}

void ScriptSystem::luaInterrupt(lua_State* L, int gc) {
    if (gc >= 0) return;
    ScriptSystem* s = Impl::self(L);
    Impl* im = s->m_impl;
    if (!im->budgetActive || s->m_config.frameBudgetMs <= 0.0f) return;
    if (im->budgetWatch.elapsedMs() - im->budgetExcludeMs > static_cast<f64>(s->m_config.frameBudgetMs)) {
        im->budgetActive = false;
        im->budgetBroken = true;
        ++s->m_stats.budgetBreaks;
        luaL_error(L, "script vuot ngan sach %.1f ms/frame", static_cast<f64>(s->m_config.frameBudgetMs));
    }
}

ScriptSystem::~ScriptSystem() {
    if (m_L) shutdown();
}

bool ScriptSystem::init(const ScriptConfig& cfg) {
    TE_ASSERT(!m_L);
    m_config = cfg;
    m_stats = {};
    m_impl = systemAllocator().create<Impl>(MemTag::Script);
    m_L = lua_newstate(&ScriptSystem::luaAlloc, m_impl);
    if (!m_L) {
        TE_LOG_ERROR("script", "lua_newstate that bai");
        systemAllocator().destroy(m_impl, MemTag::Script);
        m_impl = nullptr;
        return false;
    }
    lua_callbacks(m_L)->userdata = this;
    lua_callbacks(m_L)->interrupt = &ScriptSystem::luaInterrupt;
    if (cfg.openLibs) luaL_openlibs(m_L);
    registerBindings(m_L);
    if (cfg.sandbox) luaL_sandbox(m_L);
    TE_LOG_INFO("script", "init: Luau VM, sandbox %s, ngan sach %.1f ms/frame", cfg.sandbox ? "bat" : "tat",
                static_cast<f64>(cfg.frameBudgetMs));
    return true;
}

void ScriptSystem::shutdown() {
    if (!m_L) return;
    for (u32 i = 0; i < m_impl->modules.size(); ++i) {
        if (m_impl->modules[i].alive) unloadModule(ModuleHandle{(m_impl->modules[i].gen << 16) | (i + 1)});
    }
    lua_close(m_L);
    m_L = nullptr;
    systemAllocator().destroy(m_impl, MemTag::Script);
    m_impl = nullptr;
    TE_LOG_DEBUG("script", "shutdown (%llu update, %u loi)", static_cast<unsigned long long>(m_stats.updates), m_stats.errors);
}

void ScriptSystem::attachWorld(world::WorldSystem* w) {
    m_world = w;
}
void ScriptSystem::attachAudio(audio::AudioSystem* a) {
    m_audio = a;
}

void ScriptSystem::setError(const char* ctx, const char* msg) {
    std::snprintf(m_lastError, sizeof(m_lastError), "%s: %s", ctx, msg ? msg : "?");
    TE_LOG_ERROR("script", "%s", m_lastError);
    ++m_stats.errors;
}

// ---------------------------------------------------------------------------
// Module
// ---------------------------------------------------------------------------
ModuleHandle ScriptSystem::runSource(const char* name, const char* source, usize size) {
    if (!m_L) return {};
    if (size == 0) size = std::strlen(source);
    Vector<u8> bc;
    char err[256];
    if (!compileSource(source, size, bc, err, sizeof(err))) {
        setError(name, err);
        return {};
    }
    return runLoaded(name, bc.span(), nullptr, hashSource(source, size), ~0u);
}

ModuleHandle ScriptSystem::runBytecode(const char* name, Span<const u8> bytecode) {
    if (!m_L) return {};
    return runLoaded(name, bytecode, nullptr, 0, ~0u);
}

ModuleHandle ScriptSystem::loadModuleBlob(Span<const u8> assetBlob) {
    const resource::ScriptView v = resource::ScriptView::parse(assetBlob);
    if (!v.valid()) {
        setError("script", "blob Script sai dinh dang");
        return {};
    }
    if (!m_L) return {};
    return runLoaded(v.name(), v.bytecode(), nullptr, v.header->sourceHash, ~0u);
}

ModuleHandle ScriptSystem::watchSource(const char* name, const char* path, f32 pollSec) {
    if (!m_L) return {};
    Vector<u8> src;
    if (!platform::readFile(path, src)) {
        setError(name, "khong doc duoc file nguon");
        return {};
    }
    Vector<u8> bc;
    char err[256];
    if (!compileSource(reinterpret_cast<const char*>(src.data()), src.size(), bc, err, sizeof(err))) {
        setError(name, err);
        return {};
    }
    const ModuleHandle h = runLoaded(name, bc.span(), path, hashSource(reinterpret_cast<const char*>(src.data()), src.size()), ~0u);
    if (h.isValid()) {
        Module& m = m_impl->modules[(h.value & 0xFFFFu) - 1];
        u64 sz = 0;
        platform::fileInfo(path, sz, m.mtime);
        m.pollSec = pollSec;
    }
    return h;
}

ModuleHandle ScriptSystem::runLoaded(const char* name, Span<const u8> bytecode, const char* sourcePath, u64 sourceHash,
                                     u32 reuseSlot) {
    Impl* im = m_impl;
    // slot: dung lai module cung ten (nap lai) / slot trong / them moi
    u32 slot = reuseSlot;
    if (slot == ~0u) {
        for (u32 i = 0; i < im->modules.size(); ++i) {
            if (im->modules[i].alive && std::strcmp(im->modules[i].name, name) == 0) {
                slot = i;
                break;
            }
        }
    }
    if (slot != ~0u && im->modules[slot].alive) {
        char keepPath[260];
        std::memcpy(keepPath, im->modules[slot].sourcePath, sizeof(keepPath));
        const f32 keepPoll = im->modules[slot].pollSec;
        unloadModule(ModuleHandle{(im->modules[slot].gen << 16) | (slot + 1)});
        if (!sourcePath && keepPath[0]) sourcePath = nullptr; // nguoi goi runSource thay module dang theo doi -> thoi theo doi
        im->modules[slot].pollSec = keepPoll;
    }
    if (slot == ~0u) {
        for (u32 i = 0; i < im->modules.size(); ++i) {
            if (!im->modules[i].alive) {
                slot = i;
                break;
            }
        }
    }
    if (slot == ~0u) {
        im->modules.pushBack(Module{});
        slot = static_cast<u32>(im->modules.size() - 1);
    }
    Module& m = im->modules[slot];
    lua_State* T = lua_newthread(m_L);
    m.threadRef = lua_ref(m_L, -1);
    lua_pop(m_L, 1);
    if (m_config.sandbox) luaL_sandboxthread(T);
    lua_setthreaddata(T, this);
    char chunk[80];
    std::snprintf(chunk, sizeof(chunk), "=%s", name);
    if (luau_load(T, chunk, reinterpret_cast<const char*>(bytecode.data()), bytecode.size(), 0) != 0) {
        setError(name, lua_tostring(T, -1));
        lua_pop(T, 1);
        lua_unref(m_L, m.threadRef);
        m.threadRef = -1;
        return {};
    }
    std::snprintf(m.name, sizeof(m.name), "%s", name);
    std::snprintf(m.sourcePath, sizeof(m.sourcePath), "%s", sourcePath ? sourcePath : "");
    m.sourceHash = sourceHash;
    m.alive = true;
    m.gen = m.gen + 1 >= 0xFFFFu ? 1u : m.gen + 1;
    const ModuleHandle h{(m.gen << 16) | (slot + 1)};
    const u32 prev = im->currentModule;
    im->currentModule = slot;
    im->beginBudget();
    const int status = lua_pcall(T, 0, 0, 0);
    im->budgetActive = false;
    im->currentModule = prev;
    if (status != 0) {
        setError(name, lua_tostring(T, -1));
        lua_pop(T, 1);
        // module van ton tai (hook da dang ky truoc loi van chay) nhung bao loi
    }
    m_stats.modules = 0;
    for (u32 i = 0; i < im->modules.size(); ++i) m_stats.modules += im->modules[i].alive ? 1u : 0u;
    TE_LOG_DEBUG("script", "module '%s': %u byte bytecode%s%s", name, static_cast<u32>(bytecode.size()),
                 status != 0 ? " (loi khi chay)" : "", sourcePath ? " (theo doi file)" : "");
    return h;
}

bool ScriptSystem::moduleValid(ModuleHandle h) const noexcept {
    if (!m_impl || !h.isValid()) return false;
    const u32 i = (h.value & 0xFFFFu) - 1;
    return i < m_impl->modules.size() && m_impl->modules[i].alive && m_impl->modules[i].gen == (h.value >> 16);
}

void ScriptSystem::unloadModule(ModuleHandle h) {
    if (!moduleValid(h)) return;
    Impl* im = m_impl;
    const u32 i = (h.value & 0xFFFFu) - 1;
    Module& m = im->modules[i];
    for (usize k = 0; k < im->hooks.size();) {
        if (im->hooks[k].module == i) {
            lua_unref(m_L, im->hooks[k].fnRef);
            im->hooks[k] = im->hooks[im->hooks.size() - 1];
            im->hooks.popBack();
        } else {
            ++k;
        }
    }
    for (usize k = 0; k < im->timers.size(); ++k) {
        if (im->timers[k].module == i) im->timers[k].cancelled = true;
    }
    if (m.threadRef >= 0) lua_unref(m_L, m.threadRef);
    m.threadRef = -1;
    m.thread = nullptr;
    m.alive = false;
    m.sourcePath[0] = '\0';
    m_stats.modules = m_stats.modules ? m_stats.modules - 1 : 0;
    m_stats.hooks = static_cast<u32>(im->hooks.size());
}

bool ScriptSystem::reloadModule(u32 slot) {
    Module& m = m_impl->modules[slot];
    Vector<u8> src;
    if (!platform::readFile(m.sourcePath, src)) return false;
    const u64 hash = hashSource(reinterpret_cast<const char*>(src.data()), src.size());
    if (hash == m.sourceHash) return false; // chi doi mtime (luu lai), noi dung giu nguyen
    Vector<u8> bc;
    char err[256];
    if (!compileSource(reinterpret_cast<const char*>(src.data()), src.size(), bc, err, sizeof(err))) {
        setError(m.name, err);
        m.sourceHash = hash; // khong thu lai cho den khi file doi tiep
        return false;
    }
    char name[64], path[260];
    std::memcpy(name, m.name, sizeof(name));
    std::memcpy(path, m.sourcePath, sizeof(path));
    const f32 poll = m.pollSec;
    const ModuleHandle h = runLoaded(name, bc.span(), path, hash, slot);
    if (!h.isValid()) return false;
    Module& nm = m_impl->modules[slot];
    nm.pollSec = poll;
    u64 sz = 0;
    platform::fileInfo(path, sz, nm.mtime);
    ++m_stats.reloads;
    TE_LOG_INFO("script", "hot-reload '%s' (%s)", name, path);
    emit("reload");
    return true;
}

// ---------------------------------------------------------------------------
// Goi ham / hook / update
// ---------------------------------------------------------------------------
bool ScriptSystem::callFunction(ModuleHandle h, const char* function, Span<const f64> args) {
    if (!moduleValid(h)) return false;
    Impl* im = m_impl;
    const u32 slot = (h.value & 0xFFFFu) - 1;
    lua_getref(m_L, im->modules[slot].threadRef);
    lua_State* T = lua_tothread(m_L, -1);
    lua_pop(m_L, 1);
    if (!T) return false;
    lua_getglobal(T, function);
    if (!lua_isfunction(T, -1)) {
        lua_pop(T, 1);
        return false;
    }
    for (usize i = 0; i < args.size() && i < 4; ++i) lua_pushnumber(T, args[i]);
    const u32 prev = im->currentModule;
    im->currentModule = slot;
    im->beginBudget();
    const int status = lua_pcall(T, static_cast<int>(args.size() > 4 ? 4 : args.size()), 0, 0);
    im->budgetActive = false;
    im->currentModule = prev;
    if (status != 0) {
        setError(function, lua_tostring(T, -1));
        lua_pop(T, 1);
        return false;
    }
    return true;
}

u32 ScriptSystem::emit(const char* event, f64 arg0, f64 arg1) {
    if (!m_L) return 0;
    Impl* im = m_impl;
    u32 called = 0;
    // hook co the dang ky/huy trong luc goi -> lap theo chi so, kiem tra lai kich thuoc
    for (usize k = 0; k < im->hooks.size(); ++k) {
        if (std::strcmp(im->hooks[k].event, event) != 0) continue;
        const u32 slot = im->hooks[k].module;
        if (slot >= im->modules.size() || !im->modules[slot].alive) continue;
        lua_getref(m_L, im->modules[slot].threadRef);
        lua_State* T = lua_tothread(m_L, -1);
        lua_pop(m_L, 1);
        lua_getref(T, im->hooks[k].fnRef);
        lua_pushnumber(T, arg0);
        lua_pushnumber(T, arg1);
        const u32 prev = im->currentModule;
        im->currentModule = slot;
        im->beginBudget();
        const int status = lua_pcall(T, 2, 0, 0);
        im->budgetActive = false;
        im->currentModule = prev;
        if (status != 0) {
            setError(event, lua_tostring(T, -1));
            lua_pop(T, 1);
        }
        ++called;
    }
    return called;
}

void ScriptSystem::update(f32 dt) {
    if (!m_L) return;
    Stopwatch sw;
    Impl* im = m_impl;
    im->timeSec += static_cast<f64>(dt);
    im->lastDt = dt;
    // hot-reload: theo doi mtime
    for (u32 i = 0; i < im->modules.size(); ++i) {
        Module& m = im->modules[i];
        if (!m.alive || !m.sourcePath[0]) continue;
        m.pollTimer += dt;
        if (m.pollTimer < m.pollSec) continue;
        m.pollTimer = 0.0f;
        u64 sz = 0, mt = 0;
        if (platform::fileInfo(m.sourcePath, sz, mt) && mt != m.mtime) {
            m.mtime = mt;
            reloadModule(i);
        }
    }
    // timer
    for (usize k = 0; k < im->timers.size(); ++k) {
        Impl::Timer& t = im->timers[k];
        if (t.cancelled) continue;
        t.remaining -= dt;
        if (t.remaining > 0.0f) continue;
        const u32 slot = t.module;
        if (slot < im->modules.size() && im->modules[slot].alive) {
            lua_getref(m_L, im->modules[slot].threadRef);
            lua_State* T = lua_tothread(m_L, -1);
            lua_pop(m_L, 1);
            lua_getref(T, t.fnRef);
            const u32 prev = im->currentModule;
            im->currentModule = slot;
            im->beginBudget();
            const int status = lua_pcall(T, 0, 0, 0);
            im->budgetActive = false;
            im->currentModule = prev;
            if (status != 0) {
                setError("timer", lua_tostring(T, -1));
                lua_pop(T, 1);
            }
        }
        Impl::Timer& t2 = im->timers[k]; // vector co the doi dia chi khi callback them timer
        if (t2.interval > 0.0f && !t2.cancelled) {
            t2.remaining += t2.interval;
        } else {
            t2.cancelled = true;
        }
    }
    // don timer da huy
    for (usize k = 0; k < im->timers.size();) {
        if (im->timers[k].cancelled) {
            lua_unref(m_L, im->timers[k].fnRef);
            im->timers[k] = im->timers[im->timers.size() - 1];
            im->timers.popBack();
        } else {
            ++k;
        }
    }
    emit("update", static_cast<f64>(dt), im->timeSec);
    if (m_config.gcStepKb) lua_gc(m_L, LUA_GCSTEP, static_cast<int>(m_config.gcStepKb));
    m_stats.timers = static_cast<u32>(im->timers.size());
    m_stats.hooks = static_cast<u32>(im->hooks.size());
    m_stats.memoryKb = static_cast<u32>(im->memory / 1024);
    ++m_stats.updates;
    m_stats.updateMs = static_cast<f32>(sw.elapsedMs());
}

// ---------------------------------------------------------------------------
// Binding "te"
// ---------------------------------------------------------------------------
namespace {

void concatArgs(lua_State* L, char* buf, usize size) {
    const int n = lua_gettop(L);
    usize off = 0;
    for (int i = 1; i <= n && off + 1 < size; ++i) {
        usize len = 0;
        const char* s = luaL_tolstring(L, i, &len);
        const int w = std::snprintf(buf + off, size - off, "%s%s", i > 1 ? " " : "", s ? s : "nil");
        lua_pop(L, 1);
        if (w > 0) off += static_cast<usize>(w);
    }
    buf[size - 1] = '\0';
}

const char* const kBusNames[] = {"master", "bgm", "ambient", "sfx", "ui", "voice", nullptr};

} // namespace

int ScriptSystem::Impl::l_log(lua_State* L) {
    char buf[512];
    concatArgs(L, buf, sizeof(buf));
    TE_LOG_INFO("script", "%s", buf);
    return 0;
}
int ScriptSystem::Impl::l_warn(lua_State* L) {
    char buf[512];
    concatArgs(L, buf, sizeof(buf));
    TE_LOG_WARN("script", "%s", buf);
    return 0;
}
int ScriptSystem::Impl::l_time(lua_State* L) {
    lua_pushnumber(L, of(L)->timeSec);
    return 1;
}
int ScriptSystem::Impl::l_dt(lua_State* L) {
    lua_pushnumber(L, static_cast<f64>(of(L)->lastDt));
    return 1;
}
int ScriptSystem::Impl::l_on(lua_State* L) {
    const char* event = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    Impl* im = of(L);
    Hook h;
    h.module = im->currentModule;
    lua_pushvalue(L, 2);
    h.fnRef = lua_ref(L, -1);
    lua_pop(L, 1);
    std::snprintf(h.event, sizeof(h.event), "%s", event);
    im->hooks.pushBack(h);
    return 0;
}
int ScriptSystem::Impl::addTimer(lua_State* L, bool repeat) {
    const f64 sec = luaL_checknumber(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    Impl* im = of(L);
    Timer t;
    t.id = im->nextTimerId++;
    t.module = im->currentModule;
    lua_pushvalue(L, 2);
    t.fnRef = lua_ref(L, -1);
    lua_pop(L, 1);
    t.remaining = static_cast<f32>(sec > 0.0 ? sec : 0.0);
    t.interval = repeat ? (t.remaining > 0.001f ? t.remaining : 0.001f) : 0.0f;
    im->timers.pushBack(t);
    lua_pushunsigned(L, t.id);
    return 1;
}
int ScriptSystem::Impl::l_schedule(lua_State* L) {
    return addTimer(L, false);
}
int ScriptSystem::Impl::l_every(lua_State* L) {
    return addTimer(L, true);
}
int ScriptSystem::Impl::l_cancel(lua_State* L) {
    const u32 id = luaL_checkunsigned(L, 1);
    Impl* im = of(L);
    bool found = false;
    for (usize k = 0; k < im->timers.size(); ++k) {
        if (im->timers[k].id == id && !im->timers[k].cancelled) {
            im->timers[k].cancelled = true;
            found = true;
        }
    }
    lua_pushboolean(L, found ? 1 : 0);
    return 1;
}
int ScriptSystem::Impl::l_cvarGet(lua_State* L) {
    const CVar* cv = CVarRegistry::find(luaL_checkstring(L, 1));
    if (!cv) {
        lua_pushnil(L);
    } else if (cv->type() == CVarType::Bool) {
        lua_pushboolean(L, cv->asBool() ? 1 : 0);
    } else {
        lua_pushnumber(L, static_cast<f64>(cv->asFloat()));
    }
    return 1;
}
int ScriptSystem::Impl::l_cvarSet(lua_State* L) {
    CVar* cv = CVarRegistry::find(luaL_checkstring(L, 1));
    bool ok = false;
    if (cv) {
        if (lua_isboolean(L, 2)) {
            cv->setBool(lua_toboolean(L, 2) != 0);
            ok = true;
        } else if (lua_isnumber(L, 2)) {
            if (cv->type() == CVarType::Float) cv->setFloat(static_cast<f32>(lua_tonumber(L, 2)));
            else cv->setInt(static_cast<i32>(lua_tonumber(L, 2)));
            ok = true;
        } else if (lua_isstring(L, 2)) {
            ok = cv->setFromString(lua_tostring(L, 2));
        }
    }
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}
int ScriptSystem::Impl::l_worldPlayer(lua_State* L) {
    world::WorldSystem* w = self(L)->m_world;
    const world::Entity e = w ? w->player() : world::kNullEntity;
    if (!world::valid(e)) lua_pushnil(L);
    else lua_pushunsigned(L, static_cast<u32>(e));
    return 1;
}
int ScriptSystem::Impl::l_worldPosition(lua_State* L) {
    world::WorldSystem* w = self(L)->m_world;
    const world::Entity e = entityArg(L, 1);
    if (!w || !w->registry().valid(e) || !w->registry().all_of<world::LocalTransform>(e)) {
        lua_pushnil(L);
        return 1;
    }
    const float3 p = w->registry().get<world::LocalTransform>(e).position;
    lua_pushvector(L, p.x, p.y, p.z);
    return 1;
}
int ScriptSystem::Impl::l_worldMoveTo(lua_State* L) {
    world::WorldSystem* w = self(L)->m_world;
    const world::Entity e = entityArg(L, 1);
    const float* v = luaL_checkvector(L, 2);
    Impl::EngineScope scope(self(L)->m_impl); // findPath tren navmesh: thoi gian cua engine
    const bool ok = w && w->registry().valid(e) && w->moveTo(e, float3(v[0], v[1], v[2]));
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}
int ScriptSystem::Impl::l_worldYaw(lua_State* L) {
    world::WorldSystem* w = self(L)->m_world;
    const world::Entity e = entityArg(L, 1);
    if (!w || !w->registry().valid(e) || !w->registry().all_of<world::LocalTransform>(e)) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushnumber(L, static_cast<f64>(world::yawOf(w->registry().get<world::LocalTransform>(e).rotation)));
    return 1;
}
int ScriptSystem::Impl::l_worldName(lua_State* L) {
    world::WorldSystem* w = self(L)->m_world;
    const world::Entity e = entityArg(L, 1);
    if (!w || !w->registry().valid(e) || !w->registry().all_of<world::Name>(e)) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushstring(L, w->registry().get<world::Name>(e).value);
    return 1;
}
int ScriptSystem::Impl::l_worldFind(lua_State* L) {
    world::WorldSystem* w = self(L)->m_world;
    const char* name = luaL_checkstring(L, 1);
    if (w) {
        for (world::Entity e : w->registry().view<world::Name>()) {
            if (std::strcmp(w->registry().get<world::Name>(e).value, name) == 0) {
                lua_pushunsigned(L, static_cast<u32>(e));
                return 1;
            }
        }
    }
    lua_pushnil(L);
    return 1;
}
int ScriptSystem::Impl::l_worldSpeed(lua_State* L) {
    world::WorldSystem* w = self(L)->m_world;
    const world::Entity e = entityArg(L, 1);
    if (!w || !w->registry().valid(e) || !w->registry().all_of<world::Locomotion>(e)) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushnumber(L, static_cast<f64>(w->registry().get<world::Locomotion>(e).speed));
    return 1;
}
int ScriptSystem::Impl::l_worldCount(lua_State* L) {
    world::WorldSystem* w = self(L)->m_world;
    lua_pushunsigned(L, w ? static_cast<unsigned>(w->registry().storage<world::Entity>().free_list()) : 0u);
    return 1;
}
int ScriptSystem::Impl::l_audioSetBus(lua_State* L) {
    const int bus = luaL_checkoption(L, 1, nullptr, kBusNames);
    const f32 vol = static_cast<f32>(luaL_checknumber(L, 2));
    audio::AudioSystem* a = self(L)->m_audio;
    if (a) a->setBusVolume(static_cast<audio::AudioBus>(bus), vol);
    lua_pushboolean(L, a ? 1 : 0);
    return 1;
}
int ScriptSystem::Impl::l_audioBus(lua_State* L) {
    const int bus = luaL_checkoption(L, 1, nullptr, kBusNames);
    audio::AudioSystem* a = self(L)->m_audio;
    lua_pushnumber(L, a ? static_cast<f64>(a->busVolume(static_cast<audio::AudioBus>(bus))) : 0.0);
    return 1;
}

void ScriptSystem::registerBindings(lua_State* L) {
    static const luaL_Reg teLib[] = {{"log", &Impl::l_log},           {"warn", &Impl::l_warn},     {"time", &Impl::l_time},
                                     {"dt", &Impl::l_dt},             {"on", &Impl::l_on},         {"schedule", &Impl::l_schedule},
                                     {"every", &Impl::l_every},       {"cancel", &Impl::l_cancel}, {nullptr, nullptr}};
    static const luaL_Reg cvarLib[] = {{"get", &Impl::l_cvarGet}, {"set", &Impl::l_cvarSet}, {nullptr, nullptr}};
    static const luaL_Reg worldLib[] = {{"player", &Impl::l_worldPlayer}, {"position", &Impl::l_worldPosition},
                                        {"moveTo", &Impl::l_worldMoveTo}, {"yaw", &Impl::l_worldYaw},
                                        {"name", &Impl::l_worldName},     {"find", &Impl::l_worldFind},
                                        {"speed", &Impl::l_worldSpeed},   {"count", &Impl::l_worldCount},
                                        {nullptr, nullptr}};
    static const luaL_Reg audioLib[] = {{"setBus", &Impl::l_audioSetBus}, {"bus", &Impl::l_audioBus}, {nullptr, nullptr}};
    luaL_register(L, "te", teLib); // global te
    luaL_register(L, "te.cvar", cvarLib);
    lua_pop(L, 1);
    luaL_register(L, "te.world", worldLib);
    lua_pop(L, 1);
    luaL_register(L, "te.audio", audioLib);
    lua_pop(L, 1);
    lua_pop(L, 1);
}

} // namespace te::script
