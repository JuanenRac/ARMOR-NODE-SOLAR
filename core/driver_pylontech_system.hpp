// ARMOR-NODE-SOLAR - a Pylontech battery system asked as a whole over RS485 (protocol V3.5: US5000, Force), 9600 baud. Read only: the requests this driver can build are 0x61 (the
// analogue values of the system), 0x62 (its alarms and protections) and 0x63 (the voltages and currents it asks of its charger), all with an empty INFO, to the host address 0x12.
// The layouts are those of the public "Battery compatibility" guide that lists the commands. The figures are of the whole system, not of one module: the two cells listed are the
// lowest and the highest. No battery has been read this way: tried with frames made for the tests only.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <string>
#include <vector>

#include "equipment_driver.hpp"

namespace armor::solar::drivers {

class PylontechSystemDriver final : public Driver {
 public:
  static constexpr unsigned kVersion = 0x20, kHost = 0x12, kBattery = 0x46, kAnalog = 0x61, kAlarm = 0x62, kManagement = 0x63;
  static constexpr unsigned kReadOnly[] = {kAnalog, kAlarm, kManagement};
  static constexpr std::size_t kMostText = 1024;

  bool inverter() const override { return false; }

  std::vector<std::uint8_t> begin() override {
    out_ = Out();
    error_ = "";
    return ask(kAnalog, "system analogue values (0x61)");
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
    if (whole == sent_) return Rx::kMore;   // our own request, heard back on the half-duplex line
    pylontech::Frame frame;
    if (!pylontech::parse_frame(whole, frame)) return step_ == kAnalog ? bad("crc") : skip(next);
    if (frame.cid1 != kBattery || frame.address != kHost) return Rx::kMore;
    if (frame.cid2 != 0) return step_ == kAnalog ? bad("nak") : skip(next);
    if (step_ == kAnalog) {
      pylontech::Module m;
      if (!decode_analog(frame.info, m)) return bad("format");
      out_.modules.assign(1, m);
    } else if (step_ == kAlarm) {
      decode_alarms(frame.info, out_.modules.front());
    } else {
      decode_management(frame.info, out_.system);
    }
    return skip(next);
  }

  // The alarms and the limits are extras: without them the reading goes out as it is.
  Rx timeout(std::vector<std::uint8_t>& next) override {
    text_.clear();
    return step_ == kAnalog ? bad("timeout") : skip(next);
  }

  // The 49 bytes of the answer to 0x61: total voltage (mV), current (10 mA, signed), state of charge (%), average and highest number of cycles, average and lowest health (%),
  // the highest and the lowest cell voltage (mV), each with its module, and the average, highest and lowest temperature (tenths of a kelvin, the extremes with their module) of the
  // cells, of the MOSFETs and of the electronics.
  static bool decode_analog(std::string_view info, pylontech::Module& m) {
    if (info.size() != 98) return false;
    pylontech::detail::HexReader in(info);
    const auto u16 = [&] { return static_cast<int>(in.take(4)); };
    const auto kelvin = [&] { return (u16() - 2731) / 10.0; };
    m.voltage_v = u16() / 1000.0;
    m.current_a = in.signed16() / 100.0;
    m.soc_percent = static_cast<int>(in.take(2));
    u16();   // the average number of cycles
    m.cycles = u16();   // the highest
    in.take(2);   // the average health
    m.health_percent = static_cast<int>(in.take(2));   // the lowest
    const double cell_max = u16() / 1000.0;
    u16();
    const double cell_min = u16() / 1000.0;
    u16();
    struct Range { double average, high, low; };
    Range range[3];
    for (Range& r : range) {
      r.average = kelvin();
      r.high = kelvin();
      u16();
      r.low = kelvin();
      u16();
    }
    if (!in.done()) return false;
    m.cells_v = {cell_min, cell_max};
    m.temperatures_c = {range[0].low, range[0].average, range[0].high};
    m.base_state = m.current_a > 0.5 ? "Charge" : m.current_a < -0.5 ? "Dischg" : "Idle";
    detail::finish_module(m);
    m.cell_count = -1;   // the two cells are the extremes, not how many there are
    detail::add_sensor(m, range[0].low, "cells", "min");
    detail::add_sensor(m, range[0].average, "cells", "avg");
    detail::add_sensor(m, range[0].high, "cells", "max");
    detail::add_sensor(m, range[1].high, "mos", "max");
    detail::add_sensor(m, range[2].high, "bms", "max");
    m.manufacturer = "Pylon";
    m.manufacturer_deduced = true;
    pylontech::keep_plausible(m);
    return true;
  }

  // The four bytes of the answer to 0x62: two of alarms (a limit is near) and two of protections (the battery has opened a circuit), one bit each.
  static bool decode_alarms(std::string_view info, pylontech::Module& m) {
    if (info.size() != 8) return false;
    pylontech::detail::HexReader in(info);
    long d[4];
    for (long& v : d) v = in.take(2);
    if (!in.ok()) return false;
    struct Bit { std::uint8_t byte, bit; const char* name; };
    static const Bit kProtections[] = {{2, 7, "PackOverVolt"}, {2, 6, "PackUnderVolt"}, {2, 5, "CellOverVolt"}, {2, 4, "CellUnderVolt"}, {2, 3, "CellOverTemp"},
                                       {2, 2, "CellUnderTemp"}, {2, 1, "MosOverTemp"}, {3, 6, "ChgOverCurrent"}, {3, 5, "DsgOverCurrent"}, {3, 3, "SystemFailure"}};
    static const Bit kWarnings[] = {{0, 7, "PackVoltHigh"}, {0, 6, "PackVoltLow"}, {0, 5, "CellVoltHigh"}, {0, 4, "CellVoltLow"}, {0, 3, "CellTempHigh"}, {0, 2, "CellTempLow"},
                                    {0, 1, "MosTempHigh"}, {0, 0, "CellDiffHigh"}, {1, 7, "TempDiffHigh"}, {1, 6, "ChgCurrentHigh"}, {1, 5, "DsgCurrentHigh"}, {1, 4, "InternalComm"}};
    bool any = false, protecting = false;
    const auto flag = [&](const char* name) {
      any = true;
      if (m.cell_flags.size() < 8) m.cell_flags.push_back(pylontech::CellFlag{-1, "system", name});
    };
    for (const Bit& b : kProtections) if ((d[b.byte] >> b.bit) & 1) { flag(b.name); protecting = true; }
    for (const Bit& b : kWarnings) if ((d[b.byte] >> b.bit) & 1) flag(b.name);
    m.protecting = protecting;
    m.system_alarm_state = any ? "Alarm" : "Normal";
    return true;
  }

  // The nine bytes of the answer to 0x63: highest charge voltage and lowest discharge voltage (mV), highest charge and discharge current (0.1 A) and a byte of requests (bit 7
  // charge allowed, bit 6 discharge allowed, bits 5 and 4 charge now).
  static bool decode_management(std::string_view info, pylontech::SystemSheet& system) {
    if (info.size() != 18) return false;
    pylontech::detail::HexReader in(info);
    const double charge_v = in.take(4) / 1000.0, discharge_v = in.take(4) / 1000.0;
    const int charge_a = in.signed16(), discharge_a = in.signed16();
    const long requests = in.take(2);
    if (!in.ok()) return false;
    system.valid = true;
    if (pylontech::within(charge_v, 0, 1000)) system.charge_voltage_v = charge_v;
    if (pylontech::within(discharge_v, 0, 1000)) system.discharge_voltage_v = discharge_v;
    const double charge = (charge_a < 0 ? -charge_a : charge_a) * 0.1, discharge = (discharge_a < 0 ? -discharge_a : discharge_a) * 0.1;
    if (pylontech::within(charge, 0, 16000)) system.charge_current_a = charge;
    if (pylontech::within(discharge, 0, 16000)) system.discharge_current_a = discharge;
    system.charge_allowed = (requests & 0x80) != 0 ? 1 : 0;
    system.discharge_allowed = (requests & 0x40) != 0 ? 1 : 0;
    system.force_charge = (requests & 0x30) != 0 ? 1 : 0;
    return true;
  }

 private:
  std::vector<std::uint8_t> ask(unsigned command, const char* name) {
    step_ = command;
    command_ = name;
    text_.clear();
    sent_ = pylontech::build_frame(kVersion, kHost, kBattery, command, "");
    return std::vector<std::uint8_t>(sent_.begin(), sent_.end());
  }
  Rx skip(std::vector<std::uint8_t>& next) {
    if (step_ == kAnalog) { next = ask(kAlarm, "system alarm status (0x62)"); return Rx::kNext; }
    if (step_ == kAlarm) { next = ask(kManagement, "system charge management (0x63)"); return Rx::kNext; }
    return Rx::kDone;
  }

  unsigned step_ = kAnalog;
  std::string text_, sent_;
};

}  // namespace armor::solar::drivers
