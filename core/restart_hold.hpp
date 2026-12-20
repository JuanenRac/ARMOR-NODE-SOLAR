// ARMOR-NODE-SOLAR - a restart never cuts an operation on a battery: a battery left in the middle of its firmware update stays in its bootloader. Pure code, tested on a computer.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <cstdint>

namespace armor::restarthold {

constexpr std::uint32_t kRetryMs = 5000;                       // how soon a restart that was held is asked again
constexpr std::uint64_t kMaxHoldMs = 60ULL * 60ULL * 1000ULL;  // an operation that never ends does not keep a node that needs a restart for ever
constexpr std::uint64_t kImminentMs = 60ULL * 1000ULL;         // a restart this close refuses a new operation (a periodic restart hours away does not)
constexpr unsigned kOomWaits = 20;                             // how many times a failed allocation waits (kOomWaitMs each) while a battery operation is under way
constexpr unsigned kOomWaitMs = 500;

class Hold {
 public:
  // A restart is due now. True: restart. False: an operation is under way, ask again in kRetryMs.
  bool may_restart(bool battery_busy, std::uint64_t now_ms) {
    if (!battery_busy) return true;
    if (!held_) { held_ = true; since_ms_ = now_ms; }
    return now_ms - since_ms_ >= kMaxHoldMs;   // the clock only goes forward
  }

 private:
  bool held_ = false;
  std::uint64_t since_ms_ = 0;
};

// Whether a restart scheduled for `due_ms` (0: none) is close enough that nothing long should be started.
constexpr bool imminent(std::uint64_t due_ms, std::uint64_t now_ms) { return due_ms != 0 && (due_ms <= now_ms || due_ms - now_ms <= kImminentMs); }

}  // namespace armor::restarthold
