// ARMOR-NODE-SOLAR - the modules of a battery stack that stop answering (pure logic, tested on a computer; nothing here has run on a board).
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// A Pylontech console lists the modules of a stack in its `pwr` table. A module that is taken away (or dies) may stay in that table for a long time, and the node asks it
// for its cells every turn and keeps what it said last: a "ghost" that counts in the stack, in its alarms and in its totals. This class watches, per module number, whether the
// questions the node asks a module are answered, on the monotonic clock of the port (never the wall clock, which jumps when the node learns the time):
//
//   - a module is listed while `pwr` says it is present; it gets a fresh start (nothing is held against it) the first time it is listed;
//   - an answer (cells that are read, its sheet) resets its silence; a miss (no answer, or a table of cells that all read 0 V) counts only when a question was really asked,
//     so a module whose turn has not come (the cells are read in rotation) is never held against;
//   - after `after_minutes` of silence with misses the module is ABSENT: the poller counts it out of the stack and tells it as absent. 0 minutes: never, by itself;
//   - an absent module is still asked now and then (kProbeMs): when it answers it is back, with nothing to do by hand;
//   - the owner can forget the modules that do not answer at once (`forget`): they are counted out and not told any more, until they answer again.
//
// What the owner saved for a port or a module is never touched here: this is only the live list of discovered modules and their readings.
#pragma once
#include <array>
#include <cstdint>

namespace armor::solar {

class ModuleAbsence {
 public:
  static constexpr int kModules = 16;                       // a console lists up to sixteen
  static constexpr int kDefaultMinutes = 30;                // the default of the setting `absent_after_min`
  static constexpr int kMaxMinutes = 1440;                  // a day
  static constexpr std::uint64_t kProbeMs = 5ULL * 60ULL * 1000ULL;   // how often an absent module is asked again, to see whether it came back

  // The setting, in minutes (0: never by itself). Out of range values are held to the limits. Turning it off lets every module back in.
  void set_after_minutes(int minutes) {
    after_min_ = minutes < 0 ? 0 : (minutes > kMaxMinutes ? kMaxMinutes : minutes);
    if (after_min_ == 0) for (Slot& s : slots_) { s.absent = false; s.dismissed = false; }
  }
  int after_minutes() const { return after_min_; }

  // `pwr` listed module `n`: present or not. A module that is not listed leaves no trace (the console itself says it is not there).
  void listed(int n, bool present, std::uint64_t now_ms) {
    Slot* s = at(n);
    if (s == nullptr) return;
    if (!present) { *s = Slot{}; return; }
    if (!s->listed) { *s = Slot{}; s->listed = true; s->last_ok_ms = now_ms; }
  }
  // The module answered a question of its own (a table of cells with a voltage, its sheet).
  void answered(int n, std::uint64_t now_ms) {
    Slot* s = at(n);
    if (s == nullptr || !s->listed) return;
    s->last_ok_ms = now_ms;
    s->misses = 0;
    if (s->absent) { s->absent = false; s->dismissed = false; back_ |= 1u << n; }
  }
  // A question to the module got no answer (or one with nothing in it).
  void missed(int n) {
    Slot* s = at(n);
    if (s != nullptr && s->listed && s->misses < 1000000) ++s->misses;
  }

  // Decides who has been silent for long enough. Returns the modules that became absent now (bit n).
  std::uint32_t update(std::uint64_t now_ms) {
    std::uint32_t gone = 0;
    if (after_min_ <= 0) return 0;
    const std::uint64_t limit = static_cast<std::uint64_t>(after_min_) * 60000ULL;
    for (int n = 1; n <= kModules; ++n) {
      Slot& s = slots_[static_cast<std::size_t>(n)];
      if (!s.listed || s.absent || s.misses <= 0 || now_ms < s.last_ok_ms) continue;
      if (now_ms - s.last_ok_ms >= limit) { s.absent = true; s.probe_ms = now_ms; gone |= 1u << n; }
    }
    gone_ |= gone;
    return gone;
  }
  // The owner forgets the modules that do not answer: those that missed their last question and those already absent. They leave the stack and are not told any more.
  // Returns the modules touched (bit n).
  std::uint32_t forget(std::uint64_t now_ms) {
    std::uint32_t touched = 0;
    for (int n = 1; n <= kModules; ++n) {
      Slot& s = slots_[static_cast<std::size_t>(n)];
      if (!s.listed) continue;
      if (s.absent) { s.dismissed = true; touched |= 1u << n; }
      else if (s.misses > 0) { s.absent = true; s.dismissed = true; s.probe_ms = now_ms; touched |= 1u << n; }
    }
    gone_ |= touched;
    return touched;
  }

  bool absent(int n) const { const Slot* s = at(n); return s != nullptr && s->absent; }
  // Absent and forgotten by the owner: not told at all.
  bool dismissed(int n) const { const Slot* s = at(n); return s != nullptr && s->absent && s->dismissed; }
  // Whether an absent module should be asked again now (and the mark that it was).
  bool probe_due(int n, std::uint64_t now_ms) {
    Slot* s = at(n);
    if (s == nullptr || !s->absent || (now_ms >= s->probe_ms && now_ms - s->probe_ms < kProbeMs)) return false;
    s->probe_ms = now_ms;
    return true;
  }
  // How many modules are absent and told (not forgotten).
  int told() const {
    int count = 0;
    for (int n = 1; n <= kModules; ++n) if (slots_[static_cast<std::size_t>(n)].absent && !slots_[static_cast<std::size_t>(n)].dismissed) ++count;
    return count;
  }
  // The modules that became absent, and those that came back, since the last time this was asked (bit n); for the log of the node.
  std::uint32_t take_gone() { const std::uint32_t m = gone_; gone_ = 0; return m; }
  std::uint32_t take_back() { const std::uint32_t m = back_; back_ = 0; return m; }
  // Forgets everything (a port that starts again).
  void reset() { const int minutes = after_min_; *this = ModuleAbsence{}; after_min_ = minutes; }

 private:
  struct Slot {
    bool listed = false, absent = false, dismissed = false;
    std::uint64_t last_ok_ms = 0, probe_ms = 0;
    int misses = 0;
  };
  Slot* at(int n) { return n >= 1 && n <= kModules ? &slots_[static_cast<std::size_t>(n)] : nullptr; }
  const Slot* at(int n) const { return n >= 1 && n <= kModules ? &slots_[static_cast<std::size_t>(n)] : nullptr; }

  std::array<Slot, kModules + 1> slots_;
  int after_min_ = kDefaultMinutes;
  std::uint32_t gone_ = 0, back_ = 0;
};

}  // namespace armor::solar
