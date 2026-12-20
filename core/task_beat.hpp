// ARMOR - the heartbeat of the tasks that carry the node's work (the ports, the radar reader): a task that stops answering for a long time is found and put right by one clean restart. No hardware.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// node_guard only misses a task that is GONE; one that is stuck (a driver or a mutex that never comes back) leaves the port mute or the sensors unread for ever and nothing notices. Each watched task
// calls beat() once in every turn of its loop; the guard looks every two seconds. The limit is long on purpose (a quarter of an hour) and it is never held against a task while something is excused:
// an operation on a battery, a firmware being written, a node the server paused or put in standby, a restart that is already on its way, the first minutes of a run, and the time after any of those (the
// excuse is a time, so the count starts again when it ends). The guard turns what is found into the same one clean restart, with the same limit of three an hour, as a task that is missing.
// The hardware watchdog of ESP-IDF is NOT used for this: it would reset in the middle of an operation on a battery.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace armor::taskbeat {

constexpr std::uint64_t kLimitMs = 15ull * 60ull * 1000ull;   // how long a watched task may be silent
constexpr std::uint64_t kStartGraceMs = 5ull * 60ull * 1000ull;   // nothing is judged in the first minutes of a run
constexpr std::size_t kMaxWatched = 12;
constexpr std::size_t kNameBytes = 16;

// True when a task whose last beat was at `last_ms` is silent for too long at `now_ms`, with the node excused until `excused_until_ms` (0 when it never was). Time that was excused does not count.
inline bool is_stuck(std::uint64_t now_ms, std::uint64_t last_ms, std::uint64_t excused_until_ms, std::uint64_t limit_ms) {
  const std::uint64_t from = last_ms > excused_until_ms ? last_ms : excused_until_ms;
  return now_ms > from && now_ms - from > limit_ms;
}

// What excuses the node from being judged now.
struct Excuses {
  bool battery_busy = false;       // an operation on a battery is under way
  bool writing_firmware = false;   // an image is being written to the flash
  bool not_working = false;        // paused or in standby by the server's order
  bool restart_pending = false;    // a restart is already on its way
};
inline bool excused(const Excuses& e, std::uint64_t uptime_ms) {
  return e.battery_busy || e.writing_firmware || e.not_working || e.restart_pending || uptime_ms < kStartGraceMs;
}

// The tasks being watched. add() is for the start of a task (a mutex; a few times in a run), beat() is lock-free.
class Board {
 public:
  // Registers a task (or finds the one of that name) and counts it as having just beaten. Returns its index, or -1 when the board is full or the name is empty.
  int add(const char* name, std::uint64_t now_ms) {
    if (name == nullptr || *name == '\0') return -1;
    std::lock_guard<std::mutex> guard(lock_);
    const std::size_t used = count_.load();
    for (std::size_t i = 0; i < used; ++i) {
      if (std::strncmp(names_[i], name, kNameBytes - 1) == 0) { removed_[i] = false; last_[i] = now_ms; return static_cast<int>(i); }
    }
    if (used >= kMaxWatched) return -1;
    for (std::size_t k = 0; k + 1 < kNameBytes && name[k] != '\0'; ++k) names_[used][k] = name[k];
    last_[used] = now_ms;
    count_.store(used + 1);
    return static_cast<int>(used);
  }
  void beat(int index, std::uint64_t now_ms) {
    if (index >= 0 && static_cast<std::size_t>(index) < kMaxWatched) last_[index] = now_ms;
  }
  // A task that ended on purpose is no longer waited for.
  void remove(int index) {
    if (index >= 0 && static_cast<std::size_t>(index) < kMaxWatched) removed_[index] = true;
  }
  std::size_t size() const { return count_.load(); }
  std::uint64_t last(int index) const { return index >= 0 && static_cast<std::size_t>(index) < kMaxWatched ? last_[index].load() : 0; }
  // The names of the tasks that are stuck now (see is_stuck).
  std::vector<std::string> stuck(std::uint64_t now_ms, std::uint64_t excused_until_ms, std::uint64_t limit_ms = kLimitMs) const {
    std::vector<std::string> out;
    const std::size_t used = count_.load();
    for (std::size_t i = 0; i < used && i < kMaxWatched; ++i) {
      if (removed_[i].load()) continue;
      if (is_stuck(now_ms, last_[i].load(), excused_until_ms, limit_ms)) out.emplace_back(names_[i]);
    }
    return out;
  }

 private:
  std::mutex lock_;
  std::atomic<std::size_t> count_{0};
  char names_[kMaxWatched][kNameBytes] = {};
  std::atomic<std::uint64_t> last_[kMaxWatched] = {};
  std::atomic<bool> removed_[kMaxWatched] = {};
};

// The excuse as a time: it moves forward to `now_ms` at every look that finds the node excused, so the silence of a task is counted only from the moment the excuse ended.
class Excuse {
 public:
  void look(bool is_excused, std::uint64_t now_ms) { if (is_excused) until_ms_ = now_ms; }
  std::uint64_t until_ms() const { return until_ms_; }

 private:
  std::uint64_t until_ms_ = 0;
};

}  // namespace armor::taskbeat
