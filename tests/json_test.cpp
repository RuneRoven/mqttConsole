#include <catch2/catch_test_macros.hpp>
#include "json.hpp"
#include <fstream>
#include <sstream>


using namespace json;
TEST_CASE("check client_config.json", "[json][valid]") {
    std::ifstream ifs("client_config.json");
    if (!ifs.is_open()) return;
    std::stringstream ss;
    ss << ifs.rdbuf();
    CHECK(isValidJson(ss.str()));
}

TEST_CASE("isValidJson accepts well-formed JSON", "[json][valid]") {
    CHECK(isValidJson(R"({"a":1})"));
    CHECK(isValidJson(R"([1,2,3])"));
    CHECK(isValidJson(R"({"nested":{"a":[1,2,{"b":true}]}})"));
    CHECK(isValidJson(R"("just a string")"));
    CHECK(isValidJson("42"));
    CHECK(isValidJson("-3.14"));
    CHECK(isValidJson("1e10"));
    CHECK(isValidJson("true"));
    CHECK(isValidJson("false"));
    CHECK(isValidJson("null"));
    CHECK(isValidJson(R"({})"));
    CHECK(isValidJson(R"([])"));
}

TEST_CASE("isValidJson rejects malformed input", "[json][invalid]") {
    CHECK_FALSE(isValidJson(R"({"a":1)"));          // unclosed object
    CHECK_FALSE(isValidJson(R"({"a":1}garbage)"));   // trailing junk
    CHECK_FALSE(isValidJson("not json at all"));
    CHECK_FALSE(isValidJson(""));
    CHECK_FALSE(isValidJson(R"("unterminated)"));    // unclosed string
    CHECK_FALSE(isValidJson("}{"));                  // closes before opening
}

TEST_CASE("isValidJson rejects malformed grammar the old heuristic missed", "[json][invalid]") {
    CHECK_FALSE(isValidJson(R"({a:1})"));            // unquoted key
    CHECK_FALSE(isValidJson(R"({"a" 1})"));           // missing colon
    CHECK_FALSE(isValidJson(R"({"a":1,})"));          // trailing comma
    CHECK_FALSE(isValidJson(R"([1,,2])"));            // empty element
    CHECK_FALSE(isValidJson("tru"));                  // truncated literal
    CHECK_FALSE(isValidJson("1.2.3"));                // malformed number
    CHECK_FALSE(isValidJson("--5"));                  // malformed number
}

TEST_CASE("isValidJson ignores escaped quotes inside strings", "[json][valid]") {
    CHECK(isValidJson(R"({"a":"she said \"hi\""})"));
}

TEST_CASE("tryPrettyPrintJson indents nested structures", "[json][pretty]") {
    std::string input = R"({"i":287,"arr":[1,2,3]})";
    std::string expected =
        "{\n"
        "  \"i\": 287,\n"
        "  \"arr\": [\n"
        "    1,\n"
        "    2,\n"
        "    3\n"
        "  ]\n"
        "}";
    auto result = tryPrettyPrintJson(input);
    REQUIRE(result.has_value());
    CHECK(*result == expected);
}

TEST_CASE("tryPrettyPrintJson keeps empty containers on one line", "[json][pretty]") {
    auto result = tryPrettyPrintJson(R"({"a":{},"b":[]})");
    REQUIRE(result.has_value());
    CHECK(*result == "{\n  \"a\": {},\n  \"b\": []\n}");
}

TEST_CASE("tryPrettyPrintJson returns nullopt for invalid JSON", "[json][pretty][invalid]") {
    CHECK_FALSE(tryPrettyPrintJson(R"({"a":1)").has_value());       // unclosed
    CHECK_FALSE(tryPrettyPrintJson(R"({"a":1}garbage)").has_value()); // trailing junk
    CHECK_FALSE(tryPrettyPrintJson("not json").has_value());
}
