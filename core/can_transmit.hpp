// ARMOR-NODE-SOLAR - the gate every frame the node sends on the CAN bus of a battery has to pass. OFF unless the owner turns on `can.transmit`. A frame leaves only when
//   1. the switch is on and the bus is not listen-only,
//   2. the frame is EXACTLY one of the entries of the closed list below (identifier, standard or extended, length and every byte),
//   3. it does not come sooner than the entry allows (and than the owner's own minimum), and no more than kMaxPerMinute frames leave in a minute whatever they are,
// and every decision, sent or refused, is written to a short audit trail that the panel and the status of the link show.
// The list holds the keepalive 0x305 (eight zero bytes) and nothing else. It holds no frame that writes a setting, a limit, a threshold, a calibration or a firmware image of a
// battery, and a frame that is not on it is refused, never guessed: adding an entry is a change of this file, reviewed and tested, never of a setting.
// The gate sends nothing by itself: the caller hands it a function that puts the frame on the bus (the CAN controller on the board, a recording double in the host tests), and the
// gate calls it only for a frame it lets through. Evidence: simulator (host tests with a recording bus). NOT VERIFIED ON A BOARD OR ON A BATTERY.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

#include "can_battery.hpp"
#include "json.hpp"

namespace armor::solar::can {

constexpr std::size_t kTxRuleCount = 1;

// One frame the node may send.
struct TxRule {
  const char* name;
  std::uint32_t id;
  bool extended;
  std::uint8_t length;
  std::array<std::uint8_t, 8> data;
  std::uint64_t min_interval_ms;   // the soonest the same entry may leave again
};

// THE CLOSED LIST. Nothing else is ever sent.
inline const std::array<TxRule, kTxRuleCount>& tx_rules() {
  static const std::array<TxRule, kTxRuleCount> rules = {{
      {"keepalive", kKeepaliveId, false, 8, {0, 0, 0, 0, 0, 0, 0, 0}, kKeepaliveEveryMs},
  }};
  return rules;
}

constexpr std::uint32_t kTxMaxPerMinute = 120;     // all frames together, whatever the entries say
constexpr std::uint64_t kTxMinuteMs = 60000;
constexpr std::uint64_t kTxMinIntervalMs = 1000;   // the lowest minimum the owner can set
constexpr std::uint64_t kTxMaxIntervalMs = 60000;  // and the highest
constexpr std::size_t kTxAuditEntries = 24;

enum class TxVerdict : std::uint8_t { Sent, Off, ListenOnly, NotListed, TooSoon, MinuteFull, BusError };

inline const char* tx_verdict_name(TxVerdict v) {
  switch (v) {
    case TxVerdict::Sent: return "sent";
    case TxVerdict::Off: return "off";
    case TxVerdict::ListenOnly: return "listen_only";
    case TxVerdict::NotListed: return "not_listed";
    case TxVerdict::TooSoon: return "too_soon";
    case TxVerdict::MinuteFull: return "minute_full";
    case TxVerdict::BusError: return "bus_error";
  }
  return "not_listed";
}

class TxGate {
 public:
  // `on`: can.transmit; `listen_only`: can.listen_only; `min_interval_ms`: the owner's minimum between two frames of one entry (never below the entry's own, clamped to 1 s .. 60 s).
  void configure(bool on, bool listen_only, std::uint64_t min_interval_ms) {
    on_ = on;
    listen_only_ = listen_only;
    owner_min_ms_ = min_interval_ms < kTxMinIntervalMs ? kTxMinIntervalMs : min_interval_ms > kTxMaxIntervalMs ? kTxMaxIntervalMs : min_interval_ms;
  }
  bool on() const { return on_ && !listen_only_; }

  // Ask to send `frame`. `put` is called as put(frame) -> bool only when the frame passes; its false is a bus error. Returns what was decided; the decision is always audited.
  template <typename Put>
  TxVerdict send(const Frame& frame, std::uint64_t now_ms, Put put) {
    const TxVerdict verdict = decide(frame, now_ms);
    if (verdict != TxVerdict::Sent) {
      record(frame, verdict, now_ms);
      return verdict;
    }
    if (!put(frame)) {
      record(frame, TxVerdict::BusError, now_ms);
      return TxVerdict::BusError;
    }
    note_sent(frame, now_ms);
    record(frame, TxVerdict::Sent, now_ms);
    return TxVerdict::Sent;
  }

  std::uint32_t sent() const { return sent_; }
  std::uint32_t refused() const { return refused_; }

  // {"on": bool, "min_interval_ms", "max_per_minute", "allowed": [...], "sent", "refused", "audit": [{"id","length","verdict","count","first_ms","last_ms"}]}. Never the bytes of a frame that is
  // not on the list (they are unknown and may be anything): only its identifier and length.
  std::string status_json() const {
    json::Writer w;
    w.begin_object().field("on", on()).key("min_interval_ms").integer(static_cast<long long>(owner_min_ms_)).key("max_per_minute").integer(kTxMaxPerMinute).key("allowed").begin_array();
    for (const TxRule& r : tx_rules()) {
      char id[12];
      std::snprintf(id, sizeof id, r.extended ? "0x%08X" : "0x%03X", static_cast<unsigned>(r.id));
      w.begin_object().field("name", r.name).field("id", id).key("length").integer(r.length).end_object();
    }
    w.end_array().key("sent").integer(static_cast<long long>(sent_)).key("refused").integer(static_cast<long long>(refused_)).key("audit").begin_array();
    for (std::size_t i = 0; i < used_; ++i) {
      const Entry& e = trail_[(first_ + i) % kTxAuditEntries];
      char id[12];
      std::snprintf(id, sizeof id, e.extended ? "0x%08X" : "0x%03X", static_cast<unsigned>(e.id));
      w.begin_object().field("id", id).key("length").integer(e.length).field("verdict", tx_verdict_name(e.verdict)).key("count").integer(static_cast<long long>(e.count));
      w.key("first_ms").integer(static_cast<long long>(e.first_ms)).key("last_ms").integer(static_cast<long long>(e.last_ms)).end_object();
    }
    w.end_array().end_object();
    return w.str();
  }

 private:
  struct Entry {
    std::uint32_t id = 0;
    bool extended = false;
    std::uint8_t length = 0;
    TxVerdict verdict = TxVerdict::Sent;
    std::uint32_t count = 0;
    std::uint64_t first_ms = 0, last_ms = 0;
  };

  static const TxRule* find(const Frame& f) {
    for (const TxRule& r : tx_rules()) {
      if (r.id != f.id || r.extended != f.extended || r.length != f.length) continue;
      bool same = true;
      for (std::size_t i = 0; i < r.length; ++i) same = same && r.data[i] == f.data[i];
      if (same) return &r;
    }
    return nullptr;
  }

  TxVerdict decide(const Frame& f, std::uint64_t now_ms) const {
    if (!on_) return TxVerdict::Off;
    if (listen_only_) return TxVerdict::ListenOnly;
    const TxRule* rule = find(f);
    if (rule == nullptr) return TxVerdict::NotListed;
    const std::size_t index = static_cast<std::size_t>(rule - tx_rules().data());
    const std::uint64_t gap = rule->min_interval_ms > owner_min_ms_ ? rule->min_interval_ms : owner_min_ms_;
    if (last_[index] != 0 && now_ms - (last_[index] - 1) < gap) return TxVerdict::TooSoon;
    std::uint32_t in_minute = 0;
    for (std::size_t i = 0; i < kTxMaxPerMinute; ++i)
      if (stamps_[i] != 0 && now_ms - (stamps_[i] - 1) < kTxMinuteMs) ++in_minute;
    if (in_minute >= kTxMaxPerMinute) return TxVerdict::MinuteFull;
    return TxVerdict::Sent;
  }

  void note_sent(const Frame& f, std::uint64_t now_ms) {
    const TxRule* rule = find(f);
    if (rule != nullptr) last_[static_cast<std::size_t>(rule - tx_rules().data())] = now_ms + 1;
    stamps_[stamp_next_] = now_ms + 1;
    stamp_next_ = (stamp_next_ + 1) % kTxMaxPerMinute;
    ++sent_;
  }

  // The same decision about the same frame is one line with a count, so a keepalive every second does not push everything else out of the trail.
  void record(const Frame& f, TxVerdict verdict, std::uint64_t now_ms) {
    if (verdict != TxVerdict::Sent) ++refused_;
    if (used_ > 0) {
      Entry& last = trail_[(first_ + used_ - 1) % kTxAuditEntries];
      if (last.id == f.id && last.extended == f.extended && last.length == f.length && last.verdict == verdict) {
        ++last.count;
        last.last_ms = now_ms;
        return;
      }
    }
    if (used_ == kTxAuditEntries) {
      first_ = (first_ + 1) % kTxAuditEntries;
      --used_;
    }
    Entry& e = trail_[(first_ + used_) % kTxAuditEntries];
    e = Entry{f.id, f.extended, f.length, verdict, 1, now_ms, now_ms};
    ++used_;
  }

  bool on_ = false, listen_only_ = true;
  std::uint64_t owner_min_ms_ = kTxMinIntervalMs;
  std::array<std::uint64_t, kTxRuleCount> last_{};                  // per entry, the time of the last frame plus one (0: never)
  std::array<std::uint64_t, kTxMaxPerMinute> stamps_{};    // the times of the last frames sent, plus one
  std::size_t stamp_next_ = 0;
  std::array<Entry, kTxAuditEntries> trail_{};
  std::size_t first_ = 0, used_ = 0;
  std::uint32_t sent_ = 0, refused_ = 0;
};

}  // namespace armor::solar::can
