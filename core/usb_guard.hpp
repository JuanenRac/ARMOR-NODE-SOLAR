// ARMOR-NODE-SOLAR - what the node does when something is on its USB socket but cannot be enumerated (bad data lines, bad cable, no 5 V).
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// The USB host of ESP-IDF 5.5 has no call that says "a device is there and its enumeration failed": its clients only hear of a device after it enumerated (usb_host_lib_info counts devices, not
// failures, and the enumeration filter is asked only once the device descriptor was read). What there is are the error lines of its enumeration and hub drivers (tags ENUM and HUB), written by the
// task that runs usb_host_lib_handle_events. main/usb_port.cpp hands those lines to this file, which decides what to do with them:
//   - after one error, and while errors keep coming, there is something on the socket that cannot be read (the panel says so);
//   - once that has lasted `storm_after_s`, the lines are no longer printed (`quiet_log`) and the USB task waits `retry_pause_ms` after an error, so the retries do not load the node;
//   - as soon as a device enumerates, or no error comes for `calm_s`, everything is as before.
// Pure: tested on a computer. Nothing here has run on a board.
#pragma once
#include <algorithm>
#include <cstdint>
#include <string_view>

namespace armor::usbguard {

constexpr std::uint64_t kSameAttemptMs = 100;   // error lines this close after a wait belong to the attempt that already waited
constexpr int kMinStormAfterS = 5, kMaxStormAfterS = 600, kMinCalmS = 5, kMaxCalmS = 600, kMaxRetryPauseMs = 10000;

// The settings (usb_host.quiet_log, storm_after_s, calm_s, retry_pause_ms).
struct Limits {
  bool quiet_log = true;       // stop printing the error lines of a failing enumeration
  int storm_after_s = 30;      // seconds of repeated errors before the node calms down
  int calm_s = 15;             // seconds without an error after which the trouble is over
  int retry_pause_ms = 1000;   // how long the USB task waits after an error during the trouble; 0: no wait
};

// Whether a formatted log line is an error of the enumeration or hub drivers of the USB host: "E (1234) ENUM: ..." or "E (1234) HUB: ...", with or without the colour codes in front.
// Warnings are not counted: a device that enumerates well can warn too.
inline bool is_stack_error(std::string_view line) {
  if (line.size() > 1 && line[0] == '\x1b') {
    const std::size_t end = line.find('m');
    if (end == std::string_view::npos) return false;
    line.remove_prefix(end + 1);
  }
  if (line.size() < 4 || line[0] != 'E' || line[1] != ' ' || line[2] != '(') return false;
  const std::size_t close = line.find(") ");
  if (close == std::string_view::npos) return false;
  const std::string_view rest = line.substr(close + 2);
  return rest.substr(0, 6) == "ENUM: " || rest.substr(0, 5) == "HUB: ";
}

class Guard {
 public:
  void configure(const Limits& limits) { limits_ = limits; }

  // One error line of the USB host. True when the line must not be printed.
  bool on_error(std::uint64_t now_ms) {
    if (!active(now_ms)) { since_ms_ = now_ms; trouble_ = true; }
    last_ms_ = now_ms;
    ++errors_;
    const bool hide = limits_.quiet_log && stormy(now_ms);
    if (hide) ++hidden_;
    return hide;
  }
  // A device enumerated (or was unplugged cleanly): whatever failed before is over.
  void on_device() { trouble_ = false; }

  // Something is on the socket and cannot be read: there were errors, and not long ago.
  bool unreadable(std::uint64_t now_ms) const { return active(now_ms); }
  // The trouble has lasted long enough for the node to calm down.
  bool stormy(std::uint64_t now_ms) const { return active(now_ms) && now_ms - since_ms_ >= static_cast<std::uint64_t>(limits_.storm_after_s) * 1000; }
  // Whether the error lines are being hidden now.
  bool hiding(std::uint64_t now_ms) const { return limits_.quiet_log && stormy(now_ms); }

  // How long the task that has just logged an error should wait now; 0: not at all. The lines of one failed attempt come together and wait once.
  std::uint32_t take_pause(std::uint64_t now_ms) {
    if (limits_.retry_pause_ms <= 0 || !stormy(now_ms)) return 0;
    if (paused_ && now_ms < resumed_ms_ + kSameAttemptMs) return 0;
    paused_ = true;
    resumed_ms_ = now_ms + static_cast<std::uint64_t>(limits_.retry_pause_ms);
    return static_cast<std::uint32_t>(limits_.retry_pause_ms);
  }

  std::uint32_t errors() const { return errors_; }
  std::uint32_t hidden() const { return hidden_; }

 private:
  // Errors are still coming: the last one is at most `calm_s` old (never less than two pauses and an attempt, so the wait itself does not look like calm).
  bool active(std::uint64_t now_ms) const {
    if (!trouble_) return false;
    const std::uint64_t calm = std::max<std::uint64_t>(static_cast<std::uint64_t>(limits_.calm_s) * 1000, 2 * static_cast<std::uint64_t>(std::max(limits_.retry_pause_ms, 0)) + 5000);
    return now_ms - last_ms_ <= calm;   // the clock only goes forward
  }

  Limits limits_;
  bool trouble_ = false, paused_ = false;
  std::uint64_t since_ms_ = 0, last_ms_ = 0, resumed_ms_ = 0;
  std::uint32_t errors_ = 0, hidden_ = 0;
};

}  // namespace armor::usbguard
