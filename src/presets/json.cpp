#include "presets/json.h"

#include <cctype>
#include <cmath>
#include <cstdio>

namespace zero::json {

namespace {

struct Parser {
    const std::string& s;
    std::size_t pos = 0;
    std::string& error;
    Parser(const std::string& text, std::string& err) : s(text), error(err) {}

    void skipWs() {
        while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos;
    }
    bool fail(const std::string& msg) {
        error = msg + " at offset " + std::to_string(pos);
        return false;
    }
    bool parseValue(Value& out) {
        skipWs();
        if (pos >= s.size()) return fail("unexpected end of input");
        char c = s[pos];
        if (c == '{') return parseObject(out);
        if (c == '[') return parseArray(out);
        if (c == '"') { out.type = Value::Type::String; return parseString(out.str); }
        if (c == 't') return parseLiteral("true", out, true);
        if (c == 'f') return parseLiteral("false", out, false);
        if (c == 'n') {
            if (s.compare(pos, 4, "null") != 0) return fail("invalid literal");
            pos += 4;
            out.type = Value::Type::Null;
            return true;
        }
        return parseNumber(out);
    }
    bool parseLiteral(const char* lit, Value& out, bool b) {
        std::size_t n = 0;
        while (lit[n]) ++n;
        if (s.compare(pos, n, lit) != 0) return fail("invalid literal");
        pos += n;
        out.type = Value::Type::Bool;
        out.boolean = b;
        return true;
    }
    bool parseNumber(Value& out) {
        std::size_t start = pos;
        if (pos < s.size() && (s[pos] == '-' || s[pos] == '+')) ++pos;
        while (pos < s.size() && (std::isdigit(static_cast<unsigned char>(s[pos])) || s[pos] == '.' ||
                                  s[pos] == 'e' || s[pos] == 'E' || s[pos] == '+' || s[pos] == '-'))
            ++pos;
        if (start == pos) return fail("expected value");
        try {
            out.type = Value::Type::Number;
            out.number = std::stod(s.substr(start, pos - start));
        } catch (...) {
            return fail("invalid number");
        }
        return true;
    }
    bool parseString(std::string& out) {
        if (s[pos] != '"') return fail("expected string");
        ++pos;
        out.clear();
        while (pos < s.size() && s[pos] != '"') {
            char c = s[pos++];
            if (c == '\\' && pos < s.size()) {
                char e = s[pos++];
                switch (e) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                default: out += e; break;
                }
            } else {
                out += c;
            }
        }
        if (pos >= s.size()) return fail("unterminated string");
        ++pos; // closing quote
        return true;
    }
    bool parseArray(Value& out) {
        out.type = Value::Type::Array;
        ++pos; // [
        skipWs();
        if (pos < s.size() && s[pos] == ']') { ++pos; return true; }
        while (true) {
            Value v;
            if (!parseValue(v)) return false;
            out.array.push_back(std::move(v));
            skipWs();
            if (pos >= s.size()) return fail("unterminated array");
            if (s[pos] == ',') { ++pos; continue; }
            if (s[pos] == ']') { ++pos; return true; }
            return fail("expected ',' or ']'");
        }
    }
    bool parseObject(Value& out) {
        out.type = Value::Type::Object;
        ++pos; // {
        skipWs();
        if (pos < s.size() && s[pos] == '}') { ++pos; return true; }
        while (true) {
            skipWs();
            std::string key;
            if (!parseString(key)) return false;
            skipWs();
            if (pos >= s.size() || s[pos] != ':') return fail("expected ':'");
            ++pos;
            Value v;
            if (!parseValue(v)) return false;
            out.object[key] = std::move(v);
            skipWs();
            if (pos >= s.size()) return fail("unterminated object");
            if (s[pos] == ',') { ++pos; continue; }
            if (s[pos] == '}') { ++pos; return true; }
            return fail("expected ',' or '}'");
        }
    }
};

void serializeInto(const Value& v, std::string& out, int indent) {
    std::string pad(static_cast<std::size_t>(indent) * 2, ' ');
    std::string pad2(static_cast<std::size_t>(indent + 1) * 2, ' ');
    switch (v.type) {
    case Value::Type::Null: out += "null"; break;
    case Value::Type::Bool: out += v.boolean ? "true" : "false"; break;
    case Value::Type::Number: {
        char buf[64];
        double rounded = std::round(v.number * 1e9) / 1e9;
        std::snprintf(buf, sizeof(buf), "%.9g", rounded);
        out += buf;
        break;
    }
    case Value::Type::String: {
        out += '"';
        for (char c : v.str) {
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\t': out += "\\t"; break;
            case '\r': out += "\\r"; break;
            default: out += c; break;
            }
        }
        out += '"';
        break;
    }
    case Value::Type::Array: {
        out += '[';
        for (std::size_t i = 0; i < v.array.size(); ++i) {
            if (i) out += ", ";
            serializeInto(v.array[i], out, indent);
        }
        out += ']';
        break;
    }
    case Value::Type::Object: {
        out += "{\n";
        std::size_t i = 0;
        for (const auto& kv : v.object) {
            out += pad2 + '"' + kv.first + "\": ";
            serializeInto(kv.second, out, indent + 1);
            if (++i < v.object.size()) out += ',';
            out += '\n';
        }
        out += pad + '}';
        break;
    }
    }
}

} // namespace

bool parse(const std::string& text, Value& out, std::string& error) {
    Parser p(text, error);
    if (!p.parseValue(out)) return false;
    p.skipWs();
    if (p.pos != text.size()) {
        error = "trailing characters at offset " + std::to_string(p.pos);
        return false;
    }
    return true;
}

std::string serialize(const Value& v, int indent) {
    std::string out;
    serializeInto(v, out, indent);
    out += '\n';
    return out;
}

} // namespace zero::json
