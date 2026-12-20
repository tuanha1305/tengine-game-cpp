#include "json_lite.h"

#include <cstdlib>
#include <cstring>

namespace te::cook::json {

namespace {

struct Parser {
    const char* p;
    const char* end;
    std::string* err;
    u32 depth = 0;

    bool fail(const char* msg) {
        if (err->empty()) {
            *err = std::string(msg) + " tai byte " + std::to_string(static_cast<long long>(p - (end - (end - p))));
        }
        return false;
    }
    void ws() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
    }
    bool lit(const char* s) {
        const usize n = std::strlen(s);
        if (static_cast<usize>(end - p) < n || std::memcmp(p, s, n) != 0) return false;
        p += n;
        return true;
    }
    static void putUtf8(std::string& o, u32 cp) {
        if (cp < 0x80) {
            o.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            o.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            o.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            o.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            o.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            o.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            o.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            o.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            o.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            o.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    bool hex4(u32& out) {
        if (end - p < 4) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = *p++;
            u32 d;
            if (c >= '0' && c <= '9') d = static_cast<u32>(c - '0');
            else if (c >= 'a' && c <= 'f') d = static_cast<u32>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = static_cast<u32>(c - 'A' + 10);
            else return false;
            out = (out << 4) | d;
        }
        return true;
    }
    bool string(std::string& out) {
        if (p >= end || *p != '"') return fail("mong doi chuoi");
        ++p;
        out.clear();
        while (p < end) {
            const char c = *p++;
            if (c == '"') return true;
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (p >= end) break;
            const char e = *p++;
            switch (e) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
                u32 cp;
                if (!hex4(cp)) return fail("\\u sai");
                if (cp >= 0xD800 && cp <= 0xDBFF && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                    p += 2;
                    u32 lo;
                    if (!hex4(lo)) return fail("\\u sai");
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                }
                putUtf8(out, cp);
                break;
            }
            default: return fail("escape khong hop le");
            }
        }
        return fail("chuoi khong dong");
    }
    bool value(Value& v) {
        ws();
        if (p >= end) return fail("het du lieu");
        if (++depth > 512) return fail("long qua sau");
        bool ok = true;
        const char c = *p;
        if (c == '{') {
            ++p;
            v.type = Value::Type::Object;
            ws();
            if (p < end && *p == '}') {
                ++p;
            } else {
                for (;;) {
                    ws();
                    std::string key;
                    if (!string(key)) return false;
                    ws();
                    if (p >= end || *p != ':') return fail("mong doi ':'");
                    ++p;
                    v.obj.push_back(Member{std::move(key), Value{}});
                    if (!value(v.obj.back().second)) return false;
                    ws();
                    if (p < end && *p == ',') {
                        ++p;
                        continue;
                    }
                    if (p < end && *p == '}') {
                        ++p;
                        break;
                    }
                    return fail("mong doi ',' hoac '}'");
                }
            }
        } else if (c == '[') {
            ++p;
            v.type = Value::Type::Array;
            ws();
            if (p < end && *p == ']') {
                ++p;
            } else {
                for (;;) {
                    v.arr.emplace_back();
                    if (!value(v.arr.back())) return false;
                    ws();
                    if (p < end && *p == ',') {
                        ++p;
                        continue;
                    }
                    if (p < end && *p == ']') {
                        ++p;
                        break;
                    }
                    return fail("mong doi ',' hoac ']'");
                }
            }
        } else if (c == '"') {
            v.type = Value::Type::String;
            ok = string(v.str);
        } else if (c == 't' && lit("true")) {
            v.type = Value::Type::Bool;
            v.b = true;
        } else if (c == 'f' && lit("false")) {
            v.type = Value::Type::Bool;
            v.b = false;
        } else if (c == 'n' && lit("null")) {
            v.type = Value::Type::Null;
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            // strtod can chuoi NUL-terminated: copy doan so (ngan)
            const char* s = p;
            while (p < end && ((*p >= '0' && *p <= '9') || *p == '-' || *p == '+' || *p == '.' || *p == 'e' || *p == 'E')) ++p;
            char buf[64];
            const usize n = static_cast<usize>(p - s);
            if (n == 0 || n >= sizeof(buf)) return fail("so sai");
            std::memcpy(buf, s, n);
            buf[n] = 0;
            char* ep = nullptr;
            v.type = Value::Type::Number;
            v.num = std::strtod(buf, &ep);
            if (ep != buf + n) return fail("so sai");
        } else {
            return fail("ky tu khong hop le");
        }
        --depth;
        return ok;
    }
};

} // namespace

bool parse(const char* text, usize len, Value& out, std::string& err) {
    err.clear();
    out = Value{};
    Parser ps{text, text + len, &err};
    if (!ps.value(out)) return false;
    ps.ws();
    if (ps.p != ps.end) {
        err = "du lieu thua sau JSON";
        return false;
    }
    return true;
}

} // namespace te::cook::json
