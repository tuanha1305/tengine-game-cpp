#pragma once
// CVar: tham so cau hinh/tier/quality co ten, doi duoc tu file, server, console (docs/02 §4.1).
// Dang ky tinh qua bien global: static CVarInt g_rMaxDrawCalls("r.maxDrawCalls", 300, "...").
#include <te/core/string_id.h>
#include <te/core/types.h>

namespace te {

enum class CVarType : u8 { Int, Float, Bool };

enum CVarFlags : u32 {
    CVar_None = 0,
    CVar_ReadOnly = 1u << 0, // khong doi luc chay
    CVar_Saved = 1u << 1,    // luu vao settings nguoi choi
    CVar_Cheat = 1u << 2,    // chi dev build
    CVar_Tier = 1u << 3,     // thuoc quality tier, duoc preset ghi de
};

class CVar {
public:
    const char* name() const noexcept { return m_name; }
    const char* description() const noexcept { return m_desc; }
    CVarType type() const noexcept { return m_type; }
    u32 flags() const noexcept { return m_flags; }
    StringId id() const noexcept { return m_id; }

    i32 asInt() const noexcept { return m_type == CVarType::Float ? static_cast<i32>(m_f) : m_i; }
    f32 asFloat() const noexcept { return m_type == CVarType::Float ? m_f : static_cast<f32>(m_i); }
    bool asBool() const noexcept { return asInt() != 0; }

    // Gan tu chuoi ("123", "1.5", "true/false/on/off"). Tra ve false neu khong parse duoc / ReadOnly.
    TE_API bool setFromString(const char* value);
    TE_API void setInt(i32 v);
    TE_API void setFloat(f32 v);
    TE_API void setBool(bool v) { setInt(v ? 1 : 0); }
    // Ghi gia tri hien tai vao buffer; tra ve so ky tu.
    TE_API usize toString(char* buf, usize bufSize) const;

    CVar* next() const noexcept { return m_next; }

protected:
    CVar(const char* name, CVarType type, const char* desc, u32 flags);
    ~CVar();
    TE_NONCOPYABLE(CVar);

    const char* m_name;
    const char* m_desc;
    StringId m_id;
    CVarType m_type;
    u32 m_flags;
    i32 m_i = 0;
    f32 m_f = 0.0f;
    CVar* m_next = nullptr;
    friend class CVarRegistry;
};

class CVarInt final : public CVar {
public:
    CVarInt(const char* name, i32 def, const char* desc, u32 flags = CVar_None)
        : CVar(name, CVarType::Int, desc, flags) {
        m_i = def;
    }
    i32 get() const noexcept { return m_i; }
    void set(i32 v) { setInt(v); }
};
class CVarFloat final : public CVar {
public:
    CVarFloat(const char* name, f32 def, const char* desc, u32 flags = CVar_None)
        : CVar(name, CVarType::Float, desc, flags) {
        m_f = def;
    }
    f32 get() const noexcept { return m_f; }
    void set(f32 v) { setFloat(v); }
};
class CVarBool final : public CVar {
public:
    CVarBool(const char* name, bool def, const char* desc, u32 flags = CVar_None)
        : CVar(name, CVarType::Bool, desc, flags) {
        m_i = def ? 1 : 0;
    }
    bool get() const noexcept { return m_i != 0; }
    void set(bool v) { setBool(v); }
};

class CVarRegistry {
public:
    TE_API static CVar* find(const char* name);
    TE_API static CVar* find(StringId id);
    TE_API static CVar* first(); // danh sach lien ket, thu tu dang ky
    TE_API static u32 count();
    // "name value" ; tra ve false neu khong tim thay / khong hop le.
    TE_API static bool set(const char* name, const char* value);
    template <typename F>
    static void forEach(F&& f) {
        for (CVar* c = first(); c; c = c->next()) {
            f(*c);
        }
    }
};

} // namespace te
