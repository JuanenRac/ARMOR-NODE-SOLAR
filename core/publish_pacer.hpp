// ARMOR-NODE-SOLAR - hands the readings of the ports to the broker link one at a time, without a pile of big messages behind a slow link.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// A battery port with many modules makes a state message of 10 to 25 KB, and up to ten ports make one every few seconds. On a link with a lot of jitter one such message can take
// seconds to be written, and the client of the broker cannot answer its keep-alive meanwhile; messages that wait behind it also hold memory. The pacer sits between the ports and the
// link: it keeps only the NEWEST reading of each device that has not gone yet (an older one of the same device is worth nothing once a newer one exists), hands the next one only when
// the one before has been dealt with, lets the link rest after a big message as long as the message took, and holds the readings while the broker is away so the newest of each is
// the first thing sent when it is back. It decides only; the task that carries it out is main/solar_pacer.cpp. No hardware: tested on a computer.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <utility>

namespace armor::pacer {

// The settings ("publish" in the settings document). The defaults are the ones that were found to keep the broker link up with six battery ports.
struct Settings {
  bool enabled = true;           // off: every message goes to the link at once, as before
  int big_message_bytes = 4096;  // a message of at least this size makes the link rest afterwards (0: every message does)
  int rest_ms = 500;             // the least rest after a big message (0: no rest at all); a message that took longer than this earns a rest as long as it took, at most kMaxRestMs
  int wait_ms = 20000;           // how long one message may be waited for before the next one is handed on anyway
  int hold_kb = 256;             // the most the readings that wait may hold, in KB; above it the oldest are dropped
};

constexpr int kMaxBigBytes = 65536;
constexpr int kMaxRestMs = 5000;
constexpr int kMinWaitMs = 1000, kMaxWaitMs = 60000;
constexpr int kMinHoldKb = 32, kMaxHoldKb = 2048;

// What is paced: the readings of a device (armor/solar/<node>/<device>/state), the one kind of message whose older copy is worth nothing once a newer one exists. Everything
// else (answers to an order, the history in pieces, the sessions of the service) is a sequence that must arrive whole and in order: it goes to the link at once.
inline bool is_reading(const std::string& topic) {
  static const char kEnd[] = "/state";
  constexpr std::size_t n = sizeof kEnd - 1;
  return topic.size() > n && topic.compare(topic.size() - n, n, kEnd) == 0;
}

class Pacer {
 public:
  explicit Pacer(const Settings& settings = Settings()) : s_(settings) {}

  // A new reading: it takes the place of the one of the same topic that is still waiting; otherwise it waits behind the others. When what waits holds more than the limit the
  // oldest readings are dropped (never the one just offered).
  void offer(const std::string& topic, const std::string& payload) {
    for (Entry& entry : waiting_) {
      if (entry.topic != topic) continue;
      held_ = held_ - entry.payload.size() + payload.size();
      entry.payload = payload;
      ++replaced_;
      trim(topic);
      return;
    }
    waiting_.push_back({topic, payload});
    held_ += payload.size();
    trim(topic);
  }

  // The next reading to hand to the link, if it is the time: the broker is connected, the last one handed is through (`finished` is how many messages the link has dealt with so far,
  // sent or dropped, only ever growing; or it has been waited for `wait_ms`) and the rest after a big message is over.
  bool take(std::uint64_t now_ms, bool connected, std::uint64_t finished, std::string& topic, std::string& payload) {
    if (!connected) return false;   // the readings wait; the newest of each is the first to go when the broker is back
    if (in_flight_) {
      const bool through = finished > finished_at_hand_;
      const bool given_up = now_ms - handed_at_ms_ >= static_cast<std::uint64_t>(std::clamp(s_.wait_ms, kMinWaitMs, kMaxWaitMs));
      if (!through && !given_up) return false;
      in_flight_ = false;
      if (given_up && !through) ++given_up_;
      const std::uint64_t took = now_ms - handed_at_ms_;
      if (took > longest_ms_) longest_ms_ = took;
      const bool big = s_.big_message_bytes <= 0 || handed_size_ >= static_cast<std::size_t>(s_.big_message_bytes);
      if (s_.rest_ms > 0 && big) rest_until_ms_ = now_ms + std::min<std::uint64_t>(std::max<std::uint64_t>(static_cast<std::uint64_t>(s_.rest_ms), took), kMaxRestMs);
    }
    if (now_ms < rest_until_ms_ || waiting_.empty()) return false;
    topic = std::move(waiting_.front().topic);
    payload = std::move(waiting_.front().payload);
    waiting_.pop_front();
    held_ -= payload.size();
    in_flight_ = true;
    handed_at_ms_ = now_ms;
    finished_at_hand_ = finished;
    handed_size_ = payload.size();
    ++handed_;
    return true;
  }

  std::size_t waiting() const { return waiting_.size(); }
  std::size_t held_bytes() const { return held_; }
  bool in_flight() const { return in_flight_; }
  std::uint32_t handed() const { return handed_; }
  std::uint32_t replaced() const { return replaced_; }   // readings that a newer one took the place of
  std::uint32_t dropped() const { return dropped_; }     // readings thrown out for the limit of what may wait
  std::uint32_t given_up() const { return given_up_; }   // messages the next one did not wait for any longer
  std::uint64_t longest_ms() const { return longest_ms_; }

 private:
  struct Entry { std::string topic, payload; };

  // Throws out the oldest readings (never the one of `keep`, just offered) until what waits is within the limit.
  void trim(const std::string& keep) {
    const std::size_t limit = static_cast<std::size_t>(std::clamp(s_.hold_kb, kMinHoldKb, kMaxHoldKb)) * 1024u;
    for (auto it = waiting_.begin(); held_ > limit && it != waiting_.end();) {
      if (it->topic == keep) { ++it; continue; }
      held_ -= it->payload.size();
      it = waiting_.erase(it);
      ++dropped_;
    }
  }

  Settings s_;
  std::deque<Entry> waiting_;
  std::size_t held_ = 0;
  bool in_flight_ = false;
  std::uint64_t handed_at_ms_ = 0, finished_at_hand_ = 0, rest_until_ms_ = 0, longest_ms_ = 0;
  std::size_t handed_size_ = 0;
  std::uint32_t handed_ = 0, replaced_ = 0, dropped_ = 0, given_up_ = 0;
};

}  // namespace armor::pacer
