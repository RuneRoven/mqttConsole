#include <catch2/catch_test_macros.hpp>

#include "data.hpp"
#include "json.hpp"
#include <atomic>
#include <chrono>
#include <cstddef>
#include <string>
#include <thread>
#include <vector>

constexpr std::chrono::system_clock::time_point Timestamp1 =
    std::chrono::sys_days{
        std::chrono::year{2026} / std::chrono::November / std::chrono::day{10},
    } +
    std::chrono::hours{12} + std::chrono::milliseconds{123};

constexpr std::chrono::system_clock::time_point Timestamp2 =
    std::chrono::sys_days{
        std::chrono::year{2026} / std::chrono::November / std::chrono::day{10},
    } +
    std::chrono::hours{12} + std::chrono::milliseconds{223};

TEST_CASE("SharedData hands data to the reader only on swapBuffers",
          "[shared_data]") {
  SharedData data;

  SECTION("nothing to read at the start") { CHECK(data.read().empty()); }

  SECTION("an update is not visible to the reader yet") {
    data.update("a/b", R"({"x":1})", Timestamp1);
    CHECK(data.read().empty());
  }

  SECTION("it becomes visible after swapBuffers") {
    data.update("a/b", R"({"x":1})", Timestamp1);
    data.swapBuffers();
    REQUIRE(data.read().size() == 1);
    CHECK(data.read().count("a/b") == 1);
  }

  SECTION("swapBuffers without new data changes nothing") {
    data.update("a/b", "one", Timestamp1);
    data.swapBuffers();
    data.swapBuffers();
    REQUIRE(data.read().size() == 1);
    CHECK(data.read().at("a/b").payload == "one");
  }
}

// Regression test. The UI parses the payload as JSON, but the payload used to
// have the timestamp glued onto the front of it ("<time> :  {...}"), so the
// parse failed and pretty-printing silently stopped working.
TEST_CASE("SharedData keeps the payload and its timestamp separate",
          "[shared_data][regression]") {
  SharedData data;
  data.update("a/b", R"({"x":1})", Timestamp1);
  data.swapBuffers();

  const auto &entry = data.read().at("a/b");
  CHECK(entry.payload == R"({"x":1})");
  CHECK(entry.timestamp == Timestamp1);
  CHECK(json::isValidJson(entry.payload));
}

TEST_CASE("SharedData keeps the newest value per topic", "[shared_data]") {
  SharedData data;

  SECTION("several updates before a swap: the last one wins") {
    data.update("a", "first", Timestamp2);
    data.update("a", "second", Timestamp2);
    data.swapBuffers();
    CHECK(data.read().at("a").payload == "second");
    CHECK(data.read().at("a").timestamp == Timestamp2);
  }

  SECTION("a later swap replaces that topic and leaves the others alone") {
    data.update("a", "a1", Timestamp1);
    data.update("b", "b1", Timestamp1);
    data.swapBuffers();

    data.update("a", "a2", Timestamp2);
    data.swapBuffers();

    REQUIRE(data.read().size() == 2);
    CHECK(data.read().at("a").payload == "a2");
    CHECK(data.read().at("b").payload == "b1");
  }

  SECTION("topics from earlier swaps are kept") {
    data.update("a", "a1", Timestamp1);
    data.swapBuffers();
    data.update("b", "b1", Timestamp2);
    data.swapBuffers();
    CHECK(data.read().size() == 2);
  }
}

// The MQTT thread calls update() while the UI thread calls swapBuffers() and
// read(). Run this one under ThreadSanitizer too (see the CMake note).
TEST_CASE(
    "SharedData survives concurrent writers without losing or tearing updates",
    "[shared_data][threads]") {
  constexpr std::size_t WRITERS = 4;
  constexpr std::size_t UPDATES = 2000;
  static constexpr std::chrono::system_clock::time_point BaseTimestamp{
      std::chrono::milliseconds{1794312000123LL} // NOLINT
  };

  SharedData data;
  std::atomic<std::size_t> finished{0};

  std::vector<std::thread> writers;
  writers.reserve(WRITERS);
  for (std::size_t w = 0; w < WRITERS; w++) { // NOLINT
    writers.emplace_back([&data, &finished, w] {
      for (std::size_t i = 0; i < UPDATES; i++) {
        data.update("topic/" + std::to_string(w), "p" + std::to_string(i),
                    BaseTimestamp +
                        std::chrono::milliseconds{static_cast<long long>(i)});
      }
      finished++;
    });
  }

  // Meanwhile this thread (the "UI") keeps swapping and reading. Every entry
  // it sees must carry a payload and a timestamp from the SAME update.
  bool torn = false;
  while (finished < WRITERS) {
    data.swapBuffers();
    for (const auto &[topic, entry] : data.read()) {
      const auto index = std::stoll(entry.payload.substr(1));
      const auto expectedTimestamp =
          BaseTimestamp + std::chrono::milliseconds{index};
      if (entry.timestamp != expectedTimestamp) {
        torn = true;
      }
    }
  }

  for (auto &writer : writers) {
    writer.join();
  }
  data.swapBuffers();

  CHECK_FALSE(torn);
  REQUIRE(data.read().size() == WRITERS);
  for (std::size_t w = 0; w < WRITERS; w++) { // NOLINT
    const auto &entry = data.read().at("topic/" + std::to_string(w));
    CHECK(entry.payload == "p" + std::to_string(UPDATES - 1));
    CHECK(entry.timestamp ==
          BaseTimestamp +
              std::chrono::milliseconds{static_cast<long long>(UPDATES - 1)});
  }
  REQUIRE(data.swapBuffers());
  REQUIRE(data.read().size() == WRITERS);
  for (std::size_t w = 0; w < WRITERS; w++) {
    const auto &entry = data.read().at("topic/" + std::to_string(w));
    CHECK(entry.payload == "p" + std::to_string(UPDATES - 1));
    CHECK(entry.timestamp ==
          BaseTimestamp +
              std::chrono::milliseconds{static_cast<long long>(UPDATES - 1)});
  }

  CHECK_FALSE(data.swapBuffers());
  CHECK(data.read().empty());
}
