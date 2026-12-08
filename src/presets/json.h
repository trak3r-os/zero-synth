// ZERO-OS — minimal JSON reader/writer for preset files.
// Supports exactly what the preset format needs: objects, strings, numbers,
// booleans, null, arrays. No external dependencies. Values are variant-like.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace zero::json {

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string str;
    std::vector<Value> array;
    std::map<std::string, Value> object;

    static Value makeNumber(double n) { Value v; v.type = Type::Number; v.number = n; return v; }
    static Value makeString(const std::string& s) { Value v; v.type = Type::String; v.str = s; return v; }
    static Value makeObject() { Value v; v.type = Type::Object; return v; }

    const Value* find(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        auto it = object.find(key);
        return it == object.end() ? nullptr : &it->second;
    }
};

// Parse; returns false on syntax error (error message in `error`).
bool parse(const std::string& text, Value& out, std::string& error);

// Serialize with 2-space indentation.
std::string serialize(const Value& v, int indent = 0);

} // namespace zero::json
