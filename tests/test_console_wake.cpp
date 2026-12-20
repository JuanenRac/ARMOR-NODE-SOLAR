// ARMOR-NODE-SOLAR - host tests: waking the 1200-baud console of an older Pylontech battery (core/console_wake.hpp).
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdio>
#include <string>
#include <vector>

#include "../core/console_wake.hpp"
#include "../core/solar_config.hpp"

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

using namespace armor;
using namespace armor::solar;
using Action = ConsoleWake::Action;

// The frame is a whole protocol frame: its check sum is the two's complement of the sum of the characters between `~` and the check sum.
static void test_frame() {
  const std::vector<std::uint8_t>& f = ConsoleWake::wake_frame();
  CHECK(f.size() == 22 && f.front() == '~' && f.back() == '\r');
  unsigned sum = 0;
  for (std::size_t i = 1; i < 17; ++i) sum += f[i];
  char check[5];
  std::snprintf(check, sizeof check, "%04X", static_cast<unsigned>((~sum + 1) & 0xFFFF));
  CHECK(std::string(f.begin() + 17, f.begin() + 21) == check);
  CHECK(ConsoleWake::newline() == std::vector<std::uint8_t>({0x0E, 0x0A}));
}

// A console that answers is never woken; one that stays silent for three questions is, and not again before two minutes.
static void test_when() {
  ConsoleWake w;
  CHECK(!w.due(0, 0, 0));
  CHECK(!w.due(2, 0, 1000));
  CHECK(!w.due(5, 1, 2000));            // a reading came: the count starts again
  CHECK(!w.due(7, 1, 3000));
  CHECK(w.due(8, 1, 4000));
  w.start(4000);
  CHECK(w.active() && w.attempts() == 1 && !w.due(20, 1, 5000));
  // run it out without an answer
  std::uint64_t t = 4000;
  Action a = Action::kNone;
  for (int i = 0; i < 200 && a != Action::kGaveUp; ++i, t += 200) a = w.step(t);
  CHECK(a == Action::kGaveUp && !w.active());
  CHECK(!w.due(30, 1, t + 1000));                       // too soon
  CHECK(w.due(30, 1, 4000 + ConsoleWake::kRetryMs));    // two minutes after the last try
  // a reading between: no wake
  ConsoleWake quiet;
  CHECK(!quiet.due(0, 0, 0) && !quiet.due(10, 3, 1000) && !quiet.due(12, 3, 2000));
}

// The order of the steps: slow speed, the frame, a second, fast speed, the newline once a second until something answers.
static void test_steps() {
  ConsoleWake w;
  w.start(0);
  CHECK(w.step(0) == Action::kSetSlow);
  CHECK(w.step(0) == Action::kSendWake);
  w.heard(5);                                       // an echo at 1200 baud does not count
  CHECK(w.step(500) == Action::kNone);
  CHECK(w.step(1000) == Action::kSetFast);
  CHECK(w.step(1000) == Action::kSendNewline);
  CHECK(w.step(1500) == Action::kNone);
  CHECK(w.step(2000) == Action::kSendNewline);      // the second try
  w.heard(0);
  CHECK(w.step(2100) == Action::kNone);
  w.heard(3);                                       // the console answered
  CHECK(w.step(2200) == Action::kDone && !w.active() && w.woken() == 1);
  CHECK(w.step(9000) == Action::kNone);

  // ten newlines at most
  ConsoleWake silent;
  silent.start(0);
  int newlines = 0;
  Action a = Action::kNone;
  for (std::uint64_t t = 0; t < 60000 && a != Action::kGaveUp; t += 100) {
    a = silent.step(t);
    if (a == Action::kSendNewline) ++newlines;
  }
  CHECK(a == Action::kGaveUp && newlines == ConsoleWake::kTries && silent.woken() == 0);
}

// A shared line (a multiplexer group): the whole wake at once, with a stand-in UART whose console answers at 115200 after the frame came at 1200.
struct FakeLine {
  std::uint64_t clock = 0;
  int baud = 115200;
  bool frame_at_slow = false;
  bool console_alive = true;
  int newlines = 0;
  std::vector<int> speeds;
  void discard() {}
  bool write(const std::uint8_t* data, std::size_t length) {
    const std::vector<std::uint8_t> bytes(data, data + length);
    if (bytes == ConsoleWake::wake_frame() && baud == ConsoleWake::kSlowBaud) frame_at_slow = true;
    if (bytes == ConsoleWake::newline() && baud == 115200) ++newlines;
    return true;
  }
  std::size_t read(std::uint8_t* out, std::size_t capacity, unsigned wait_ms) {
    clock += wait_ms;
    if (console_alive && frame_at_slow && newlines >= 2 && baud == 115200 && capacity > 0) { out[0] = '>'; return 1; }
    return 0;
  }
};

static void test_shared_line() {
  FakeLine line;
  ConsoleWake w;
  const auto set_speed = [&line](int baud) { line.baud = baud; line.speeds.push_back(baud); };
  const auto now = [&line] { return line.clock; };
  CHECK(run_wake(w, line, set_speed, 115200, now));
  CHECK(line.frame_at_slow && line.newlines == 2 && line.baud == 115200 && w.woken() == 1 && !w.active());
  CHECK(line.speeds == std::vector<int>({1200, 115200}));
  CHECK(line.clock < 12000);
  // a console that never answers: ten newlines, about eleven seconds, and the line ends at its own speed
  FakeLine dead;
  dead.console_alive = false;
  ConsoleWake d;
  const auto dead_speed = [&dead](int baud) { dead.baud = baud; };
  const auto dead_now = [&dead] { return dead.clock; };
  CHECK(!run_wake(d, dead, dead_speed, 115200, dead_now));
  CHECK(dead.newlines == ConsoleWake::kTries && dead.baud == 115200 && dead.clock < 13000 && d.woken() == 0);
}

// The switch is off by default and only a console port may have it.
static void test_switch() {
  config::Settings s = config::default_settings("a1b2c3");
  for (const config::PortConfig& p : s.ports) CHECK(!p.wake_1200);
  s.ports[0].enabled = true;
  s.ports[0].kind = "pylontech";
  s.ports[0].dialect = "";
  s.ports[0].wake_1200 = true;
  config::Problems problems = config::validate(s);
  bool refused = false;
  for (const auto& p : problems) if (p.path == "ports.0.wake_1200") refused = true;
  CHECK(!refused);
  s.ports[0].dialect = "rs485";
  problems = config::validate(s);
  refused = false;
  for (const auto& p : problems) if (p.path == "ports.0.wake_1200") refused = true;
  CHECK(refused);
}

int main() {
  test_frame();
  test_when();
  test_steps();
  test_shared_line();
  test_switch();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
