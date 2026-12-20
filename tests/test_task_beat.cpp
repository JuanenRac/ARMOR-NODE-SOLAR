// ARMOR host tests of the heartbeat of the watched tasks: when a task counts as stuck and what excuses it.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#if __has_include("../core/task_beat.hpp")
#include "../core/task_beat.hpp"
#else
#include "../main/core/task_beat.hpp"   // RADAR keeps the shared core files under main/
#endif

static int failures = 0;
static int checks = 0;
#define CHECK(condition)                                                              \
  do {                                                                                \
    ++checks;                                                                         \
    if (!(condition)) {                                                               \
      ++failures;                                                                     \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #condition);                \
    }                                                                                 \
  } while (0)

using namespace armor::taskbeat;

constexpr std::uint64_t kMinute = 60ull * 1000ull;

static void test_is_stuck() {
  CHECK(!is_stuck(10 * kMinute, 10 * kMinute, 0, kLimitMs));                // it just beat
  CHECK(!is_stuck(10 * kMinute + kLimitMs, 10 * kMinute, 0, kLimitMs));     // exactly at the limit is not over it
  CHECK(is_stuck(10 * kMinute + kLimitMs + 1, 10 * kMinute, 0, kLimitMs));
  CHECK(!is_stuck(5, 10, 0, 1));                                            // a beat from the future (a clock that went back) is not a stuck task
  // the time the node was excused does not count: the silence is counted from the end of the excuse
  CHECK(!is_stuck(100 * kMinute, 1 * kMinute, 99 * kMinute, kLimitMs));
  CHECK(is_stuck(99 * kMinute + kLimitMs + 1, 1 * kMinute, 99 * kMinute, kLimitMs));
  CHECK(!is_stuck(30 * kMinute, 1 * kMinute, 30 * kMinute, kLimitMs));      // excused right now
}

static void test_excused() {
  Excuses none;
  CHECK(!excused(none, kStartGraceMs) && excused(none, kStartGraceMs - 1) && excused(none, 0));   // the first minutes of a run
  for (int which = 0; which < 4; ++which) {
    Excuses e;
    if (which == 0) e.battery_busy = true;
    if (which == 1) e.writing_firmware = true;
    if (which == 2) e.not_working = true;
    if (which == 3) e.restart_pending = true;
    CHECK(excused(e, 10 * kMinute));
  }
}

static void test_board() {
  Board board;
  const int a = board.add("port1", 1000);
  const int b = board.add("port2", 1000);
  CHECK(a == 0 && b == 1 && board.size() == 2);
  CHECK(board.add("port1", 5000) == a && board.size() == 2 && board.last(a) == 5000);   // the same name is the same task
  CHECK(board.add("", 0) == -1 && board.add(nullptr, 0) == -1);
  CHECK(board.stuck(1000 + kLimitMs, 0).empty());
  board.beat(a, 2000);
  const std::vector<std::string> stuck = board.stuck(1000 + kLimitMs + 1, 0);
  CHECK(stuck.size() == 1 && stuck[0] == "port2");                                       // port1 beat later
  board.beat(b, 1000 + kLimitMs + 1);
  CHECK(board.stuck(1000 + kLimitMs + 1, 0).empty());
  board.beat(-1, 5); board.beat(99, 5);                                                  // an index that is nobody's changes nothing
  CHECK(board.last(-1) == 0 && board.last(99) == 0);
  // a task that ended on purpose is not waited for, and one that starts again is
  board.remove(b);
  CHECK(board.stuck(10 * kLimitMs, 0).size() == 1);
  CHECK(board.add("port2", 10 * kLimitMs) == b);
  CHECK(board.stuck(10 * kLimitMs, 0).size() == 1);   // only port1 now; port2 has just been added
  // the excuse
  CHECK(board.stuck(10 * kLimitMs, 10 * kLimitMs).empty());
}

static void test_full_and_long_names() {
  Board board;
  for (std::size_t i = 0; i < kMaxWatched; ++i) CHECK(board.add(("task" + std::to_string(i)).c_str(), 0) == static_cast<int>(i));
  CHECK(board.add("one-too-many", 0) == -1 && board.size() == kMaxWatched);
  Board longer;
  const int id = longer.add("a-name-that-is-longer-than-the-slot-holds", 0);
  CHECK(id == 0);
  CHECK(longer.add("a-name-that-is-longer-than-the-slot-holds", 7) == 0 && longer.size() == 1);   // cut the same way both times
  const std::vector<std::string> names = longer.stuck(10 * kLimitMs, 0);
  CHECK(names.size() == 1 && names[0].size() == kNameBytes - 1);
}

static void test_excuse_over_time() {
  Excuse excuse;
  Board board;
  const int id = board.add("port1", 0);
  CHECK(excuse.until_ms() == 0);
  // a battery operation of two hours: no beats, but nothing is judged; then the task beats again at once and is never found stuck
  for (std::uint64_t now = 0; now <= 120 * kMinute; now += 2000) {
    excuse.look(true, now);
    CHECK(board.stuck(now, excuse.until_ms()).empty());
  }
  // the operation ends and the task does not come back: it is judged only after a whole limit from the end
  const std::uint64_t ended = 120 * kMinute;
  CHECK(board.stuck(ended + kLimitMs, excuse.until_ms()).empty());
  excuse.look(false, ended + 2000);
  CHECK(excuse.until_ms() == ended);
  CHECK(board.stuck(ended + kLimitMs + 1, excuse.until_ms()).size() == 1);
  board.beat(id, ended + 1000);
  CHECK(board.stuck(ended + kLimitMs + 1, excuse.until_ms()).empty());
}

int main() {
  test_is_stuck();
  test_excused();
  test_board();
  test_full_and_long_names();
  test_excuse_over_time();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
