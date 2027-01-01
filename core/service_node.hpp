// ARMOR-NODE-SOLAR - the battery service mode towards the server: takes solar_service_command, answers solar_service_result and tells solar_service_state (ARMOR-COMMON), over the machine
// of core/service_session.hpp. Off unless security.remote_service is on. Nothing is ever sent to a battery. Pure: tested on a computer (tests/test_service_node.cpp).
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <algorithm>
#include <cstdint>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "json.hpp"
#include "service_session.hpp"

namespace armor::solar::service {

// What the node knows when an order arrives.
struct Context {
  std::string node_id;
  bool enabled = false;   // security.remote_service
  bool busy = false;      // the node is writing to a battery or updating itself
};

class Node {
 public:
  static constexpr std::size_t kRemembered = 16;          // answers kept, so that an order repeated by the network answers the same and does nothing twice
  static constexpr std::int64_t kStateEveryMs = 60000;    // while a session is open its state is told at every change and at least this often

  Settings settings;
  Machine machine;

  // What the port of a group reads now. A port that is not here is not a battery port of this node.
  void observe(const std::string& node_id, const std::string& device, const GroupView& view, std::int64_t now) {
    views_[device] = view;
    machine.observe(node_id, device, view, settings, now);
  }
  // The ports that are battery ports of this node (their readings come later).
  void known_port(const std::string& device) { views_.try_emplace(device); }

  // Whether the group of this port is in a session: no battery of it is written to, its port settings stay and its modules that do not answer are not counted out.
  bool blocked(const std::string& node_id, const std::string& device) const { return machine.battery_blocked(node_id, device); }

  // One order. Returns the solar_service_result to publish, or "" when the text is not an order for this node (dropped without an answer).
  std::string handle(std::string_view payload, const Context& ctx, std::int64_t now, std::int64_t wall_ms) {
    json::Value d;
    if (!json::parse(payload, d) || !d.is_object() || d.string_or("kind", "") != "solar_service_command" || d.string_or("node_id", "") != ctx.node_id) return std::string();
    Order o{d.string_or("command_id", ""), d.string_or("session_id", ""), d.string_or("device", ""), d.string_or("op", "")};
    if (!hex16(o.command_id) || !hex16(o.session_id) || !detail::safe_name(o.device) || !one_of(o.op, {"start", "step", "answer", "extend", "close", "cancel"})) return std::string();
    for (const auto& [id, said] : remembered_)
      if (id == o.command_id) return said;
    std::string busy_by;
    const std::string refusal = apply(o, d, ctx, now, wall_ms, busy_by);
    std::string out = result(o, ctx.node_id, wall_ms, refusal, busy_by);
    remembered_.emplace_back(o.command_id, out);
    if (remembered_.size() > kRemembered) remembered_.pop_front();
    return out;
  }

  // The states to publish now: of every session that changed or has been silent for a minute, and one last time of each that ended (which is then forgotten). While there is no
  // link to the broker nothing is told and nothing forgotten, so the end of a session is not lost: it goes out when the link is back.
  std::vector<std::string> states(const std::string& node_id, std::int64_t now, std::int64_t wall_ms, bool link_up = true) {
    std::vector<std::string> out;
    std::vector<std::string> done;
    for (const Session& s : machine.sessions()) {
      if (!link_up) {
        if (is_final(s.phase) && held_.insert(s.id).second) unsaved_ = true;
        continue;
      }
      const std::string body = state(s, node_id, 0, 0);
      auto& [said, at] = told_[s.id];
      if (body != said || now - at >= kStateEveryMs) {
        out.push_back(state(s, node_id, wall_ms, s.elapsed(now) / 1000));
        said = body;
        at = now;
      }
      if (is_final(s.phase)) done.push_back(s.id);
    }
    for (const std::string& id : done) {
      machine.dismiss(id);
      told_.erase(id);
      held_.erase(id);
    }
    return out;
  }

  // Whether a session ended with no link since this was last asked: it has to be kept in flash until it is told.
  bool take_unsaved() { const bool was = unsaved_; unsaved_ = false; return was; }

  // What is kept across a restart. The orders of the machine's outbox are for a screen that has no server; a node answers the server itself, so they are dropped.
  std::string save(std::int64_t now) {
    machine.checkpoint(now);
    machine.outbox_sent(kMaxOutbox);
    return machine.to_json();
  }
  bool load(std::string_view text, std::int64_t now) {
    if (!machine.from_json(text)) return false;
    machine.resume(now);
    return true;
  }

 private:
  struct Order {
    std::string command_id, session_id, device, op;
  };

  static bool hex16(std::string_view s) {
    return s.size() == 16 && std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
  }
  static bool one_of(std::string_view v, std::initializer_list<std::string_view> list) { return std::find(list.begin(), list.end(), v) != list.end(); }

  // The words of the machine as the refusals of the contract.
  static std::string refusal_of(const std::string& why) {
    if (why.empty()) return "none";
    if (why == "busy" || why == "too_many") return "busy";
    if (why == "no_session") return "no_session";
    if (why == "bad_step" || why == "bad_answer") return "wrong_phase";
    if (why == "no_group") return "not_ready";
    return "invalid";
  }

  std::string apply(const Order& o, const json::Value& d, const Context& ctx, std::int64_t now, std::int64_t wall_ms, std::string& busy_by) {
    if (!ctx.enabled) return "disabled";
    if (views_.count(o.device) == 0) return "unknown_port";
    const Session* open = machine.find(ctx.node_id, o.device);
    if (o.op == "start") {
      if (open != nullptr) {
        if (open->id == o.session_id) return "none";   // already open: the same order again
        busy_by = open->by;
        return "busy";
      }
      if (ctx.busy) return "busy";
      StartRequest r;
      r.node = ctx.node_id;
      r.device = o.device;
      r.id = o.session_id;
      const auto kase = detail::parse<Case>(detail::kCases, d.string_or("case", ""));
      if (!kase) return "invalid";
      r.kase = *kase;
      if (const json::Value* b = d.get("battery"); b != nullptr && b->is_object()) r.battery = b->string_or("serial", "");
      r.position = static_cast<int>(d.integer_or("position", 0, 0, kMaxModules));
      r.bridge = d.bool_or("bridge", false);
      r.minutes = static_cast<int>(d.integer_or("expected_minutes", settings.default_minutes, 1, 43200));
      r.by = d.string_or("by", "server");
      r.origin = d.string_or("origin", "studio");
      r.link_session_id = d.string_or("link_session_id", "");
      r.admin = true;       // who may do what is the server's rule; the node only takes orders the server let through
      r.wall_ms = wall_ms;
      Settings remote = settings;
      remote.local = true;  // the switch of this path is security.remote_service, asked above
      return refusal_of(machine.start(r, views_[o.device], remote, now));
    }
    if (open == nullptr || open->id != o.session_id) return "no_session";
    if (o.op == "step") {
      const auto to = detail::parse<Phase>(detail::kPhases, d.string_or("to", ""));
      if (!to) return "invalid";
      return refusal_of(machine.step(ctx.node_id, o.device, *to, settings, now, wall_ms));
    }
    if (o.op == "answer") {
      const auto answer = detail::parse<Answer>(detail::kAnswers, d.string_or("answer", ""));
      if (!answer) return "invalid";
      // the server only lets a serial through that was read from a label: the machine takes it in the form of that label
      const std::string qr = d.string_or("serial_source", "") == "qr" ? battery_code::encode("battery", d.string_or("serial", "")) : std::string();
      return refusal_of(machine.answer(ctx.node_id, o.device, *answer, qr, true, settings, now, wall_ms));
    }
    if (o.op == "extend") return refusal_of(machine.extend(ctx.node_id, o.device, static_cast<int>(d.integer_or("add_minutes", 0, 0, 43200)), now, wall_ms));
    if (o.op == "cancel") return refusal_of(machine.cancel(ctx.node_id, o.device, d.string_or("reason", ""), now, wall_ms));
    return "not_ready";   // close: the check of the group closes a session by itself; until then it is not ready
  }

  static std::string result(const Order& o, const std::string& node_id, std::int64_t wall_ms, const std::string& refusal, const std::string& busy_by) {
    json::Writer w;
    w.begin_object().field("kind", "solar_service_result").field("node_id", node_id).field("timestamp_ms", static_cast<long long>(std::max<std::int64_t>(0, wall_ms)));
    w.field("command_id", o.command_id).field("session_id", o.session_id).field("device", o.device).field("op", o.op).field("accepted", refusal == "none").field("refusal", refusal);
    if (refusal == "busy" && !busy_by.empty()) w.field("busy_by", busy_by.substr(0, 64));
    w.end_object();
    return w.str();
  }

  static std::string state(const Session& s, const std::string& node_id, std::int64_t wall_ms, std::int64_t elapsed_s) {
    const bool final = is_final(s.phase);
    json::Writer w;
    w.begin_object().field("kind", "solar_service_state").field("node_id", node_id).field("timestamp_ms", static_cast<long long>(std::max<std::int64_t>(0, wall_ms)));
    w.field("session_id", s.id).field("device", s.device).field("case", name(s.kase)).field("phase", name(s.phase)).field("origin", s.origin);
    if (!s.by.empty()) w.field("by", s.by.substr(0, 64));
    // a group that is switched off does not report, and an ended session says nothing is missing
    const GroupData data = s.phase == Phase::kGroupOff ? GroupData::kNone : s.group_data;
    w.field("group_data", name(data));
    if (data == GroupData::kPartial) w.field("blind_from", std::clamp(s.blind_from, 1, kMaxModules));
    w.field("elapsed_s", static_cast<long long>(elapsed_s)).field("expected_s", static_cast<long long>(std::clamp<std::int64_t>(s.expected_ms / 1000, 60, 2592000)));
    w.field("overdue", !final && s.overdue);
    const Question question = final ? Question::kNone : s.question == Question::kOverdue && !s.overdue ? Question::kNone : s.question;
    w.field("question", name(question));
    if (!s.battery.empty() && serial_ok(s.battery)) {
      w.key("battery").begin_object().field("serial", s.battery);
      if (synthetic(s.battery)) w.field("synthetic", true);
      w.end_object();
    }
    if (s.position > 0) w.field("position", s.position);
    w.field("master_involved", std::find(s.warnings.begin(), s.warnings.end(), Warning::kMasterRemoval) != s.warnings.end());
    w.field("bridge", s.bridge);
    if (!s.link_session_id.empty() && (s.kase == Case::kMoveOut || s.kase == Case::kMoveIn)) w.field("link_session_id", s.link_session_id);
    w.key("modules_expected").begin_array();
    for (const std::string& e : s.expected)
      if (serial_ok(e)) w.string(e);
    w.end_array().key("modules_seen").begin_array();
    for (const Seen& m : s.seen) {
      if (m.n < 1 || m.n > kMaxModules || !serial_ok(m.serial)) continue;
      w.begin_object().field("n", m.n).field("serial", m.serial);
      if (synthetic(m.serial)) w.field("synthetic", true);
      w.end_object();
    }
    w.end_array();
    if (s.voltage_delta_mv > 0) w.field("voltage_delta_mv", std::min(s.voltage_delta_mv, 100000));
    w.key("warnings").begin_array();
    for (std::size_t i = 0; i < s.warnings.size() && i < 8; ++i) w.string(name(s.warnings[i]));
    w.end_array();
    if (s.phase == Phase::kClosed) w.field("outcome", name(s.outcome));
    if (!s.reason.empty()) w.field("reason", s.reason.substr(0, 120));
    w.end_object();
    return w.str();
  }

  std::set<std::string> held_;
  bool unsaved_ = false;
  std::map<std::string, GroupView> views_;
  std::map<std::string, std::pair<std::string, std::int64_t>> told_;
  std::deque<std::pair<std::string, std::string>> remembered_;
};

}  // namespace armor::solar::service
