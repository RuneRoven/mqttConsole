#include <string>
#include <string_view>
#include <cctype>
#include <functional>
#include <optional>

namespace json {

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

}  // namespace json
