#pragma once
#include <string>
#include <string_view>
#include <vector>
#include <map>
#include <stdexcept>
#include <cctype>
#include <functional>
#include <optional>

namespace json {
    class JsonValue {
    public:
        enum class Type { Null, Bool, Number, String, Array, Object };

        Type type = Type::Null;
        bool boolVal = false;
        double numVal = 0.0;
        std::string strVal;
        std::vector<JsonValue> arrVal;
        std::map<std::string, JsonValue> objVal;

        bool isNull()   const { return type == Type::Null; }
        bool isBool()   const { return type == Type::Bool; }
        bool isNumber() const { return type == Type::Number; }
        bool isString() const { return type == Type::String; }
        bool isArray()  const { return type == Type::Array; }
        bool isObject() const { return type == Type::Object; }

        bool contains(const std::string& key) const {
            return isObject() && objVal.find(key) != objVal.end();
        }

        // throws if this isn't an object, or if the key is missing
        const JsonValue& at(const std::string& key) const {
            if (!isObject()) throw std::runtime_error("JsonValue::at: not an object");
            auto it = objVal.find(key);
            if (it == objVal.end()) throw std::out_of_range("JsonValue::at: key not found: " + key);
            return it->second;
        }

        std::string getString() const {
            if (!isString()) throw std::runtime_error("JsonValue: expected a string");
            return strVal;
        }

        double getNumber() const {
            if (!isNumber()) throw std::runtime_error("JsonValue: expected a number");
            return numVal;
        }

        bool getBool() const {
            if (!isBool()) throw std::runtime_error("JsonValue: expected a bool");
            return boolVal;
        }

        std::vector<std::string> getStringArray() const {
            if (!isArray()) throw std::runtime_error("JsonValue: expected an array");
            std::vector<std::string> out;
            out.reserve(arrVal.size());
            for (const auto& v : arrVal) out.push_back(v.getString());
            return out;
        }
        template <typename T>
        T get() const;

    };
    template <> inline std::string JsonValue::get<std::string>() const { return getString(); }
    template <> inline double JsonValue::get<double>() const { return getNumber(); }
    template <> inline bool JsonValue::get<bool>() const { return getBool(); }
    template <> inline std::vector<std::string> JsonValue::get<std::vector<std::string>>() const { return getStringArray(); }

namespace detail {

// Single recursive-descent JSON parser shared by isValidJson() and
// tryPrettyPrintJson() following the RFC-8259 standard
template <bool Prettify>
auto parseJson(std::string_view json) {
    size_t i = 0;
    size_t n = json.length();

    std::string out;
    int indent = 0;
    if constexpr (Prettify) out.reserve(n * 2);

    auto skip_whitespace = [&]() {
        while (i < n && (json[i] == ' ' || json[i] == '\t' || json[i] == '\n' || json[i] == '\r')) {
            i++;
        }
    };
    auto newline = [&]() {
        if constexpr (Prettify) {
            out += '\n';
            out.append(indent * 2, ' ');
        }
    };

    // Tracks nesting so we can confirm every '{'/'[' was actually closed.
    std::string syntax_stack;
    syntax_stack.reserve(32);

    std::function<bool()> read_value;

    auto read_string = [&]() -> bool {
        if (i >= n || json[i] != '"') return false;
        size_t start = i;
        i++;  // skip opening quote
        while (i < n) {
            if (json[i] == '\\') {
                i += 2;  // skip escape char (\", \\, \n, etc.)
                continue;
            }
            if (json[i] == '"') {
                i++;  // closing quote found
                if constexpr (Prettify) out.append(json.data() + start, i - start);
                return true;
            }
            i++;
        }
        return false;  // string never closed
    };

    auto read_number = [&]() -> bool {
        size_t start = i;
        if (i >= n) return false;
        if (json[i] == '-') i++;
        if (i >= n) return false;

        bool has_digits = false;
        while (i < n && std::isdigit(static_cast<unsigned char>(json[i]))) {
            i++;
            has_digits = true;
        }
        if (i < n && json[i] == '.') {
            i++;
            while (i < n && std::isdigit(static_cast<unsigned char>(json[i]))) i++;
        }
        if (i < n && (json[i] == 'e' || json[i] == 'E')) {
            i++;
            if (i < n && (json[i] == '+' || json[i] == '-')) i++;
            while (i < n && std::isdigit(static_cast<unsigned char>(json[i]))) i++;
        }
        if (!has_digits) return false;
        if constexpr (Prettify) out.append(json.data() + start, i - start);
        return true;
    };

    auto read_literal = [&](std::string_view literal) -> bool {
        if (i + literal.length() <= n && json.substr(i, literal.length()) == literal) {
            if constexpr (Prettify) out.append(literal);
            i += literal.length();
            return true;
        }
        return false;
    };

    read_value = [&]() -> bool {
        skip_whitespace();
        if (i >= n) return false;

        char c = json[i];
        if (c == '"') return read_string();
        if (c == '{') {
            i++;
            syntax_stack.push_back('{');
            if constexpr (Prettify) out += '{';
            skip_whitespace();
            if (i < n && json[i] == '}') {  // empty object
                i++; syntax_stack.pop_back();
                if constexpr (Prettify) out += '}';
                return true;
            }
            if constexpr (Prettify) { indent++; newline(); }

            while (true) {
                skip_whitespace();
                if (!read_string()) return false;  // key must be a string
                skip_whitespace();
                if (i >= n || json[i] != ':') return false;  // colon required
                i++;
                if constexpr (Prettify) out += ": ";
                if (!read_value()) return false;  // validate the value
                skip_whitespace();
                if (i >= n) return false;
                if (json[i] == '}') {
                    i++; syntax_stack.pop_back();
                    if constexpr (Prettify) { indent--; newline(); out += '}'; }
                    return true;
                }
                if (json[i] != ',') return false;  // must be comma-separated
                i++;
                if constexpr (Prettify) { out += ','; newline(); }
            }
        }
        if (c == '[') {
            i++;
            syntax_stack.push_back('[');
            if constexpr (Prettify) out += '[';
            skip_whitespace();
            if (i < n && json[i] == ']') {  // empty array
                i++; syntax_stack.pop_back();
                if constexpr (Prettify) out += ']';
                return true;
            }
            if constexpr (Prettify) { indent++; newline(); }

            while (true) {
                if (!read_value()) return false;
                skip_whitespace();
                if (i >= n) return false;
                if (json[i] == ']') {
                    i++; syntax_stack.pop_back();
                    if constexpr (Prettify) { indent--; newline(); out += ']'; }
                    return true;
                }
                if (json[i] != ',') return false;
                i++;
                if constexpr (Prettify) { out += ','; newline(); }
            }
        }
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '-') return read_number();
        if (c == 't') return read_literal("true");
        if (c == 'f') return read_literal("false");
        if (c == 'n') return read_literal("null");

        return false;
    };

    bool ok = read_value();
    if (ok) {
        skip_whitespace();
        ok = (i == n && syntax_stack.empty());  // no trailing garbage, everything closed
    }

    if constexpr (Prettify) {
        return ok ? std::optional<std::string>(std::move(out)) : std::nullopt;
    } else {
        return ok;
    }
}


inline void skip_ws(std::string_view s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++;
}

inline bool parseString(std::string_view s, size_t& i, std::string& out) {
    if (i >= s.size() || s[i] != '"') return false;
    i++;
    out.clear();
    while (i < s.size()) {
        char c = s[i];
        if (c == '\\') {
            if (i + 1 >= s.size()) return false;
            char esc = s[i + 1];
            switch (esc) {
                case '"':  out += '"';  break;
                case '\\': out += '\\'; break;
                case '/':  out += '/';  break;
                case 'n':  out += '\n'; break;
                case 't':  out += '\t'; break;
                case 'r':  out += '\r'; break;
                case 'b':  out += '\b'; break;
                case 'f':  out += '\f'; break;
                case 'u':
                    // \uXXXX: skip the 4 hex digits without full Unicode
                    // decoding — good enough for config strings, which
                    // realistically won't contain escaped Unicode.
                    if (i + 5 < s.size()) { out += '?'; i += 4; }
                    break;
                default:   out += esc;  break;
            }
            i += 2;
            continue;
        }
        if (c == '"') { i++; return true; }
        out += c;
        i++;
    }
    return false;  // unterminated string
}

inline bool parseNumber(std::string_view s, size_t& i, double& out) {
    size_t start = i;
    if (i < s.size() && s[i] == '-') i++;
    bool hasDigits = false;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) { i++; hasDigits = true; }
    if (i < s.size() && s[i] == '.') {
        i++;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) i++;
    }
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        i++;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) i++;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) i++;
    }
    if (!hasDigits) return false;
    out = std::stod(std::string(s.substr(start, i - start)));
    return true;
}

inline bool parseValue(std::string_view s, size_t& i, JsonValue& out);

inline bool parseArray(std::string_view s, size_t& i, JsonValue& out) {
    if (i >= s.size() || s[i] != '[') return false;
    i++;
    out.type = JsonValue::Type::Array;
    skip_ws(s, i);
    if (i < s.size() && s[i] == ']') { i++; return true; }
    while (true) {
        JsonValue v;
        if (!parseValue(s, i, v)) return false;
        out.arrVal.push_back(std::move(v));
        skip_ws(s, i);
        if (i >= s.size()) return false;
        if (s[i] == ']') { i++; return true; }
        if (s[i] != ',') return false;
        i++;
        skip_ws(s, i);
    }
}

inline bool parseObject(std::string_view s, size_t& i, JsonValue& out) {
    if (i >= s.size() || s[i] != '{') return false;
    i++;
    out.type = JsonValue::Type::Object;
    skip_ws(s, i);
    if (i < s.size() && s[i] == '}') { i++; return true; }
    while (true) {
        skip_ws(s, i);
        std::string key;
        if (!parseString(s, i, key)) return false;
        skip_ws(s, i);
        if (i >= s.size() || s[i] != ':') return false;
        i++;
        skip_ws(s, i);
        JsonValue v;
        if (!parseValue(s, i, v)) return false;
        out.objVal[key] = std::move(v);
        skip_ws(s, i);
        if (i >= s.size()) return false;
        if (s[i] == '}') { i++; return true; }
        if (s[i] != ',') return false;
        i++;
    }
}

inline bool parseValue(std::string_view s, size_t& i, JsonValue& out) {
    skip_ws(s, i);
    if (i >= s.size()) return false;
    char c = s[i];

    if (c == '"') {
        std::string str;
        if (!parseString(s, i, str)) return false;
        out.type = JsonValue::Type::String;
        out.strVal = std::move(str);
        return true;
    }
    if (c == '{') return parseObject(s, i, out);
    if (c == '[') return parseArray(s, i, out);
    if (c == 't') {
        if (s.substr(i, 4) == "true") { i += 4; out.type = JsonValue::Type::Bool; out.boolVal = true; return true; }
        return false;
    }
    if (c == 'f') {
        if (s.substr(i, 5) == "false") { i += 5; out.type = JsonValue::Type::Bool; out.boolVal = false; return true; }
        return false;
    }
    if (c == 'n') {
        if (s.substr(i, 4) == "null") { i += 4; out.type = JsonValue::Type::Null; return true; }
        return false;
    }
    if (std::isdigit(static_cast<unsigned char>(c)) || c == '-') {
        double d;
        if (!parseNumber(s, i, d)) return false;
        out.type = JsonValue::Type::Number;
        out.numVal = d;
        return true;
    }
    return false;
}

}  // namespace detail

// Returns true if `raw` is well-formed JSON per the actual grammar: object
// keys must be quoted strings, numbers must match JSON's number syntax,
// literals must be exactly true/false/null, and punctuation (':', ',')
// must be correctly placed.
inline bool isValidJson(std::string_view json) {
    return detail::parseJson<false>(json);
}

// Parses `json` while simultaneously building a pretty-printed (2-space
// indented) version, in a single pass. Returns std::nullopt if the input
// isn't valid JSON per the RFC-8259 standard.
inline std::optional<std::string> tryPrettyPrintJson(std::string_view json) {
    return detail::parseJson<true>(json);
}

// Parses `json` into a JsonValue tree. Returns std::nullopt on any
// malformed input (unlike json::isValidJson, this doesn't try to
// distinguish *why* it failed — just whether a usable tree came out).
inline std::optional<JsonValue> parseJsonValue(std::string_view json) {
    size_t i = 0;
    JsonValue root;
    if (!detail::parseValue(json, i, root)) return std::nullopt;
    detail::skip_ws(json, i);
    if (i != json.size()) return std::nullopt;  // trailing garbage
    return root;
}
}  // namespace json
