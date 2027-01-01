// ARMOR-NODE-SOLAR - the battery service mode as the node keeps it: one group (a battery port) in maintenance while a person takes a battery out of it, puts one in or moves one.
// The node is the authority of the live state. It guides nothing by itself and gives no order to a battery: it follows the orders of the server (solar_service_command), watches
// what the group tells and asks when it differs from what was expected. The machine is the one of the wall screen (ARMOR-NODE-SOLAR-HMI core/service_session.hpp), with the
// phases, cases and questions of ARMOR-COMMON (service_phases.json). A battery is told by its SERIAL, never by its place.
// Pure: no hardware, no clock of its own (the caller gives milliseconds of a monotonic clock). core/service_node.hpp turns the orders and the states of the contract into it.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "battery_code.hpp"
#include "json.hpp"

namespace armor::solar::service {

constexpr const char* kSyntheticPrefix = "SYN-";   // a key the owner makes for a battery that tells no serial (printed in its sticker); the contract reserves it
constexpr std::size_t kMaxSessions = 4;            // groups in service at once on one screen
constexpr std::size_t kMaxOutbox = 32;             // orders kept for a server that is not there; the oldest is never dropped silently (see Machine::outbox_full)
constexpr int kMaxModules = 16;

enum class Phase { kPreparing, kGroupOff, kRemoved, kRewired, kGroupOn, kVerifying, kAwaitingAnswer, kClosed, kCancelled };
enum class Case { kShort, kLong, kSwap, kAdd, kMoveOut, kMoveIn };
enum class Question { kNone, kOverdue, kSerialNew, kSerialMissing, kCountMismatch, kVoltageMismatch, kCableCheck, kSerialConflict };
enum class Answer { kKeepWaiting, kLeaveRetired, kNewBattery, kMissingBattery, kAcceptVoltage, kCheckCable };
enum class GroupData { kReading, kPartial, kNone };
enum class Outcome { kNone, kReinstated, kRetired, kReplaced, kAdded, kMovedOut, kMovedIn };
enum class Warning { kCurrentFlowing, kMasterRemoval, kChainCut, kPowerCycleRequired, kBridgePossible, kVoltageCheckNeeded };

namespace detail {
constexpr std::array<const char*, 9> kPhases{"preparing", "group_off", "removed", "rewired", "group_on", "verifying", "awaiting_answer", "closed", "cancelled"};
constexpr std::array<const char*, 6> kCases{"short", "long", "swap", "add", "move_out", "move_in"};
constexpr std::array<const char*, 8> kQuestions{"none", "overdue", "serial_new", "serial_missing", "count_mismatch", "voltage_mismatch", "cable_check", "serial_conflict"};
constexpr std::array<const char*, 6> kAnswers{"keep_waiting", "leave_retired", "new_battery", "missing_battery", "accept_voltage", "check_cable"};
constexpr std::array<const char*, 3> kGroupData{"reading", "partial", "none"};
constexpr std::array<const char*, 7> kOutcomes{"", "reinstated", "retired", "replaced", "added", "moved_out", "moved_in"};
constexpr std::array<const char*, 6> kWarnings{"current_flowing", "master_removal", "chain_cut", "power_cycle_required", "bridge_possible", "voltage_check_needed"};

template <typename E, std::size_t N>
std::optional<E> parse(const std::array<const char*, N>& names, std::string_view text) {
  for (std::size_t i = 0; i < N; ++i)
    if (text == names[i]) return static_cast<E>(i);
  return std::nullopt;
}
}  // namespace detail

inline const char* name(Phase v) { return detail::kPhases[static_cast<std::size_t>(v)]; }
inline const char* name(Case v) { return detail::kCases[static_cast<std::size_t>(v)]; }
inline const char* name(Question v) { return detail::kQuestions[static_cast<std::size_t>(v)]; }
inline const char* name(Answer v) { return detail::kAnswers[static_cast<std::size_t>(v)]; }
inline const char* name(GroupData v) { return detail::kGroupData[static_cast<std::size_t>(v)]; }
inline const char* name(Outcome v) { return detail::kOutcomes[static_cast<std::size_t>(v)]; }
inline const char* name(Warning v) { return detail::kWarnings[static_cast<std::size_t>(v)]; }

// The order of the phases: the same table as service_phases.json.
inline bool allowed(Phase from, Phase to) {
  switch (from) {
    case Phase::kPreparing: return to == Phase::kGroupOff || to == Phase::kCancelled;
    case Phase::kGroupOff: return to == Phase::kRemoved || to == Phase::kCancelled;
    case Phase::kRemoved: return to == Phase::kRewired || to == Phase::kGroupOn || to == Phase::kCancelled;
    case Phase::kRewired: return to == Phase::kRemoved || to == Phase::kGroupOn || to == Phase::kCancelled;
    case Phase::kGroupOn: return to == Phase::kVerifying || to == Phase::kCancelled;
    case Phase::kVerifying: return to == Phase::kClosed || to == Phase::kAwaitingAnswer || to == Phase::kGroupOff || to == Phase::kCancelled;
    case Phase::kAwaitingAnswer: return to == Phase::kVerifying || to == Phase::kClosed || to == Phase::kGroupOff || to == Phase::kCancelled;
    case Phase::kClosed:
    case Phase::kCancelled: return false;
  }
  return false;
}
inline bool is_final(Phase p) { return p == Phase::kClosed || p == Phase::kCancelled; }

// The answers each question takes (the table of service_phases.json).
inline bool answer_fits(Question q, Answer a) {
  switch (q) {
    case Question::kOverdue: return a == Answer::kKeepWaiting || a == Answer::kLeaveRetired;
    case Question::kSerialNew: return a == Answer::kNewBattery || a == Answer::kMissingBattery || a == Answer::kCheckCable;
    case Question::kSerialMissing:
    case Question::kCountMismatch: return a == Answer::kMissingBattery || a == Answer::kCheckCable;
    case Question::kVoltageMismatch: return a == Answer::kAcceptVoltage || a == Answer::kCheckCable;
    case Question::kCableCheck: return a == Answer::kCheckCable || a == Answer::kMissingBattery;
    case Question::kSerialConflict: return a == Answer::kCheckCable;
    case Question::kNone: return false;
  }
  return false;
}

// A serial the contract takes: 1 to 24 letters, digits, '_' and '-'.
inline bool serial_ok(std::string_view s) {
  if (s.empty() || s.size() > 24) return false;
  for (const char c : s)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
  return true;
}
inline bool synthetic(std::string_view s) { return s.substr(0, std::string_view(kSyntheticPrefix).size()) == kSyntheticPrefix; }

struct Settings {
  bool local = false;                  // service.local: the screen itself may open and close a session; off by default
  int max_voltage_delta_mv = 500;      // a battery that comes back with more difference than this to the group is told (it only warns)
  int reminder_minutes = 60;           // a session past its time is reminded on the screen every so many minutes (never an ARMOR alert)
  int default_minutes = 60;            // the time chosen when a session is opened, and what "keep waiting" adds
  int max_minutes = 10080;             // after this long a session is reminded once a day instead
  int cable_check_after_s = 120;       // the group is given this long to answer again before the screen asks about the cable
  double current_flowing_a = 2.0;      // the group is said to carry current above this
};

// One module of a group as the screen reads it now.
struct Seen {
  int n = 0;               // its address on the bus (1 to 16): the number on the label of its slot
  std::string serial;      // empty: the screen does not know it
  int voltage_mv = -1;     // -1: not known
};

// What the screen reads of one group now.
struct GroupView {
  bool known = false;      // the group is in the data the screen has
  bool stale = false;      // and it is old
  double current_a = std::nan("");
  std::vector<Seen> seen;
};

struct Session {
  std::string id;          // 16 lowercase hex
  std::string node, device;
  Case kase = Case::kShort;
  Phase phase = Phase::kPreparing;
  Question question = Question::kNone;
  GroupData group_data = GroupData::kReading;
  Outcome outcome = Outcome::kNone;
  int blind_from = 0;              // partial: the first address that is not read
  int position = 0;                // the address of the slot worked on (0: none, as in add)
  std::string battery;             // its serial ("" when not known)
  std::string new_serial;          // the serial of the battery that is new, once seen (and once read from its QR, `registered`)
  bool registered = false;         // the new battery was confirmed by its QR
  bool bridge = false;
  bool voltage_accepted = false;
  bool missing_accepted = false;   // a person said the battery that does not answer is gone
  bool slot_checked = false, battery_checked = false;   // the two stickers were read and fit
  bool overdue = false;
  bool reconciled = true;          // nothing waits in the outbox for this session
  std::string link_session_id;     // move_out and move_in name each other
  std::string reason;
  std::string by = "screen";
  std::string origin = "screen";
  std::vector<std::string> expected;   // the serials the group had when the session opened
  int unnamed = 0;                     // and how many batteries it had that tell no serial
  std::vector<Seen> seen;              // what it said at the last look
  std::vector<Warning> warnings;
  int voltage_delta_mv = 0;
  std::int64_t expected_ms = 3600000;
  std::int64_t acc_ms = 0;             // the time of the session up to `mark_ms`
  std::int64_t mark_ms = 0;
  std::int64_t phase_ms = 0;           // elapsed time when the phase began
  std::int64_t reminded_ms = -1;       // elapsed time of the last reminder (-1: none)

  std::int64_t elapsed(std::int64_t now) const { return is_final(phase) ? acc_ms : acc_ms + std::max<std::int64_t>(0, now - mark_ms); }
};

// A battery that left one group for another and has not arrived: the book follows the serial.
struct Transit {
  std::string serial, link_session_id, from_node, from_device;
};

// The result of reading a sticker.
enum class Sticker { kNotOurs, kSlotOk, kSlotWrong, kBatteryOk, kBatteryWrong };

struct StartRequest {
  std::string node, device;
  Case kase = Case::kShort;
  int position = 0;               // the address of the slot (1 to 16); 0 for add and move_in
  std::string battery;            // the serial read from a QR, when it was
  int minutes = 60;
  bool bridge = false;
  bool admin = false;             // the PIN session is open: the administrator's cases are open
  std::string link_session_id;    // move_in: the move_out it follows (found in the transit list when empty)
  std::string by = "screen";
  std::uint64_t entropy = 0;      // makes the id
  std::string id;                 // or the id chosen by whoever opens it (16 hex), and then this one is kept
  std::string origin = "studio";  // where the person pressed: screen, studio, phone or server
  std::int64_t wall_ms = 0;
};

namespace detail {

inline std::string hex16(std::uint64_t v) {
  static const char kHex[] = "0123456789abcdef";
  std::string out(16, '0');
  for (int i = 15; i >= 0; --i, v >>= 4) out[static_cast<std::size_t>(i)] = kHex[v & 0xF];
  return out;
}
inline bool has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }
inline void erase_value(std::vector<std::string>& v, const std::string& s) { v.erase(std::remove(v.begin(), v.end(), s), v.end()); }
inline bool safe_name(std::string_view s) {
  if (s.empty() || s.size() > 64) return false;
  for (const char c : s)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
  return true;
}
inline bool admin_case(Case c) { return c == Case::kLong || c == Case::kSwap || c == Case::kMoveOut || c == Case::kMoveIn; }
// The case takes a battery out of the group, puts one in, or both.
inline bool removes(Case c) { return c == Case::kShort || c == Case::kLong || c == Case::kSwap || c == Case::kMoveOut; }
inline bool needs_slot(Case c) { return removes(c); }
inline bool ends_without_it(Case c) { return c == Case::kLong || c == Case::kMoveOut; }   // the battery is not back when the session ends
}  // namespace detail

// The order of the verification, a pure function: what to ask or what to close as, from the plan and what the group says now.
struct Verdict {
  Question question = Question::kNone;
  Outcome outcome = Outcome::kNone;   // not kNone: the session may close as this
  std::string new_serial;             // the battery that is not expected, when exactly one
  int voltage_delta_mv = 0;
  bool wait = false;                  // the group has not told enough yet (no question before the time to answer again)
};

inline Verdict evaluate(const Session& s, const std::vector<Seen>& seen, std::int64_t in_phase_ms, const Settings& settings) {
  Verdict v;
  std::vector<std::string> serials;
  int unread = 0;
  for (const Seen& m : seen) {
    if (m.serial.empty()) ++unread;
    else serials.push_back(m.serial);
  }
  std::vector<std::string> sorted = serials;
  std::sort(sorted.begin(), sorted.end());
  if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end()) {
    v.question = Question::kSerialConflict;   // two batteries with one serial register none
    return v;
  }
  // what the group should hold
  std::vector<std::string> target = s.expected;
  if ((detail::ends_without_it(s.kase) || s.kase == Case::kSwap) && !s.battery.empty()) detail::erase_value(target, s.battery);
  const std::size_t had = s.expected.size() + static_cast<std::size_t>(s.unnamed);   // batteries the group had, with or without a serial
  std::size_t target_count = had;   // short: all of them back; swap: one out, one in
  if (detail::ends_without_it(s.kase)) target_count = had == 0 ? 0 : had - 1;
  if (s.kase == Case::kAdd || s.kase == Case::kMoveIn) target_count = had + 1;
  // the batteries seen that nobody expected, and the ones expected that are not seen
  std::vector<std::string> fresh;
  for (const std::string& serial : serials) {
    const bool old_member = detail::has(s.expected, serial);
    if (!old_member) fresh.push_back(serial);
  }
  std::vector<std::string> missing;
  for (const std::string& serial : target)
    if (!detail::has(serials, serial)) missing.push_back(serial);
  const std::size_t seen_count = seen.size();
  const bool old_back = !s.battery.empty() && detail::has(serials, s.battery);
  if (old_back && detail::ends_without_it(s.kase)) target_count = had;   // it was put back

  // the battery that rejoined or arrived, for the voltage and for the outcome
  std::string subject;
  Outcome ok = Outcome::kNone;
  switch (s.kase) {
    case Case::kShort:
      ok = Outcome::kReinstated;
      subject = s.battery;
      if (!fresh.empty()) {   // somebody else's battery in the place: not what a short stop expects
        v.question = Question::kSerialNew;
        v.new_serial = fresh.size() == 1 ? fresh[0] : std::string();
        if (fresh.size() > 1) v.question = Question::kCountMismatch;
        return v;
      }
      break;
    case Case::kLong:
    case Case::kMoveOut:
      ok = s.kase == Case::kLong ? Outcome::kRetired : Outcome::kMovedOut;
      if (old_back) {   // it was put back: that is a return, whatever was said at the start
        ok = Outcome::kReinstated;
        subject = s.battery;
      }
      if (!fresh.empty()) {
        v.question = fresh.size() == 1 ? Question::kSerialNew : Question::kCountMismatch;
        v.new_serial = fresh.size() == 1 ? fresh[0] : std::string();
        return v;
      }
      break;
    case Case::kSwap:
      if (old_back && fresh.empty()) {
        ok = Outcome::kReinstated;
        subject = s.battery;
        break;
      }
      ok = Outcome::kReplaced;
      if (fresh.size() > 1) {
        v.question = Question::kCountMismatch;
        return v;
      }
      if (fresh.size() == 1) {
        subject = fresh[0];
        v.new_serial = fresh[0];
        if (!(s.registered && s.new_serial == fresh[0])) {
          v.question = Question::kSerialNew;   // never registered by itself: its QR is read
          return v;
        }
      }
      break;
    case Case::kAdd:
      ok = Outcome::kAdded;
      if (fresh.size() > 1) {
        v.question = Question::kCountMismatch;
        return v;
      }
      if (fresh.size() == 1) {
        subject = fresh[0];
        v.new_serial = fresh[0];
        if (!(s.registered && s.new_serial == fresh[0])) {
          v.question = Question::kSerialNew;
          return v;
        }
      }
      break;
    case Case::kMoveIn:
      ok = Outcome::kMovedIn;
      if (fresh.size() > 1) {
        v.question = Question::kCountMismatch;
        return v;
      }
      if (fresh.size() == 1) {
        subject = fresh[0];
        v.new_serial = fresh[0];
        // the battery named when the move began (its QR was read then) is the one expected here; any other is a question
        if (!(s.battery == fresh[0] || (s.registered && s.new_serial == fresh[0]))) {
          v.question = Question::kSerialNew;
          return v;
        }
      }
      break;
  }

  // not enough told yet: a battery that should be there and is not, or fewer than the plan
  if (!missing.empty() || seen_count < target_count) {
    if (in_phase_ms < static_cast<std::int64_t>(settings.cable_check_after_s) * 1000) {
      v.wait = true;
      return v;
    }
    if (seen_count == 0 || missing.empty()) v.question = Question::kCableCheck;
    else v.question = missing.size() == 1 && unread == 0 ? Question::kSerialMissing : Question::kCountMismatch;
    return v;
  }
  if (seen_count > target_count && fresh.empty()) {
    v.question = Question::kCountMismatch;
    return v;
  }

  // the voltage of the battery that rejoined or arrived against the rest of the group
  if (!subject.empty() && !s.voltage_accepted) {
    int subject_mv = -1;
    long long others = 0;
    int count = 0;
    for (const Seen& m : seen) {
      if (m.serial == subject) subject_mv = m.voltage_mv;
      else if (m.voltage_mv >= 0) {
        others += m.voltage_mv;
        ++count;
      }
    }
    if (subject_mv >= 0 && count > 0) {
      v.voltage_delta_mv = std::abs(subject_mv - static_cast<int>(others / count));
      if (v.voltage_delta_mv > settings.max_voltage_delta_mv) {
        v.question = Question::kVoltageMismatch;
        return v;
      }
    }
  }
  v.outcome = ok;
  return v;
}

// The warnings the assistant shows before anybody touches anything: only codes, the screen words them in its eight languages. They inform; nothing is ordered.
inline std::vector<Warning> warnings_for(const Session& s, const GroupView& view, const Settings& settings) {
  std::vector<Warning> out;
  if (!std::isnan(view.current_a) && std::fabs(view.current_a) >= settings.current_flowing_a) out.push_back(Warning::kCurrentFlowing);
  if (detail::removes(s.kase) && s.position > 0) {
    int lowest = kMaxModules + 1, highest = 0;
    for (const Seen& m : view.seen) {
      lowest = std::min(lowest, m.n);
      highest = std::max(highest, m.n);
    }
    if (s.position == lowest) out.push_back(Warning::kMasterRemoval);
    if (s.position < highest) {
      out.push_back(Warning::kChainCut);
      if (s.position != lowest && (s.kase == Case::kLong || s.kase == Case::kMoveOut)) out.push_back(Warning::kBridgePossible);
    }
  }
  out.push_back(Warning::kPowerCycleRequired);   // every change of the chain: the group is switched off and on again
  out.push_back(Warning::kVoltageCheckNeeded);
  return out;
}

class Machine {
 public:
  const std::vector<Session>& sessions() const { return sessions_; }
  const std::vector<Transit>& transit() const { return transit_; }
  const std::vector<std::string>& outbox() const { return outbox_; }
  bool outbox_full() const { return outbox_full_; }
  std::size_t pending() const { return outbox_.size(); }

  // The session of a group, or null.
  const Session* find(const std::string& node, const std::string& device) const {
    for (const Session& s : sessions_)
      if (s.node == node && s.device == device && !is_final(s.phase)) return &s;
    return nullptr;
  }
  Session* find_mut(const std::string& node, const std::string& device) {
    for (Session& s : sessions_)
      if (s.node == node && s.device == device && !is_final(s.phase)) return &s;
    return nullptr;
  }
  const Session* find_id(const std::string& id) const {
    for (const Session& s : sessions_)
      if (s.id == id) return &s;
    return nullptr;
  }
  // Whether the screen may give an order to a battery of this group or change its port settings now (the owner's rule: not while a session is open there).
  bool battery_blocked(const std::string& node, const std::string& device) const { return find(node, device) != nullptr; }
  std::size_t open_count() const {
    std::size_t n = 0;
    for (const Session& s : sessions_)
      if (!is_final(s.phase)) ++n;
    return n;
  }

  // Opens a session. "" when it opened, or why not (a code: local_off, bad_name, busy, too_many, administrator_needed, no_group, bad_position, bad_serial, no_transit).
  std::string start(const StartRequest& r, const GroupView& view, const Settings& settings, std::int64_t now) {
    if (!settings.local) return "local_off";
    if (!detail::safe_name(r.node) || !detail::safe_name(r.device)) return "bad_name";
    if (find(r.node, r.device) != nullptr) return "busy";
    if (open_count() >= kMaxSessions) return "too_many";
    if (detail::admin_case(r.kase) && !r.admin) return "administrator_needed";
    if (!view.known) return "no_group";
    if (detail::needs_slot(r.kase) && (r.position < 1 || r.position > kMaxModules)) return "bad_position";
    if (!r.battery.empty() && !serial_ok(r.battery)) return "bad_serial";
    Session s;
    s.id = r.id.size() == 16 ? r.id : detail::hex16(r.entropy ? r.entropy : 0x5eed5eed5eed5eedULL + counter_);
    s.origin = r.origin;
    ++counter_;
    s.node = r.node;
    s.device = r.device;
    s.kase = r.kase;
    s.position = detail::needs_slot(r.kase) ? r.position : 0;
    s.battery = r.battery;
    s.bridge = r.bridge;
    s.by = r.by.empty() ? "screen" : r.by;
    s.expected_ms = static_cast<std::int64_t>(std::clamp(r.minutes, 1, 43200)) * 60000;
    for (const Seen& m : view.seen) {
      if (!m.serial.empty()) s.expected.push_back(m.serial);
      else ++s.unnamed;
      if (m.n == s.position && detail::removes(r.kase)) {
        if (!s.battery.empty() && !m.serial.empty() && m.serial != s.battery) return "battery_not_in_slot";   // the QR of another battery than the one the group has there
        if (s.battery.empty()) s.battery = m.serial;   // the one the group has in that slot
      }
    }
    if (r.kase == Case::kMoveOut && s.battery.empty()) return "serial_unknown";   // the book follows a battery by its serial: one that has none cannot be moved
    s.seen = view.seen;
    if (r.kase == Case::kMoveIn) {
      std::size_t at = transit_.size();
      for (std::size_t i = 0; i < transit_.size() && at == transit_.size(); ++i) {
        if (!r.link_session_id.empty()) {
          if (transit_[i].link_session_id == r.link_session_id) at = i;
        } else if (s.battery.empty() || transit_[i].serial == s.battery) {
          at = i;
        }
      }
      if (at < transit_.size()) {
        s.link_session_id = transit_[at].link_session_id;
        s.battery = transit_[at].serial;   // the one that is on its way
      } else if (!r.link_session_id.empty() && !s.battery.empty()) {
        s.link_session_id = r.link_session_id;   // it comes from another node: the server names the move and the battery
      } else {
        return "no_transit";
      }
    } else if (r.kase == Case::kMoveOut) {
      s.link_session_id = detail::hex16(~(r.entropy ? r.entropy : 0x5eed5eed5eed5eedULL) + counter_);
    }
    s.acc_ms = 0;
    s.mark_ms = now;
    s.warnings = warnings_for(s, view, settings);
    s.group_data = GroupData::kReading;
    sessions_.push_back(s);
    emit(sessions_.back(), "start", r.wall_ms, now);
    return std::string();
  }

  // Moves to the next phase by hand ("I switched it off", "it is out", "the cables are changed", "I switched it on"). "" or why not (no_session, bad_step).
  std::string step(const std::string& node, const std::string& device, Phase to, const Settings& settings, std::int64_t now, std::int64_t wall_ms = 0) {
    Session* s = find_mut(node, device);
    if (s == nullptr) return "no_session";
    if (to == Phase::kClosed || to == Phase::kAwaitingAnswer || to == Phase::kCancelled || !allowed(s->phase, to)) return "bad_step";
    enter(*s, to, now);
    s->question = Question::kNone;
    if (to == Phase::kGroupOff || to == Phase::kRemoved || to == Phase::kRewired) s->group_data = GroupData::kNone;
    if (to == Phase::kGroupOff) s->voltage_accepted = false;
    emit(*s, "step", wall_ms, now);
    (void)settings;
    return std::string();
  }

  // What the group says now. Moves the session along (group_on -> verifying when it answers again; verifying -> closed or a question) and tells `group_data`.
  void observe(const std::string& node, const std::string& device, const GroupView& view, const Settings& settings, std::int64_t now, std::int64_t wall_ms = 0) {
    Session* s = find_mut(node, device);
    if (s == nullptr) return;
    if (view.known && !view.stale && !view.seen.empty()) s->seen = view.seen;
    const bool dark = s->phase == Phase::kGroupOff || s->phase == Phase::kRemoved || s->phase == Phase::kRewired;
    if (s->phase == Phase::kGroupOn && view.known && !view.stale && !view.seen.empty()) {
      enter(*s, Phase::kVerifying, now);
      emit(*s, "step", wall_ms, now);
    }
    if (dark || !view.known || view.stale || view.seen.empty()) {
      s->group_data = s->phase == Phase::kPreparing ? GroupData::kReading : GroupData::kNone;
      if (s->phase == Phase::kPreparing && (view.stale || !view.known)) s->group_data = GroupData::kNone;
      // switched on and still silent after the time to answer: the cable is asked about, never the batteries
      if (s->phase == Phase::kGroupOn && s->acc_ms + std::max<std::int64_t>(0, now - s->mark_ms) - s->phase_ms >= static_cast<std::int64_t>(settings.cable_check_after_s) * 1000) {
        enter(*s, Phase::kVerifying, now);
        enter(*s, Phase::kAwaitingAnswer, now);
        s->question = Question::kCableCheck;
        emit(*s, "state", wall_ms, now);
      }
      return;
    }
    s->group_data = GroupData::kReading;
    int contiguous = 0;
    for (int n = 1; n <= kMaxModules; ++n) {
      bool there = false;
      for (const Seen& m : view.seen) there = there || m.n == n;
      if (!there) break;
      contiguous = n;
    }
    // a cut in the chain: addresses after the gap are not read
    if (s->phase == Phase::kGroupOn || s->phase == Phase::kVerifying || s->phase == Phase::kAwaitingAnswer) {
      std::size_t want = s->expected.size() + static_cast<std::size_t>(s->unnamed);
      if (detail::ends_without_it(s->kase) && want > 0) --want;
      if (s->kase == Case::kAdd || s->kase == Case::kMoveIn) ++want;
      if (view.seen.size() < want) {
        s->group_data = GroupData::kPartial;
        s->blind_from = std::min(kMaxModules, contiguous + 1);
      } else {
        s->blind_from = 0;
      }
    }
    if (s->phase == Phase::kVerifying || s->phase == Phase::kAwaitingAnswer) judge(*s, settings, now, wall_ms);
  }

  // The answer of the person to the question. "" or why not. `qr_text` is what the camera read for new_battery (the QR of the battery: a serial typed by hand is never taken).
  std::string answer(const std::string& node, const std::string& device, Answer a, const std::string& qr_text, bool admin, const Settings& settings, std::int64_t now,
                     std::int64_t wall_ms = 0) {
    Session* s = find_mut(node, device);
    if (s == nullptr) return "no_session";
    if (s->question == Question::kNone || !answer_fits(s->question, a)) return "bad_answer";
    if (a == Answer::kNewBattery && !(s->kase == Case::kSwap || s->kase == Case::kAdd || s->kase == Case::kMoveIn)) return "bad_answer";
    if (a == Answer::kLeaveRetired && !admin) return "administrator_needed";
    if (a == Answer::kNewBattery) {
      const std::optional<battery_code::BatteryCode> code = battery_code::decode(qr_text);
      if (!code) return "qr_required";
      if (!serial_ok(code->serial)) return "bad_serial";
      if (s->new_serial.empty() || code->serial != s->new_serial) return "serial_mismatch";   // the QR must be the one of the battery the group shows
      s->new_serial = code->serial;
      s->registered = true;
      s->battery_checked = true;
    } else if (a == Answer::kKeepWaiting) {
      s->expected_ms += static_cast<std::int64_t>(settings.default_minutes) * 60000;
      s->overdue = false;
    } else if (a == Answer::kLeaveRetired) {
      s->kase = s->kase == Case::kMoveOut ? Case::kMoveOut : Case::kLong;
      s->overdue = false;
      s->expected_ms += static_cast<std::int64_t>(settings.max_minutes) * 60000;
    } else if (a == Answer::kAcceptVoltage) {
      s->voltage_accepted = true;
    } else if (a == Answer::kMissingBattery) {
      s->missing_accepted = true;   // somebody says the battery that does not answer is gone for good: the group is taken as it is
    } else if (a == Answer::kCheckCable) {
      s->question = Question::kNone;
      enter(*s, Phase::kGroupOff, now);
      s->group_data = GroupData::kNone;
      emit(*s, "answer", wall_ms, now, name(a));
      return std::string();
    }
    s->question = Question::kNone;
    if (s->phase == Phase::kAwaitingAnswer) enter(*s, Phase::kVerifying, now);
    emit(*s, "answer", wall_ms, now, name(a));
    return std::string();
  }

  // Closes the session as a person says it is done (only from a phase that allows it: the verification closes the others by itself). "" or why not.
  std::string cancel(const std::string& node, const std::string& device, const std::string& reason, std::int64_t now, std::int64_t wall_ms = 0) {
    Session* s = find_mut(node, device);
    if (s == nullptr) return "no_session";
    s->reason = reason.empty() ? "cancelled" : reason.substr(0, 120);
    enter(*s, Phase::kCancelled, now);
    // a move_out cancelled with the battery already out leaves it in transit only when it closed, so nothing to undo here
    emit(*s, "cancel", wall_ms, now);
    return std::string();
  }

  // Adds time to a session (the "extend" order).
  std::string extend(const std::string& node, const std::string& device, int minutes, std::int64_t now, std::int64_t wall_ms = 0) {
    Session* s = find_mut(node, device);
    if (s == nullptr) return "no_session";
    if (minutes < 1 || minutes > 43200) return "bad_step";
    s->expected_ms += static_cast<std::int64_t>(minutes) * 60000;
    s->overdue = s->elapsed(now) > s->expected_ms;
    if (!s->overdue && s->question == Question::kOverdue) s->question = Question::kNone;
    emit(*s, "extend", wall_ms, now);
    return std::string();
  }

  // The two stickers of the work in hand: the slot's (ARMOR-SLOT) and the battery's (ARMOR-BAT). Says whether they fit this session. A battery's code seen while its slot's was not
  // yet is fine; the screen asks both. Never changes a phase.
  Sticker read_sticker(const std::string& node, const std::string& device, const std::string& text) {
    Session* s = find_mut(node, device);
    if (s == nullptr) return Sticker::kNotOurs;
    if (const std::optional<battery_code::SlotCode> slot = battery_code::slot_decode(text)) {
      const bool fits = slot->node == s->node && slot->device == s->device && (s->position == 0 || slot->position == s->position);
      if (fits) s->slot_checked = true;
      return fits ? Sticker::kSlotOk : Sticker::kSlotWrong;
    }
    if (const std::optional<battery_code::BatteryCode> code = battery_code::decode(text)) {
      if (s->battery.empty() || code->serial == s->battery || (s->kase == Case::kAdd || s->kase == Case::kSwap)) {
        if (s->battery.empty() && !s->expected.empty() && detail::has(s->expected, code->serial) && s->kase == Case::kShort) s->battery = code->serial;
        s->battery_checked = !s->battery.empty() && code->serial == s->battery;
        return code->serial == s->battery || s->battery.empty() ? Sticker::kBatteryOk : Sticker::kBatteryWrong;
      }
      return Sticker::kBatteryWrong;
    }
    return Sticker::kNotOurs;
  }

  // The time passes: marks a session past its time, raises the "overdue" question when nothing else is asked.
  void tick(std::int64_t now) {
    for (Session& s : sessions_) {
      if (is_final(s.phase)) continue;
      const bool late = s.elapsed(now) > s.expected_ms;
      s.overdue = late;
      if (late && s.question == Question::kNone && s.phase != Phase::kPreparing) {
        s.question = Question::kOverdue;
        if (s.phase == Phase::kVerifying) enter(s, Phase::kAwaitingAnswer, now);
      }
    }
  }

  // Whether the screen should remind now of a session that went past its time: once, then again every reminder_minutes (every day after max_minutes). Only for the screen.
  bool take_reminder(const std::string& node, const std::string& device, const Settings& settings, std::int64_t now) {
    Session* s = find_mut(node, device);
    if (s == nullptr || !s->overdue) return false;
    const std::int64_t elapsed = s->elapsed(now);
    const std::int64_t every = static_cast<std::int64_t>(elapsed > static_cast<std::int64_t>(settings.max_minutes) * 60000 ? 1440 : std::max(1, settings.reminder_minutes)) * 60000;
    if (s->reminded_ms >= 0 && elapsed - s->reminded_ms < every) return false;
    s->reminded_ms = elapsed;
    return true;
  }

  // The orders in the outbox are taken by a server; `count` of them are gone (it said it has them).
  void outbox_sent(std::size_t count) {
    count = std::min(count, outbox_.size());
    outbox_.erase(outbox_.begin(), outbox_.begin() + static_cast<std::ptrdiff_t>(count));
    outbox_full_ = false;
    for (Session& s : sessions_) s.reconciled = outbox_.empty();
  }
  // Takes a closed or cancelled session out of the list (the screen has shown it).
  void dismiss(const std::string& id) {
    sessions_.erase(std::remove_if(sessions_.begin(), sessions_.end(), [&](const Session& s) { return s.id == id && is_final(s.phase); }), sessions_.end());
  }
  // After a restart the clock of every open session runs from `now` again; what was counted before is kept.
  void resume(std::int64_t now) {
    for (Session& s : sessions_) s.mark_ms = now;
  }
  // Saves the time of every open session up to `now` (the screen does it every minute and before it is saved).
  void checkpoint(std::int64_t now) {
    for (Session& s : sessions_) {
      if (is_final(s.phase)) continue;
      s.acc_ms += std::max<std::int64_t>(0, now - s.mark_ms);
      s.mark_ms = now;
    }
  }

  // ---- what is kept across a restart --------------------------------------------------------------------------------------------------------
  std::string to_json() const {
    json::Writer w;
    w.begin_object().field("v", 1).field("counter", static_cast<long long>(counter_)).key("sessions").begin_array();
    for (const Session& s : sessions_) write(w, s);
    w.end_array().key("transit").begin_array();
    for (const Transit& t : transit_) w.begin_object().field("serial", t.serial).field("link", t.link_session_id).field("node", t.from_node).field("device", t.from_device).end_object();
    w.end_array().key("outbox").begin_array();
    for (const std::string& o : outbox_) w.string(o);
    w.end_array().field("full", outbox_full_).end_object();
    return w.str();
  }
  bool from_json(std::string_view text) {
    json::Value d;
    if (!json::parse(text, d) || !d.is_object()) return false;
    Machine next;
    next.counter_ = static_cast<std::uint64_t>(d.integer_or("counter", 0, 0, 1LL << 52));
    if (const json::Value* list = d.get("sessions"); list != nullptr && list->is_array())
      for (const json::Value& item : list->items) {
        Session s;
        if (!read(item, s) || next.sessions_.size() >= kMaxSessions + 4) return false;
        next.sessions_.push_back(std::move(s));
      }
    if (const json::Value* list = d.get("transit"); list != nullptr && list->is_array())
      for (const json::Value& item : list->items) next.transit_.push_back(Transit{item.string_or("serial", ""), item.string_or("link", ""), item.string_or("node", ""), item.string_or("device", "")});
    if (const json::Value* list = d.get("outbox"); list != nullptr && list->is_array())
      for (const json::Value& item : list->items)
        if (item.is_string() && next.outbox_.size() < kMaxOutbox) next.outbox_.push_back(item.text);
    next.outbox_full_ = d.bool_or("full", false);
    *this = std::move(next);
    return true;
  }

 private:
  std::vector<Session> sessions_;
  std::vector<Transit> transit_;
  std::vector<std::string> outbox_;
  bool outbox_full_ = false;
  std::uint64_t counter_ = 0;

  void enter(Session& s, Phase to, std::int64_t now) {
    s.acc_ms += std::max<std::int64_t>(0, now - s.mark_ms);
    s.mark_ms = now;
    s.phase = to;
    s.phase_ms = s.acc_ms;
  }

  // Closes a session as `outcome` and keeps what the book needs of it: a move_out leaves its battery in transit, a move_in takes it out of it.
  void close(Session& s, Outcome outcome, std::int64_t now, std::int64_t wall_ms) {
    s.outcome = outcome;
    s.question = Question::kNone;
    enter(s, Phase::kClosed, now);
    if (outcome == Outcome::kMovedOut && !s.battery.empty()) transit_.push_back(Transit{s.battery, s.link_session_id, s.node, s.device});
    if (outcome == Outcome::kMovedIn)
      transit_.erase(std::remove_if(transit_.begin(), transit_.end(), [&](const Transit& t) { return t.link_session_id == s.link_session_id; }), transit_.end());
    emit(s, "close", wall_ms, now);
  }

  void judge(Session& s, const Settings& settings, std::int64_t now, std::int64_t wall_ms) {
    const Verdict v = evaluate(s, s.seen, s.acc_ms + std::max<std::int64_t>(0, now - s.mark_ms) - s.phase_ms, settings);
    s.voltage_delta_mv = v.voltage_delta_mv;
    if (!v.new_serial.empty() && !s.registered) s.new_serial = v.new_serial;
    if (v.wait) return;
    if (s.missing_accepted && (v.question == Question::kSerialMissing || v.question == Question::kCountMismatch || v.question == Question::kCableCheck || v.question == Question::kSerialNew)) {
      if (s.kase == Case::kAdd || s.kase == Case::kMoveIn) {   // nothing arrived: nothing is added
        s.reason = "no_battery";
        enter(s, Phase::kCancelled, now);
        emit(s, "cancel", wall_ms, now);
      } else {
        close(s, ends_as(s), now, wall_ms);
      }
      return;
    }
    if (v.question != Question::kNone) {
      if (s.question != v.question) {
        s.question = v.question;
        if (s.phase == Phase::kVerifying) enter(s, Phase::kAwaitingAnswer, now);
        emit(s, "state", wall_ms, now);
      }
      return;
    }
    if (v.outcome != Outcome::kNone) {
      close(s, v.outcome, now, wall_ms);
      return;
    }
  }

  static Outcome ends_as(const Session& s) {
    switch (s.kase) {
      case Case::kShort: return Outcome::kRetired;
      case Case::kLong: return Outcome::kRetired;
      case Case::kMoveOut: return Outcome::kMovedOut;
      case Case::kSwap: return Outcome::kReplaced;
      case Case::kAdd: return Outcome::kAdded;
      case Case::kMoveIn: return Outcome::kMovedIn;
    }
    return Outcome::kRetired;
  }

  // One order of the outbox: the command a server would be given (solar_service_command), built now, taken whenever a server is there.
  void emit(Session& s, const char* op, std::int64_t wall_ms, std::int64_t, const char* answer = nullptr) {
    if (std::string(op) == "state") {   // nothing to say to a server: the node would tell it; a question is the screen's own
      ++counter_;
      return;
    }
    json::Writer w;
    w.begin_object().field("kind", "solar_service_command").field("node_id", s.node).field("timestamp_ms", static_cast<long long>(std::max<std::int64_t>(0, wall_ms)));
    w.field("command_id", detail::hex16(counter_ * 0x9E3779B97F4A7C15ULL + 0x1234567ULL)).field("session_id", s.id).field("device", s.device);
    ++counter_;
    const std::string kind = op;
    w.field("op", op).field("by", s.by).field("origin", "screen");
    if (kind == "start") {
      w.field("case", name(s.kase)).field("expected_minutes", static_cast<int>(std::clamp<std::int64_t>(s.expected_ms / 60000, 1, 43200)));
      if (!s.battery.empty() && serial_ok(s.battery)) w.key("battery").begin_object().field("serial", s.battery).end_object();
      if (s.position > 0) w.field("position", s.position);
      w.field("bridge", s.bridge);
      if (!s.link_session_id.empty()) w.field("link_session_id", s.link_session_id);
    } else if (kind == "step") {
      const char* to = name(s.phase);
      w.field("to", to);
    } else if (kind == "answer") {
      w.field("answer", answer == nullptr ? "check_cable" : answer);
      if (answer != nullptr && std::string(answer) == "new_battery") w.field("serial", s.new_serial).field("serial_source", "qr");
    } else if (kind == "cancel") {
      w.field("reason", s.reason.empty() ? "cancelled" : s.reason);
    }
    w.end_object();
    if (outbox_.size() >= kMaxOutbox) {
      outbox_full_ = true;   // the newest are not kept: the screen says that the server must be asked from the start
      s.reconciled = false;
      return;
    }
    outbox_.push_back(w.str());
    for (Session& other : sessions_) other.reconciled = false;
  }

  static void write(json::Writer& w, const Session& s) {
    w.begin_object().field("id", s.id).field("node", s.node).field("device", s.device).field("case", name(s.kase)).field("phase", name(s.phase)).field("question", name(s.question));
    w.field("group_data", name(s.group_data)).field("outcome", name(s.outcome)).field("blind_from", s.blind_from).field("position", s.position).field("battery", s.battery);
    w.field("new_serial", s.new_serial).field("registered", s.registered).field("bridge", s.bridge).field("voltage_accepted", s.voltage_accepted).field("slot_checked", s.slot_checked);
    w.field("battery_checked", s.battery_checked).field("overdue", s.overdue).field("reconciled", s.reconciled).field("link", s.link_session_id).field("reason", s.reason).field("by", s.by).field("origin", s.origin);
    w.field("missing_accepted", s.missing_accepted).field("voltage_delta_mv", s.voltage_delta_mv);
    w.field("expected_ms", static_cast<long long>(s.expected_ms)).field("acc_ms", static_cast<long long>(s.acc_ms)).field("phase_ms", static_cast<long long>(s.phase_ms));
    w.field("reminded_ms", static_cast<long long>(s.reminded_ms));
    w.field("unnamed", s.unnamed);
    w.key("expected").begin_array();
    for (const std::string& e : s.expected) w.string(e);
    w.end_array().key("seen").begin_array();
    for (const Seen& m : s.seen) w.begin_object().field("n", m.n).field("serial", m.serial).field("mv", m.voltage_mv).end_object();
    w.end_array().key("warnings").begin_array();
    for (const Warning k : s.warnings) w.string(name(k));
    w.end_array().end_object();
  }

  static bool read(const json::Value& d, Session& s) {
    if (!d.is_object()) return false;
    s.id = d.string_or("id", "");
    s.node = d.string_or("node", "");
    s.device = d.string_or("device", "");
    const auto kase = detail::parse<Case>(detail::kCases, d.string_or("case", ""));
    const auto phase = detail::parse<Phase>(detail::kPhases, d.string_or("phase", ""));
    const auto question = detail::parse<Question>(detail::kQuestions, d.string_or("question", ""));
    const auto data = detail::parse<GroupData>(detail::kGroupData, d.string_or("group_data", ""));
    if (s.id.size() != 16 || !detail::safe_name(s.node) || !detail::safe_name(s.device) || !kase || !phase || !question || !data) return false;
    s.kase = *kase;
    s.phase = *phase;
    s.question = *question;
    s.group_data = *data;
    s.outcome = Outcome::kNone;
    for (std::size_t i = 1; i < detail::kOutcomes.size(); ++i)
      if (d.string_or("outcome", "") == detail::kOutcomes[i]) s.outcome = static_cast<Outcome>(i);
    s.blind_from = static_cast<int>(d.integer_or("blind_from", 0, 0, kMaxModules));
    s.position = static_cast<int>(d.integer_or("position", 0, 0, kMaxModules));
    s.battery = d.string_or("battery", "");
    s.new_serial = d.string_or("new_serial", "");
    s.registered = d.bool_or("registered", false);
    s.bridge = d.bool_or("bridge", false);
    s.voltage_accepted = d.bool_or("voltage_accepted", false);
    s.slot_checked = d.bool_or("slot_checked", false);
    s.battery_checked = d.bool_or("battery_checked", false);
    s.overdue = d.bool_or("overdue", false);
    s.reconciled = d.bool_or("reconciled", true);
    s.link_session_id = d.string_or("link", "");
    s.reason = d.string_or("reason", "");
    s.by = d.string_or("by", "screen");
    s.origin = d.string_or("origin", "studio");
    s.missing_accepted = d.bool_or("missing_accepted", false);
    s.voltage_delta_mv = static_cast<int>(d.integer_or("voltage_delta_mv", 0, 0, 100000));
    s.expected_ms = d.integer_or("expected_ms", 3600000, 60000, 2592000000LL);
    s.acc_ms = d.integer_or("acc_ms", 0, 0, 1LL << 50);
    s.phase_ms = d.integer_or("phase_ms", 0, 0, 1LL << 50);
    s.reminded_ms = d.integer_or("reminded_ms", -1, -1, 1LL << 50);
    s.unnamed = static_cast<int>(d.integer_or("unnamed", 0, 0, kMaxModules));
    if (const json::Value* list = d.get("expected"); list != nullptr && list->is_array())
      for (const json::Value& e : list->items)
        if (e.is_string() && s.expected.size() < kMaxModules) s.expected.push_back(e.text);
    if (const json::Value* list = d.get("seen"); list != nullptr && list->is_array())
      for (const json::Value& e : list->items)
        if (s.seen.size() < kMaxModules) s.seen.push_back(Seen{static_cast<int>(e.integer_or("n", 0, 0, kMaxModules)), e.string_or("serial", ""), static_cast<int>(e.integer_or("mv", -1, -1, 100000))});
    if (const json::Value* list = d.get("warnings"); list != nullptr && list->is_array())
      for (const json::Value& e : list->items)
        if (const auto w = detail::parse<Warning>(detail::kWarnings, e.is_string() ? e.text : std::string())) s.warnings.push_back(*w);
    return true;
  }
};

}  // namespace armor::solar::service
