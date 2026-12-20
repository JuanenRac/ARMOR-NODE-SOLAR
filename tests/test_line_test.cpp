// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// ARMOR-NODE-SOLAR - host tests of the line test of a port (core/line_test.hpp, run through Probe::line_tick of core/port_probe.hpp): it holds the line at one level and then at the opposite
// one for a multimeter, it never writes a byte, it only works on an emulated port with a TX pin, it has a time limit of its own, it can be stopped, and the line is let go whenever it ends.
// The line and the clock are stand-ins (evidence: simulator); nothing has been measured on a board.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

#include "../core/line_test.hpp"
#include "../core/port_probe.hpp"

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

using namespace armor::solar::probe;
using armor::solar::linetest::Hold;

static std::uint64_t g_now = 0;
static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

static Clock fake_clock() {
  Clock c;
  c.uptime_ms = [] { return g_now; };
  c.stamp = [] { return "+" + std::to_string(g_now) + "ms"; };
  return c;
}

// A line that can hold a level (as the emulated port does) and records everything done to it. Time passes only in it.
struct HoldLine {
  std::vector<Hold> holds;          // every hold, in order (kNone: let go)
  bool refuse = false;              // cannot hold a level (a hardware UART, a multiplexed group)
  unsigned bytes_per_read = 0;      // bytes "heard" at every read (a transceiver that hears itself)
  std::uint64_t read_cost_ms = 0;   // 0: the wait asked for

  bool hold(Hold h) {
    if (refuse) return false;
    holds.push_back(h);
    return true;
  }
  std::size_t read(std::uint8_t* out, std::size_t capacity, unsigned wait_ms) {
    g_now += read_cost_ms != 0 ? read_cost_ms : wait_ms;
    const std::size_t n = std::min<std::size_t>(capacity, bytes_per_read);
    for (std::size_t i = 0; i < n; ++i) out[i] = 0x55;
    return n;
  }
  std::size_t count(Hold h) const { std::size_t n = 0; for (const Hold x : holds) if (x == h) ++n; return n; }
  // the two hooks of Probe::line_tick: the only things the test can do to a line (there is no write among them)
  Probe::HoldFn hold_fn() { return [this](Hold h) { return hold(h); }; }
  Probe::ReadFn read_fn() { return [this](std::uint8_t* out, std::size_t capacity, unsigned wait_ms) { return read(out, capacity, wait_ms); }; }
};

static std::string tick(Probe& p, HoldLine& line, const std::atomic<bool>* cancel = nullptr) { return p.line_tick(line.hold_fn(), line.read_fn(), cancel); }

static Setup test_setup(int port, bool emulated, bool can_transmit, bool own_rs485) {
  Setup s;
  s.port = port;
  s.emulated = emulated;
  s.can_transmit = can_transmit;
  s.line_test = true;
  s.own_rs485 = own_rs485;
  s.max_baud = 19200;
  s.version = "test";
  return s;
}

static std::string run(Probe& p, HoldLine& line) {
  std::string record = p.header();
  for (int guard = 0; !p.finished() && guard < 1000; ++guard) record += tick(p, line);
  record += p.summary();
  return record;
}

static void test_the_plan_of_the_test() {
  namespace lt = armor::solar::linetest;
  CHECK(lt::kPhaseMs == 15'000 && lt::kTickMs == 1'000 && lt::kRounds == 2);
  CHECK(lt::kStepsPerPhase == 15 && lt::kSteps == 60);
  // mark first (the idle level of a line at rest), then break, twice: 15 ticks each
  for (int i = 0; i < lt::kSteps; ++i) CHECK(lt::hold_of_step(i) == ((i / 15) % 2 == 0 ? Hold::kMark : Hold::kBreak));
  CHECK(lt::hold_of_step(0) == Hold::kMark && lt::hold_of_step(14) == Hold::kMark && lt::hold_of_step(15) == Hold::kBreak && lt::hold_of_step(29) == Hold::kBreak);
  CHECK(lt::hold_of_step(30) == Hold::kMark && lt::hold_of_step(44) == Hold::kMark && lt::hold_of_step(45) == Hold::kBreak && lt::hold_of_step(59) == Hold::kBreak);
  // where it is allowed: an emulated port with a TX pin, nothing else
  CHECK(lt::allowed(true, true) && !lt::allowed(true, false) && !lt::allowed(false, true) && !lt::allowed(false, false));
  // the test lasts far less than its own limits
  CHECK(lt::kSteps * lt::kTickMs < lt::kActiveLimitMs && lt::kActiveLimitMs <= lt::kWallLimitMs);
  CHECK(std::string(lt::hold_name(Hold::kMark)) == "mark" && std::string(lt::hold_name(Hold::kBreak)) == "break" && std::string(lt::hold_name(Hold::kNone)) == "released");
  // what is said of each level and of a refusal
  CHECK(has(lt::expectation(Hold::kMark, true), "POSITIVE") && has(lt::expectation(Hold::kBreak, true), "NEGATIVE"));
  CHECK(has(lt::expectation(Hold::kMark, false), "+3.3 V") && has(lt::expectation(Hold::kBreak, false), "about 0 V"));
  CHECK(has(lt::refusal(false, true), "only for the emulated ports") && has(lt::refusal(true, false), "no TX pin") && lt::refusal(true, true).empty());
}

static void test_a_full_test_on_the_own_rs485() {
  g_now = 0;
  Probe p(test_setup(12, true, true, true), fake_clock());
  HoldLine line;
  const std::string record = run(p, line);
  CHECK(p.line_test() && p.progress().state == State::kDone && p.progress().total == 60 && p.progress().step == 60);
  CHECK(p.progress().sent == 0);                                               // not one question: the hooks of the test have no write at all
  CHECK(line.count(Hold::kMark) == 30 && line.count(Hold::kBreak) == 30);     // 15 s and 15 s, twice
  CHECK(line.holds.size() == 61 && line.holds.back() == Hold::kNone);          // and the line is let go at the end, once
  CHECK(line.count(Hold::kNone) == 1);
  for (std::size_t i = 0; i < 60; ++i) CHECK(line.holds[i] == armor::solar::linetest::hold_of_step(static_cast<int>(i)));
  CHECK(g_now >= 60'000 && g_now < 61'000);                                    // a minute, a second to a tick
  // the record says what to measure and how to read it
  CHECK(has(record, "LINE TEST for a multimeter, port 12 (the board's own RS-485)"));
  CHECK(has(record, "SP3485") && has(record, "GPIO 9") && has(record, "GPIO 11"));
  CHECK(has(record, "A-B must read POSITIVE") && has(record, "A-B must read NEGATIVE"));
  CHECK(has(record, "ROUND 1 of 2, MARK") && has(record, "ROUND 1 of 2, BREAK") && has(record, "ROUND 2 of 2, MARK") && has(record, "ROUND 2 of 2, BREAK"));
  CHECK(has(record, "NOTHING is sent") && has(record, "evidence: simulator"));
  CHECK(has(record, "the fault is of protocol") && has(record, "wiring between the SP3485 and the RJ45") && has(record, "swap A and B"));
  CHECK(has(record, "pin 1 = 485A, pin 3 = 485B"));
  CHECK(has(record, "SUMMARY (port 12") && has(record, "line test finished: 60 of 60 steps; nothing was sent to any equipment"));
  CHECK(has(record, "A-B changed sign between mark and break") && has(record, "A and B are swapped"));
  CHECK(!has(record, "questions sent") && !has(record, "NOT ONE BYTE"));        // not the verdict of a probe of questions
  const std::size_t a = record.find("ROUND 1 of 2, MARK"), b = record.find("ROUND 1 of 2, BREAK"), c = record.find("ROUND 2 of 2, MARK"), d = record.find("ROUND 2 of 2, BREAK");
  CHECK(a < b && b < c && c < d);
  std::size_t ends = 0;
  for (std::size_t at = record.find("end of the phase: read the multimeter now"); at != std::string::npos; at = record.find("end of the phase: read the multimeter now", at + 1)) ++ends;
  CHECK(ends == 4);
  // once finished, a tick does nothing more but let go (it is idempotent)
  line.holds.clear();
  CHECK(tick(p, line).empty() && line.holds.size() == 1 && line.holds.front() == Hold::kNone);
}

static void test_another_emulated_port() {
  g_now = 0;
  Probe p(test_setup(5, true, true, false), fake_clock());
  HoldLine line;
  const std::string record = run(p, line);
  CHECK(p.progress().state == State::kDone && line.count(Hold::kMark) == 30 && line.count(Hold::kBreak) == 30);
  CHECK(has(record, "port 5 (an emulated port)") && has(record, "TX pin") && has(record, "+3.3 V against GND") && has(record, "about 0 V against GND"));
  CHECK(!has(record, "SP3485") && !has(record, "pin 1 = 485A"));
  CHECK(has(record, "the voltage followed the two phases"));
}

static void test_the_test_is_refused_where_the_line_cannot_be_held() {
  {   // a hardware UART or a multiplexed port: not emulated
    g_now = 0;
    Probe p(test_setup(2, false, true, false), fake_clock());
    HoldLine line;
    const std::string record = run(p, line);
    CHECK(p.progress().state == State::kDone && p.progress().total == 0);
    CHECK(line.count(Hold::kMark) == 0 && line.count(Hold::kBreak) == 0);        // nothing was driven
    CHECK(has(record, "REFUSED") && has(record, "only for the emulated ports") && has(record, "Nothing was driven"));
    CHECK(has(p.summary(), "refused"));
  }
  {   // an emulated port with no TX pin
    g_now = 0;
    Probe p(test_setup(7, true, false, false), fake_clock());
    HoldLine line;
    const std::string record = run(p, line);
    CHECK(line.count(Hold::kMark) == 0 && line.count(Hold::kBreak) == 0);
    CHECK(has(record, "REFUSED") && has(record, "no TX pin"));
  }
  {   // a line that cannot hold a level (a hardware UART, a group of the multiplexer): it ends at once and drives nothing
    g_now = 0;
    Probe p(test_setup(12, true, true, true), fake_clock());
    HoldLine line;
    line.refuse = true;
    const std::string record = run(p, line);
    CHECK(p.progress().state == State::kStopped && p.progress().step == 1);
    CHECK(has(record, "could not hold the line: stopped, nothing was driven"));
    CHECK(line.holds.empty());
  }
}

static void test_it_can_be_stopped_and_lets_the_line_go() {
  g_now = 0;
  Probe p(test_setup(12, true, true, true), fake_clock());
  HoldLine line;
  std::atomic<bool> cancel{false};
  for (int i = 0; i < 20; ++i) tick(p, line, &cancel);   // into the break phase
  CHECK(p.progress().step == 20 && !p.finished() && line.holds.back() == Hold::kBreak);
  cancel = true;
  tick(p, line, &cancel);
  CHECK(p.progress().state == State::kStopped && p.progress().step == 20);
  CHECK(line.holds.back() == Hold::kNone && line.count(Hold::kNone) == 1);
  CHECK(has(p.summary(), "line test stopped by hand: 20 of 60 steps"));
  // stopped in the middle of a tick: the wait ends at once, the tick is the last and the line is let go
  g_now = 0;
  Probe q(test_setup(12, true, true, true), fake_clock());
  HoldLine other;
  other.read_cost_ms = 1;
  std::atomic<bool> in_tick{false};
  const Probe::ReadFn read_then_stop = [&in_tick](std::uint8_t*, std::size_t, unsigned) { in_tick = true; return std::size_t{0}; };
  q.line_tick(other.hold_fn(), read_then_stop, &in_tick);
  CHECK(q.progress().state == State::kStopped && q.progress().step == 1 && other.holds.size() == 2 && other.holds.back() == Hold::kNone);
  // a probe stopped from outside, and a tick that comes after
  Probe r(test_setup(12, true, true, true), fake_clock());
  HoldLine third;
  r.stop();
  CHECK(tick(r, third).empty() && third.holds.size() == 1 && third.holds.front() == Hold::kNone);
}

static void test_it_has_a_time_limit_of_its_own() {
  g_now = 0;
  Probe p(test_setup(12, true, true, true), fake_clock());
  HoldLine line;
  line.read_cost_ms = 10'000;   // a clock that runs far faster than the steps: every tick costs ten seconds
  for (int guard = 0; !p.finished() && guard < 1000; ++guard) tick(p, line);
  CHECK(p.progress().state == State::kTimeLimit);
  CHECK(p.progress().step < 60 && g_now <= armor::solar::linetest::kActiveLimitMs + 2 * armor::solar::linetest::kTickMs + 10'000);
  CHECK(line.holds.back() == Hold::kNone);
  CHECK(has(p.summary(), "line test stopped at the time limit"));
  // the wall limit: the probe was started long ago and ticks have been few
  g_now = 0;
  Probe w(test_setup(12, true, true, true), fake_clock());
  HoldLine slow;
  g_now = armor::solar::linetest::kWallLimitMs + 1;
  tick(w, slow);
  CHECK(w.progress().state == State::kTimeLimit && slow.count(Hold::kMark) == 0 && slow.holds.size() == 1 && slow.holds.front() == Hold::kNone);
  // the limits of the test are not the ones of the probe (they are much longer)
  CHECK(armor::solar::linetest::kActiveLimitMs < Probe::kActiveLimitMs && armor::solar::linetest::kWallLimitMs < Probe::kWallLimitMs);
}

static void test_bytes_heard_are_counted_not_taken_for_answers() {
  g_now = 0;
  Probe p(test_setup(12, true, true, true), fake_clock());
  HoldLine line;
  line.bytes_per_read = 2;
  const std::string record = run(p, line);
  CHECK(p.progress().state == State::kDone && p.progress().rx_bytes > 0 && p.progress().answers == 0 && p.progress().found.empty());
  CHECK(has(record, "bytes heard while the line was held: " + std::to_string(p.progress().rx_bytes)));
  CHECK(has(record, "bytes heard in the last second"));
}

static void test_the_line_test_is_off_unless_asked() {
  CHECK(!Setup{}.line_test && !Setup{}.own_rs485);
  Setup s;
  s.emulated = true;
  s.max_baud = 19200;
  Probe ordinary(s, fake_clock());
  CHECK(!ordinary.line_test() && ordinary.progress().total > 60);   // the ordinary probe is the one of questions
  CHECK(has(ordinary.header(), "serial port probe") && !has(ordinary.header(), "line test"));
  // the extended level together with the line test: still no question, the same 60 ticks
  Setup e = test_setup(12, true, true, true);
  e.extended = true;
  Probe both(e, fake_clock());
  CHECK(both.progress().total == 60);
}

int main() {
  test_the_plan_of_the_test();
  test_a_full_test_on_the_own_rs485();
  test_another_emulated_port();
  test_the_test_is_refused_where_the_line_cannot_be_held();
  test_it_can_be_stopped_and_lets_the_line_go();
  test_it_has_a_time_limit_of_its_own();
  test_bytes_heard_are_counted_not_taken_for_answers();
  test_the_line_test_is_off_unless_asked();
  std::printf("line test: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
