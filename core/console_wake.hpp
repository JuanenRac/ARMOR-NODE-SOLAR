// ARMOR-NODE-SOLAR - waking the console of an older Pylontech battery (US2000B, US2000 Plus) that starts at 1200 baud.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// Some older batteries keep their console at 1200 baud after power-up and only move to 115200 when they are told to: at 1200 baud the frame
// `~20014682C0048520FCC3` (a protocol frame that switches the console's speed, nothing of the battery's settings), then, at 115200, the bytes 0x0E 0x0A once a second
// until the console answers (ten tries at most). This is how the community tools that read these batteries do it; it has not run against a battery on a board.
//
// The port's switch `wake_1200` (off by default) turns it on. It starts only when the console has been silent: three unanswered questions in a row with no reading in between;
// then it waits two minutes before it tries again. A console that already answers at its speed is never woken.
//
// The class only says what to do and when: the port's task changes the speed, writes the bytes and tells it whether anything came back; run_wake() below does it all at once on
// a shared line, between two turns of a multiplexer group (tests/test_console_wake.cpp).
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace armor::solar {

class ConsoleWake {
 public:
  static constexpr int kSlowBaud = 1200;
  static constexpr std::uint32_t kMissesBeforeWake = 3;
  static constexpr std::uint64_t kRetryMs = 2ULL * 60ULL * 1000ULL;
  static constexpr std::uint64_t kSettleMs = 1000;
  static constexpr int kTries = 10;

  enum class Action { kNone, kSetSlow, kSendWake, kSetFast, kSendNewline, kDone, kGaveUp };

  static const std::vector<std::uint8_t>& wake_frame() {
    static const std::vector<std::uint8_t> frame = {'~', '2', '0', '0', '1', '4', '6', '8', '2', 'C', '0', '0', '4', '8', '5', '2', '0', 'F', 'C', 'C', '3', '\r'};
    return frame;
  }
  static const std::vector<std::uint8_t>& newline() {
    static const std::vector<std::uint8_t> bytes = {0x0E, 0x0A};
    return bytes;
  }

  // Whether a wake should start now, from the port's counters: the questions that went unanswered since the last reading.
  bool due(std::uint32_t timeouts, std::uint32_t readings, std::uint64_t now_ms) {
    if (!seen_) { seen_ = true; base_timeouts_ = timeouts; base_readings_ = readings; }
    if (readings != base_readings_) { base_readings_ = readings; base_timeouts_ = timeouts; return false; }   // the console answers: nothing to wake
    if (state_ != State::kIdle) return false;
    if (timeouts - base_timeouts_ < kMissesBeforeWake) return false;
    if (attempts_ > 0 && now_ms - last_start_ms_ < kRetryMs) return false;
    return true;
  }

  void start(std::uint64_t now_ms) {
    state_ = State::kSlow;
    tries_ = 0;
    heard_ = false;
    last_start_ms_ = now_ms;
    ++attempts_;
  }

  bool active() const { return state_ != State::kIdle; }

  // What the port must do now. kDone and kGaveUp end the wake (the port goes back to its own speed in both: it is already there).
  Action step(std::uint64_t now_ms) {
    switch (state_) {
      case State::kIdle: return Action::kNone;
      case State::kSlow: state_ = State::kSendWake; return Action::kSetSlow;
      case State::kSendWake: state_ = State::kWaitSlow; at_ms_ = now_ms; return Action::kSendWake;
      case State::kWaitSlow:
        if (now_ms - at_ms_ < kSettleMs) return Action::kNone;
        state_ = State::kFast;
        return Action::kSetFast;
      case State::kFast: state_ = State::kWaitFast; at_ms_ = now_ms; ++tries_; heard_ = false; return Action::kSendNewline;
      case State::kWaitFast:
        if (heard_) { state_ = State::kIdle; ++woken_; return Action::kDone; }
        if (now_ms - at_ms_ < kSettleMs) return Action::kNone;
        if (tries_ >= kTries) { state_ = State::kIdle; return Action::kGaveUp; }
        at_ms_ = now_ms; ++tries_;
        return Action::kSendNewline;
    }
    return Action::kNone;
  }

  // Bytes came back. Only an answer at the fast speed counts (what arrives at 1200 baud is the echo of a line that is still changing).
  void heard(std::size_t bytes) { if (bytes > 0 && state_ == State::kWaitFast) heard_ = true; }

  std::uint32_t attempts() const { return attempts_; }
  std::uint32_t woken() const { return woken_; }

 private:
  enum class State { kIdle, kSlow, kSendWake, kWaitSlow, kFast, kWaitFast };
  State state_ = State::kIdle;
  bool seen_ = false, heard_ = false;
  std::uint32_t base_timeouts_ = 0, base_readings_ = 0, attempts_ = 0, woken_ = 0;
  std::uint64_t last_start_ms_ = 0, at_ms_ = 0;
  int tries_ = 0;
};

// The whole wake at once, for a line that is shared (the ports of a multiplexer board take their turns on one UART): the task runs it between two turns, on the port's
// channel, and the others wait for it (twelve seconds at most). `set_speed(baud)` changes the UART's speed, `now()` is the node's clock in milliseconds; the line's read waits.
// True when the console answered.
template <class Line, class SetSpeed, class Now>
bool run_wake(ConsoleWake& wake, Line& line, SetSpeed set_speed, int fast_baud, Now now) {
  std::uint8_t buffer[64];
  bool woke = false;
  wake.start(now());
  for (int guard = 0; guard < 1000 && wake.active(); ++guard) {
    switch (wake.step(now())) {
      case ConsoleWake::Action::kSetSlow: line.discard(); set_speed(ConsoleWake::kSlowBaud); break;
      case ConsoleWake::Action::kSendWake: line.write(ConsoleWake::wake_frame().data(), ConsoleWake::wake_frame().size()); break;
      case ConsoleWake::Action::kSetFast: set_speed(fast_baud); line.discard(); break;
      case ConsoleWake::Action::kSendNewline: line.write(ConsoleWake::newline().data(), ConsoleWake::newline().size()); break;
      case ConsoleWake::Action::kDone: woke = true; break;
      case ConsoleWake::Action::kGaveUp: break;
      case ConsoleWake::Action::kNone: break;
    }
    if (!wake.active()) break;
    wake.heard(line.read(buffer, sizeof buffer, 50));
  }
  line.discard();
  return woke;
}

}  // namespace armor::solar
