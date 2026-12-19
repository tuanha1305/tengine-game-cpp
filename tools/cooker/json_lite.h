#pragma once
// JSON DOM toi gian cho tool offline (import_lacmap doc assets/maps/*.json cua lacduong-threejs). Khong exception, khong
// RTTI; so luu double; chuoi UTF-8 giu nguyen (\\uXXXX -> UTF-8). Du cho file vai MB.
#include <te/core/core.h>

#include <string>
#include <utility>
#include <vector>

namespace te::cook::json {

struct Value {
    enum class Type : u8 { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool b = false;
    double num = 0.0;
    std::string str;
    std::vector<Value> arr;
    std::vector<std::pair<std::string, Value>> obj;

    bool isNull() const { return type == Type::Null; }
    bool isArray() const { return type == Type::Array; }
    bool isObject() const { return type == Type::Object; }
    bool isNumber() const { return type == Type::Number; }
    bool isString() const { return type == Type::String; }
    usize size() const { return type == Type::Array ? arr.size() : type == Type::Object ? obj.size() : 0; }
    const Value& at(usize i) const {
        static const Value kNull;
        return type == Type::Array && i < arr.size() ? arr[i] : kNull;
    }
    const Value* get(const char* key) const {
        if (type != Type::Object) return nullptr;
        for (const auto& kv : obj) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }
    const Value& operator[](const char* key) const {
        static const Value kNull;
        const Value* v = get(key);
        return v ? *v : kNull;
    }
    f32 asF(f32 def = 0.0f) const { return type == Type::Number ? static_cast<f32>(num) : type == Type::Bool ? (b ? 1.0f : 0.0f) : def; }
    f64 asD(f64 def = 0.0) const { return type == Type::Number ? num : def; }
    i64 asI(i64 def = 0) const { return type == Type::Number ? static_cast<i64>(num) : def; }
    bool asBool(bool def = false) const { return type == Type::Bool ? b : type == Type::Number ? num != 0.0 : def; }
    const std::string& asStr() const {
        static const std::string kEmpty;
        return type == Type::String ? str : kEmpty;
    }
};

// Parse toan bo text. false -> err = mo ta + vi tri byte.
bool parse(const char* text, usize len, Value& out, std::string& err);
inline bool parse(const std::string& text, Value& out, std::string& err) { return parse(text.data(), text.size(), out, err); }

} // namespace te::cook::json
