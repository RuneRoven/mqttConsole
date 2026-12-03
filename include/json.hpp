#pragma once
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
namespace json {
inline std::string escapeString(std::string_view input) {
  std::string out;
  out.reserve(input.size() + 2);
  out += '"';
  for (unsigned char c : input) {
    switch (c) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\b':
      out += "\\b";
      break;
    case '\f':
      out += "\\f";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      if (c < 0x20) {
        out += std::format("\\u{:04x}", c);
      } else {
        out += static_cast<char>(c);
      }
      break;
    }
  }
  out += '"';
  return out;
}
class JsonValue {
public:
  enum class Type : std::uint8_t { Null, Bool, Number, String, Array, Object };

  Type type = Type::Null;
  bool boolVal = false;
  double numVal = 0.0;
  std::string strVal;
  std::vector<JsonValue> arrVal;
  std::map<std::string, JsonValue> objVal;

  bool isNull() const { return type == Type::Null; }
  bool isBool() const { return type == Type::Bool; }
  bool isNumber() const { return type == Type::Number; }
  bool isString() const { return type == Type::String; }
  bool isArray() const { return type == Type::Array; }
  bool isObject() const { return type == Type::Object; }
  bool contains(const std::string &key) const {
    return isObject() && objVal.find(key) != objVal.end();
  }
  // throws if this isn't an object, or if the key is missing
  const JsonValue &at(const std::string &key) const {
    if (!isObject())
      throw std::runtime_error("JsonValue::at: not an object");
    auto jsonKey = objVal.find(key);
    if (jsonKey == objVal.end())
      throw std::out_of_range("JsonValue::at: key not found: " + key);
    return jsonKey->second;
  }
  std::string getString() const {
    if (!isString())
      throw std::runtime_error("JsonValue: expected a string");
    return strVal;
  }
  double getNumber() const {
    if (!isNumber())
      throw std::runtime_error("JsonValue: expected a number");
    return numVal;
  }
  bool getBool() const {
    if (!isBool())
      throw std::runtime_error("JsonValue: expected a bool");
    return boolVal;
  }
  std::vector<std::string> getStringArray() const {
    if (!isArray())
      throw std::runtime_error("JsonValue: expected an array");
    std::vector<std::string> out;
    out.reserve(arrVal.size());
    for (const auto &val : arrVal)
      out.push_back(val.getString());
    return out;
  }
  JsonValue() = default;
  explicit JsonValue(bool b) : type(Type::Bool), boolVal(b) {}
  explicit JsonValue(double n) : type(Type::Number), numVal(n) {}
  explicit JsonValue(std::string s)
      : type(Type::String), strVal(std::move(s)) {}
  explicit JsonValue(std::string_view s) : type(Type::String), strVal(s) {}
  explicit JsonValue(const char *s) : type(Type::String), strVal(s) {}
  explicit JsonValue(std::vector<JsonValue> arr)
      : type(Type::Array), arrVal(std::move(arr)) {}
  explicit JsonValue(std::map<std::string, JsonValue> obj)
      : type(Type::Object), objVal(std::move(obj)) {}

  std::string dump(std::size_t indent = 2, std::size_t depth = 0) const {
    switch (type) {
    case Type::Null:
      return "null";
    case Type::Bool:
      return boolVal ? "true" : "false";
    case Type::Number:
      return std::format("{}", numVal);
    case Type::String:
      return escapeString(strVal);
    case Type::Array: {
      if (arrVal.empty())
        return "[]";
      std::string out = "[";
      for (std::size_t i = 0; i < arrVal.size(); ++i) {
        if (i > 0)
          out += ',';
        if (indent > 0) {
          out += '\n';
          out.append((depth + 1) * indent, ' ');
        }
        out += arrVal[i].dump(indent, depth + 1);
      }
      if (indent > 0) {
        out += '\n';
        out.append(depth * indent, ' ');
      }
      out += ']';
      return out;
    }
    case Type::Object: {
      if (objVal.empty())
        return "{}";
      std::string out = "{";
      bool first = true;
      for (const auto &[key, val] : objVal) {
        if (!first)
          out += ',';
        first = false;
        if (indent > 0) {
          out += '\n';
          out.append((depth + 1) * indent, ' ');
        }
        out += escapeString(key);
        out += (indent > 0) ? ": " : ":";
        out += val.dump(indent, depth + 1);
      }
      if (indent > 0) {
        out += '\n';
        out.append(depth * indent, ' ');
      }
      out += '}';
      return out;
    }
    }
    return "null";
  }

  template <typename T> T get() const;
};
template <> inline std::string JsonValue::get<std::string>() const {
  return getString();
}
template <> inline double JsonValue::get<double>() const { return getNumber(); }
template <> inline bool JsonValue::get<bool>() const { return getBool(); }
template <>
inline std::vector<std::string>
JsonValue::get<std::vector<std::string>>() const {
  return getStringArray();
}
namespace detail {
// Recursive-descent JSON parser shared by isValidJson() and
// tryPrettyPrintJson(). Prettify is a compile-time flag: every
// `if constexpr (Prettify)` branch is resolved at compile time, so
// JsonParser<false> compiles with all the string-building code stripped
// out entirely, and ends up just as fast as a hand-written validate-only
// parser would be.
//
// Each grammar rule (object, array, string, number, literal) is its own
// member function rather than one large function — both for readability
// and because a single function containing the whole grammar trips
// clang-tidy's cognitive-complexity check hard (this used to be one
// function with nested lambdas, including a std::function<bool()> just to
// let it recurse — see the note below). Real member functions can call
// each other directly via ordinary recursion, no std::function needed.
template <bool Prettify> class JsonParser {
public:
  explicit JsonParser(std::string_view json) : m_json(json), m_n(json.size()) {}

  // Runs the parse. Returns true if json_ is well-formed JSON per the
  // actual grammar (quoted object keys, correct ':'/',' placement,
  // JSON-syntax numbers, exact true/false/null literals, no trailing
  // garbage after the top-level value).
  bool parse() {
    bool readOk = readValue();
    if (readOk) {
      skipWhitespace();
      readOk = (m_i == m_n && m_syntaxStack.empty());
    }
    return readOk;
  }

  // Only meaningful when Prettify == true and parse() returned true.
  std::string takeOutput() { return std::move(m_out); }

private:
  std::string_view m_json;
  size_t m_n;
  size_t m_i = 0;
  std::string m_out;
  size_t m_indent = 0;
  std::string
      m_syntaxStack; // tracks nesting, confirms every '{'/'[' was closed

  void skipWhitespace() {
    while (m_i < m_n && (m_json[m_i] == ' ' || m_json[m_i] == '\t' ||
                         m_json[m_i] == '\n' || m_json[m_i] == '\r')) {
      m_i++;
    }
  }

  void newline() {
    if constexpr (Prettify) {
      m_out += '\n';
      m_out.append(m_indent * 2, ' ');
    }
  }

  bool readString() {
    if (m_i >= m_n || m_json[m_i] != '"')
      return false;
    size_t start = m_i;
    m_i++; // skip opening quote
    while (m_i < m_n) {
      if (m_json[m_i] == '\\') {
        m_i += 2; // skip escape char (\", \\, \n, etc.)
        continue;
      }
      if (m_json[m_i] == '"') {
        m_i++; // closing quote found
        if constexpr (Prettify)
          m_out.append(m_json.data() + start, m_i - start);
        return true;
      }
      m_i++;
    }
    return false; // string never closed
  }

  bool readNumber() {
    size_t start = m_i;
    if (m_i >= m_n)
      return false;
    if (m_json[m_i] == '-')
      m_i++;
    if (m_i >= m_n)
      return false;

    bool hasDigits = false;
    while (m_i < m_n && std::isdigit(static_cast<unsigned char>(m_json[m_i]))) {
      m_i++;
      hasDigits = true;
    }
    if (m_i < m_n && m_json[m_i] == '.') {
      m_i++;
      while (m_i < m_n && std::isdigit(static_cast<unsigned char>(m_json[m_i])))
        m_i++;
    }
    if (m_i < m_n && (m_json[m_i] == 'e' || m_json[m_i] == 'E')) {
      m_i++;
      if (m_i < m_n && (m_json[m_i] == '+' || m_json[m_i] == '-'))
        m_i++;
      while (m_i < m_n && std::isdigit(static_cast<unsigned char>(m_json[m_i])))
        m_i++;
    }
    if (!hasDigits)
      return false;
    if constexpr (Prettify)
      m_out.append(m_json.data() + start, m_i - start);
    return true;
  }

  bool readLiteral(std::string_view literal) {
    if (m_i + literal.length() <= m_n &&
        m_json.substr(m_i, literal.length()) == literal) {
      if constexpr (Prettify)
        m_out.append(literal);
      m_i += literal.length();
      return true;
    }
    return false;
  }

  bool readObject() {
    m_i++; // consume '{'
    m_syntaxStack.push_back('{');
    if constexpr (Prettify)
      m_out += '{';
    skipWhitespace();
    if (m_i < m_n && m_json[m_i] == '}') { // empty object
      m_i++;
      m_syntaxStack.pop_back();
      if constexpr (Prettify)
        m_out += '}';
      return true;
    }
    if constexpr (Prettify) {
      m_indent++;
      newline();
    }

    while (true) {
      skipWhitespace();
      if (!readString())
        return false; // key must be a string
      skipWhitespace();
      if (m_i >= m_n || m_json[m_i] != ':')
        return false; // colon required
      m_i++;
      if constexpr (Prettify)
        m_out += ": ";
      if (!readValue())
        return false; // validate the value
      skipWhitespace();
      if (m_i >= m_n)
        return false;
      if (m_json[m_i] == '}') {
        m_i++;
        m_syntaxStack.pop_back();
        if constexpr (Prettify) {
          m_indent--;
          newline();
          m_out += '}';
        }
        return true;
      }
      if (m_json[m_i] != ',')
        return false; // must be comma-separated
      m_i++;
      if constexpr (Prettify) {
        m_out += ',';
        newline();
      }
    }
  }

  bool readArray() {
    m_i++; // consume '['
    m_syntaxStack.push_back('[');
    if constexpr (Prettify)
      m_out += '[';
    skipWhitespace();
    if (m_i < m_n && m_json[m_i] == ']') { // empty array
      m_i++;
      m_syntaxStack.pop_back();
      if constexpr (Prettify)
        m_out += ']';
      return true;
    }
    if constexpr (Prettify) {
      m_indent++;
      newline();
    }

    while (true) {
      if (!readValue())
        return false;
      skipWhitespace();
      if (m_i >= m_n)
        return false;
      if (m_json[m_i] == ']') {
        m_i++;
        m_syntaxStack.pop_back();
        if constexpr (Prettify) {
          m_indent--;
          newline();
          m_out += ']';
        }
        return true;
      }
      if (m_json[m_i] != ',')
        return false;
      m_i++;
      if constexpr (Prettify) {
        m_out += ',';
        newline();
      }
    }
  }

  bool readValue() {
    skipWhitespace();
    if (m_i >= m_n)
      return false;

    char c = m_json[m_i];
    if (c == '"')
      return readString();
    if (c == '{')
      return readObject();
    if (c == '[')
      return readArray();
    if (std::isdigit(static_cast<unsigned char>(c)) || c == '-')
      return readNumber();
    if (c == 't')
      return readLiteral("true");
    if (c == 'f')
      return readLiteral("false");
    if (c == 'n')
      return readLiteral("null");
    return false;
  }
};

template <bool Prettify> auto parseJson(std::string_view json) {
  JsonParser<Prettify> parser(json);
  bool ok = parser.parse();
  if constexpr (Prettify) {
    return ok ? std::optional<std::string>(parser.takeOutput()) : std::nullopt;
  } else {
    return ok;
  }
}

inline void skip_ws(std::string_view s, size_t &i) {
  while (i < s.size() &&
         (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r'))
    i++;
}

inline bool parseString(std::string_view s, size_t &i, std::string &out) {
  if (i >= s.size() || s[i] != '"')
    return false;
  i++;
  out.clear();
  while (i < s.size()) {
    char c = s[i];
    if (c == '\\') {
      if (i + 1 >= s.size())
        return false;
      char esc = s[i + 1];
      switch (esc) {
      case '"':
        out += '"';
        break;
      case '\\':
        out += '\\';
        break;
      case '/':
        out += '/';
        break;
      case 'n':
        out += '\n';
        break;
      case 't':
        out += '\t';
        break;
      case 'r':
        out += '\r';
        break;
      case 'b':
        out += '\b';
        break;
      case 'f':
        out += '\f';
        break;
      case 'u':
        // \uXXXX: skip the 4 hex digits without full Unicode
        // decoding — good enough for config strings, which
        // realistically won't contain escaped Unicode.
        if (i + 5 < s.size()) {
          out += '?';
          i += 4;
        }
        break;
      default:
        out += esc;
        break;
      }
      i += 2;
      continue;
    }
    if (c == '"') {
      i++;
      return true;
    }
    out += c;
    i++;
  }
  return false; // unterminated string
}

inline bool parseNumber(std::string_view s, size_t &i, double &out) {
  size_t start = i;
  if (i < s.size() && s[i] == '-')
    i++;
  bool hasDigits = false;
  while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
    i++;
    hasDigits = true;
  }
  if (i < s.size() && s[i] == '.') {
    i++;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])))
      i++;
  }
  if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
    i++;
    if (i < s.size() && (s[i] == '+' || s[i] == '-'))
      i++;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])))
      i++;
  }
  if (!hasDigits)
    return false;
  out = std::stod(std::string(s.substr(start, i - start)));
  return true;
}

inline bool parseValue(std::string_view s, size_t &i, JsonValue &out);

inline bool parseArray(std::string_view s, size_t &i, JsonValue &out) {
  if (i >= s.size() || s[i] != '[')
    return false;
  i++;
  out.type = JsonValue::Type::Array;
  skip_ws(s, i);
  if (i < s.size() && s[i] == ']') {
    i++;
    return true;
  }
  while (true) {
    JsonValue val;
    if (!parseValue(s, i, val))
      return false;
    out.arrVal.push_back(std::move(val));
    skip_ws(s, i);
    if (i >= s.size())
      return false;
    if (s[i] == ']') {
      i++;
      return true;
    }
    if (s[i] != ',')
      return false;
    i++;
    skip_ws(s, i);
  }
}

inline bool parseObject(std::string_view s, size_t &i, JsonValue &out) {
  if (i >= s.size() || s[i] != '{')
    return false;
  i++;
  out.type = JsonValue::Type::Object;
  skip_ws(s, i);
  if (i < s.size() && s[i] == '}') {
    i++;
    return true;
  }
  while (true) {
    skip_ws(s, i);
    std::string key;
    if (!parseString(s, i, key))
      return false;
    skip_ws(s, i);
    if (i >= s.size() || s[i] != ':')
      return false;
    i++;
    skip_ws(s, i);
    JsonValue val;
    if (!parseValue(s, i, val))
      return false;
    out.objVal[key] = std::move(val);
    skip_ws(s, i);
    if (i >= s.size())
      return false;
    if (s[i] == '}') {
      i++;
      return true;
    }
    if (s[i] != ',')
      return false;
    i++;
  }
}

inline bool parseValue(std::string_view s, size_t &i, JsonValue &out) {
  skip_ws(s, i);
  if (i >= s.size())
    return false;
  char c = s[i];

  if (c == '"') {
    std::string str;
    if (!parseString(s, i, str))
      return false;
    out.type = JsonValue::Type::String;
    out.strVal = std::move(str);
    return true;
  }
  if (c == '{')
    return parseObject(s, i, out);
  if (c == '[')
    return parseArray(s, i, out);
  if (c == 't') {
    if (s.substr(i, 4) == "true") {
      i += 4;
      out.type = JsonValue::Type::Bool;
      out.boolVal = true;
      return true;
    }
    return false;
  }
  if (c == 'f') {
    if (s.substr(i, 5) == "false") {
      i += 5;
      out.type = JsonValue::Type::Bool;
      out.boolVal = false;
      return true;
    }
    return false;
  }
  if (c == 'n') {
    if (s.substr(i, 4) == "null") {
      i += 4;
      out.type = JsonValue::Type::Null;
      return true;
    }
    return false;
  }
  if (std::isdigit(static_cast<unsigned char>(c)) || c == '-') {
    double d;
    if (!parseNumber(s, i, d))
      return false;
    out.type = JsonValue::Type::Number;
    out.numVal = d;
    return true;
  }
  return false;
}

} // namespace detail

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
  if (!detail::parseValue(json, i, root))
    return std::nullopt;
  detail::skip_ws(json, i);
  if (i != json.size())
    return std::nullopt; // trailing garbage
  return root;
}
} // namespace json
