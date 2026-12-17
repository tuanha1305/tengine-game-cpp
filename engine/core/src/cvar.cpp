#include <te/core/cvar.h>
#include <te/core/log.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace te {
namespace {
// Danh sach lien ket toan cuc; zero-init nen an toan voi static init order.
CVar* g_head = nullptr;
CVar* g_tail = nullptr;
u32 g_count = 0;

bool parseBool(const char* s, i32& out) {
    if (!std::strcmp(s, "1") || !std::strcmp(s, "true") || !std::strcmp(s, "on") || !std::strcmp(s, "yes")) {
        out = 1;
        return true;
    }
    if (!std::strcmp(s, "0") || !std::strcmp(s, "false") || !std::strcmp(s, "off") || !std::strcmp(s, "no")) {
        out = 0;
        return true;
    }
    return false;
}
} // namespace

CVar::CVar(const char* name, CVarType type, const char* desc, u32 flags)
    : m_name(name), m_desc(desc), m_id(StringId::fromLiteral(name)), m_type(type), m_flags(flags) {
    if (g_tail) {
        g_tail->m_next = this;
    } else {
        g_head = this;
    }
    g_tail = this;
    ++g_count;
}

CVar::~CVar() {
    // Go khoi danh sach (CVar thuong song den het chuong trinh; ho tro cho test/unload).
    CVar* prev = nullptr;
    for (CVar* c = g_head; c; prev = c, c = c->m_next) {
        if (c == this) {
            if (prev) {
                prev->m_next = m_next;
            } else {
                g_head = m_next;
            }
            if (g_tail == this) {
                g_tail = prev;
            }
            --g_count;
            return;
        }
    }
}

void CVar::setInt(i32 v) {
    if (m_flags & CVar_ReadOnly) {
        TE_LOG_WARN("cvar", "'%s' la ReadOnly", m_name);
        return;
    }
    if (m_type == CVarType::Float) {
        m_f = static_cast<f32>(v);
    } else if (m_type == CVarType::Bool) {
        m_i = v != 0 ? 1 : 0;
    } else {
        m_i = v;
    }
}

void CVar::setFloat(f32 v) {
    if (m_flags & CVar_ReadOnly) {
        TE_LOG_WARN("cvar", "'%s' la ReadOnly", m_name);
        return;
    }
    if (m_type == CVarType::Float) {
        m_f = v;
    } else {
        setInt(static_cast<i32>(v));
    }
}

bool CVar::setFromString(const char* value) {
    if (!value || (m_flags & CVar_ReadOnly)) {
        return false;
    }
    char* end = nullptr;
    switch (m_type) {
    case CVarType::Int: {
        const long v = std::strtol(value, &end, 10);
        if (end == value || *end != '\0') {
            return false;
        }
        setInt(static_cast<i32>(v));
        return true;
    }
    case CVarType::Float: {
        const f32 v = std::strtof(value, &end);
        if (end == value || *end != '\0') {
            return false;
        }
        setFloat(v);
        return true;
    }
    case CVarType::Bool: {
        i32 b;
        if (!parseBool(value, b)) {
            return false;
        }
        setInt(b);
        return true;
    }
    }
    return false;
}

usize CVar::toString(char* buf, usize bufSize) const {
    int n = 0;
    switch (m_type) {
    case CVarType::Int: n = std::snprintf(buf, bufSize, "%d", m_i); break;
    case CVarType::Float: n = std::snprintf(buf, bufSize, "%g", static_cast<double>(m_f)); break;
    case CVarType::Bool: n = std::snprintf(buf, bufSize, "%s", m_i ? "true" : "false"); break;
    }
    return n > 0 ? static_cast<usize>(n) : 0;
}

CVar* CVarRegistry::find(const char* name) { return find(StringId::fromLiteral(name)); }

CVar* CVarRegistry::find(StringId id) {
    for (CVar* c = g_head; c; c = c->m_next) {
        if (c->m_id == id) {
            return c;
        }
    }
    return nullptr;
}

CVar* CVarRegistry::first() { return g_head; }
u32 CVarRegistry::count() { return g_count; }

bool CVarRegistry::set(const char* name, const char* value) {
    CVar* c = find(name);
    if (!c) {
        TE_LOG_WARN("cvar", "khong tim thay '%s'", name);
        return false;
    }
    return c->setFromString(value);
}

} // namespace te
