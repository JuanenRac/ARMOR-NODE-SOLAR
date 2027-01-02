// ARMOR-NODE-SOLAR - a Seplos battery management system (protocol 2.0) asked for its telemetry (command 0x42) and its alarms (command 0x44) over RS485 or RS232, 9600 baud.
// Read only: those two requests are the only ones this driver can build. The frame is the one of the Pylontech protocol (pylontech.hpp).
// The layout of the telemetry is the one of the public Apache-2.0 project syssi/esphome-seplos-bms, whose published captured answer the tests read; that of the alarms is the one of
// the maker's public "BMS Communication Protocol V2.0"; both written again here. A pack is asked at its own address (0 to 15, the DIP switches): the port's "addresses" setting,
// or the pack at address 0 when it is empty. No Seplos battery of this project has been read this way: tried with the simulator only.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <string>
#include <vector>

#include "equipment_driver.hpp"

namespace armor::solar::drivers {

class SeplosDriver final : public Driver {
 public:
  static constexpr unsigned kVersion = 0x20, kAddress = 0x00, kBattery = 0x46, kTelemetry = 0x42, kAlarms = 0x44;
  static constexpr unsigned kReadOnly[] = {kTelemetry, kAlarms};
  static constexpr std::size_t kMostText = 1024, kMostPacks = 15;

  bool inverter() const override { return false; }

  int lowest_address() const override { return 0; }   // a pack may be at address 0

  void set_bus(const std::vector<int>& addresses, bool) override {
    addresses_.clear();
    for (const int a : addresses) if (a >= 0 && a <= 15 && addresses_.size() < kMostPacks) addresses_.push_back(static_cast<unsigned>(a));
    if (addresses_.empty()) addresses_.push_back(kAddress);
  }

  std::vector<std::uint8_t> begin() override {
    out_ = Out();
    error_ = "";
    at_ = 0;
    alarms_ = false;
    last_error_ = "timeout";
    return ask();
  }

  Rx feed(std::uint8_t byte, std::vector<std::uint8_t>& next) override {
    if (byte == '~') text_.clear();
    else if (text_.empty()) return Rx::kMore;
    text_ += static_cast<char>(byte);
    if (byte != '\r') {
      if (text_.size() >= kMostText) text_.clear();
      return Rx::kMore;
    }
    const std::string whole = text_;
    text_.clear();
    if (whole == sent_) return Rx::kMore;   // our own request, heard back on a half-duplex line
    pylontech::Frame frame;
    if (!pylontech::parse_frame(whole, frame)) return failed("crc", next);
    if (frame.cid1 != kBattery || frame.address != addresses_[at_]) return Rx::kMore;
    if (frame.cid2 != 0) return failed("nak", next);
    if (alarms_) {
      decode_alarms(frame.info, out_.modules.back());   // an answer that does not read leaves the pack as the telemetry told it
      return next_pack(next);
    }
    pylontech::Module m;
    if (!decode(frame.info, m)) return failed("format", next);
    m.number = static_cast<int>(at_) + 1;   // the place of the address in the port's list: a silent pack leaves a gap
    out_.modules.push_back(m);
    alarms_ = true;
    next = ask();
    return Rx::kNext;
  }

  Rx timeout(std::vector<std::uint8_t>& next) override { text_.clear(); return failed("timeout", next); }

  // INFO: data flag, command group, cells and their millivolts, temperatures (tenths of a kelvin), current (0.01 A), voltage (0.01 V), remaining (0.01 Ah), a count of
  // further items, capacity (0.01 Ah), state of charge (0.1 %), rated capacity, cycles, state of health (0.1 %), port voltage. What follows cycles may be missing.
  static bool decode(std::string_view info, pylontech::Module& m) {
    pylontech::detail::HexReader in(info);
    in.take(2);
    in.take(2);
    const long cells = in.take(2);
    if (!in.ok() || cells < 1 || cells > 32) return false;
    for (long i = 0; i < cells; ++i) m.cells_v.push_back(in.take(4) / 1000.0);
    const long temperatures = in.take(2);
    if (!in.ok() || temperatures < 0 || temperatures > 16) return false;
    for (long i = 0; i < temperatures; ++i) m.temperatures_c.push_back((in.take(4) - 2731) / 10.0);
    m.current_a = in.signed16() * 0.01;
    m.voltage_v = in.take(4) * 0.01;
    const long remaining = in.take(4);
    in.take(2);
    const long full = in.take(4);
    const long soc = in.take(4);
    const long rated = in.take(4);
    if (!in.ok()) return false;
    (void)rated;
    detail::finish_module(m);
    m.has_temperature = !m.temperatures_c.empty();
    label_temperatures(m);
    if (full > 0) { m.capacity_ah = remaining * 0.01; m.full_capacity_ah = full * 0.01; }
    m.soc_percent = static_cast<int>((soc + 5) / 10);
    const long cycles = in.take(4);
    if (in.ok()) m.cycles = static_cast<int>(cycles);
    const long health = in.take(4);
    if (in.ok()) m.health_percent = static_cast<int>((health + 5) / 10);
    m.manufacturer = "Seplos";
    m.manufacturer_deduced = true;
    pylontech::keep_plausible(m);
    return true;
  }

  // INFO of the answer to 0x44: data flag, command group, the number of cells and a byte for each, the number of temperatures and a byte for each (00 normal, 01 below the lower
  // limit, 02 above the upper one, anything else another alarm), a byte for the current and one for the total voltage, the number of event bytes P (20) and those bytes:
  // events 1 to 6, the switches, two bytes of balancing, the system state, two bytes of broken sense wires, events 7 and 8. False, and nothing changed, when it does not read.
  static bool decode_alarms(std::string_view info, pylontech::Module& m) {
    pylontech::detail::HexReader in(info);
    in.take(2);
    in.take(2);
    const long cells = in.take(2);
    if (!in.ok() || cells < 1 || cells > 32) return false;
    std::vector<long> cell(static_cast<std::size_t>(cells), 0);
    for (long& v : cell) v = in.take(2);
    const long count = in.take(2);
    if (!in.ok() || count < 0 || count > 16) return false;
    std::vector<long> temperature(static_cast<std::size_t>(count), 0);
    for (long& v : temperature) v = in.take(2);
    const long current = in.take(2), voltage = in.take(2), events = in.take(2);
    if (!in.ok() || events < 14 || events > 32) return false;
    std::vector<long> e(static_cast<std::size_t>(events), 0);
    for (long& v : e) v = in.take(2);
    if (!in.ok()) return false;

    bool any = false, protecting = false;
    const auto flag = [&](int at, const char* column, const char* word) {
      any = true;
      if (m.cell_flags.size() < 8) m.cell_flags.push_back(pylontech::CellFlag{at, column, word});
    };
    // the named events first: the eight flags a module takes keep what matters most
    struct Bit { std::uint8_t byte, bit; const char* name; bool protection; };
    static const Bit kBits[] = {
        {4, 5, "ShortCircuit", true},     {4, 1, "ChgOverCurrent", true},   {4, 3, "DsgOverCurrent", true},   {4, 4, "SurgeCurrent", true},
        {1, 1, "CellOverVolt", true},     {1, 3, "CellUnderVolt", true},    {1, 5, "PackOverVolt", true},     {1, 7, "PackUnderVolt", true},
        {2, 1, "ChgOverTemp", true},      {2, 3, "ChgUnderTemp", true},     {2, 5, "DsgOverTemp", true},      {2, 7, "DsgUnderTemp", true},
        {3, 1, "EnvOverTemp", true},      {3, 3, "EnvUnderTemp", true},     {3, 4, "MosOverTemp", true},      {4, 6, "SurgeLocked", true},
        {4, 7, "ShortLocked", true},      {5, 0, "ChgHighVolt", true},      {5, 3, "SocTooLow", true},        {5, 4, "LowVoltNoChg", true},
        {5, 5, "ReversePolarity", true},  {5, 6, "OutputFault", true},      {0, 0, "VoltSensorFault", false}, {0, 1, "TempSensorFault", false},
        {0, 2, "CurrSensorFault", false}, {0, 3, "KeySwitchFault", false},  {0, 4, "CellDropOut", false},     {0, 5, "ChgSwitchFault", false},
        {0, 6, "DsgSwitchFault", false},  {0, 7, "CurLimitFault", false},   {13, 0, "EepromError", false},    {13, 1, "ClockError", false},
        {1, 0, "CellVoltHigh", false},    {1, 2, "CellVoltLow", false},     {1, 4, "PackVoltHigh", false},    {1, 6, "PackVoltLow", false},
        {2, 0, "ChgTempHigh", false},     {2, 2, "ChgTempLow", false},      {2, 4, "DsgTempHigh", false},     {2, 6, "DsgTempLow", false},
        {3, 0, "EnvTempHigh", false},     {3, 2, "EnvTempLow", false},      {3, 5, "MosTempHigh", false},     {4, 0, "ChgCurrentHigh", false},
        {4, 2, "DsgCurrentHigh", false},  {5, 2, "SocLow", false}};
    for (const Bit& b : kBits)
      if ((e[b.byte] >> b.bit) & 1) { flag(-1, "system", b.name); protecting = protecting || b.protection; }
    const auto word = [](long v) { return v == 1 ? "Low" : v == 2 ? "High" : "Alarm"; };
    for (std::size_t i = 0; i < cell.size(); ++i) if (cell[i] != 0) flag(static_cast<int>(i), "voltage", word(cell[i]));
    for (std::size_t i = 0; i < temperature.size(); ++i) {
      if (temperature[i] == 0) continue;
      flag(-1, "temperature", word(temperature[i]));
      if (i < m.temperature_sensors.size()) m.temperature_sensors[i].state = word(temperature[i]);
    }
    if (current != 0) flag(-1, "current", word(current));
    if (voltage != 0) flag(-1, "voltage", word(voltage));
    m.discharge_mos = (e[6] & 0x01) != 0 ? 1 : 0;
    m.charge_mos = (e[6] & 0x02) != 0 ? 1 : 0;
    m.cells_balancing.clear();
    for (int i = 0; i < 16 && i < static_cast<int>(cells); ++i) if ((e[7 + i / 8] >> (i % 8)) & 1) m.cells_balancing.push_back(i);
    m.balancing = static_cast<int>(m.cells_balancing.size());
    m.protecting = protecting;
    m.system_alarm_state = any ? "Alarm" : "Normal";
    return true;
  }

 private:
  // Six sensors are four on the cells, the air around and the power transistors, in that order; any other number is told as probes.
  static void label_temperatures(pylontech::Module& m) {
    static const char* const kProbes[] = {"T1", "T2", "T3", "T4", "T5", "T6", "T7", "T8"};
    const bool six = m.temperatures_c.size() == 6;
    for (std::size_t i = 0; i < m.temperatures_c.size() && i < 8; ++i) {
      const bool ambient = six && i == 4, mos = six && i == 5;
      detail::add_sensor(m, m.temperatures_c[i], ambient ? "ambient" : mos ? "mos" : "probe", ambient ? "ENV" : mos ? "MOS" : kProbes[i]);
    }
  }

  std::vector<std::uint8_t> ask() {
    const unsigned address = addresses_[at_];
    command_ = alarms_ ? "alarms (0x44)" : "telemetry (0x42)";
    text_.clear();
    sent_ = pylontech::build_frame(kVersion, address, kBattery, alarms_ ? kAlarms : kTelemetry, pylontech::hex(address, 2));
    return std::vector<std::uint8_t>(sent_.begin(), sent_.end());
  }
  // The alarms are an extra: without them the pack goes out as its telemetry told it. A pack that does not give its telemetry is left out of this cycle.
  Rx failed(const char* why, std::vector<std::uint8_t>& next) {
    if (!alarms_) last_error_ = why;
    return next_pack(next);
  }
  Rx next_pack(std::vector<std::uint8_t>& next) {
    alarms_ = false;
    if (++at_ >= addresses_.size()) {
      at_ = 0;
      return out_.modules.empty() ? bad(last_error_) : Rx::kDone;
    }
    next = ask();
    return Rx::kNext;
  }

  std::vector<unsigned> addresses_{kAddress};
  std::size_t at_ = 0;
  bool alarms_ = false;
  const char* last_error_ = "timeout";
  std::string text_, sent_;
};

}  // namespace armor::solar::drivers
