// ARMOR-NODE-SOLAR - a change of the settings of a battery port ordered by the server (solar_port_settings_command): the chemistry of its cells, the nominal voltage of the pack and the cell
// limits. It changes the node's OWN settings, what its panel edits; nothing is ever sent to a battery. Off unless security.remote_port_settings is on.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <string>
#include <string_view>

#include "json.hpp"
#include "solar_config.hpp"

namespace armor::portsettings {

struct Order {
  std::string command_id, device;
};

inline bool is_hex_id(const std::string& id) {
  if (id.size() != 16) return false;
  for (const char c : id) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}

// The kinds of port that read a battery: not an inverter, a raw port or a VE.Direct charger.
inline bool is_battery(config::Kind kind, const std::string& dialect) {
  using config::Kind;
  if (kind == Kind::kVedirect) return dialect != "mppt";
  return kind == Kind::kPylontech || kind == Kind::kAnt || kind == Kind::kDaly || kind == Kind::kJbd || kind == Kind::kJk || kind == Kind::kSeplos || kind == Kind::kPace;
}

// Reads the order and applies it to `s`. Returns nullptr when `payload` is not an order for this node (nothing is answered), else the refusal of the contract: "none" when `s` now holds the
// change and has to be saved; with any other, `s` is not to be saved. `busy`: the node is writing to a battery or updating.
inline const char* apply(std::string_view payload, config::Settings& s, bool busy, Order& order) {
  json::Value in;
  if (payload.size() > 1024 || !json::parse(payload, in) || !in.is_object()) return nullptr;
  if (in.string_or("kind", "") != "solar_port_settings_command" || in.string_or("node_id", "") != s.node_id) return nullptr;
  order.command_id = in.string_or("command_id", "");
  order.device = in.string_or("device", "");
  if (!is_hex_id(order.command_id) || order.device.empty() || order.device.size() > 64) return nullptr;
  for (const char c : order.device) if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return nullptr;
  if (!s.remote_port_settings) return "disabled";
  if (busy) return "busy";
  config::PortConfig* port = nullptr;
  for (config::PortConfig& p : s.ports) {
    config::Kind kind;
    if (p.enabled && p.name == order.device && config::kind_from_text(p.kind, kind) && is_battery(kind, p.dialect)) { port = &p; break; }
  }
  if (port == nullptr) return "unknown_port";
  const std::string chemistry = in.string_or("chemistry", "");
  if (config::chemistry_of(chemistry) == nullptr) return "invalid";
  const json::Value* volts = in.get("nominal_v");
  if (volts == nullptr || !volts->is_number()) return "invalid";
  int nominal = -1;
  for (const int v : config::kNominalVolts) if (volts->number == v) nominal = v;
  if (nominal < 0) return "invalid";
  config::CellLimits limits = chemistry == port->chemistry ? port->limits : config::chemistry_limits(chemistry);
  if (const json::Value* given = in.get("cell_limits"); given != nullptr) {
    if (!given->is_object()) return "invalid";
    for (const char* name : {"low_alarm_mv", "low_warn_mv", "high_warn_mv", "high_alarm_mv"}) if (given->get(name) == nullptr) return "invalid";
    config::Problems problems;
    config::detail::read_limits(*given, limits, "", problems);
    if (!problems.empty()) return "invalid";
  }
  config::Problems order_problems;
  config::detail::check_limits(limits, "", order_problems);
  if (!order_problems.empty()) return "invalid";
  if (chemistry != port->chemistry || nominal != port->nominal_v) port->cells = 0;   // the cells in series are those of the new chemistry and voltage
  port->chemistry = chemistry;
  port->nominal_v = nominal;
  port->limits = limits;
  return "none";
}

inline std::string result_json(const std::string& node, unsigned long long timestamp_ms, const Order& order, std::string_view refusal) {
  const bool accepted = refusal == "none";
  json::Writer w;
  w.begin_object().field("kind", "solar_port_settings_result").field("node_id", node);
  w.key("timestamp_ms").integer(static_cast<long long>(timestamp_ms));
  w.field("command_id", order.command_id).field("device", order.device).field("accepted", accepted).field("refusal", std::string(refusal));
  if (accepted) w.field("restart_needed", true);
  w.end_object();
  return w.str();
}

}  // namespace armor::portsettings
