// ARMOR-NODE-SOLAR - the messages a gateway node publishes for an inverter and for a battery stack (contract version 0, see docs/SOLAR_MESSAGES.md).
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
//   armor/solar/<node>/<device>/state     one message per device, every few seconds and on a change; JSON, no retained flag.
//   kind "inverter": the readings of one inverter (mode, grid, output, battery side, PV, warnings).
//   kind "battery":  the readings of one battery stack (state of charge, voltage, current, temperatures, cell range, modules).
// `node_id` and `device` are lowercase letters, digits, - and _ (the same rule as everywhere in A.R.M.O.R.); `timestamp_ms` is the node's clock.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "json.hpp"
#include "pylontech.hpp"
#include "pylontech_hardware.hpp"
#include "voltronic.hpp"

namespace armor::solar {

inline bool valid_name(const std::string& text) {
  if (text.empty() || text.size() > 32) return false;
  if (text.front() == '-' || text.front() == '_') return false;
  for (char c : text) if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
  return true;
}

inline std::string topic(const std::string& node_id, const std::string& device) {
  if (!valid_name(node_id) || !valid_name(device)) return "";
  return "armor/solar/" + node_id + "/" + device + "/state";
}

// An inverter's message. `mode` is the letter of QMOD (0 when unknown), `warnings` the names of QPIWS's active flags.
// What an inverter may add to its message: a second PV input, and the units of a parallel system.
struct InverterExtras {
  const char* reported_mode = nullptr;   // the finer mode the inverter says, or nullptr
  bool has_pv2 = false;
  voltronic::Pv2 pv2;
  std::vector<voltronic::ParallelUnit> units;
  std::string serial, firmware;        // QID and QVFW, once the inverter has said them
  bool has_ratings = false;            // QPIRI: what the unit is rated for and how it is set
  voltronic::Ratings ratings;
  bool has_energy = false;             // QET: the energy the panels have made in all, in Wh
  double energy_total_wh = 0;
  bool warnings_unknown = false;       // the dialect cannot ask for the warnings (REVO): an empty list means "unknown", and the message says so
  std::string manufacturer;            // who made it, "" when not known
  bool manufacturer_deduced = false;
  const voltronic::Extended* extended = nullptr;   // the energy counters, the flags, the defaults, the current lists and what the unit says of its battery
  int grid_idle_w = 30;                // the port's `grid_idle_w`: a grid power within this many watts either way is told as idle (grid_direction)
};

// The default of the port setting `grid_idle_w` (core/solar_config.hpp): a few tens of watts, so the meter's own noise around zero is not told as taking or feeding.
constexpr int kGridIdleDefaultW = 30;

// Which way the power flows at the grid, from the grid power the inverter reports (positive while taking from the grid): "idle" within `idle_w` watts either way (a negative
// threshold counts as 0), "import" above it, "export" below minus it.
inline const char* grid_direction(double grid_w, int idle_w) {
  const double band = idle_w > 0 ? static_cast<double>(idle_w) : 0.0;
  if (grid_w > band) return "import";
  if (grid_w < -band) return "export";
  return "idle";
}

// The maker and how it is known; nothing at all when it is not known.
inline void write_maker(json::Writer& w, const std::string& maker, bool deduced, bool configured = false) {
  if (maker.empty() || maker.size() > 32) return;
  w.field("manufacturer", maker).field("manufacturer_source", configured ? "configured" : deduced ? "deduced" : "reported");
}
// A number only when it is one the contract takes: one beyond it would make the server refuse the whole message.
inline void write_within(json::Writer& w, const char* name, double value, double low, double high, int decimals) {
  if (pylontech::within(value, low, high)) w.key(name).number(value, decimals);
}

// What the inverter counts and says of itself (read only): each part is left out until the unit has answered it.
inline void write_extended(json::Writer& w, const voltronic::Extended& x) {
  bool any_energy = false;
  for (const double v : x.energy_wh) if (v >= 0) any_energy = true;
  if (any_energy) {
    w.key("energy").begin_object();
    if (!x.day.empty()) w.field("day", x.day);
    for (std::size_t i = 0; i < x.energy_wh.size(); ++i) if (x.energy_wh[i] >= 0) write_within(w, voltronic::kEnergyNames[i], x.energy_wh[i], 0, 1e12, 0);
    w.end_object();
  }
  if (!x.model_name.empty()) w.field("model_name", x.model_name);
  if (x.has_flags) {
    w.key("options_on").begin_array();
    for (const char* name : x.on) w.string(name);
    w.end_array();
    w.key("options_off").begin_array();
    for (const char* name : x.off) w.string(name);
    w.end_array();
  }
  if (x.has_defaults) {
    const voltronic::Ratings& r = x.defaults;
    w.key("defaults").begin_object();
    write_within(w, "out_rating_v", r.out_rating_v, 0, 600, 1); write_within(w, "out_rating_hz", r.out_rating_hz, 0, 100, 1);
    write_within(w, "battery_recharge_v", r.battery_recharge_v, 0, 600, 1); write_within(w, "battery_under_v", r.battery_under_v, 0, 600, 1);
    write_within(w, "battery_bulk_v", r.battery_bulk_v, 0, 600, 1); write_within(w, "battery_float_v", r.battery_float_v, 0, 600, 1);
    write_within(w, "max_charge_a", r.max_charge_a, 0, 2000, 0); write_within(w, "max_ac_charge_a", r.max_ac_charge_a, 0, 2000, 0);
    if (*voltronic::battery_type_name(r.battery_type) != 0) w.field("battery_type", voltronic::battery_type_name(r.battery_type));
    if (*voltronic::input_range_name(r.input_range) != 0) w.field("input_range", voltronic::input_range_name(r.input_range));
    if (*voltronic::output_priority_name(r.output_priority) != 0) w.field("output_priority", voltronic::output_priority_name(r.output_priority));
    if (*voltronic::charger_priority_name(r.charger_priority) != 0) w.field("charger_priority", voltronic::charger_priority_name(r.charger_priority));
    w.end_object();
  }
  const auto list = [&w](const char* name, const std::vector<int>& values) {
    if (values.empty()) return;
    w.key(name).begin_array();
    for (const int v : values) w.integer(v);
    w.end_array();
  };
  list("charge_current_options_a", x.charge_options);
  list("ac_charge_current_options_a", x.ac_charge_options);
  if (x.has_bms) {
    const voltronic::Bms& b = x.bms;
    w.key("bms").begin_object().field("connected", b.connected);
    if (b.connected) {   // with no battery on the line the rest of the answer means nothing
      w.field("soc_percent", b.soc_percent).field("force_charge", b.force_charge).field("stop_discharge", b.stop_discharge).field("stop_charge", b.stop_charge);
      write_within(w, "bulk_v", b.bulk_v, 0, 600, 1); write_within(w, "float_v", b.float_v, 0, 600, 1); write_within(w, "cutoff_v", b.cutoff_v, 0, 600, 1);
      write_within(w, "max_charge_a", b.max_charge_a, 0, 2000, 0); write_within(w, "max_discharge_a", b.max_discharge_a, 0, 2000, 0);
    }
    w.end_object();
  }
}

inline std::string inverter_json(const std::string& node_id, const std::string& device, std::uint64_t timestamp_ms, char mode, const voltronic::Status& s,
                                 const std::vector<std::string>& warnings, const InverterExtras* extras = nullptr) {
  const bool pv2 = extras != nullptr && extras->has_pv2;
  json::Writer w;
  w.begin_object().field("kind", "inverter").field("node_id", node_id).field("device", device).key("timestamp_ms").integer(static_cast<long long>(timestamp_ms));
  w.field("mode", mode == 0 ? "unknown" : voltronic::mode_name(mode));
  if (extras != nullptr && extras->reported_mode != nullptr) w.field("reported_mode", extras->reported_mode);
  if (s.out_a >= 0 && s.out_a <= 2000) w.key("out_a").number(s.out_a, 1);
  w.key("grid_v").number(s.grid_v, 1).key("grid_hz").number(s.grid_hz, 1).key("out_v").number(s.out_v, 1).key("out_hz").number(s.out_hz, 1);
  w.key("out_va").number(s.out_va, 0).key("out_w").number(s.out_w, 0).key("load_percent").number(s.load_percent, 0);
  w.key("battery_v").number(s.battery_v, 2).key("battery_a").number(s.battery_a(), 1).key("battery_percent").number(s.battery_percent, 0);
  if (s.bus_v > 0 && s.bus_v <= 1500) w.key("bus_v").number(s.bus_v, 1);   // when the dialect says it
  if (s.three_inputs) {   // PI00/PI16: three inputs apart in one answer; pv_w is their sum, pv_* the first
    const auto amps = [](double watts, double volts) { return volts > 1.0 ? voltronic::hold(watts / volts, 0, 500) : 0.0; };
    w.key("pv_v").number(voltronic::hold(s.input_v[0], 0, 1500), 1).key("pv_a").number(amps(s.input_w[0], s.input_v[0]), 1).key("pv_w").number(s.pv_w, 0).key("heatsink_c").number(s.heatsink_c, 0);
  } else {
    w.key("pv_v").number(s.pv_v, 1).key("pv_a").number(s.pv_a, 1).key("pv_w").number(pv2 ? s.pv_w + extras->pv2.power_w : s.pv_w, 0).key("heatsink_c").number(s.heatsink_c, 0);
  }
  w.field("ac_charging", s.ac_charging).field("pv_charging", s.scc_charging).field("load_on", s.load_on);
  w.key("warnings").begin_array();
  for (const std::string& name : warnings) w.string(name);
  w.end_array();
  if (extras != nullptr && extras->warnings_unknown) w.field("warnings_known", false);
  if (!s.clamped.empty()) {
    w.key("clamped").begin_array();
    for (const std::string& name : s.clamped) w.string(name);
    w.end_array();
  }
  if (s.three_inputs) {
    const auto amps = [](double watts, double volts) { return volts > 1.0 ? voltronic::hold(watts / volts, 0, 500) : 0.0; };
    for (int i = 1; i < 3; ++i) {
      if (i == 2 && s.input_v[2] <= 0 && s.input_w[2] <= 0) break;   // a unit with two inputs has no third one to tell
      const std::string n = i == 1 ? "pv2_" : "pv3_";
      w.key(n + "v").number(voltronic::hold(s.input_v[i], 0, 1500), 1).key(n + "a").number(amps(s.input_w[i], s.input_v[i]), 1).key(n + "w").number(voltronic::hold(s.input_w[i], 0, 100000), 0);
    }
  } else if (pv2) {
    w.key("pv2_v").number(extras->pv2.voltage_v, 1).key("pv2_a").number(extras->pv2.current_a, 1).key("pv2_w").number(extras->pv2.power_w, 0);
  }
  // what the equipment measures of the grid and of its battery, only when it says it (never worked out here)
  write_within(w, "grid_a", s.grid_a, 0, 2000, 1);
  if (s.has_grid_w && pylontech::within(s.grid_w, -1000000, 1000000)) {   // the direction goes only with the power it is told from
    w.key("grid_w").number(s.grid_w, 0);
    w.field("grid_direction", grid_direction(s.grid_w, extras != nullptr ? extras->grid_idle_w : kGridIdleDefaultW));
  } else if (s.grid_flow >= 0 && s.grid_flow <= 2) {   // a unit that says the direction and not the power (PI18)
    w.field("grid_direction", s.grid_flow == 1 ? "import" : s.grid_flow == 2 ? "export" : "idle");
  }
  if (s.pv_today_wh >= 0 && s.pv_today_wh <= 1e12) w.key("energy").begin_object().key("pv_today_wh").number(s.pv_today_wh, 0).end_object();
  if (s.phases > 0) {
    w.key("phases").begin_array();
    for (int i = 0; i < s.phases && i < 3; ++i) {
      w.begin_object().field("n", i + 1);
      write_within(w, "voltage_v", s.phase[i].v, 0, 1000, 1);
      write_within(w, "current_a", s.phase[i].a, 0, 2000, 1);
      write_within(w, "va", s.phase[i].va, 0, 1000000, 0);
      w.end_object();
    }
    w.end_array();
  }
  if (s.has_battery_w) write_within(w, "battery_w", s.battery_w, -1000000, 1000000, 0);
  if (s.pv_a_calculated) w.field("pv_a_source", "calculated");
  if (!s.not_reported.empty()) {
    w.key("not_reported").begin_array();
    int named = 0;
    for (const char* name : s.not_reported) if (named++ < 16) w.string(name);
    w.end_array();
  }
  if (extras != nullptr && !extras->units.empty()) {
    const voltronic::ParallelUnit& first = extras->units.front();   // the totals are those of the whole system, whichever unit says them
    w.key("total_out_w").number(first.total_out_w, 0).key("total_out_va").number(first.total_out_va, 0).key("total_load_percent").number(first.total_load_percent, 0)
        .key("total_charging_a").number(first.total_charging_a, 0);
    w.key("units").begin_array();
    for (const voltronic::ParallelUnit& u : extras->units) {
      w.begin_object().field("unit", u.number).field("serial", u.serial).field("mode", voltronic::mode_name(u.mode)).field("fault_code", u.fault);
      w.key("grid_v").number(u.grid_v, 1).key("out_v").number(u.out_v, 1).key("out_va").number(u.out_va, 0).key("out_w").number(u.out_w, 0).key("load_percent").number(u.load_percent, 0);
      w.key("battery_v").number(u.battery_v, 1).key("battery_percent").number(u.battery_percent, 0).key("pv_v").number(u.pv_v, 1).key("charging_a").number(u.charging_a, 0).end_object();
    }
    w.end_array();
  }
  if (extras != nullptr) {
    write_maker(w, extras->manufacturer, extras->manufacturer_deduced);
    if (!extras->serial.empty()) w.field("serial", extras->serial);
    if (!extras->firmware.empty()) w.field("firmware", extras->firmware);
    if (extras->has_energy) write_within(w, "pv_energy_total_wh", extras->energy_total_wh, 0, 1e12, 0);
    if (extras->extended != nullptr) write_extended(w, *extras->extended);
    if (extras->has_ratings) {
      const voltronic::Ratings& r = extras->ratings;
      w.key("ratings").begin_object();
      write_within(w, "grid_rating_v", r.grid_rating_v, 0, 600, 1); write_within(w, "out_rating_v", r.out_rating_v, 0, 600, 1); write_within(w, "out_rating_hz", r.out_rating_hz, 0, 100, 1);
      write_within(w, "out_rating_va", r.out_rating_va, 0, 1000000, 0); write_within(w, "out_rating_w", r.out_rating_w, 0, 1000000, 0);
      write_within(w, "battery_rating_v", r.battery_rating_v, 0, 600, 1); write_within(w, "battery_recharge_v", r.battery_recharge_v, 0, 600, 1); write_within(w, "battery_under_v", r.battery_under_v, 0, 600, 1);
      write_within(w, "battery_bulk_v", r.battery_bulk_v, 0, 600, 1); write_within(w, "battery_float_v", r.battery_float_v, 0, 600, 1);
      write_within(w, "max_charge_a", r.max_charge_a, 0, 2000, 0); write_within(w, "max_ac_charge_a", r.max_ac_charge_a, 0, 2000, 0);
      if (*voltronic::battery_type_name(r.battery_type) != 0) w.field("battery_type", voltronic::battery_type_name(r.battery_type));
      if (*voltronic::input_range_name(r.input_range) != 0) w.field("input_range", voltronic::input_range_name(r.input_range));
      if (*voltronic::output_priority_name(r.output_priority) != 0) w.field("output_priority", voltronic::output_priority_name(r.output_priority));
      if (*voltronic::charger_priority_name(r.charger_priority) != 0) w.field("charger_priority", voltronic::charger_priority_name(r.charger_priority));
      w.end_object();
    }
  }
  w.end_object();
  return w.str();
}

// The number of the last battery that is there (0: none).
inline int last_present(const std::vector<pylontech::Module>& modules) {
  int last = 0;
  for (const pylontech::Module& m : modules) if (m.present && m.number > last) last = m.number;
  return last;
}

// What the battery says is not well: each state column that is not normal and each cell's own, with the console's word, and the cells it does not read.
inline void write_flags(json::Writer& w, const pylontech::Module& m) {
  struct Column { const char* name; const std::string* word; };
  const Column columns[] = {{"base", &m.base_state}, {"voltage", &m.voltage_state}, {"current", &m.current_state}, {"temperature", &m.temperature_state},
                            {"cell_voltage", &m.cell_voltage_state}, {"cell_temperature", &m.cell_temperature_state}, {"mosfet_temperature", &m.mosfet_temperature_state},
                            {"system", &m.system_alarm_state}};
  int written = 0;
  const auto one = [&](const char* column, const std::string& word, int cell) {
    if (word.empty() || word.size() > 16 || written >= 48) return;
    if (written++ == 0) w.key("flags").begin_array();
    w.begin_object().field("column", column).field("word", word);
    if (cell >= 0 && cell <= 31) w.field("cell", cell);
    w.end_object();
  };
  for (const Column& c : columns)
    if (c.name[0] == 'b' ? pylontech::base_word_matters(*c.word) : pylontech::state_word_matters(*c.word)) one(c.name, *c.word, -1);
  one("system", m.fault_code, -1);   // the battery's own code for its fault, when its sheet was read
  for (const pylontech::CellFlag& f : m.cell_flags) one(f.column, f.word, f.cell);
  if (written > 0) w.end_array();
  if (!m.cells_unread.empty()) {
    w.key("cells_unread").begin_array();
    for (const int cell : m.cells_unread) if (cell >= 0 && cell <= 31) w.integer(cell);
    w.end_array();
  }
  if (m.balancing >= 0) {   // only when the battery says which: an empty list is "none", a missing key is "does not say"
    w.key("cells_balancing").begin_array();
    for (const int cell : m.cells_balancing) if (cell >= 0 && cell <= 31) w.integer(cell);
    w.end_array();
  }
}

// What the shared rules of ARMOR-COMMON tell of a module's hardware from its model and serial number (core/pylontech_hardware.hpp, generated). Only for a model the rules know.
inline void write_hardware(json::Writer& w, const pylontech::Module& m) {
  const hardware::Hardware h = hardware::identify(m.model, m.plate.serial);
  if (!h.known) return;
  w.key("hardware").begin_object().field("source", "deduced_serial");
  if (h.year != 0) w.field("year", h.year);
  if (h.plant != 0) w.field("plant", std::string(1, h.plant));
  if (!h.revision.empty()) w.field("revision", h.revision);
  if (!h.board.empty() && h.board.size() <= 32) w.field("board", h.board);
  if (h.cells_series > 0) w.field("cells_series", h.cells_series);
  if (!h.family.empty()) w.field("family", h.family);
  if (h.part.size() >= 4 && h.part.size() <= 20) w.field("part", h.part);
  w.end_object();
}

// Every temperature sensor of a module with what it measures, its own lowest and highest temperature, and the charge of every cell.
inline void write_temperatures(json::Writer& w, const pylontech::Module& m) {
  if (m.has_temperature_range && m.has_temperature) {
    write_within(w, "temperature_low_c", m.temperature_low_c, -50, 200, 1);
    write_within(w, "temperature_high_c", m.temperature_high_c, -50, 200, 1);
  }
  const std::vector<pylontech::TempSensor> sensors = pylontech::sensors_of(m);
  int written = 0;
  for (const pylontech::TempSensor& t : sensors) {
    if (!(t.c >= -50 && t.c <= 200)) continue;
    if (written++ == 0) w.key("temperature_sensors").begin_array();
    w.begin_object().field("kind", t.kind);
    if (!t.label.empty() && t.label.size() <= 12) w.field("label", t.label.view());
    w.key("c").number(t.c, 1);
    if (!t.state.empty() && t.state.size() <= 16) w.field("state", t.state.view());
    w.end_object();
  }
  if (written > 0) w.end_array();
  if (!m.cells_coulomb.empty() && m.cells_coulomb.size() <= 32) {
    w.key("cells_coulomb_percent").begin_array();
    for (const std::uint8_t percent : m.cells_coulomb) w.integer(percent > 100 ? 100 : percent);
    w.end_array();
  }
}

// What the shared rules say is wrong with the mix of the modules that are there (the first one is the master).
inline void write_mix(json::Writer& w, const std::vector<pylontech::Module>& modules) {
  std::vector<hardware::Hardware> found;
  for (const pylontech::Module& m : modules) if (m.present) found.push_back(hardware::identify(m.model, m.plate.serial));
  const std::vector<std::string> notes = hardware::mix_notes(found);
  if (notes.empty()) return;
  w.key("mix_notes").begin_array();
  for (const std::string& note : notes) w.string(note);
  w.end_array();
}

// A battery stack's message from the console's table. The console lists sixteen places whatever is connected: the empty ones after the last battery are not sent. An empty place
// between two batteries is, and so is one up to `keep_up_to` (a battery seen before that is not there now).
inline void write_system(json::Writer& w, const pylontech::SystemSheet& s) {
  w.key("bms_system").begin_object();
  if (s.modules_total >= 0) w.field("modules_total", s.modules_total);
  if (s.modules_present >= 0) w.field("modules_present", s.modules_present);
  if (s.modules_sleep >= 0) w.field("modules_sleep", s.modules_sleep);
  if (s.soc_percent >= 0) w.field("soc_percent", s.soc_percent);
  if (s.health_percent >= 0) w.field("health_percent", s.health_percent);
  if (s.remaining_ah >= 0) w.key("remaining_ah").number(s.remaining_ah, 2);
  if (s.full_capacity_ah >= 0) w.key("full_capacity_ah").number(s.full_capacity_ah, 2);
  if (s.charge_voltage_v >= 0) w.key("charge_voltage_v").number(s.charge_voltage_v, 2);
  if (s.discharge_voltage_v >= 0) w.key("discharge_voltage_v").number(s.discharge_voltage_v, 2);
  if (s.charge_current_a >= 0) w.key("charge_current_a").number(s.charge_current_a, 1);
  if (s.discharge_current_a >= 0) w.key("discharge_current_a").number(s.discharge_current_a, 1);
  if (s.charge_allowed >= 0) w.field("charge_allowed", s.charge_allowed == 1);
  if (s.discharge_allowed >= 0) w.field("discharge_allowed", s.discharge_allowed == 1);
  if (s.force_charge >= 0) w.field("force_charge", s.force_charge == 1);
  w.end_object();
}

// The chemistry of a battery port as its settings say it, with the cell voltages it warns and alarms at (in millivolts).
struct BatteryChemistry {
  std::string chemistry = "lfp";
  int nominal_v = 0;
  int low_alarm_mv = 0, low_warn_mv = 0, high_warn_mv = 0, high_alarm_mv = 0;
};
// Told only when it is not what every screen takes for granted (LFP with no nominal voltage set), so a node with the usual settings sends what it always sent.
inline void write_chemistry(json::Writer& w, const BatteryChemistry& c) {
  const bool known = c.chemistry == "lfp" || c.chemistry == "lto" || c.chemistry == "li-ion";
  const bool nominal = c.nominal_v == 12 || c.nominal_v == 24 || c.nominal_v == 48;
  if (!known || (c.chemistry == "lfp" && !nominal)) return;
  w.field("chemistry", c.chemistry);
  if (nominal) w.field("nominal_v", c.nominal_v);
  const auto volts = [](int mv) { return mv > 0 && mv <= 10000; };
  if (volts(c.low_alarm_mv) && volts(c.low_warn_mv) && volts(c.high_warn_mv) && volts(c.high_alarm_mv))
    w.key("cell_limits").begin_object().key("low_alarm_v").number(c.low_alarm_mv / 1000.0, 3).key("low_warn_v").number(c.low_warn_mv / 1000.0, 3)
        .key("high_warn_v").number(c.high_warn_mv / 1000.0, 3).key("high_alarm_v").number(c.high_alarm_mv / 1000.0, 3).end_object();
}

inline std::string battery_json(const std::string& node_id, const std::string& device, std::uint64_t timestamp_ms, const std::vector<pylontech::Module>& read, int keep_up_to = 0,
                                const pylontech::SystemSheet* system = nullptr, int console_port = 0, const BatteryChemistry* chemistry = nullptr) {
  std::vector<pylontech::Module> modules = read;   // whatever protocol they came by: no figure beyond the contract goes out
  for (pylontech::Module& m : modules) pylontech::keep_plausible(m);
  const pylontech::Stack s = pylontech::summarise(modules);
  json::Writer w;
  w.begin_object().field("kind", "battery").field("node_id", node_id).field("device", device).key("timestamp_ms").integer(static_cast<long long>(timestamp_ms));
  w.field("modules", s.modules);
  if (chemistry != nullptr) write_chemistry(w, *chemistry);
  if (s.modules > 0 && !s.model.empty()) w.field("model", s.model);
  if (s.modules > 0) {
    write_maker(w, s.manufacturer, s.manufacturer_deduced, s.manufacturer_configured);
    if (!s.state.empty()) w.field("state", s.state);
    if (s.has_voltage) w.key("voltage_v").number(s.voltage_v, 2);
    if (s.has_current) write_within(w, "current_a", s.current_a, -16000, 16000, 2);
    // a value the equipment does not give is left out: a zero would read as a measurement
    if (s.has_temperature) w.key("temperature_min_c").number(s.temperature_min_c, 1).key("temperature_max_c").number(s.temperature_max_c, 1);
    if (s.cell_high_v > 0) w.key("cell_min_v").number(s.cell_low_v, 3).key("cell_max_v").number(s.cell_high_v, 3);
    if (s.soc_percent >= 0) w.field("soc_percent", s.soc_percent);   // left out when unknown: the contract has no nulls
    w.field("alarm", s.alarm);
    if (s.capacity_ah >= 0) w.key("capacity_ah").number(s.capacity_ah, 2);
    if (s.full_capacity_ah >= 0) w.key("full_capacity_ah").number(s.full_capacity_ah, 2);
    if (s.energy_kwh >= 0) w.key("energy_kwh").number(s.energy_kwh, 2);
    if (s.cycles >= 0) w.field("cycles", s.cycles);
    if (s.health_percent >= 0) w.field("health_percent", s.health_percent);
    if (s.has_power) w.key("power_w").number(s.power_w, 1);
    if (s.balancing >= 0) w.field("balancing", s.balancing);
    if (s.charge_mos >= 0) { w.field("protecting", s.protecting); w.field("charge_mos", s.charge_mos); }
    if (s.discharge_mos >= 0) w.field("discharge_mos", s.discharge_mos);
    if (system != nullptr && system->valid) write_system(w, *system);
    write_mix(w, modules);
  }
  int absent = 0;   // modules that stopped answering and were counted out (core/module_absence.hpp): told, unless the owner forgot them
  for (const pylontech::Module& m : modules) if (m.absent && !m.forgotten && !m.present) ++absent;
  if (absent > 0) w.field("modules_absent", absent);
  w.key("stack").begin_array();
  const int last = last_present(modules) > keep_up_to ? last_present(modules) : keep_up_to;
  for (const pylontech::Module& m : modules) {
    if (m.forgotten) continue;
    if (!m.present && m.number > last && !m.absent) continue;
    w.begin_object().field("n", m.number).field("present", m.present);
    if (m.absent && !m.present) w.field("absent", true);
    if (m.present) {
      if (!m.model.empty()) w.field("model", m.model);
      write_maker(w, m.manufacturer, m.manufacturer_deduced, m.manufacturer_configured);
      if (console_port >= 1 && console_port <= 10) w.field("console_port", console_port);   // the port a battery command for this module goes to
      if (m.has_voltage) w.key("voltage_v").number(m.voltage_v, 3);
      if (m.has_current) w.key("current_a").number(m.current_a, 3);
      if (m.has_temperature) w.key("temperature_c").number(m.temperature_c, 1);
      if (m.soc_percent >= 0) w.field("soc_percent", m.soc_percent);
      if (!m.base_state.empty()) w.field("state", m.base_state);
      if (m.capacity_ah >= 0) w.key("capacity_ah").number(m.capacity_ah, 2);
      if (m.full_capacity_ah >= 0) w.key("full_capacity_ah").number(m.full_capacity_ah, 2);
      if (m.cycles >= 0) w.field("cycles", m.cycles);
      if (m.health_percent >= 0) w.field("health_percent", m.health_percent);
      if (m.cell_count >= 0) w.field("cell_count", m.cell_count);
      if (!m.board_version.empty()) w.field("board_version", m.board_version);
      if (!m.main_soft_version.empty()) w.field("main_soft_version", m.main_soft_version);
      if (!m.soft_version.empty()) w.field("soft_version", m.soft_version);
      if (m.plate.chip != nullptr) w.field("chip", m.plate.chip);
      // the serial number is private: this message is never retained, and only signed-in people are shown it
      if (!m.plate.serial.empty()) w.field("serial", m.plate.serial);
      if (!m.plate.board.empty()) w.field("board", m.plate.board);
      if (!m.plate.specification.empty()) w.field("specification", m.plate.specification);
      if (!m.plate.boot_version.empty()) w.field("boot_version", m.plate.boot_version);
      if (!m.plate.comm_version.empty()) w.field("comm_version", m.plate.comm_version);
      if (!m.plate.release_date.empty()) w.field("release_date", m.plate.release_date);
      if (!m.manufacture_date.empty()) w.field("manufacture_date", m.manufacture_date.view());
      if (!m.battery_time.empty()) w.field("battery_time", m.battery_time.view());
      if (!m.cells_mah.empty() && m.cells_mah.size() <= 32) {
        w.key("cells_capacity_mah").begin_array();
        for (const std::uint32_t mah : m.cells_mah) w.integer(mah > 1000000u ? 1000000 : mah);
        w.end_array();
      }
      if (m.max_charge_a >= 0) w.key("max_charge_a").number(m.max_charge_a, 1);
      if (m.max_discharge_a >= 0) w.key("max_discharge_a").number(m.max_discharge_a, 1);
      if (m.console_baud >= 0) w.field("console_baud", m.console_baud);
      if (!m.soh_counts.empty()) {
        w.key("soh_counts").begin_array();
        for (int count : m.soh_counts) w.integer(count);
        w.end_array();
        w.key("soh_abnormal").begin_array();
        for (int cell : m.soh_abnormal) w.integer(cell);
        w.end_array();
      }
      if (!m.counters.empty()) {
        w.key("counters").begin_object();
        for (const auto& counter : m.counters) if (counter.second >= 0 && counter.second <= 9999999999LL) w.key(counter.first).integer(counter.second);
        w.end_object();
      }
      if (m.last_event.valid && m.last_event.index >= 0 && m.last_event.index <= 1000000 && !m.last_event.time.empty() && m.last_event.time.size() <= 40) {
        const pylontech::Event& ev = m.last_event;
        w.key("last_event").begin_object().field("index", ev.index).field("time", ev.time);
        write_within(w, "voltage_v", ev.voltage_v, 0, 1000, 3); write_within(w, "current_a", ev.current_a, -1000, 1000, 3); write_within(w, "temperature_c", ev.temperature_c, -50, 200, 1);
        if (ev.percent >= 0 && ev.percent <= 100) w.field("percent", ev.percent);
        if (!ev.base_state.empty()) w.field("base_state", ev.base_state);
        if (!ev.voltage_state.empty()) w.field("voltage_state", ev.voltage_state);
        if (!ev.current_state.empty()) w.field("current_state", ev.current_state);
        if (!ev.temperature_state.empty()) w.field("temperature_state", ev.temperature_state);
        if (!ev.coulomb_state.empty()) w.field("coulomb_state", ev.coulomb_state);
        if (!ev.power_events.empty()) w.field("power_events", ev.power_events);
        if (!ev.battery_events.empty()) w.field("battery_events", ev.battery_events);
        if (!ev.system_fault.empty()) w.field("system_fault", ev.system_fault);
        w.end_object();
      }
      if (!m.cells_v.empty()) { w.key("cells_v").begin_array(); for (double v : m.cells_v) w.number(v, 3); w.end_array(); }
      write_flags(w, m);
      if (!m.left_out.empty()) { w.key("left_out").begin_array(); for (const char* name : m.left_out) w.string(name); w.end_array(); }
      if (!m.temperatures_c.empty()) { w.key("temperatures_c").begin_array(); for (double v : m.temperatures_c) w.number(v, 1); w.end_array(); }
      write_temperatures(w, m);
      write_hardware(w, m);
    }
    w.end_object();
  }
  w.end_array().end_object();
  return w.str();
}

}  // namespace armor::solar
