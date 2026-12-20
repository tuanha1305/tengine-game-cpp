#pragma once
// JSON DOM toi gian cho tool offline (import_lacmap doc assets/maps/*.json cua lacduong-threejs). Khong exception, khong
// RTTI; so luu double; chuoi UTF-8 giu nguyen (\\uXXXX -> UTF-8). Du cho file vai MB.
#include <te/core/core.h>

#include <string>
#include <utility>
#include <vector>

namespace te::cook::json {

struct Member; // (khoa, gia tri) cua object; dinh nghia sau Value (std::pair<string, Value> voi Value chua day du bi libstdc++ 15 tu choi)

struct Value {
    enum class Type : u8 { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool b = false;
    double num = 0.0;
    std::string str;
    std::vector<Value> arr;
    std::vector<Member> obj; // theo thu tu trong file

    bool isNull() const { return type == Type::Null; }
    bool isArray() const { return type == Type::Array; }
    bool isObject() const { return type == Type::Object; }
    bool isNumber() const { return type == Type::Number; }
    bool isString() const { return type == Type::String; }
    // Cac ham dung toi obj / dung Value (kNull) dinh nghia sau Member: trong than lop Member con chua day du (clang/libc++).
    usize size() const;
    const Value& at(usize i) const;
    const Value* get(const char* key) const;
    const Value& operator[](const char* key) const;
    f32 asF(f32 def = 0.0f) const { return type == Type::Number ? static_cast<f32>(num) : type == Type::Bool ? (b ? 1.0f : 0.0f) : def; }
    f64 asD(f64 def = 0.0) const { return type == Type::Number ? num : def; }
    i64 asI(i64 def = 0) const { return type == Type::Number ? static_cast<i64>(num) : def; }
    bool asBool(bool def = false) const { return type == Type::Bool ? b : type == Type::Number ? num != 0.0 : def; }
    const std::string& asStr() const {
        static const std::string kEmpty;
        return type == Type::String ? str : kEmpty;
    }
};

struct Member {
    std::string first;
    Value second;
};

inline usize Value::size() const { return type == Type::Array ? arr.size() : type == Type::Object ? obj.size() : 0; }
inline const Value& Value::at(usize i) const {
    static const Value kNull;
    return type == Type::Array && i < arr.size() ? arr[i] : kNull;
}
inline const Value& Value::operator[](const char* key) const {
    static const Value kNull;
    const Value* v = get(key);
    return v ? *v : kNull;
}
inline const Value* Value::get(const char* key) const {
    if (type != Type::Object) return nullptr;
    for (const Member& kv : obj) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

// Parse toan bo text. false -> err = mo ta + vi tri byte.
bool parse(const char* text, usize len, Value& out, std::string& err);
inline bool parse(const std::string& text, Value& out, std::string& err) { return parse(text.data(), text.size(), out, err); }

} // namespace te::cook::json
