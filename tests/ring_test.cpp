#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <deque>
#include <string>
#include <vector>

#include "ui.hpp" // whichever header defines PayloadRing

namespace {

// What the ring currently holds, in index order: ring[0], ring[1], ...
std::vector<std::string> contents(const PayloadRing &ring) {
  std::vector<std::string> out;
  out.reserve(ring.size());
  for (std::size_t i = 0; i < ring.size(); i++) {
    out.push_back(ring[i]);
  }
  return out;
}

using Strings = std::vector<std::string>;

} // namespace

// NOTE: these tests assume ring[0] is the OLDEST entry. That is a decision,
// not a fact I could read from your code. If the order tests fail because the
// ring is newest-first, either the test or the class is wrong: pick the order
// you want your log view to have, then make both agree.

TEST_CASE("PayloadRing starts empty", "[payload_ring]") {
  PayloadRing ring(5UL); // NOLINT
  CHECK(ring.size() == 0);
  CHECK(ring.capacity() == 5);
}

TEST_CASE("PayloadRing keeps entries in order until it is full",
          "[payload_ring]") {
  PayloadRing ring(5UL); // NOLINT
  ring.push("a");
  ring.push("b");
  ring.push("c");
  CHECK(ring.size() == 3);
  CHECK(contents(ring) == Strings{"c", "b", "a"});
}

TEST_CASE("PayloadRing drops the oldest entry when full", "[payload_ring]") {
  PayloadRing ring(3UL);
  for (const char *value : {"a", "b", "c", "d", "e"}) {
    ring.push(value);
  }
  CHECK(ring.size() == 3);
  CHECK(contents(ring) == Strings{"e", "d", "c"});
}

// The log limit can be set to 0 from the UI. The usual ring buffer bug is a
// modulo by zero, which crashes instead of failing a test, so this one matters.
TEST_CASE("PayloadRing with capacity 0 accepts pushes without crashing",
          "[payload_ring][edge]") {
  PayloadRing ring(0UL);
  ring.push("a");
  ring.push("b");
  CHECK(ring.size() == 0);
  CHECK(ring.capacity() == 0);
}

TEST_CASE("PayloadRing resize keeps the right entries", "[payload_ring]") {
  SECTION("growing keeps everything and leaves room for more") {
    PayloadRing ring(3UL);
    for (const char *value : {"a", "b", "c"}) {
      ring.push(value);
    }
    ring.resize(5); // NOLINT
    CHECK(ring.capacity() == 5);
    CHECK(contents(ring) == Strings{"c", "b", "a"});

    ring.push("d");
    ring.push("e");
    CHECK(contents(ring) == Strings{"e", "d", "c", "b", "a"});
    ring.push("f");
    CHECK(contents(ring) == Strings{"f", "e", "d", "c", "b"});
  }

  SECTION("shrinking keeps the newest entries") {
    PayloadRing ring(5UL); // NOLINT
    for (const char *value : {"a", "b", "c", "d", "e"}) {
      ring.push(value);
    }
    ring.resize(2);
    CHECK(ring.capacity() == 2);
    CHECK(contents(ring) == Strings{"e", "d"});
  }

  // Resizing a ring that has already wrapped around is where copying the raw
  // storage in the wrong order would show up.
  SECTION("resizing after wrap-around keeps the order") {
    PayloadRing ring(3UL);
    for (const char *value : {"a", "b", "c", "d", "e"}) {
      ring.push(value);
    }
    ring.resize(4);
    CHECK(contents(ring) == Strings{"e", "d", "c"});
    ring.push("f");
    CHECK(contents(ring) == Strings{"f", "e", "d", "c"});
  }
}

// Compares the ring with a trivially correct model (a std::deque) for every
// small capacity and number of pushes, so wrap-around is exercised at every
// possible offset.
TEST_CASE("PayloadRing behaves like a bounded deque", "[payload_ring]") {
  for (std::size_t capacity = 0UL; capacity <= 6UL; capacity++) { // NOLINT
    for (std::size_t pushes = 0UL; pushes <= 20UL; pushes++) {    // NOLINT
      PayloadRing ring(capacity);
      std::deque<std::string> model;
      for (std::size_t i = 0; i < pushes; i++) {
        std::string value = "v" + std::to_string(i);
        ring.push(value);
        model.push_front(value);
        if (model.size() > capacity) {
          model.pop_back();
        }
      }
      Strings expected(model.begin(), model.end());
      CHECK(contents(ring) == expected);
    }
  }
}
