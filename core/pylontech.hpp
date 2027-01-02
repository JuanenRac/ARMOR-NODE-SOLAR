// ARMOR-NODE-SOLAR - Pylontech batteries (US2000, US3000, US5000 and the C versions): the text of the console, and the frames of the RS485 protocol.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// Sources: what the batteries print on their console port and the public description of their RS485 frame; NOTHING here has been connected to a battery.
//
// CONSOLE (RJ45 "console", RS232 levels, 115200 baud 8N1): typing `pwr` and Enter prints a table with one row per module of the stack, the master
// answering for all of them, then "Command completed successfully" and a prompt. Columns, in order:
//     Power  Volt(mV)  Curr(mA)  Tempr(m°C)  Tlow  Thigh  Vlow(mV)  Vhigh(mV)  Base.St  Volt.St  Curr.St  Temp.St  Coulomb(%)  Time(date time)  B.V.St  B.T.St
// A module that is not there has "Absent" in its row. The columns are read by the NAMES in the header line (`Power Volt Curr ...`), because the firmwares
// differ: the older ones stop at B.T.St, others add MosTempr and M.T.St, and the newer ones (US5000 V2.3) add an Id column after Tlow, Thigh, Vlow and Vhigh and a
// SysAlarm.St at the end. Without a header line, the columns listed above are assumed. The Time column is two words (a date and a time).
//
// `bat <n>` prints a row per cell; the newer firmwares add the charge in mAH and whether the cell is being balanced (Y/N). `info <n>` prints the identity of the module
// (Device name, Specification such as "48V/74AH", Cell Number, versions) and `stat <n>` its history (CYCLE Times).
//
// RS485 (the other RJ45, 9600 or 115200 baud): frames of ASCII hexadecimal  '~' VER ADR CID1 CID2 LENGTH INFO CHKSUM CR,
//     LENGTH = the length of INFO in characters (12 bits) with a 4-bit check in front: the check is the sum of the three 4-bit groups of the length,
//              inverted, plus one, in 4 bits; CHKSUM = the sum of the ASCII codes from VER to the end of INFO, inverted, plus one, in 16 bits.
// The framing and the decoding of two replies are here (analogue values 0x42, charge limits 0x92); the meaning of INFO differs between versions of the protocol
// and no capture of a battery of this project exists.
#pragma once
#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "battery_info.hpp"

namespace armor::solar::pylontech {

// ---- the console ---------------------------------------------------------------------------------------------------------------------

// The counters of a battery's life that the console's `stat <module>` prints as "Name : value". The names are the console's own, and what a counter means is not documented by the maker
// in the sources we have: the groups and the "severe" mark are an interpretation (not official), kept short on purpose. A severe counter that goes up is worth telling about.
enum class StatGroup { kUse, kHealth, kVoltage, kCurrent, kTemperature, kOther };
struct StatCounterInfo {
  const char* console;   // the name as the console prints it, lowercase
  const char* key;       // the name in the message (lowercase letters, digits and underscores)
  StatGroup group;
  bool severe;           // one of the counters of a protection or an error: an increase is told
};
inline const std::vector<StatCounterInfo>& stat_catalog() {
  static const std::vector<StatCounterInfo> table = {
      {"data items", "data_items", StatGroup::kUse, false}, {"hisdata items", "hisdata_items", StatGroup::kUse, false}, {"charge times", "charge_times", StatGroup::kUse, false},
      {"shut times", "shut_times", StatGroup::kUse, false}, {"reset times", "reset_times", StatGroup::kUse, false}, {"idle times", "idle_times", StatGroup::kUse, false},
      {"soh times", "soh_times", StatGroup::kHealth, false}, {"lifewarn times", "lifewarn_times", StatGroup::kHealth, false}, {"lifealarm times", "lifealarm_times", StatGroup::kHealth, true},
      {"dsg cap", "dsg_cap", StatGroup::kHealth, false}, {"pwr percent", "pwr_percent", StatGroup::kHealth, false},
      {"bat ov times", "bat_ov_times", StatGroup::kVoltage, true}, {"bat hv times", "bat_hv_times", StatGroup::kVoltage, true}, {"bat lv times", "bat_lv_times", StatGroup::kVoltage, false},
      {"bat uv times", "bat_uv_times", StatGroup::kVoltage, true}, {"input ov times", "input_ov_times", StatGroup::kVoltage, true}, {"pwr ov times", "pwr_ov_times", StatGroup::kVoltage, true},
      {"pwr hv times", "pwr_hv_times", StatGroup::kVoltage, true}, {"pwr lv times", "pwr_lv_times", StatGroup::kVoltage, false}, {"pwr uv times", "pwr_uv_times", StatGroup::kVoltage, true},
      {"bat slp times", "bat_slp_times", StatGroup::kVoltage, false},
      {"coc times", "coc_times", StatGroup::kCurrent, true}, {"coc2 times", "coc2_times", StatGroup::kCurrent, true}, {"doc times", "doc_times", StatGroup::kCurrent, true},
      {"doc2 times", "doc2_times", StatGroup::kCurrent, true}, {"sc times", "sc_times", StatGroup::kCurrent, true}, {"coca times", "coca_times", StatGroup::kCurrent, false},
      {"doca times", "doca_times", StatGroup::kCurrent, false},
      {"cot times", "cot_times", StatGroup::kTemperature, true}, {"cut times", "cut_times", StatGroup::kTemperature, false}, {"dot times", "dot_times", StatGroup::kTemperature, true},
      {"dut times", "dut_times", StatGroup::kTemperature, false}, {"cht times", "cht_times", StatGroup::kTemperature, false}, {"clt times", "clt_times", StatGroup::kTemperature, false},
      {"dht times", "dht_times", StatGroup::kTemperature, false}, {"dlt times", "dlt_times", StatGroup::kTemperature, false}, {"ht cnt", "ht_cnt", StatGroup::kTemperature, false},
      {"lt cnt", "lt_cnt", StatGroup::kTemperature, false}, {"ht@0.5c cnt", "ht_half_c_cnt", StatGroup::kTemperature, false},
      {"bmicerr times", "bmicerr_times", StatGroup::kOther, true}, {"rv times", "rv_times", StatGroup::kOther, false}, {"system error times", "system_error_times", StatGroup::kOther, true},
      {"charge cnt.", "charge_cnt", StatGroup::kUse, false}, {"discharge cnt.", "discharge_cnt", StatGroup::kUse, false}, {"status cnt.", "status_cnt", StatGroup::kUse, false},
      {"pwr slp times", "pwr_slp_times", StatGroup::kVoltage, false}, {"lv cnt", "lv_cnt", StatGroup::kVoltage, false}, {"lt@0.5c cnt", "lt_half_c_cnt", StatGroup::kTemperature, false},
  };
  return table;
}

// One entry of the battery's event log, as `data event <item>` prints it. The protection and fault fields are kept as the console wrote them ("0x2 PHV"): the meaning of the
// numbers is not decoded here, the mnemonics beside them are what a person reads.
struct Event {
  int index = 0;
  std::string time;                              // "17-05-13 20:52:58" as printed (the battery's own clock)
  double voltage_v = 0, current_a = 0, temperature_c = 0;
  int percent = -1;
  std::string base_state, voltage_state, current_state, temperature_state, coulomb_state;   // Charge, High, Normal, Normal, Full ...
  std::string power_events, battery_events, system_fault;                                   // "0x2 PHV", "0x0", "0x0"
  bool valid = false;
};

// What names a module, from one answer of its console's `info`: the serial number (PRIVATE data), the Board, the chip those two and the model tell (battery_info.hpp's rules, the same that
// decide which firmware image fits), the specification and the versions as printed. Kept together: a serial number is never put beside the Board of another answer.
struct DataPlate {
  const char* chip = nullptr;   // "older", "newer", "tm4c123" or "unknown"; nullptr while `info` has not been read (the rest is then empty too)
  std::string serial, board, specification, boot_version, comm_version, release_date;
};

// A state of one cell that is not the normal one, as the console's `bat` table prints it: the cell (from 0, like cells_v), the column and the word.
struct CellFlag {
  int cell = 0;
  const char* column = "";   // "base", "voltage", "current" or "temperature"
  std::string word;
};

// One temperature sensor of a module with what it measures (the contract's temperature_sensors): "bms" (the electronics), "cells" (a group of cells, label "1-5"), "mos",
// "ambient" or "probe"; state is the battery's own word for that sensor when it tells one.
// A short text kept inside the object (no block of its own: a stack of sixteen modules keeps a few of these per module and the small blocks of memory are counted).
template <std::size_t N>
struct ShortText {
  char text[N] = {};
  ShortText& operator=(std::string_view from) {
    const std::size_t n = from.size() < N - 1 ? from.size() : N - 1;
    for (std::size_t i = 0; i < n; ++i) text[i] = from[i];
    text[n] = 0;
    return *this;
  }
  std::size_t size() const { std::size_t n = 0; while (n < N && text[n] != 0) ++n; return n; }
  bool empty() const { return text[0] == 0; }
  std::string_view view() const { return std::string_view(text, size()); }
  operator std::string_view() const { return view(); }
  bool operator==(std::string_view other) const { return view() == other; }
};

struct TempSensor {
  const char* kind = "cells";
  ShortText<8> label;     // "11-15" at most for 32 cells ("31-32")
  float c = 0;
  ShortText<17> state;    // the battery's word, sixteen characters at most
};

// A cell the monitoring chip does not read comes out as 0 V.
constexpr double kUnreadCellV = 0.1;

struct Module {
  int number = 0;
  bool present = false;
  bool absent = false;               // the module stopped answering for longer than the setting allows and was counted out of the stack (present is false then; see core/module_absence.hpp)
  bool forgotten = false;            // ... and the owner told the node to forget it: it is not told any more
  double voltage_v = 0, current_a = 0, temperature_c = 0, temperature_low_c = 0, temperature_high_c = 0;
  double cell_low_v = 0, cell_high_v = 0;
  int soc_percent = -1;               // the "Coulomb" column
  double capacity_ah = -1, full_capacity_ah = -1;   // remaining and total capacity in ampere-hours, from the console's `info` text; -1 when it was not read
  int cycles = -1;
  int health_percent = -1;            // the capacity the module has learned (`stat`'s Pwr Coulomb) against its rated one, in percent; -1 when unknown
  std::vector<std::pair<std::string_view, long long>> counters;   // the counters of `stat`'s text that are in stat_catalog(): the message key (the catalogue's own text, not a copy) and the value, in the order the console printed them
  std::string model;                  // the device name from `info` (US3000C ...)
  std::string manufacturer;           // who made it, as the equipment said it or as its protocol or model tells; "" when not known
  bool manufacturer_deduced = false;  // true: the equipment did not say it, its protocol or model does
  bool has_voltage = true, has_current = true;   // false: the figure that came was impossible and is not told (see keep_plausible)
  std::vector<const char*> left_out;             // which figures came impossible and were left out (the contract's `left_out`): the screens say so
  std::string fault_code;                        // `System Fault` of the module's own sheet (`pwr <n>`) when it is not zero: "0x40 VOLT err"
  int cell_count = -1;                // `info`: Cell Number
  std::string board_version, main_soft_version, soft_version;   // `info`: the board, the main software and the software of the module (V10R04, B68.2.0.0, V2.6)
  double max_charge_a = -1, max_discharge_a = -1;   // `info`: Max Charge Curr / Max Dischg Curr, the module's current limits in amperes (both positive); -1 when not told
  int console_baud = -1;              // `info`: Console Port rate (an old unit says 19200), -1 when not told
  std::vector<int> soh_counts;        // `soh`: the SOH count of each cell, in cell order (empty when it was not read)
  std::vector<int> soh_abnormal;      // the cells (0-based, like cells_v) whose SOH status is not Normal
  DataPlate plate;                    // `info`: serial number, Board, chip and the rest of what names the module
  Event last_event;                   // the newest entry of the battery's event log (`data event`); valid = false when it was not read
  std::vector<double> cells_v;        // the voltage of each cell, in volts, from the console's `bat` table; empty when it was not read
  std::vector<double> temperatures_c;  // every temperature sensor of the module (a BMS that lists them); empty when the equipment does not
  std::string base_state, voltage_state, current_state, temperature_state;   // Idle, Charge, Dischg, Normal, Absent ...
  std::string cell_voltage_state, cell_temperature_state, mosfet_temperature_state, system_alarm_state;   // B.V.St, B.T.St, M.T.St, SysAlarm.St when the firmware prints them
  int balancing = -1;                 // how many cells are being balanced (the console's `bat` table, when its firmware tells); -1 when unknown
  std::vector<int> cells_balancing;   // which ones (from 0), when the table tells; only meaningful when `balancing` is not -1
  bool has_power = false;             // a battery management system that measures its own power
  double power_w = 0;                 // that power: negative while discharging
  int charge_mos = -1, discharge_mos = -1;   // the status codes of the MOSFETs of a battery management system (ANT-BMS); -1 when the equipment does not say
  bool protecting = false;            // a protection has switched a MOSFET off
  bool has_temperature = true;        // false: the equipment has no temperature sensor to read (its temperatures are then not published)
  std::vector<CellFlag> cell_flags;   // the states of the cells that are not normal
  std::vector<int> cells_unread;      // the cells (from 0) that read 0 V two turns in a row: a reading fault of the battery, not a voltage
  bool has_temperature_range = false; // temperature_low_c / temperature_high_c are the module's own (Tlow / Thigh of the console's pwr), not worked out here
  bool console_temperatures = false;  // the temperatures came from the console (pwr: the electronics; bat: the groups of cells; MosTempr: the transistors)
  bool has_mos_temperature = false;
  double mos_temperature_c = 0;
  std::vector<TempSensor> cell_groups;        // the console's `bat` Tempr column, one entry per group of cells that share a sensor
  std::vector<TempSensor> temperature_sensors; // what another battery management system says each of its sensors is (a driver fills it); empty when it does not say
  std::vector<std::uint8_t> cells_coulomb;    // the charge every cell counts, in percent (the console's `bat` Coulomb column); empty when not read
  std::vector<std::uint32_t> cells_mah;       // the same charge in mAh (the column after it); empty when the console does not print it
  ShortText<20> battery_time;                 // the date and time of the battery's own clock (the Time column of `pwr`), "YYYY-MM-DD HH:MM:SS"; empty when not told
  ShortText<11> manufacture_date;             // the date a battery management system says it was made, "YYYY-MM-DD"; empty when it does not say
  bool manufacturer_configured = false;       // the maker is the one the owner wrote in the port's settings (the equipment does not say it)
};

namespace detail {
inline std::vector<std::string> tokens(const std::string& line) {
  std::vector<std::string> out;
  std::string current;
  for (char c : line) {
    if (c == ' ' || c == '\t' || c == '\r') { if (!current.empty()) { out.push_back(current); current.clear(); } }
    else current += c;
  }
  if (!current.empty()) out.push_back(current);
  return out;
}
inline bool integer(const std::string& text, long& out) {
  if (text.empty() || text.size() > 11) return false;
  std::size_t i = (text[0] == '-' || text[0] == '+') ? 1 : 0;
  if (i >= text.size()) return false;
  long value = 0;
  for (std::size_t k = i; k < text.size(); ++k) { if (text[k] < '0' || text[k] > '9') return false; value = value * 10 + (text[k] - '0'); }
  out = text[0] == '-' ? -value : value;
  return true;
}
}  // namespace detail

// The limits of the figures of a battery in the message (ARMOR-COMMON solar_battery.schema.json). One figure beyond them makes the server refuse the whole message, so a
// spoiled one (bytes lost on the line, a row run into the next, not a number) is left out here and the rest of the reading still goes.
inline bool within(double value, double low, double high) { return value >= low && value <= high; }   // false for a NaN

// Notes once that a figure was left out for being impossible (a figure that was simply not told, -1, is not).
inline void note_left_out(Module& m, const char* name) {
  for (const char* known : m.left_out) if (std::string_view(known) == name) return;
  m.left_out.push_back(name);
}

inline void keep_plausible(Module& m) {
  if (m.has_voltage && !within(m.voltage_v, 0, 1000)) { m.has_voltage = false; note_left_out(m, "voltage"); }
  if (!m.has_voltage) m.voltage_v = 0;
  if (m.has_current && !within(m.current_a, -1000, 1000)) { m.has_current = false; note_left_out(m, "current"); }
  if (!m.has_current) m.current_a = 0;
  if (m.has_temperature && !(within(m.temperature_c, -50, 200) && within(m.temperature_low_c, -50, 200) && within(m.temperature_high_c, -50, 200))) { m.has_temperature = false; note_left_out(m, "temperature"); }
  if (!m.has_temperature) m.temperature_c = m.temperature_low_c = m.temperature_high_c = 0;
  if (m.temperatures_c.size() > 8) m.temperatures_c.resize(8);
  for (const double t : m.temperatures_c) if (!within(t, -50, 200)) { m.temperatures_c.clear(); note_left_out(m, "temperatures"); break; }
  if (!(within(m.cell_low_v, 0, 10) && within(m.cell_high_v, 0, 10) && m.cell_low_v <= m.cell_high_v)) { m.cell_low_v = m.cell_high_v = 0; note_left_out(m, "cells"); }   // 0 and 0: not told
  if (m.cells_v.size() > 32) { m.cells_v.clear(); note_left_out(m, "cells"); }
  for (const double v : m.cells_v) if (!within(v, 0, 10)) { m.cells_v.clear(); note_left_out(m, "cells"); break; }
  if (m.soc_percent != -1 && (m.soc_percent < 0 || m.soc_percent > 100)) note_left_out(m, "soc");
  if (m.soc_percent < 0 || m.soc_percent > 100) m.soc_percent = -1;
  if (m.capacity_ah != -1 && !within(m.capacity_ah, 0, 100000)) note_left_out(m, "capacity");
  if (!within(m.capacity_ah, 0, 100000)) m.capacity_ah = -1;
  if (m.full_capacity_ah != -1 && !within(m.full_capacity_ah, 0, 100000)) note_left_out(m, "capacity");
  if (!within(m.full_capacity_ah, 0, 100000)) m.full_capacity_ah = -1;
  if (m.cycles != -1 && (m.cycles < 0 || m.cycles > 1000000)) note_left_out(m, "cycles");
  if (m.cycles < 0 || m.cycles > 1000000) m.cycles = -1;
  if (m.health_percent != -1 && (m.health_percent < 0 || m.health_percent > 100)) note_left_out(m, "health");
  if (m.health_percent < 0 || m.health_percent > 100) m.health_percent = -1;
  if (m.cell_count != -1 && (m.cell_count < 1 || m.cell_count > 32)) note_left_out(m, "cell_count");
  if (m.cell_count < 1 || m.cell_count > 32) m.cell_count = -1;
  if ((m.max_charge_a != -1 && !within(m.max_charge_a, 0, 1000)) || (m.max_discharge_a != -1 && !within(m.max_discharge_a, 0, 1000))) note_left_out(m, "limits");
  if (!within(m.max_charge_a, 0, 1000)) m.max_charge_a = -1;
  if (!within(m.max_discharge_a, 0, 1000)) m.max_discharge_a = -1;
  if (m.console_baud < 300 || m.console_baud > 1000000) m.console_baud = -1;
  if (m.balancing < 0 || m.balancing > 512) m.balancing = -1;
  if (m.has_power && !within(m.power_w, -1000000, 1000000)) { m.has_power = false; m.power_w = 0; }
  if (m.charge_mos < 0 || m.charge_mos > 255) m.charge_mos = -1;
  if (m.discharge_mos < 0 || m.discharge_mos > 255) m.discharge_mos = -1;
  if (m.model.size() > 24) m.model.clear();
  if (m.base_state.size() > 16) m.base_state.clear();
  if (m.manufacturer.size() > 32) m.manufacturer.clear();
  bool soh_good = m.soh_counts.size() <= 32 && m.soh_abnormal.size() <= 32;
  for (const int count : m.soh_counts) if (count < 0 || count > 1000000) soh_good = false;
  for (const int cell : m.soh_abnormal) if (cell < 0 || cell > 31) soh_good = false;
  if (!soh_good) { m.soh_counts.clear(); m.soh_abnormal.clear(); }
}

// Who made a battery that did not say it, when its model leaves no doubt: the families of Pylontech, with the word their own consoles print.
inline void deduce_maker(Module& m) {
  if (!m.present || !m.manufacturer.empty()) return;
  for (const char* family : {"US2000", "US3000", "US5000", "UP5000", "UP2500", "US2KBPL", "UF5000", "PELIO", "FORCE"})
    if (m.model.rfind(family, 0) == 0) { m.manufacturer = "Pylon"; m.manufacturer_deduced = true; return; }
}

// The Time column of `pwr` ("17-05-13" or "2017-05-13" and "20:52:58") as the message carries it, "2017-05-13 20:52:58"; empty when it is not a date and a time that can be.
inline std::string clock_text(const std::string& date, const std::string& time) {
  const std::string d = date.size() == 8 ? "20" + date : date;
  const auto digits = [](const std::string& text, const char* shape) {
    std::size_t i = 0;
    for (; shape[i] != 0; ++i) if (i >= text.size() || (shape[i] == '0' ? (text[i] < '0' || text[i] > '9') : text[i] != shape[i])) return false;
    return i == text.size();
  };
  if (!digits(d, "0000-00-00") || !digits(time, "00:00:00")) return "";
  const auto two = [](const std::string& text, std::size_t at) { return (text[at] - '0') * 10 + (text[at + 1] - '0'); };
  if (d[0] != '2' || d[1] != '0' || two(d, 5) < 1 || two(d, 5) > 12 || two(d, 8) < 1 || two(d, 8) > 31 || two(time, 0) > 23 || two(time, 3) > 59 || two(time, 6) > 59) return "";
  return d + " " + time;
}

// The modules of the text a `pwr` command printed (any number of lines, with or without the header and the prompt). Returns how many rows were read.
inline std::size_t parse_pwr(const std::string& text, std::vector<Module>& modules) {
  modules.clear();
  std::vector<std::string> columns{"Power", "Volt", "Curr", "Tempr", "Tlow", "Thigh", "Vlow", "Vhigh", "Base.St", "Volt.St", "Curr.St", "Temp.St", "Coulomb", "Time", "B.V.St", "B.T.St"};
  std::string line;
  const auto handle = [&](const std::string& row) {
    const std::vector<std::string> t = detail::tokens(row);
    if (t.size() >= 8 && t[0] == "Power" && t[1] == "Volt") {   // the header of this firmware; a name of two words ("LC. St") is one column
      columns.clear();
      for (std::size_t i = 0; i < t.size(); ++i) {
        if (t[i] == "LC." && i + 1 < t.size() && t[i + 1] == "St") { columns.push_back("LC.St"); ++i; }
        else columns.push_back(t[i]);
      }
      return;
    }
    long number = 0;
    if (t.empty() || !detail::integer(t[0], number) || number < 1 || number > 16) return;
    for (const Module& seen : modules) if (seen.number == number) return;   // a place is listed once: a second row of it is a spoiled line
    Module m;
    m.number = static_cast<int>(number);
    bool absent = false;
    for (const std::string& token : t) if (token == "Absent") absent = true;
    if (absent) { m.present = false; m.base_state = "Absent"; modules.push_back(m); return; }
    std::map<std::string, std::string> cell;
    std::size_t at = 1;
    std::string clock;
    for (std::size_t c = 1; c < columns.size() && at < t.size(); ++c) {
      if (columns[c] == "Time" && at + 1 < t.size() && t[at].find('-') != std::string::npos && t[at + 1].find(':') != std::string::npos) { clock = clock_text(t[at], t[at + 1]); at += 2; continue; }
      cell[columns[c]] = t[at++];
    }
    long v[7] = {};
    static const char* const kNumbers[7] = {"Volt", "Curr", "Tempr", "Tlow", "Thigh", "Vlow", "Vhigh"};
    for (std::size_t i = 0; i < 7; ++i) { const auto found = cell.find(kNumbers[i]); if (found == cell.end() || !detail::integer(found->second, v[i])) return; }
    for (const char* name : {"Base.St", "Volt.St", "Curr.St", "Temp.St", "Coulomb"}) if (cell.find(name) == cell.end()) return;
    m.present = true;
    m.voltage_v = v[0] / 1000.0; m.current_a = v[1] / 1000.0; m.temperature_c = v[2] / 1000.0;
    m.temperature_low_c = v[3] / 1000.0; m.temperature_high_c = v[4] / 1000.0; m.cell_low_v = v[5] / 1000.0; m.cell_high_v = v[6] / 1000.0;
    m.base_state = cell["Base.St"]; m.voltage_state = cell["Volt.St"]; m.current_state = cell["Curr.St"]; m.temperature_state = cell["Temp.St"];
    const auto state = [&](const char* name, std::string& into) { const auto found = cell.find(name); if (found != cell.end()) into = found->second; };
    state("B.V.St", m.cell_voltage_state); state("B.T.St", m.cell_temperature_state); state("M.T.St", m.mosfet_temperature_state); state("SysAlarm.St", m.system_alarm_state);
    {
      const std::string& soc = cell["Coulomb"];
      long percent = 0;
      if (!soc.empty() && soc.back() == '%' && detail::integer(soc.substr(0, soc.size() - 1), percent) && percent >= 0 && percent <= 100) m.soc_percent = static_cast<int>(percent);
    }
    const auto mos = cell.find("MosTempr");
    long mos_mc = 0;
    if (mos != cell.end() && detail::integer(mos->second, mos_mc)) {
      m.temperatures_c = {m.temperature_c, mos_mc / 1000.0};   // the cells' sensor and the MOSFETs'
      m.has_mos_temperature = true;
      m.mos_temperature_c = mos_mc / 1000.0;
    }
    m.battery_time = clock;
    m.has_temperature_range = true;
    m.console_temperatures = true;
    keep_plausible(m);
    modules.push_back(m);
  };
  for (char c : text) { if (c == '\n') { handle(line); line.clear(); } else line += c; }
  handle(line);
  return modules.size();
}

// The console of a battery that is NOT the first of its stack answers `pwr` with a sheet of itself alone instead of the table: a line "Power <n>" (its place in the stack) and
// then "Voltage : ... mV", "Current : ... mA" and so on. Returns that place (2 to 16), or 0 when the text is not such a sheet.
inline int parse_pwr_slave(const std::string& text) {
  int place = 0;
  bool voltage = false;
  std::string line;
  const auto handle = [&](const std::string& row) {
    const std::vector<std::string> t = detail::tokens(row);
    long n = 0;
    if (t.size() == 2 && t[0] == "Power" && detail::integer(t[1], n) && n >= 1 && n <= 16) place = static_cast<int>(n);
    else if (place > 0 && t.size() >= 4 && t[0] == "Voltage" && t[1] == ":" && detail::integer(t[2], n) && t[3] == "mV") voltage = true;
  };
  for (char c : text) { if (c == '\n') { handle(line); line.clear(); } else line += c; }
  handle(line);
  return voltage && place >= 2 ? place : 0;
}

// The same sheet read for what a write needs to know: the current, and whether "Basic Status" is one of the quiet ones. A status that is missing or is any other word counts as an
// alarm: what the sheet says in a fault has not been seen.
struct SlaveSheet {
  int place = 0;
  long current_ma = 0;
  bool current_known = false;
  bool quiet = false;
};

inline SlaveSheet read_slave_sheet(const std::string& text) {
  SlaveSheet sheet;
  sheet.place = parse_pwr_slave(text);
  if (sheet.place == 0) return sheet;
  std::string line;
  const auto handle = [&](const std::string& row) {
    const std::vector<std::string> t = detail::tokens(row);
    long n = 0;
    if (t.size() >= 4 && t[0] == "Current" && t[1] == ":" && detail::integer(t[2], n) && t[3] == "mA") { sheet.current_ma = n; sheet.current_known = true; }
    if (t.size() >= 4 && t[0] == "Basic" && t[1] == "Status" && t[2] == ":") sheet.quiet = t[3] == "Idle" || t[3] == "Charge" || t[3] == "Dischg";
  };
  for (char c : text) { if (c == '\n') { handle(line); line.clear(); } else line += c; }
  handle(line);
  return sheet;
}

// Whether a word of the base state column is trouble: the others (Idle, Charge, Dischg, Balance...) say what the battery is doing.
inline bool base_word_matters(const std::string& word) { return word == "SysError" || word == "Protect" || word == "Alarm"; }
// Whether a word of any other state column says anything but "all is well".
inline bool state_word_matters(const std::string& word) { return !word.empty() && word != "Normal" && word != "Idle" && word != "Charge" && word != "Dischg" && word != "Absent"; }

// The states of the cells of a `bat` table that are not normal, in the order of the table (at most 32).
inline void parse_cell_flags(const std::string& text, std::vector<CellFlag>& flags) {
  flags.clear();
  std::string line;
  const auto word_like = [](const std::string& w) { if (w.empty() || w.size() > 16) return false; for (const char c : w) if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return false; return true; };
  const auto handle = [&](const std::string& row) {
    std::vector<std::string> t = detail::tokens(row);
    t.erase(std::remove(t.begin(), t.end(), std::string("-")), t.end());
    long index = 0, millivolts = 0;
    if (t.size() < 8 || !detail::integer(t[0], index) || index < 0 || index > 31 || !detail::integer(t[1], millivolts)) return;
    for (std::size_t i = 4; i < 8; ++i) if (!word_like(t[i])) return;   // a table with other columns is not guessed at
    static const char* const kColumns[4] = {"base", "voltage", "current", "temperature"};
    for (std::size_t i = 0; i < 4 && flags.size() < 32; ++i) {
      const std::string& w = t[4 + i];
      if (i == 0 ? base_word_matters(w) : state_word_matters(w)) flags.push_back(CellFlag{static_cast<int>(index), kColumns[i], w});
    }
  };
  for (char c : text) { if (c == '\n') { handle(line); line.clear(); } else line += c; }
  handle(line);
}

// The cells that read 0 V, one bit each.
inline std::uint32_t unread_mask(const std::vector<double>& cells) {
  std::uint32_t mask = 0;
  for (std::size_t i = 0; i < cells.size() && i < 32; ++i) if (cells[i] < kUnreadCellV) mask |= 1u << i;
  return mask;
}

// The cells of a module from the text a `bat <module>` command printed: one row per cell with the index, the voltage (mV), the current (mA), the temperature
// (m°C), the four states and the charge (a percentage; the newer firmwares then give the charge in mAH and a Y or N for the cell being balanced). Returns how many cells were
// read; a row that is not one is skipped, and a cell voltage out of 0 to 10 V refuses the whole table. `remaining_ah` gets the module's charge in ampere-hours when the rows have it (-1
// otherwise): the LOWEST of its cells, which are in series (a real US2000 reports exactly that one in `pwr` and `getpwr`), and `balancing` how many cells are being balanced.
// What else a `bat` table tells of each cell: its temperature (the Tempr column, in degrees; a sensor is shared by a group of cells), the word of its Temp. State column and the
// charge it counts (Coulomb, in percent). Each list is empty when the table does not have that column for every cell.
struct BatExtras {
  std::vector<double> temperatures_c;
  std::vector<std::string> temperature_states;
  std::vector<std::uint8_t> coulomb;
  std::vector<std::uint32_t> mah;   // the charge in mAH, when every row has it
};

inline std::size_t parse_bat(const std::string& text, std::vector<double>& cells, double* remaining_ah = nullptr, int* balancing = nullptr, std::vector<int>* balancing_cells = nullptr,
                             BatExtras* extras = nullptr) {
  cells.clear();
  if (extras != nullptr) *extras = BatExtras{};
  bool temperatures_whole = true, coulomb_whole = true, mah_whole = true;
  if (remaining_ah != nullptr) *remaining_ah = -1;
  if (balancing != nullptr) *balancing = 0;
  if (balancing_cells != nullptr) balancing_cells->clear();
  bool said = false;   // some row had the column of the balancing (Y or N): without it the battery does not say, and the answer is not "none"
  std::string line;
  bool bad = false;
  const auto handle = [&](const std::string& row) {
    std::vector<std::string> t = detail::tokens(row);
    t.erase(std::remove(t.begin(), t.end(), std::string("-")), t.end());   // a table printed with " - " between its columns reads the same
    long index = 0, millivolts = 0;
    if (t.size() < 3 || !detail::integer(t[0], index) || index < 0 || index > 31 || !detail::integer(t[1], millivolts)) return;   // some firmwares print fewer columns than others
    if (millivolts < 0 || millivolts > 10000) { bad = true; return; }
    if (static_cast<std::size_t>(index) != cells.size()) { bad = true; return; }   // the cells come in order, from 0
    cells.push_back(millivolts / 1000.0);
    if (extras != nullptr) {
      long millidegrees = 0;
      if (t.size() >= 8 && detail::integer(t[3], millidegrees) && millidegrees >= -50000 && millidegrees <= 200000) {
        extras->temperatures_c.push_back(millidegrees / 1000.0);
        extras->temperature_states.push_back(t[7]);
      } else {
        temperatures_whole = false;
      }
      long percent = 0;
      if (t.size() >= 9 && !t[8].empty() && t[8].back() == '%' && detail::integer(t[8].substr(0, t[8].size() - 1), percent) && percent >= 0 && percent <= 100) extras->coulomb.push_back(static_cast<std::uint8_t>(percent));
      else coulomb_whole = false;
      long mah = 0;
      if (t.size() >= 11 && detail::integer(t[9], mah) && mah >= 0 && mah <= 1000000 && t[10] == "mAH") extras->mah.push_back(static_cast<std::uint32_t>(mah));
      else mah_whole = false;
    }
    long milliamp_hours = 0;
    if (remaining_ah != nullptr && t.size() >= 11 && detail::integer(t[9], milliamp_hours) && milliamp_hours >= 0 && t[10] == "mAH" && (*remaining_ah < 0 || milliamp_hours / 1000.0 < *remaining_ah)) *remaining_ah = milliamp_hours / 1000.0;
    if (t.size() >= 12 && (t[11] == "Y" || t[11] == "N")) {
      said = true;
      if (t[11] == "Y") {
        if (balancing != nullptr) ++*balancing;
        if (balancing_cells != nullptr) balancing_cells->push_back(static_cast<int>(index));
      }
    }
  };
  for (char c : text) { if (c == '\n') { handle(line); line.clear(); } else line += c; }
  handle(line);
  if (bad) cells.clear();
  if (extras != nullptr && (bad || !temperatures_whole || extras->temperatures_c.size() != cells.size())) { extras->temperatures_c.clear(); extras->temperature_states.clear(); }
  if (extras != nullptr && (bad || !coulomb_whole || extras->coulomb.size() != cells.size())) extras->coulomb.clear();
  if (extras != nullptr && (bad || !mah_whole || extras->mah.size() != cells.size())) extras->mah.clear();
  if (!said) {
    if (balancing != nullptr) *balancing = -1;   // unknown, not zero
    if (balancing_cells != nullptr) balancing_cells->clear();
  }
  return cells.size();
}

// The groups of cells that share a temperature sensor, from the Tempr column of a `bat` table: the cells with the same reading next to each other are one group (a US2000C prints
// one sensor for cells 1-5, one for 6-10 and one for 11-15). When the readings change from cell to cell more than six times the table is not that, and the cells are put in groups of
// five with the highest reading of each (a sensor is never made up). The label counts cells from 1; the state is the word of the group that is not Normal, if any.
inline std::vector<TempSensor> cell_temperature_groups(const std::vector<double>& temperatures, const std::vector<std::string>& states) {
  std::vector<TempSensor> groups;
  if (temperatures.empty()) return groups;
  const auto label = [](std::size_t first, std::size_t last) { return std::to_string(first + 1) + (last > first ? "-" + std::to_string(last + 1) : std::string()); };
  const auto word_of = [&](std::size_t first, std::size_t last) {
    std::string word;
    for (std::size_t i = first; i <= last && i < states.size(); ++i) if (!states[i].empty() && states[i] != "Normal" && states[i].size() <= 16) { word = states[i]; break; }
    if (word.empty() && first < states.size() && states[first].size() <= 16) word = states[first];
    return word;
  };
  std::size_t start = 0;
  for (std::size_t i = 1; i <= temperatures.size(); ++i) {
    if (i == temperatures.size() || temperatures[i] != temperatures[start]) {
      TempSensor g;
      g.label = label(start, i - 1);
      g.c = temperatures[start];
      g.state = word_of(start, i - 1);
      groups.push_back(g);
      start = i;
    }
  }
  if (groups.size() <= 6) return groups;
  groups.clear();
  for (std::size_t first = 0; first < temperatures.size(); first += 5) {
    const std::size_t last = std::min(first + 4, temperatures.size() - 1);
    TempSensor g;
    g.label = label(first, last);
    g.c = *std::max_element(temperatures.begin() + static_cast<std::ptrdiff_t>(first), temperatures.begin() + static_cast<std::ptrdiff_t>(last) + 1);
    g.state = word_of(first, last);
    groups.push_back(g);
  }
  if (groups.size() > 6) groups.resize(6);
  return groups;
}

// Every temperature sensor of a module with what it measures, for the message: from the console, the electronics (pwr's Tempr), each group of cells (bat) and the transistors
// (MosTempr); from another battery management system, what its driver said. At most eight, the contract's limit.
inline std::vector<TempSensor> sensors_of(const Module& m) {
  std::vector<TempSensor> out;
  if (m.console_temperatures) {
    if (m.has_temperature) { TempSensor b; b.kind = "bms"; b.c = m.temperature_c; b.state = m.temperature_state; out.push_back(b); }
    for (const TempSensor& g : m.cell_groups) out.push_back(g);
    if (m.has_mos_temperature) { TempSensor t; t.kind = "mos"; t.c = m.mos_temperature_c; t.state = m.mosfet_temperature_state; out.push_back(t); }
  } else {
    out = m.temperature_sensors;
  }
  if (out.size() > 8) out.resize(8);
  return out;
}

// A battery whose firmware tells no charge in ampere-hours (a `bat` table with only percentages, an `info` with no "Remain capacity") still says its state of charge and its capacity:
// the charge left is that share of it, which is how the units that do print it count it (US2000: 52 % of 50 Ah is its 26,039 mAh). Nothing is made up without both figures.
inline void estimate_remaining(Module& m) {
  if (m.present && m.capacity_ah < 0 && m.full_capacity_ah >= 0 && m.soc_percent >= 0) m.capacity_ah = m.full_capacity_ah * m.soc_percent / 100.0;
}

namespace detail {
// A text of the console that may be carried in a message: at most `limit` characters, all printable ASCII (only letters, digits, - and _ when `name`, and . too when `dots`); else "".
inline std::string carried(const std::string& text, std::size_t limit, bool name = false, bool dots = false) {
  if (text.empty() || text.size() > limit) return "";
  for (const char c : text) {
    const bool word = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '_' || (dots && c == '.');
    if (name ? !word : (c < 0x20 || c > 0x7E)) return "";
  }
  return text;
}
}  // namespace detail

// Reads the data plate of a module from the text of `info <module>`. False (and `plate` untouched) when the text names no device: a refusal or a silence. A serial number that is blank
// or not of its characters is left out, and the chip is then "unknown": nothing is guessed.
inline bool read_plate(const std::string& text, DataPlate& plate) {
  const battery::Identity id = battery::parse_info(text);
  if (!id.valid) return false;
  DataPlate read;
  const battery::Chip chip = battery::chip_of(id);
  read.chip = chip == battery::Chip::kOlder ? "older" : chip == battery::Chip::kNewer ? "newer" : chip == battery::Chip::kTm4c123 ? "tm4c123" : "unknown";
  read.serial = detail::carried(id.serial, 24, true);
  read.board = detail::carried(id.board, 16, true, true);
  read.specification = detail::carried(id.specification, 24);
  std::string value;
  if (battery::detail::line_value(text, "Boot version", value)) read.boot_version = detail::carried(value, 24);
  if (battery::detail::line_value(text, "Comm version", value)) read.comm_version = detail::carried(value, 24);
  if (battery::detail::line_value(text, "Release Date", value)) read.release_date = detail::carried(value, 24);
  plate = read;
  return true;
}

// What a module says about itself in the text of the console's `info <module>` command: lines of "Name : value". Read: the device name, the remaining and the total
// capacity (in mAH, or Ah when the unit says so) and the cycle count. Names are matched without regard to case and spaces; a line that is not one is skipped. Returns
// how many of the four were found. The exact names differ between firmware versions, so a missing one is left unset rather than guessed.
inline int parse_info(const std::string& text, Module& module) {
  int found = 0;
  std::string line;
  const auto lower = [](std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a'); return s; };
  const auto trim = [](std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
    return s;
  };
  const auto amp_hours = [&](const std::string& value, double& out) {
    const std::vector<std::string> t = detail::tokens(value);
    long n = 0;
    if (t.empty() || !detail::integer(t[0], n) || n < 0) return false;
    const std::string unit = t.size() > 1 ? lower(t[1]) : "mah";
    out = unit == "ah" ? static_cast<double>(n) : n / 1000.0;
    return out <= 100000.0;
  };
  long long coulomb_mas = -1;   // `stat`'s "Pwr Coulomb": the capacity the battery has learned, in milliampere-seconds (a new 50 Ah module says 180000000)
  double specified_ah = -1;   // the "48V/74AH" of the Specification line: the rated capacity, used when there is no Total Capacity line
  const auto handle = [&](const std::string& row) {
    const std::size_t colon = row.find(':');
    if (colon == std::string::npos) return;
    const std::string name = lower(trim(row.substr(0, colon))), value = trim(row.substr(colon + 1));
    long n = 0;
    for (const StatCounterInfo& counter : stat_catalog()) {
      if (name != counter.console) continue;
      const std::vector<std::string> words = detail::tokens(value);
      if (words.empty() || words[0].empty() || words[0].size() > 10) return;
      long long parsed = 0;
      for (char c : words[0]) { if (c < '0' || c > '9') return; parsed = parsed * 10 + (c - '0'); }
      bool known = false;
      for (auto& kept : module.counters) if (kept.first == counter.key) { kept.second = parsed; known = true; }
      if (!known && module.counters.size() < 48) module.counters.emplace_back(counter.key, parsed);
      ++found;
      return;
    }
    {
      std::string squeezed;   // the name with one space between the words ("Soft  version" is "soft version")
      for (const std::string& w : detail::tokens(name)) squeezed += (squeezed.empty() ? "" : " ") + w;
      if (squeezed == "manufacturer") {   // "Pylon", spaces and all; blank on some firmwares, and then nothing is said
        if (!value.empty() && !detail::carried(value, 32).empty()) { module.manufacturer = value; module.manufacturer_deduced = false; }
        return;
      }
      std::string* into = squeezed == "board version" ? &module.board_version : squeezed == "main soft version" ? &module.main_soft_version : squeezed == "soft version" ? &module.soft_version : nullptr;
      if (into != nullptr) {
        const std::vector<std::string> w = detail::tokens(value);
        if (!w.empty() && w[0].size() <= 24) *into = w[0];
        return;
      }
    }
    if (name == "cell number") { const std::vector<std::string> w = detail::tokens(value); if (!w.empty() && detail::integer(w[0], n) && n >= 1 && n <= 32) module.cell_count = static_cast<int>(n); return; }
    if (name == "max charge curr" || name == "max dischg curr") {   // "53000mA" or "-55000mA": the figure and its unit, with no space between them
      std::string digits = value;
      if (digits.size() > 2 && lower(digits.substr(digits.size() - 2)) == "ma") digits.erase(digits.size() - 2);
      if (detail::integer(trim(digits), n) && n != 0 && n > -1000000 && n < 1000000) (name == "max charge curr" ? module.max_charge_a : module.max_discharge_a) = (n < 0 ? -n : n) / 1000.0;
      return;
    }
    if (name == "console port rate") { const std::vector<std::string> w = detail::tokens(value); if (!w.empty() && detail::integer(w[0], n) && n >= 300 && n <= 1000000) module.console_baud = static_cast<int>(n); return; }
    if (name == "pwr coulomb") {
      const std::vector<std::string> words = detail::tokens(value);
      if (words.empty() || words[0].empty() || words[0].size() > 12) return;
      long long parsed = 0;
      for (char c : words[0]) { if (c < '0' || c > '9') return; parsed = parsed * 10 + (c - '0'); }
      coulomb_mas = parsed;
      return;
    }
    if (name == "specification") {
      const std::size_t slash = value.find('/');
      if (slash != std::string::npos && value.size() > slash + 3 && detail::integer(value.substr(slash + 1, value.size() - slash - 3), n) && lower(value.substr(value.size() - 2)) == "ah" && n > 0 && n <= 100000) specified_ah = static_cast<double>(n);
      return;
    }
    if (name == "device name" || name == "devicename") { if (!value.empty() && value.size() <= 24) { module.model = value; ++found; } }
    else if (name == "remain capacity" || name == "remaining capacity") { if (amp_hours(value, module.capacity_ah)) ++found; }
    else if (name == "total capacity" || name == "full capacity" || name == "capacity") { if (amp_hours(value, module.full_capacity_ah)) ++found; }
    else if (name == "cycle times" || name == "cycle" || name == "cycles") { const std::vector<std::string> t = detail::tokens(value); if (!t.empty() && detail::integer(t[0], n) && n >= 0 && n <= 1000000) { module.cycles = static_cast<int>(n); ++found; } }
  };
  for (char c : text) { if (c == '\n') { handle(line); line.clear(); } else line += c; }
  handle(line);
  module.counters.shrink_to_fit();
  if (specified_ah > 0 && module.full_capacity_ah < 0) { module.full_capacity_ah = specified_ah; ++found; }
  if (coulomb_mas > 0 && module.full_capacity_ah > 0) {   // health: what the battery holds now against what it was made to hold
    const double percent = static_cast<double>(coulomb_mas) / (module.full_capacity_ah * 3600000.0) * 100.0;
    module.health_percent = percent >= 100.0 ? 100 : static_cast<int>(percent + 0.5);
    ++found;
  }
  return found;
}

// The event of the text a `data event <item>` printed (the header part before the per-cell table); false when it has no item index or no time.
inline bool parse_event(const std::string& text, Event& out) {
  Event e;
  std::string line;
  bool in_item = false, done = false;
  const auto trim = [](std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
    return s;
  };
  const auto number = [&](const std::string& value, double scale, double& into) {
    const std::vector<std::string> words = detail::tokens(value);
    long n = 0;
    if (words.empty() || !detail::integer(words[0], n)) return false;
    into = static_cast<double>(n) * scale;
    return true;
  };
  const auto handle = [&](const std::string& row) {
    if (done) return;
    if (row.find("-------") != std::string::npos) { if (in_item) done = true; return; }
    const std::size_t colon = row.find(':');
    if (colon == std::string::npos) return;
    const std::string name = trim(row.substr(0, colon));
    const std::string value = trim(row.substr(colon + 1));
    if (name == "Item Index") { long n = 0; const std::vector<std::string> w = detail::tokens(value); if (!w.empty() && detail::integer(w[0], n) && n >= 0) { e.index = static_cast<int>(n); in_item = true; } return; }
    if (!in_item) return;
    double v = 0;
    const auto word = [&](std::string& into) {   // as printed, with one space between the words ("0x4        BVNOR" is "0x4 BVNOR")
      const std::vector<std::string> words = detail::tokens(value);
      std::string joined;
      for (const std::string& w : words) joined += (joined.empty() ? "" : " ") + w;
      if (!joined.empty() && joined.size() <= 40) into = joined;
    };
    if (name == "Time") word(e.time);
    else if (name == "Voltage") { if (number(value, 0.001, v)) e.voltage_v = v; }
    else if (name == "Current") { if (number(value, 0.001, v)) e.current_a = v; }
    else if (name == "Temperature") { if (number(value, 0.001, v)) e.temperature_c = v; }
    else if (name == "Percent") { if (number(value, 1, v) && v >= 0 && v <= 100) e.percent = static_cast<int>(v); }
    else if (name == "Base State") word(e.base_state);
    else if (name == "Volt. State") word(e.voltage_state);
    else if (name == "Curr. State") word(e.current_state);
    else if (name == "Tempr. State") word(e.temperature_state);
    else if (name == "Coul. Status") word(e.coulomb_state);
    else if (name == "Power Events") word(e.power_events);
    else if (name == "Bat Events") word(e.battery_events);
    else if (name == "System Fault") word(e.system_fault);
  };
  for (char c : text) { if (c == '\n') { handle(line); line.clear(); } else line += c; }
  handle(line);
  e.valid = in_item && !e.time.empty();
  if (e.valid) out = e;
  return e.valid;
}

// The code of the `System Fault` line of one module's own sheet (`pwr <module>`: "System Fault    : 0x40       VOLT err" gives "0x40 VOLT err", at most the 16 characters the
// contract takes). "" when the text is not the sheet of that module (its "Power <n>" line) or the code is zero. Read only: the sheet changes nothing in the battery.
inline std::string parse_system_fault(const std::string& text, int module) {
  bool mine = false;
  std::string code, line;
  const auto handle = [&](const std::string& row) {
    const std::vector<std::string> t = detail::tokens(row);
    long n = 0;
    if (t.size() == 2 && t[0] == "Power" && detail::integer(t[1], n)) mine = n == module;
    if (!mine || t.size() < 4 || t[0] != "System" || t[1] != "Fault" || t[2] != ":" || t[3].compare(0, 2, "0x") != 0) return;
    if (t[3].find_first_not_of('0', 2) == std::string::npos) return;   // 0x0: no fault
    code = t[3];
    for (std::size_t i = 4; i < t.size(); ++i) code += " " + t[i];
    if (code.size() > 16) code.resize(16);
  };
  for (char c : text) { if (c == '\n') { handle(line); line.clear(); } else line += c; }
  handle(line);
  return code;
}

// The health of each cell from the text a `soh <module>` command printed: rows of cell, voltage (mV), SOH count and status (Normal, Abnormal ...). Fills soh_counts in cell order and
// soh_abnormal with the cells whose status is not "Normal"; returns how many cells were read (0 when the text has no such table).
inline std::size_t parse_soh(const std::string& text, Module& module) {
  std::vector<int> counts, abnormal;
  std::string line;
  long first_index = 0;
  bool bad = false;
  const auto handle = [&](const std::string& row) {
    std::vector<std::string> t = detail::tokens(row);
    t.erase(std::remove(t.begin(), t.end(), std::string("-")), t.end());
    long index = 0, millivolts = 0, count = 0;
    if (t.size() < 4 || !detail::integer(t[0], index) || index < 0 || index > 31 || !detail::integer(t[1], millivolts) || !detail::integer(t[2], count)) return;
    if (counts.empty()) first_index = index;   // the table starts at cell 0 (or 1 on some firmwares) and goes on in order
    if (index != first_index + static_cast<long>(counts.size())) { bad = true; return; }
    if (millivolts < 0 || millivolts > 10000 || count < 0 || count > 1000000) { bad = true; return; }
    if (t[3] != "Normal") abnormal.push_back(static_cast<int>(counts.size()));
    counts.push_back(static_cast<int>(count));
  };
  for (char c : text) { if (c == '\n') { handle(line); line.clear(); } else line += c; }
  handle(line);
  if (bad) return 0;
  module.soh_counts = counts;
  module.soh_abnormal = abnormal;
  return counts.size();
}

// `pwrsys`: what the first battery of a stack says of the whole stack (state of charge and health, charge left and learned) and the limits it recommends. -1: it did not say.
// The layout is the one of a public MIT-licensed capture (guybw/PylontechToESPHome); it has not been seen on the owner's batteries, and no `login debug` is ever sent for it.
struct SystemSheet {
  bool valid = false;
  int modules_total = -1, modules_present = -1, modules_sleep = -1, soc_percent = -1, health_percent = -1;
  double remaining_ah = -1, full_capacity_ah = -1;
  double charge_voltage_v = -1, discharge_voltage_v = -1, charge_current_a = -1, discharge_current_a = -1;   // the limits of the whole stack, both currents as positive amperes
  int charge_allowed = -1, discharge_allowed = -1, force_charge = -1;   // the requests of a battery on CAN (0x35C): 1 yes, 0 no, -1 not told
};

// False (and `out` untouched) unless the answer carries its title and a state of charge: a refusal, a cut answer or another table is not taken.
inline bool parse_pwrsys(const std::string& text, SystemSheet& out) {
  if (text.find("Power System Information") == std::string::npos) return false;
  SystemSheet sheet;
  std::string stack_charge_v, stack_discharge_v;
  const auto handle = [&](const std::string& row) {
    const std::size_t colon = row.find(':');
    if (colon == std::string::npos) return;
    std::string name = row.substr(0, colon);
    while (!name.empty() && (name.front() == ' ' || name.front() == '\t')) name.erase(name.begin());
    while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) name.pop_back();
    const std::vector<std::string> fields = detail::tokens(row.substr(colon + 1));
    long value = 0;
    if (fields.empty() || !detail::integer(fields.front(), value)) return;
    const double milli = value / 1000.0, amps = (value < 0 ? -value : value) / 1000.0;
    const auto whole = [value](int& into, long high) { if (value >= 0 && value <= high) into = static_cast<int>(value); };
    const auto within_into = [](double& into, double v, double high) { if (within(v, 0, high)) into = v; };
    if (name == "Total Num") whole(sheet.modules_total, 64);
    else if (name == "Present Num") whole(sheet.modules_present, 64);
    else if (name == "Sleep Num") whole(sheet.modules_sleep, 64);
    else if (name == "System SOC") whole(sheet.soc_percent, 100);
    else if (name == "System SOH") whole(sheet.health_percent, 100);
    else if (name == "System RC") within_into(sheet.remaining_ah, milli, 100000);
    else if (name == "System FCC") within_into(sheet.full_capacity_ah, milli, 100000);
    else if (name == "system Recommend chg voltage") within_into(sheet.charge_voltage_v, milli, 1000);
    else if (name == "system Recommend dsg voltage") within_into(sheet.discharge_voltage_v, milli, 1000);
    else if (name == "system Recommend chg current") within_into(sheet.charge_current_a, amps, 16000);
    else if (name == "system Recommend dsg current") within_into(sheet.discharge_current_a, amps, 16000);
    // the lines without "system" are one module's: the voltages are the stack's too (the modules are in parallel), the currents are not
    else if (name == "Recommend chg voltage" && sheet.charge_voltage_v < 0) within_into(sheet.charge_voltage_v, milli, 1000);
    else if (name == "Recommend dsg voltage" && sheet.discharge_voltage_v < 0) within_into(sheet.discharge_voltage_v, milli, 1000);
  };
  std::string line;
  for (char ch : text) {
    if (ch == '\n' || ch == '\r') { handle(line); line.clear(); }
    else line += ch;
  }
  handle(line);
  if (sheet.soc_percent < 0) return false;
  sheet.valid = true;
  out = sheet;
  return true;
}

// A whole snapshot of a stack in one answer: the text of `getpwr` ("value#" for each field). The first line is the pack's voltage (mV), current (mA), temperature (m°C), the smallest
// cell charge (mAH) and the four states; then one line per cell (voltage, temperature, two states); then "0#" and "1#". False when the first line is not that.
struct PowerSnapshot {
  double voltage_v = 0, current_a = 0, temperature_c = 0, lowest_cell_ah = 0;   // the fourth field is the smallest charge of a cell in mAH (it equals the weakest cell's charge in `bat`)
  std::string base_state, voltage_state, current_state, temperature_state;
  std::vector<double> cells_v;
  std::vector<double> cell_temperatures_c;
  std::vector<std::string> cell_states;     // the two states of each cell, joined with a space
};
inline bool parse_getpwr(const std::string& text, PowerSnapshot& out) {
  PowerSnapshot snapshot;
  bool first = true, bad = false;
  std::string line;
  const auto fields = [](const std::string& row) {
    std::vector<std::string> values;
    std::string current;
    for (char c : row) {
      if (c == '#') { values.push_back(current); current.clear(); }
      else if (c != ' ' && c != '\t' && c != '\r') current += c;
      else if (!current.empty() && c == ' ') { /* a space inside a field is not expected: dropped */ }
    }
    if (!current.empty()) values.push_back(current);
    return values;
  };
  const auto handle = [&](const std::string& row) {
    if (bad || row.find('#') == std::string::npos) return;
    const std::vector<std::string> v = fields(row);
    long a = 0, b = 0, c = 0, d = 0;
    if (first) {
      if (v.size() < 8 || !detail::integer(v[0], a) || !detail::integer(v[1], b) || !detail::integer(v[2], c) || !detail::integer(v[3], d)) { bad = true; return; }
      snapshot.voltage_v = a / 1000.0; snapshot.current_a = b / 1000.0; snapshot.temperature_c = c / 1000.0; snapshot.lowest_cell_ah = d / 1000.0;
      snapshot.base_state = v[4]; snapshot.voltage_state = v[5]; snapshot.current_state = v[6]; snapshot.temperature_state = v[7];
      first = false;
      return;
    }
    if (v.size() >= 4 && detail::integer(v[0], a) && detail::integer(v[1], b) && a > 100 && a <= 10000) {
      snapshot.cells_v.push_back(a / 1000.0);
      snapshot.cell_temperatures_c.push_back(b / 1000.0);
      snapshot.cell_states.push_back(v[2] + " " + v[3]);
    }
  };
  for (char ch : text) { if (ch == '\n') { handle(line); line.clear(); } else line += ch; }
  handle(line);
  if (bad || first || snapshot.cells_v.size() > 32) return false;
  out = snapshot;
  return true;
}

// One row of a `datalist` table (the BMS's own log in a table): an entry of the event log, or a point of the history (one every 1800 s).
struct DataRow {
  int item = 0;
  std::string date, time;                    // "25-10-28" and "16:27:27" as the battery prints them (its own clock)
  double voltage_v = 0, current_a = 0, temperature_c = 0, temperature_low_c = 0, temperature_high_c = 0, cell_low_v = 0, cell_high_v = 0;
  std::string base_state, voltage_state, current_state, temperature_state;
  int percent = -1;
  std::string events;                        // the mnemonics of an event row as printed (BHV, BOV, IDLE ...); empty when there are none
  std::string error_code, mosfet_state;      // a history row: ErrCode (0x0) and the MOSFETs' state
  bool history = false;
};
struct DataList {
  std::vector<DataRow> rows;
  int save_every_s = -1;                     // "Save data every 1800 S" of the history; -1 when the table is not a history
};

// The rows of the text a `datalist event|history|misc <item>` printed. The console cuts a long table with "Press [Enter] to be continued" and the next rows come after blanks: those
// lines are skipped like any other that is not a row. Event rows and history rows are told apart by the 14th column (a percentage, or ErrCode "0x..."). Returns how many rows were read
// (at most 512); a row with a number that is out of range is skipped.
inline std::size_t parse_datalist(const std::string& text, DataList& out) {
  DataList list;
  std::string line;
  const auto handle = [&](const std::string& row) {
    const std::vector<std::string> t = detail::tokens(row);
    if (t.size() >= 5 && t[0] == "Save" && t[1] == "data" && t[2] == "every") { long n = 0; if (detail::integer(t[3], n) && n > 0 && n <= 86400) list.save_every_s = static_cast<int>(n); return; }
    long item = 0;
    if (t.size() < 15 || list.rows.size() >= 512 || !detail::integer(t[0], item) || item < 0 || t[1].size() != 8 || t[1][2] != '-' || t[1][5] != '-' || t[2].size() != 8 || t[2][2] != ':') return;
    long n[7] = {};
    for (std::size_t i = 0; i < 7; ++i) if (!detail::integer(t[3 + i], n[i])) return;
    DataRow r;
    r.item = static_cast<int>(item);
    r.date = t[1]; r.time = t[2];
    r.voltage_v = n[0] / 1000.0; r.current_a = n[1] / 1000.0; r.temperature_c = n[2] / 1000.0; r.temperature_low_c = n[3] / 1000.0; r.temperature_high_c = n[4] / 1000.0;
    r.cell_low_v = n[5] / 1000.0; r.cell_high_v = n[6] / 1000.0;
    if (r.cell_low_v < 0 || r.cell_low_v > 10 || r.cell_high_v < 0 || r.cell_high_v > 10) return;
    r.base_state = t[10]; r.voltage_state = t[11]; r.current_state = t[12]; r.temperature_state = t[13];
    const auto percent_of = [](const std::string& s, int& into) { long p = 0; if (s.size() > 1 && s.back() == '%' && detail::integer(s.substr(0, s.size() - 1), p) && p >= 0 && p <= 100) into = static_cast<int>(p); };
    if (t[14].compare(0, 2, "0x") == 0) {   // a history row: ErrCode, the MOSFETs' state, the charge, then the columns of each module
      r.history = true;
      r.error_code = t[14];
      if (t.size() > 15) r.mosfet_state = t[15];
      if (t.size() > 16) percent_of(t[16], r.percent);
    } else {
      percent_of(t[14], r.percent);
      for (std::size_t i = 15; i < t.size(); ++i) r.events += (r.events.empty() ? "" : " ") + t[i];
      if (r.events.size() > 40) r.events.resize(40);
    }
    list.rows.push_back(r);
  };
  for (char c : text) { if (c == '\n') { handle(line); line.clear(); } else line += c; }
  handle(line);
  out = list;
  return list.rows.size();
}

// Puts the cells of `bat <number>` on the module of that number (in the list `parse_pwr` made); false when the module is not in the list or not present.
inline bool attach_cells(std::vector<Module>& modules, int number, const std::vector<double>& cells) {
  for (Module& m : modules) if (m.number == number && m.present) { m.cells_v = cells; return true; }
  return false;
}

// The console ends every answer, a good one or a refusal ("Invalid command or fail to excute."), with a line of `$$` and its prompt (`pylon>` or `pylon_debug>`): the answer is
// whole when the text ends in that prompt. Waiting for it also leaves nothing of this answer to be taken for the next one, and a command the battery does not know is over at once
// instead of after the timeout.
inline bool console_done(const std::string& text) {
  const std::size_t end = text.find_last_not_of(" \r\n\t");
  if (end == std::string::npos || text[end] != '>') return false;
  const std::size_t marker = text.rfind("$$");
  return marker != std::string::npos && marker < end;
}

// The whole stack in a few numbers: the modules that are present, their mean voltage, the total current, the temperature range and the mean state of charge.
struct Stack {
  int modules = 0;
  double voltage_v = 0, current_a = 0, temperature_min_c = 0, temperature_max_c = 0;
  int soc_percent = -1;
  double cell_low_v = 0, cell_high_v = 0;
  double capacity_ah = -1, full_capacity_ah = -1, energy_kwh = -1;   // the modules' add up (they are in parallel); -1 unless every present module said (see full_estimated)
  bool full_estimated = false;        // full_capacity_ah counts a module that has not told its own as the others (see shared_capacity)
  int cycles = -1;                    // of the most used module
  int health_percent = -1;            // the mean of the modules that know theirs
  std::string model;                  // the first module's
  std::string state;                  // "charging", "discharging", "idle"
  bool alarm = false;                 // a protection, an alarm or a word that is not known in a state column (see state_alarms)
  bool has_power = false; double power_w = 0;   // the sum of the power the modules measured themselves
  int balancing = -1;                 // cells being balanced in all (-1 when no module says)
  bool protecting = false;            // any module is protecting
  int charge_mos = -1, discharge_mos = -1;   // the first module's that says
  bool has_temperature = false;       // at least one module says its temperature
  bool has_voltage = false;           // at least one module says its voltage
  bool has_current = true;            // every present module says its current: a total is the whole stack's or it is not told
  std::string manufacturer;           // the maker of the stack: only when every present module has the same one
  bool manufacturer_deduced = false;  // true when any of them was deduced
  bool manufacturer_configured = false;   // true when any of them is the one the owner wrote
};

// The rated capacity to take for a module that has not told its own: that of the others, only when every one that told it told the same and no two present modules name different
// models. -1: nothing is assumed (none told it, they differ, or the stack mixes models).
inline double shared_capacity(const std::vector<Module>& modules) {
  double capacity = -1;
  const std::string* model = nullptr;
  for (const Module& m : modules) {
    if (!m.present) continue;
    if (!m.model.empty()) {
      if (model != nullptr && *model != m.model) return -1;
      model = &m.model;
    }
    if (m.full_capacity_ah < 0) continue;
    if (capacity >= 0 && (m.full_capacity_ah - capacity > 0.005 || capacity - m.full_capacity_ah > 0.005)) return -1;
    capacity = m.full_capacity_ah;
  }
  return capacity;
}

// Whether the word of a state column is an alarm. "Normal", "Idle", "Charge" and "Dischg" are the normal ones; a plain "High" or "Low" is a warning level (a full battery at the
// end of a charge reads "High") and is not an alarm, except in the system alarm column. Everything else, a word never seen included, is taken for an alarm: nothing a BMS declares
// as a protection is hidden.
inline bool state_alarms(const std::string& word, bool system_column) {
  if (word.empty() || word == "Normal" || word == "Idle" || word == "Charge" || word == "Dischg") return false;
  return system_column || (word != "High" && word != "Low");
}

// Whether a `bat` table agrees with what `pwr` said of the same module a moment before (its lowest and highest cell). A table with bytes lost on the line, or read while the battery
// restarts, is far from it; a cell that really is out is in both. A module whose row gave no extremes is not judged.
inline bool cells_match_row(const Module& m, const std::vector<double>& cells) {
  if (cells.empty() || m.cell_low_v <= 0 || m.cell_high_v <= 0) return true;
  constexpr double kMargin = 0.25;
  for (const double v : cells) if (v >= kUnreadCellV && (v < m.cell_low_v - kMargin || v > m.cell_high_v + kMargin)) return false;   // a cell at 0 V has its own rule (see the poller)
  return true;
}

inline Stack summarise(const std::vector<Module>& modules) {
  Stack s;
  double voltage = 0, soc = 0, current = 0, soc_ah = 0, ah = 0;
  int with_soc_ah = 0;
  int with_soc = 0, with_health = 0, with_capacity = 0, with_full = 0;
  double health = 0;
  bool first = true, one_maker = true;
  int with_voltage = 0;
  for (const Module& m : modules) {
    if (!m.present) continue;
    ++s.modules;
    if (s.modules == 1) s.manufacturer = m.manufacturer;
    else if (m.manufacturer != s.manufacturer) one_maker = false;
    if (m.manufacturer_deduced) s.manufacturer_deduced = true;
    if (m.manufacturer_configured) s.manufacturer_configured = true;
    if (m.has_voltage) { voltage += m.voltage_v; ++with_voltage; }
    if (m.has_current) current += m.current_a;
    else s.has_current = false;
    if (m.soc_percent >= 0) {
      soc += m.soc_percent; ++with_soc;
      if (m.full_capacity_ah > 0) { soc_ah += m.soc_percent * m.full_capacity_ah; ah += m.full_capacity_ah; ++with_soc_ah; }
    }
    double cell_low = m.cell_low_v, cell_high = m.cell_high_v;
    if (!m.cells_v.empty()) {   // the cells' own extremes are truer than the module's Vlow and Vhigh columns
      cell_low = 0; cell_high = 0;
      bool any = false;
      for (std::size_t i = 0; i < m.cells_v.size(); ++i) {   // a cell that is not read has no voltage: it is told as such (cells_unread), not as the lowest of the stack
        if (std::find(m.cells_unread.begin(), m.cells_unread.end(), static_cast<int>(i)) != m.cells_unread.end()) continue;
        const double v = m.cells_v[i];
        if (!any) { cell_low = cell_high = v; any = true; }
        else { if (v < cell_low) cell_low = v; if (v > cell_high) cell_high = v; }
      }
      // The table is read in turns and kept when a new one does not come, while the module's own columns are of this cycle: the worse of the two counts, so that an old
      // table never hides a cell that has gone too high or too low.
      if (m.cells_unread.empty() && m.cell_low_v > 0 && (!any || m.cell_low_v < cell_low)) cell_low = m.cell_low_v;   // with a cell not read, the column may be that cell
      if (m.cell_high_v > cell_high) cell_high = m.cell_high_v;
    }
    if (!m.cells_unread.empty() || base_word_matters(m.base_state)) s.alarm = true;
    for (const CellFlag& flag : m.cell_flags) if (flag.column[0] == 'b' || state_alarms(flag.word, false)) s.alarm = true;
    if (m.has_temperature) {
      if (!s.has_temperature || m.temperature_low_c < s.temperature_min_c) s.temperature_min_c = m.temperature_low_c;
      if (!s.has_temperature || m.temperature_high_c > s.temperature_max_c) s.temperature_max_c = m.temperature_high_c;
      s.has_temperature = true;
    }
    if (!(cell_high > 0)) {}   // this module's extremes are not told: the others' stand for the stack
    else if (first) { s.cell_low_v = cell_low; s.cell_high_v = cell_high; first = false; }
    else {
      if (cell_low < s.cell_low_v) s.cell_low_v = cell_low;
      if (cell_high > s.cell_high_v) s.cell_high_v = cell_high;
    }
    if (m.capacity_ah >= 0) { s.capacity_ah = (s.capacity_ah < 0 ? 0 : s.capacity_ah) + m.capacity_ah; ++with_capacity; }
    if (m.full_capacity_ah >= 0) { s.full_capacity_ah = (s.full_capacity_ah < 0 ? 0 : s.full_capacity_ah) + m.full_capacity_ah; ++with_full; }
    if (m.cycles > s.cycles) s.cycles = m.cycles;
    if (m.health_percent >= 0) { health += m.health_percent; ++with_health; }
    if (s.model.empty()) s.model = m.model;
    if (m.has_power) { s.has_power = true; s.power_w += m.power_w; }
    if (m.balancing >= 0) s.balancing = (s.balancing < 0 ? 0 : s.balancing) + m.balancing;
    if (m.protecting) s.protecting = true;
    if (s.charge_mos < 0) s.charge_mos = m.charge_mos;
    if (s.discharge_mos < 0) s.discharge_mos = m.discharge_mos;
    for (const std::string* state : {&m.voltage_state, &m.current_state, &m.temperature_state, &m.cell_voltage_state, &m.cell_temperature_state, &m.mosfet_temperature_state})
      if (state_alarms(*state, false)) s.alarm = true;
    if (state_alarms(m.system_alarm_state, true)) s.alarm = true;
  }
  // A total is the whole stack's or it is not told: the sum of only some modules reads as a half empty (or a small) bank. In the full capacity a module without its sheet counts as
  // the others when they are all alike: the message then has a total while that module has no full_capacity_ah, which is how a reader knows it is an estimate.
  if (with_capacity != s.modules) s.capacity_ah = -1;
  if (with_full != s.modules) {
    const double each = shared_capacity(modules);
    if (each >= 0) { s.full_capacity_ah += each * (s.modules - with_full); s.full_estimated = true; }
    else s.full_capacity_ah = -1;
  }
  if (!one_maker) s.manufacturer.clear();
  if (s.manufacturer.empty()) s.manufacturer_deduced = s.manufacturer_configured = false;
  if (!within(s.capacity_ah, 0, 100000)) s.capacity_ah = -1;
  if (!within(s.full_capacity_ah, 0, 100000)) s.full_capacity_ah = -1;
  if (s.has_power && !within(s.power_w, -1000000, 1000000)) s.has_power = false;
  if (s.balancing > 512) s.balancing = -1;
  if (s.modules > 0) {
    s.has_voltage = with_voltage > 0;
    if (s.has_voltage) s.voltage_v = voltage / with_voltage;   // the modules of a stack are in parallel: the same voltage, so the mean is what the bus has
    s.current_a = s.has_current ? current : 0;                 // and their currents add
    if (s.capacity_ah >= 0 && s.has_voltage) s.energy_kwh = s.capacity_ah * s.voltage_v / 1000.0;
    if (!within(s.energy_kwh, 0, 10000)) s.energy_kwh = -1;
    // weighted by capacity when every module with a state of charge says its capacity: a large empty battery counts for more than a small full one
    if (with_soc > 0) s.soc_percent = static_cast<int>((with_soc_ah == with_soc ? soc_ah / ah : soc / with_soc) + 0.5);
    if (with_health > 0) s.health_percent = static_cast<int>(health / with_health + 0.5);
    s.state = !s.has_current ? "" : s.current_a > 0.5 ? "charging" : s.current_a < -0.5 ? "discharging" : "idle";
  }
  return s;
}

// ---- the RS485 frame -----------------------------------------------------------------------------------------------------------------

inline char hex_digit(unsigned value) { return "0123456789ABCDEF"[value & 0xF]; }
inline std::string hex(unsigned value, int digits) {
  std::string out;
  for (int shift = (digits - 1) * 4; shift >= 0; shift -= 4) out += hex_digit(value >> shift);
  return out;
}

// The four hexadecimal characters of LENGTH for an INFO of `info_length` characters: the check nibble and the 12-bit length.
inline std::string length_field(std::size_t info_length) {
  const unsigned len = static_cast<unsigned>(info_length) & 0xFFF;
  const unsigned sum = (len & 0xF) + ((len >> 4) & 0xF) + ((len >> 8) & 0xF);
  const unsigned check = ((~sum) + 1) & 0xF;
  return hex(check, 1) + hex(len, 3);
}

// The checksum characters for the text from VER to the end of INFO.
inline std::string frame_checksum(std::string_view body) {
  unsigned sum = 0;
  for (char c : body) sum += static_cast<unsigned char>(c);
  return hex(((~sum) + 1) & 0xFFFF, 4);
}

// A frame: '~' VER ADR CID1 CID2 LENGTH INFO CHKSUM CR. `info` is the hexadecimal text of INFO (may be empty).
inline std::string build_frame(unsigned version, unsigned address, unsigned cid1, unsigned cid2, std::string_view info) {
  std::string body = hex(version, 2) + hex(address, 2) + hex(cid1, 2) + hex(cid2, 2) + length_field(info.size()) + std::string(info);
  return "~" + body + frame_checksum(body) + "\r";
}

struct Frame {
  unsigned version = 0, address = 0, cid1 = 0, cid2 = 0;   // cid2 of a reply is its return code
  std::string info;
};

inline bool parse_frame(std::string_view text, Frame& out) {
  if (text.size() < 18 || text.front() != '~' || text.back() != '\r') return false;
  const std::string_view body = text.substr(1, text.size() - 6);   // between '~' and the four checksum characters and CR
  for (char c : text.substr(1, text.size() - 2)) if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return false;
  if (frame_checksum(body) != text.substr(text.size() - 5, 4)) return false;
  const auto number = [&](std::size_t at, std::size_t digits) {
    unsigned value = 0;
    for (std::size_t i = 0; i < digits; ++i) { const char c = body[at + i]; value = value * 16 + (c <= '9' ? static_cast<unsigned>(c - '0') : static_cast<unsigned>(c - 'A' + 10)); }
    return value;
  };
  const std::size_t info_length = number(9, 3);
  if (body.size() != 12 + info_length || length_field(info_length) != body.substr(8, 4)) return false;
  out.version = number(0, 2); out.address = number(2, 2); out.cid1 = number(4, 2); out.cid2 = number(6, 2);
  out.info = std::string(body.substr(12));
  return true;
}

// ---- the INFO of two replies ---------------------------------------------------------------------------------------------------------
// The layouts of the public MIT-licensed library Frankkkkk/python-pylontech, whose captured frames of US2000, US3000 and UP2500 the tests read. They only decode: nothing here asks
// over RS485 yet, and no battery of this project has been read this way.

struct AnalogModule {
  std::vector<int> cells_mv;
  std::vector<int> temperatures_dc;   // tenths of a degree; the first is the one of the electronics
  int current_da = 0;                 // tenths of an ampere, positive while charging
  int voltage_mv = 0;
  long remaining_mah = 0, total_mah = 0;
  int cycles = 0;
};

struct ManagementInfo {
  int charge_voltage_mv = 0, discharge_voltage_mv = 0;
  int charge_current_da = 0, discharge_current_da = 0;   // the discharge limit comes negative
  bool charge_enable = false, discharge_enable = false, charge_immediately_1 = false, charge_immediately_2 = false, full_charge_request = false;
};

namespace detail {

// Reads the hexadecimal text of an INFO from left to right; once it runs short or meets another character every later read fails.
class HexReader {
 public:
  explicit HexReader(std::string_view text) : text_(text) {}
  bool ok() const { return ok_; }
  bool done() const { return ok_ && at_ == text_.size(); }
  long take(std::size_t digits) {
    if (!ok_ || at_ + digits > text_.size()) {
      ok_ = false;
      return 0;
    }
    long value = 0;
    for (std::size_t i = 0; i < digits; ++i) {
      const char c = text_[at_ + i];
      const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
      if (digit < 0) {
        ok_ = false;
        return 0;
      }
      value = value * 16 + digit;
    }
    at_ += digits;
    return value;
  }
  int signed16() {
    const long value = take(4);
    return static_cast<int>(value >= 0x8000 ? value - 0x10000 : value);
  }

 private:
  std::string_view text_;
  std::size_t at_ = 0;
  bool ok_ = true;
};

inline bool analog_module(HexReader& in, AnalogModule& out) {
  const long cells = in.take(2);
  if (!in.ok() || cells < 1 || cells > 32) return false;
  for (long i = 0; i < cells; ++i) out.cells_mv.push_back(in.signed16());
  const long temperatures = in.take(2);
  if (!in.ok() || temperatures < 1 || temperatures > 16) return false;
  for (long i = 0; i < temperatures; ++i) out.temperatures_dc.push_back(in.signed16() - 2731);   // sent as tenths of a kelvin
  out.current_da = in.signed16();
  out.voltage_mv = static_cast<int>(in.take(4));
  const long remaining = in.take(4);
  const long items = in.take(2);
  const long total = in.take(4);
  out.cycles = static_cast<int>(in.take(4));
  out.remaining_mah = remaining;
  out.total_mah = total;
  if (items > 2) {   // a large module says its capacities again, in three bytes
    out.remaining_mah = in.take(6);
    out.total_mah = in.take(6);
  }
  return in.ok();
}

}  // namespace detail

// The INFO of the reply to the analogue values (command 0x42). `whole_stack`: it was asked with FF, so a count of modules follows the information flag; otherwise the number of the
// module asked for follows it and one module comes. False (and `out` empty) for anything that does not fill the text exactly.
inline bool read_analog(std::string_view info, bool whole_stack, std::vector<AnalogModule>& out) {
  out.clear();
  detail::HexReader in(info);
  in.take(2);   // the information flag
  const long second = in.take(2);
  const long modules = whole_stack ? second : 1;
  if (!in.ok() || modules < 1 || modules > 16) return false;
  for (long i = 0; i < modules; ++i) {
    AnalogModule module;
    if (!detail::analog_module(in, module)) {
      out.clear();
      return false;
    }
    out.push_back(std::move(module));
  }
  if (!in.done()) out.clear();
  return in.done();
}

// The INFO of the reply to the management information (command 0x92): what the battery asks of its charger.
inline bool read_management(std::string_view info, ManagementInfo& out) {
  detail::HexReader in(info);
  in.take(2);   // the module asked for
  ManagementInfo read;
  read.charge_voltage_mv = static_cast<int>(in.take(4));
  read.discharge_voltage_mv = static_cast<int>(in.take(4));
  read.charge_current_da = in.signed16();
  read.discharge_current_da = in.signed16();
  const long status = in.take(2);
  if (!in.done()) return false;
  read.charge_enable = (status & 0x80) != 0;
  read.discharge_enable = (status & 0x40) != 0;
  read.charge_immediately_2 = (status & 0x20) != 0;
  read.charge_immediately_1 = (status & 0x10) != 0;
  read.full_charge_request = (status & 0x08) != 0;
  out = read;
  return true;
}


// ---- the INFO of further reading commands, as the public "RS485 protocol, low voltage" V3.3 document lays them out. Verified with made-up and simulated frames only. ----
struct SystemParameters {   // command 0x47
  int cell_high_mv = 0, cell_low_mv = 0, cell_under_mv = 0;
  int charge_high_dc = 0, charge_low_dc = 0, charge_current_da = 0;   // temperatures in tenths of a degree Celsius, currents as sent
  int module_high_mv = 0, module_low_mv = 0, module_under_mv = 0;
  int discharge_high_dc = 0, discharge_low_dc = 0, discharge_current_da = 0;
};

// INFO: an info flag, then twelve numbers of two bytes.
inline bool read_parameters(std::string_view info, SystemParameters& out) {
  if (info.size() < 50) return false;
  detail::HexReader in(info);
  in.take(2);
  SystemParameters p;
  p.cell_high_mv = static_cast<int>(in.take(4));
  p.cell_low_mv = static_cast<int>(in.take(4));
  p.cell_under_mv = in.signed16();
  p.charge_high_dc = in.signed16() - 2731;
  p.charge_low_dc = in.signed16() - 2731;
  p.charge_current_da = in.signed16();
  p.module_high_mv = static_cast<int>(in.take(4));
  p.module_low_mv = static_cast<int>(in.take(4));
  p.module_under_mv = static_cast<int>(in.take(4));
  p.discharge_high_dc = in.signed16() - 2731;
  p.discharge_low_dc = in.signed16() - 2731;
  p.discharge_current_da = in.signed16();
  if (!in.ok()) return false;
  out = p;
  return true;
}

inline std::string describe(const SystemParameters& p) {
  const auto n = [](const char* name, int value) { return std::string(name) + "=" + std::to_string(value) + " "; };
  return n("cell_high_mv", p.cell_high_mv) + n("cell_low_mv", p.cell_low_mv) + n("cell_under_mv", p.cell_under_mv) + n("charge_high_dc", p.charge_high_dc) +
         n("charge_low_dc", p.charge_low_dc) + n("charge_current_da", p.charge_current_da) + n("module_high_mv", p.module_high_mv) + n("module_low_mv", p.module_low_mv) +
         n("module_under_mv", p.module_under_mv) + n("discharge_high_dc", p.discharge_high_dc) + n("discharge_low_dc", p.discharge_low_dc) + n("discharge_current_da", p.discharge_current_da);
}

// Printable text of a fixed field sent as bytes, without the padding.
inline std::string field_text(detail::HexReader& in, int bytes) {
  std::string text;
  for (int i = 0; i < bytes; ++i) {
    const long b = in.take(2);
    if (b >= 0x20 && b < 0x7F) text += static_cast<char>(b);
  }
  while (!text.empty() && text.back() == ' ') text.pop_back();
  return text;
}

struct MakerInfo {   // command 0x51
  std::string name, version, maker;
};

// INFO: the name of the battery (10 bytes), the software version (2), the maker's name (20).
inline bool read_maker(std::string_view info, MakerInfo& out) {
  if (info.size() < 64) return false;
  detail::HexReader in(info);
  MakerInfo m;
  m.name = field_text(in, 10);
  const long major = in.take(2), minor = in.take(2);
  m.version = std::to_string(major) + "." + std::to_string(minor);
  m.maker = field_text(in, 20);
  if (!in.ok()) return false;
  out = m;
  return true;
}

// Command 0x93. INFO: the command value (the address asked), then the serial number (16 bytes).
inline bool read_serial(std::string_view info, std::string& out) {
  if (info.size() < 34) return false;
  detail::HexReader in(info);
  in.take(2);
  const std::string serial = field_text(in, 16);
  if (!in.ok() || serial.empty()) return false;
  out = serial;
  return true;
}

struct AlarmInfo {   // command 0x44
  std::vector<int> cells, temperatures;   // 0 normal, 1 below the limit, 2 above it, 0xF0 another error
  int charge_current = 0, module_voltage = 0, discharge_current = 0;
  int status1 = 0, status2 = 0, status3 = 0, status4 = 0, status5 = 0;
};

// INFO: data flag, command value, then M and M bytes, N and N bytes, charge current, module voltage, discharge current and five status bytes.
inline bool read_alarms(std::string_view info, AlarmInfo& out) {
  detail::HexReader in(info);
  in.take(2);
  in.take(2);
  AlarmInfo a;
  const long cells = in.take(2);
  if (!in.ok() || cells < 1 || cells > 32) return false;
  for (long i = 0; i < cells; ++i) a.cells.push_back(static_cast<int>(in.take(2)));
  const long temperatures = in.take(2);
  if (!in.ok() || temperatures < 0 || temperatures > 16) return false;
  for (long i = 0; i < temperatures; ++i) a.temperatures.push_back(static_cast<int>(in.take(2)));
  a.charge_current = static_cast<int>(in.take(2));
  a.module_voltage = static_cast<int>(in.take(2));
  a.discharge_current = static_cast<int>(in.take(2));
  a.status1 = static_cast<int>(in.take(2));
  a.status2 = static_cast<int>(in.take(2));
  a.status3 = static_cast<int>(in.take(2));
  a.status4 = static_cast<int>(in.take(2));
  a.status5 = static_cast<int>(in.take(2));
  if (!in.ok()) return false;
  out = a;
  return true;
}

// The alarms in the words of the console, so that every client reads them the same way.
inline void apply_alarms(const AlarmInfo& a, Module& m) {
  const auto any = [](const std::vector<int>& list, int value) { for (const int v : list) if (v == value) return true; return false; };
  m.voltage_state = (a.status1 & 0x01) ? "OV" : (a.status1 & 0x80) ? "UV" : a.module_voltage == 2 ? "High" : a.module_voltage == 1 ? "Low" : "Normal";
  m.current_state = (a.status1 & 0x14) ? "OC" : (a.charge_current == 2 || a.discharge_current == 2) ? "High" : "Normal";
  m.temperature_state = (a.status1 & 0x60) ? "OT" : any(a.temperatures, 0xF0) ? "Error" : any(a.temperatures, 2) ? "High" : any(a.temperatures, 1) ? "Low" : "Normal";
  m.cell_voltage_state = (a.status1 & 0x02) ? "UV" : any(a.cells, 0xF0) ? "Error" : any(a.cells, 2) ? "High" : any(a.cells, 1) ? "Low" : "Normal";
  m.protecting = a.status1 != 0;
}

// The word of one cell or sensor of 0x44: 1 below its limit, 2 above it, 0xF0 another error; "" when normal.
inline const char* alarm_word(int value) { return value == 1 ? "Low" : value == 2 ? "High" : value == 0xF0 ? "Error" : value == 0 ? "" : "Error"; }

// The temperature sensors of an RS485 module with what each measures, as the V3.3 document lays them out: the first is the electronics, the next ones the cells, and the sixth of a
// module with six the transistors. Labelled by their place ("T1"...), since the document does not say which cells each one sees.
inline void label_rs485_temperatures(Module& m) {
  m.temperature_sensors.clear();
  const std::size_t n = m.temperatures_c.size() < 8 ? m.temperatures_c.size() : 8;
  for (std::size_t i = 0; i < n; ++i) {
    TempSensor t;
    t.kind = i == 0 ? "bms" : (n == 6 && i == 5) ? "mos" : "cells";
    t.label = "T" + std::to_string(i + 1);
    t.c = static_cast<float>(m.temperatures_c[i]);
    m.temperature_sensors.push_back(t);
  }
}

// What 0x44 says of each cell and each sensor: a cell out of its limits becomes a flag of that cell, a sensor out of its limits says so in its state.
inline void apply_alarm_details(const AlarmInfo& a, Module& m) {
  m.cell_flags.clear();
  for (std::size_t i = 0; i < a.cells.size() && i < 32; ++i) {
    const char* word = alarm_word(a.cells[i]);
    if (*word != 0) m.cell_flags.push_back(CellFlag{static_cast<int>(i), "voltage", word});
  }
  for (std::size_t i = 0; i < a.temperatures.size() && i < m.temperature_sensors.size(); ++i) m.temperature_sensors[i].state = alarm_word(a.temperatures[i]);
}

}  // namespace armor::solar::pylontech
