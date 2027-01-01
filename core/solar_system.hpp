// ARMOR-NODE-SOLAR - the summary of the whole system, and the alerts the node raises on its own (contract: schema solar_system of ARMOR-COMMON, see docs/SOLAR_MESSAGES.md).
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
//   armor/solar/<node>/system     one short JSON message, QoS 0, not retained: the power of the panels, the load, the mean state of charge, their balance and the alerts.
//
// The node keeps the latest reading of each port; a reading older than kStaleMs is not counted (an inverter or a battery that stopped answering does not keep its last numbers in the
// totals): old is more than three polls and more than kStaleMs. The alerts are decided HERE, from the settings of the node (config::SummarySettings, off by default), so that they exist, and show on the LEDs of the ports, when the server is not
// reachable. An alert has a little hysteresis (it is raised at the limit and cleared a margin inside it) so a reading that hovers at the limit does not make the LED and the message flicker.
// Nothing here has run on a board.
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "json.hpp"
#include "pylontech.hpp"
#include "solar_config.hpp"
#include "solar_json.hpp"

namespace armor::solar {

inline std::string system_topic(const std::string& node_id) {
  if (!valid_name(node_id)) return "";
  return "armor/solar/" + node_id + "/system";
}

// An alert the node raised: a word of the contract and the device it is about. `port` is the port the device hangs on (the LED to light).
struct Alert {
  std::string code;       // soc_low, cell_over_voltage, temperature_high, temperature_low, cell_under_voltage, bms_alarm or battery_silent
  std::string device;
  std::size_t port = 0;
};

class SystemSummary {
 public:
  static constexpr std::size_t kMaxPorts = 16;
  static constexpr std::size_t kCanSlot = 12;           // the battery on the CAN bus: a place after every port
  static constexpr std::uint64_t kStaleMs = 60000;      // a reading this old is not counted
  static constexpr std::size_t kMaxAlerts = 16;         // the contract's limit
  // The margins that clear an alert after it was raised.
  static constexpr int kSocMarginPercent = 2;
  static constexpr int kCellMarginMv = 20;
  static constexpr int kTemperatureMarginC = 2;

  void configure(const config::SummarySettings& settings) { settings_ = settings; if (!settings_.alerts) active_.clear(); }
  // The limits of the alerts for the battery of one port (config::alert_limits: the node-wide ones for lithium iron phosphate, the port's own for another chemistry). A port that was
  // never given its own keeps the node-wide ones of configure().
  void set_port_limits(std::size_t port, const config::AlertLimits& limits) { if (port < kMaxPorts) { own_[port] = limits; has_own_[port] = true; } }
  // How often the port is polled: a reading is old only after three polls, and never before kStaleMs.
  void set_port_poll(std::size_t port, int poll_s) {
    if (port >= kMaxPorts) return;
    const std::uint64_t three = poll_s > 0 ? static_cast<std::uint64_t>(poll_s) * 3000ULL : 0;
    stale_ms_[port] = three > kStaleMs ? three : kStaleMs;
  }
  // The codes the contract of the message (ARMOR-COMMON, solar_system) has a word for. The others light the LEDs of the node and are not sent.
  static bool in_contract(const std::string& code) { return code == "soc_low" || code == "cell_over_voltage" || code == "temperature_high" || code == "temperature_low"; }
  const config::SummarySettings& settings() const { return settings_; }

  // An inverter answered: the power of its panels and the power it gives to the house, in watts.
  void note_inverter(std::size_t port, const std::string& device, double pv_w, double out_w, std::uint64_t now_ms) {
    if (port >= kMaxPorts) return;
    Slot& s = slots_[port];
    s = Slot{};
    s.kind = Kind::kInverter;
    s.device = device;
    s.pv_w = pv_w;
    s.out_w = out_w;
    s.at_ms = now_ms;
    s.valid = true;
  }
  // A battery stack answered (a stack with no module present is "answered, but empty": it does not count as a battery).
  void note_battery(std::size_t port, const std::string& device, const std::vector<pylontech::Module>& modules, std::uint64_t now_ms) {
    if (port >= kMaxPorts) return;
    Slot& s = slots_[port];
    const bool had = s.had_modules && s.device == device;
    s = Slot{};
    s.had_modules = had || !modules.empty();
    s.kind = Kind::kBattery;
    s.device = device;
    s.stack = pylontech::summarise(modules);
    if (s.stack.modules > 0) s.had_modules = true;
    // what the stack weighs in the state of charge of the system: its full capacity, when the stack has one (see pylontech::summarise)
    s.weight_ah = s.stack.full_capacity_ah > 0 ? s.stack.full_capacity_ah : 0;
    s.at_ms = now_ms;
    s.valid = true;
  }
  // A port that was switched off or lost: its last reading goes.
  void forget(std::size_t port) { if (port < kMaxPorts) slots_[port] = Slot{}; }

  struct Totals {
    int inverters = 0, batteries = 0;
    double pv_w = 0, load_w = 0, soc_percent = 0;
    bool has_soc = false;
  };
  Totals totals(std::uint64_t now_ms) const {
    Totals t;
    // The state of charge of the system is weighted by capacity, so a stack of one battery does not weigh as much as a stack of six. With several stacks and one that does not
    // say its capacity there is no honest figure, and none is given.
    double weighted = 0, weight = 0, only = 0;
    int soc_count = 0;
    bool unknown_capacity = false;
    for (std::size_t port = 0; port < kMaxPorts; ++port) {
      const Slot& s = slots_[port];
      if (!fresh(port, now_ms)) continue;
      if (s.kind == Kind::kInverter) { ++t.inverters; t.pv_w += s.pv_w; t.load_w += s.out_w; }
      else if (s.stack.modules > 0) {
        ++t.batteries;
        if (s.stack.soc_percent >= 0) {
          ++soc_count;
          only = s.stack.soc_percent;
          if (s.weight_ah > 0) { weighted += s.stack.soc_percent * s.weight_ah; weight += s.weight_ah; }
          else unknown_capacity = true;
        }
      }
    }
    if (soc_count == 1) { t.soc_percent = only; t.has_soc = true; }
    else if (soc_count > 1 && !unknown_capacity) { t.soc_percent = weighted / weight; t.has_soc = true; }
    return t;
  }

  // Decides the alerts at `now_ms` from the latest readings and the settings, and remembers which ones are on (for the hysteresis). Empty while the alerts are off.
  std::vector<Alert> evaluate(std::uint64_t now_ms) {
    std::vector<Alert> out;
    if (!settings_.alerts) { active_.clear(); return out; }
    std::vector<std::string> still;
    for (std::size_t port = 0; port < kMaxPorts; ++port) {
      const Slot& s = slots_[port];
      if (!s.valid || s.kind != Kind::kBattery || !valid_name(s.device)) continue;
      // A battery that stopped answering (a protection of its BMS, a cable) keeps the alerts it had: nothing says they ended. It raises one of its own.
      if (!fresh(port, now_ms) || s.stack.modules <= 0) {
        if (!s.had_modules) continue;
        for (const char* code : kCodes) {
          const std::string key = std::string(code) + "/" + s.device;
          if (std::find(active_.begin(), active_.end(), key) == active_.end()) continue;
          still.push_back(key);
          if (out.size() < kMaxAlerts) out.push_back(Alert{code, s.device, port});
        }
        if (out.size() < kMaxAlerts) out.push_back(Alert{"battery_silent", s.device, port});
        continue;
      }
      const pylontech::Stack& k = s.stack;
      const int cell_mv = static_cast<int>(k.cell_high_v * 1000.0 + 0.5);   // whole millivolts, so a limit is compared with no rounding doubt
      const auto decide = [&](const char* code, bool breach, bool inside_margin) {
        const std::string key = std::string(code) + "/" + s.device;
        const bool was = std::find(active_.begin(), active_.end(), key) != active_.end();
        if (breach || (was && !inside_margin)) {
          still.push_back(key);
          if (out.size() < kMaxAlerts) out.push_back(Alert{code, s.device, port});
        }
      };
      if (k.soc_percent >= 0) decide("soc_low", k.soc_percent <= settings_.soc_low_percent, k.soc_percent >= settings_.soc_low_percent + kSocMarginPercent);
      const config::AlertLimits l = has_own_[port] ? own_[port] : config::AlertLimits{settings_.cell_over_mv, settings_.temperature_high_c, settings_.temperature_low_c};
      const int low_mv = static_cast<int>(k.cell_low_v * 1000.0 + 0.5);
      if (k.cell_low_v > 0) decide("cell_under_voltage", low_mv <= l.cell_under_mv, low_mv >= l.cell_under_mv + kCellMarginMv);
      decide("bms_alarm", k.alarm || k.protecting, !(k.alarm || k.protecting));
      if (k.cell_high_v > 0) decide("cell_over_voltage", cell_mv >= l.cell_over_mv, cell_mv <= l.cell_over_mv - kCellMarginMv);
      if (!k.has_temperature) continue;
      decide("temperature_high", k.temperature_max_c >= l.temperature_high_c, k.temperature_max_c <= l.temperature_high_c - kTemperatureMarginC);
      decide("temperature_low", k.temperature_min_c <= l.temperature_low_c, k.temperature_min_c >= l.temperature_low_c + kTemperatureMarginC);
    }
    active_ = std::move(still);
    return out;
  }

  // The message. `wall_ms` is the node's clock (or the time since it started while the clock is not set); `alerts` is what evaluate() just returned.
  std::string json(const std::string& node_id, std::uint64_t wall_ms, std::uint64_t now_ms, const std::vector<Alert>& alerts) const {
    const Totals t = totals(now_ms);
    json::Writer w;
    w.begin_object().field("kind", "system").field("node_id", node_id).key("timestamp_ms").integer(static_cast<long long>(wall_ms));
    w.field("inverters", t.inverters).field("batteries", t.batteries);
    if (t.inverters > 0) {
      const double pv = clamp(t.pv_w, 0, 1000000), load = clamp(t.load_w, 0, 1000000);
      w.key("pv_w").number(pv, 0).key("load_w").number(load, 0).key("balance_w").number(clamp(pv - load, -1000000, 1000000), 0);
    }
    if (t.has_soc) w.key("soc_percent").number(clamp(t.soc_percent, 0, 100), 1);
    w.key("alerts").begin_array();
    for (const Alert& a : alerts) if (in_contract(a.code)) w.begin_object().field("code", a.code).field("device", a.device).end_object();
    w.end_array();
    w.end_object();
    return w.str();
  }

  // Whether the message is due, and the mark that it went out. The first one waits for the first full round, so it is not sent empty.
  bool due(std::uint64_t now_ms) const {
    if (!settings_.publish) return false;
    return now_ms >= next_ms_ && (any_fresh(now_ms) || !active_.empty());   // a battery that went silent with an alert is still told
  }
  void mark_sent(std::uint64_t now_ms) { next_ms_ = now_ms + static_cast<std::uint64_t>(settings_.every_s) * 1000ULL; }

 private:
  enum class Kind { kNone, kInverter, kBattery };
  struct Slot {
    Kind kind = Kind::kNone;
    bool valid = false;
    std::string device;
    double pv_w = 0, out_w = 0;
    pylontech::Stack stack;
    double weight_ah = 0;   // 0: the capacity is not known
    std::uint64_t at_ms = 0;
    bool had_modules = false;   // it has reported batteries at least once since the port was set up
  };
  static constexpr const char* kCodes[] = {"soc_low", "cell_over_voltage", "temperature_high", "temperature_low", "cell_under_voltage", "bms_alarm"};
  static double clamp(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
  bool fresh(std::size_t port, std::uint64_t now_ms) const {
    const Slot& s = slots_[port];
    return s.valid && now_ms >= s.at_ms && now_ms - s.at_ms <= (stale_ms_[port] != 0 ? stale_ms_[port] : kStaleMs);
  }
  bool any_fresh(std::uint64_t now_ms) const {
    for (std::size_t port = 0; port < kMaxPorts; ++port) if (fresh(port, now_ms)) return true;
    return false;
  }

  config::SummarySettings settings_;
  std::array<config::AlertLimits, kMaxPorts> own_{};
  std::array<bool, kMaxPorts> has_own_{};
  std::array<std::uint64_t, kMaxPorts> stale_ms_{};   // 0: kStaleMs
  std::array<Slot, kMaxPorts> slots_;
  std::vector<std::string> active_;
  std::uint64_t next_ms_ = 0;
};

}  // namespace armor::solar
