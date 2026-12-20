// ARMOR-NODE-SOLAR - the rule of the gateway watch: when the Wi-Fi station says it is connected but the gateway stops answering, the link is dead and only a fresh association brings it back.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// The radio can stay "connected" (no disconnect event, a good signal) while the node is no longer reachable: the gateway itself stops answering it until the node is reset by hand. The
// network code pings the gateway from time to time and gives this class the outcome of each round; the class decides. One lost packet is not an outage: a round counts as answered when AT
// LEAST ONE of its pings got a reply, and the link is declared dead only after several rounds in a row with none. This file touches no hardware, so the rule is tested on a computer.
#pragma once
#include <cstdint>

namespace armor::linkwatch {

constexpr int kDefaultCheckEverySeconds = 20;        // one round every 20 s
constexpr int kDefaultBadRoundsBeforeReconnect = 3;  // three rounds in a row without a single reply: about a minute of silence
constexpr int kMaxBadRounds = 20;                    // anything above is clamped: a watch that never fires is the same as no watch
constexpr int kMaxFruitlessReconnects = 1;           // a gateway that has NEVER answered a ping since the node got its address may simply not answer ICMP: one fresh association is tried, then the watch stands down

// What a round did to the watch.
enum class Verdict {
  kHealthy,    // the gateway answered (or the watch has nothing to judge): the count of bad rounds is zero
  kSuspect,    // a round without any reply, but not enough of them yet
  kReconnect,  // enough rounds in a row without any reply: force a fresh association now
};

// True when a round of pings counts as answered: at least one reply. `sent` is how many pings the round sent; a round that could not even send (0) is not judged as bad.
inline bool round_answered(std::uint32_t replies, std::uint32_t sent) { return sent == 0 || replies > 0; }

class Watch {
 public:
  explicit Watch(int bad_rounds_before_reconnect = kDefaultBadRoundsBeforeReconnect) { set_limit(bad_rounds_before_reconnect); }

  void set_limit(int bad_rounds) { limit_ = bad_rounds < 1 ? 1 : (bad_rounds > kMaxBadRounds ? kMaxBadRounds : bad_rounds); }
  int limit() const { return limit_; }
  int bad_rounds() const { return bad_; }
  // True once the gateway has answered at least one round since the node got its address (so a later silence is an outage and not a router that does not answer pings).
  bool gateway_answers_pings() const { return answered_; }
  // True when the watch has stood down: the gateway never answered and a fresh association did not change that. It is not an outage the node can cure; a reply (or a new address) ends it.
  bool stood_down() const { return fruitless_ > kMaxFruitlessReconnects; }

  // The node has no address, no gateway or is not a station: nothing to judge, forget the count.
  Verdict idle() { bad_ = 0; answered_ = false; fruitless_ = 0; return Verdict::kHealthy; }

  // The outcome of one round to the gateway.
  Verdict round(bool answered) {
    if (answered) { bad_ = 0; answered_ = true; fruitless_ = 0; return Verdict::kHealthy; }
    bad_ += 1;
    if (bad_ >= limit_) {
      bad_ = 0;   // after the order, count from zero: the fresh association gets its own chance
      if (!answered_ && ++fruitless_ > kMaxFruitlessReconnects) return Verdict::kSuspect;   // a router that never answers a ping is not "dead": do not reassociate every minute for ever
      return Verdict::kReconnect;
    }
    return Verdict::kSuspect;
  }

 private:
  int limit_ = kDefaultBadRoundsBeforeReconnect;
  int bad_ = 0;
  bool answered_ = false;
  int fruitless_ = 0;
};

// The way back to the first saved broker. A node that works on a backup broker asks, once in a while, whether the first one answers again: it only goes back when it does, because leaving a broker
// that works for one that is still down costs a minute of silence every time. The rule is here so that it is tested on a computer; the node's task counts its rounds and does the connecting.
enum class BackStep {
  kStay,           // nothing to decide this round
  kFirstStillDown, // the time has come, the first broker did not answer: stay where it works
  kGoBack,         // the time has come and the first broker answers: go back to it
};

class BackupReturn {
 public:
  explicit BackupReturn(int after_seconds = 1800) : after_seconds_(after_seconds < 1 ? 1 : after_seconds) {}
  // One round of a connected node (`every_seconds` apart). `broker_index` 0 is the first saved broker. `first_answers` is asked only when the time has come.
  template <class Ask>
  BackStep connected_round(int broker_index, int every_seconds, Ask first_answers) {
    if (broker_index == 0) { rounds_ = 0; return BackStep::kStay; }
    if (++rounds_ * (every_seconds < 1 ? 1 : every_seconds) < after_seconds_) return BackStep::kStay;
    rounds_ = 0;
    return first_answers() ? BackStep::kGoBack : BackStep::kFirstStillDown;
  }
  // The connection went down (or the broker changed): the count starts again.
  void reset() { rounds_ = 0; }
  int rounds() const { return rounds_; }

 private:
  int after_seconds_;
  int rounds_ = 0;
};

// The weak-signal watch of the station. A weak signal on a link that stays up may come from the association (a station keeps the access point it joined) or from the state of the node's own radio;
// from outside they look the same. The network code gives this class the signal from time to time and it says when to act: first a fresh association, and when the signal has not come back
// after one, a stop and start of the radio. Which of the two brought it back tells the causes apart. It only acts after the signal has stayed
// under the threshold without a break, it waits longer after each time (a node that is simply far from its router must not keep dropping), and it never acts while it is held back.
struct SignalSettings {
  bool enabled = false;
  int weak_dbm = -75;     // a signal under this is weak
  int weak_minutes = 5;   // how long it has to stay weak without a break
};
constexpr int kMinWeakDbm = -90, kMaxWeakDbm = -60, kMinWeakMinutes = 1, kMaxWeakMinutes = 60;
constexpr std::uint32_t kSignalCheckEverySeconds = 20;
constexpr std::uint64_t kFirstRoamPauseSeconds = 15 * 60;       // after a forced association, at least this long before the next one
constexpr std::uint64_t kMaxRoamPauseSeconds = 6 * 60 * 60;     // the pause doubles up to this
constexpr std::uint64_t kGoodSignalResetSeconds = 30 * 60;      // this long without a weak reading and the pause is the first one again

enum class SignalAction { kNone, kReassociate, kRestartRadio };

class SignalWatch {
 public:
  explicit SignalWatch(const SignalSettings& settings = {}) : settings_(settings) {}

  // One reading, `now_s` from a clock that only goes forward. `associated`: the station is on an access point and `rssi_dbm` is its signal. `held`: something must not be cut now (somebody on
  // the node's own access point, a firmware being written, an operation on a battery). The answer is what to do now.
  SignalAction observe(std::uint64_t now_s, bool associated, int rssi_dbm, bool held) {
    if (!settings_.enabled || !associated || rssi_dbm >= 0) { weak_ = false; good_ = false; return SignalAction::kNone; }   // no reading: nothing to judge
    if (rssi_dbm >= settings_.weak_dbm) {
      weak_ = false;
      unrecovered_ = 0;   // the signal came back: the next time starts with the gentle step
      if (!good_) { good_ = true; good_since_ = now_s; }
      if (now_s - good_since_ >= kGoodSignalResetSeconds) pause_ = kFirstRoamPauseSeconds;
      return SignalAction::kNone;
    }
    good_ = false;
    if (held) { weak_ = false; return SignalAction::kNone; }   // the count starts again once nothing is in the way
    if (!weak_) { weak_ = true; weak_since_ = now_s; }
    if (now_s - weak_since_ < static_cast<std::uint64_t>(settings_.weak_minutes) * 60 || now_s < not_before_) return SignalAction::kNone;
    weak_ = false;
    not_before_ = now_s + pause_;
    pause_ = pause_ * 2 > kMaxRoamPauseSeconds ? kMaxRoamPauseSeconds : pause_ * 2;
    return unrecovered_++ == 0 ? SignalAction::kReassociate : SignalAction::kRestartRadio;
  }
  std::uint64_t next_pause_seconds() const { return pause_; }

 private:
  SignalSettings settings_;
  bool weak_ = false, good_ = false;
  unsigned unrecovered_ = 0;   // actions since the last reading that was not weak
  std::uint64_t weak_since_ = 0, good_since_ = 0, not_before_ = 0, pause_ = kFirstRoamPauseSeconds;
};

}  // namespace armor::linkwatch
