// ARMOR-NODE-SOLAR - a PACE battery management system (protocol version 2.5) over RS485 or RS232, 9600 baud. Read only: the requests this driver can build are the analogue values
// (0x42), the status and alarms (0x44), the hardware version (0xC1) and the serial number (0xC2). The frame is the one of the Pylontech protocol (pylontech.hpp) with version 0x25.
// The layouts are those the public projects that speak this protocol describe (nkinnan/esphome-pace-bms); written again here and tested with frames made for the tests. A pack is
// asked at its own address (the DIP switches): the port's "addresses" setting, or the pack at address 1 when it is empty. No PACE board has been read.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <string>
#include <vector>

#include "equipment_driver.hpp"

namespace armor::solar::drivers {

class PaceDriver final : public Driver {
 public:
  static constexpr unsigned kVersion = 0x25, kFirst = 0x01, kBattery = 0x46, kAnalog = 0x42, kStatus = 0x44, kHardware = 0xC1, kSerial = 0xC2;
  static constexpr unsigned kReadOnly[] = {kAnalog, kStatus, kHardware, kSerial};
  static constexpr std::size_t kMostText = 1024, kMostPacks = 15;

  bool inverter() const override { return false; }

  void set_bus(const std::vector<int>& addresses, bool) override {
    addresses_.clear();
    for (const int a : addresses) if (a >= 1 && a <= 16 && addresses_.size() < kMostPacks) addresses_.push_back(static_cast<unsigned>(a));
    if (addresses_.empty()) addresses_.push_back(kFirst);
    version_.clear();
    serial_.clear();
    identity_tries_ = 0;
  }

  std::vector<std::uint8_t> begin() override {
    out_ = Out();
    error_ = "";
    at_ = 0;
    step_ = kAnalog;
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
    if (step_ == kAnalog) {
      pylontech::Module m;
      if (!decode(frame.info, m)) return failed("format", next);
      m.number = static_cast<int>(at_) + 1;   // the place of the address in the port's list: a silent pack leaves a gap
      out_.modules.push_back(m);
      step_ = kStatus;
      next = ask();
      return Rx::kNext;
    }
    if (step_ == kStatus) {
      decode_status(frame.info, out_.modules.back());
      return after_status(next);
    }
    if (step_ == kHardware) {
      version_ = text_of(frame.info);
      step_ = kSerial;
      next = ask();
      return Rx::kNext;
    }
    serial_ = text_of(frame.info);
    return finish_identity(next);
  }

  Rx timeout(std::vector<std::uint8_t>& next) override { text_.clear(); return failed("timeout", next); }

  // INFO of the answer to 0x42: a zero byte, the address, the number of cells and their millivolts, the number of temperatures (tenths of a kelvin), current (0.01 A, positive
  // charging), voltage (mV), remaining capacity (0.01 Ah), a byte that says how many items follow, full capacity (0.01 Ah), cycles, design capacity (0.01 Ah). What a maker
  // adds after it is not read.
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
    m.voltage_v = in.take(4) * 0.001;
    const long remaining = in.take(4);
    in.take(2);
    const long full = in.take(4);
    const long cycles = in.take(4);
    const long design = in.take(4);
    if (!in.ok()) return false;
    detail::finish_module(m);
    m.has_temperature = !m.temperatures_c.empty();
    // six sensors are four on the cells, the power transistors and the air around, in that order
    static const char* const kProbes[] = {"T1", "T2", "T3", "T4", "T5", "T6", "T7", "T8"};
    const bool six = m.temperatures_c.size() == 6;
    for (std::size_t i = 0; i < m.temperatures_c.size() && i < 8; ++i) {
      const bool mos = six && i == 4, ambient = six && i == 5;
      detail::add_sensor(m, m.temperatures_c[i], mos ? "mos" : ambient ? "ambient" : "probe", mos ? "MOS" : ambient ? "ENV" : kProbes[i]);
    }
    if (full > 0) {
      m.capacity_ah = remaining * 0.01;
      m.full_capacity_ah = full * 0.01;
      m.soc_percent = static_cast<int>(detail::bounded(remaining * 100.0 / full + 0.5, 0, 100));
    }
    m.cycles = static_cast<int>(cycles);
    if (design > 0 && full > 0) m.health_percent = static_cast<int>(detail::bounded(full * 100.0 / design + 0.5, 0, 100));
    m.manufacturer = "PACE";
    m.manufacturer_deduced = true;
    pylontech::keep_plausible(m);
    return true;
  }

  // INFO of the answer to 0x44: a zero byte, the address, the cells and a warning byte for each (00 normal, 01 below the lower limit, 02 above the upper one), the temperatures
  // likewise, the warnings of charge current, total voltage and discharge current, two bytes of protections, the system state, the configuration, the faults, two bytes of
  // balancing and two of warnings. False, and nothing changed, when it does not read.
  static bool decode_status(std::string_view info, pylontech::Module& m) {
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
    const long charge = in.take(2), voltage = in.take(2), discharge = in.take(2);
    const long protect1 = in.take(2), protect2 = in.take(2), system = in.take(2);
    in.take(2);   // the configuration
    const long fault = in.take(2), balance = in.take(4);
    if (!in.ok()) return false;

    bool any = false;
    const auto flag = [&](int at, const char* column, const char* word) {
      any = true;
      if (m.cell_flags.size() < 8) m.cell_flags.push_back(pylontech::CellFlag{at, column, word});
    };
    static const char* const kProtect1[] = {"CellOverVolt", "CellUnderVolt", "PackOverVolt", "PackUnderVolt", "ChgOverCurrent", "DsgOverCurrent", "ShortCircuit", "ChargerOverVolt"};
    static const char* const kProtect2[] = {"ChgOverTemp", "DsgOverTemp", "ChgUnderTemp", "DsgUnderTemp", "MosOverTemp", "EnvOverTemp", "EnvUnderTemp"};   // bit 7: fully charged, not a protection
    static const char* const kFaults[] = {"ChgMosFault", "DsgMosFault", "TempSensorError", "CommError", "CellFault", "SamplingFault", "CcbFault", "HeaterFault"};
    for (int bit = 0; bit < 8; ++bit) if ((protect1 >> bit) & 1) flag(-1, "system", kProtect1[bit]);
    for (int bit = 0; bit < 7; ++bit) if ((protect2 >> bit) & 1) flag(-1, "system", kProtect2[bit]);
    const bool protecting = protect1 != 0 || (protect2 & 0x7F) != 0;
    for (int bit = 0; bit < 8; ++bit) if ((fault >> bit) & 1) flag(-1, "system", kFaults[bit]);
    const auto word = [](long v) { return v == 1 ? "Low" : v == 2 ? "High" : "Alarm"; };
    for (std::size_t i = 0; i < cell.size(); ++i) if (cell[i] != 0) flag(static_cast<int>(i), "voltage", word(cell[i]));
    for (std::size_t i = 0; i < temperature.size(); ++i) {
      if (temperature[i] == 0) continue;
      flag(-1, "temperature", word(temperature[i]));
      if (i < m.temperature_sensors.size()) m.temperature_sensors[i].state = word(temperature[i]);
    }
    if (charge != 0) flag(-1, "current", word(charge));
    if (discharge != 0) flag(-1, "current", word(discharge));
    if (voltage != 0) flag(-1, "voltage", word(voltage));
    m.charge_mos = (system & 0x02) != 0 ? 1 : 0;
    m.discharge_mos = (system & 0x04) != 0 ? 1 : 0;
    m.cells_balancing.clear();
    for (int i = 0; i < 16 && i < static_cast<int>(cells); ++i) if ((balance >> i) & 1) m.cells_balancing.push_back(i);
    m.balancing = static_cast<int>(m.cells_balancing.size());
    m.protecting = protecting;
    m.system_alarm_state = any ? "Alarm" : "Normal";
    return true;
  }

  // The text of a version or serial answer: hexadecimal ASCII, padded with spaces or zeros; only letters, digits, '-', '_' and '.' are kept, at most 24.
  static std::string text_of(std::string_view info) {
    pylontech::detail::HexReader in(info);
    std::string out;
    for (std::size_t i = 0; i + 1 < info.size(); i += 2) {
      const char c = static_cast<char>(in.take(2));
      if (!in.ok()) return "";
      if (((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '_' || c == '.') && out.size() < 24) out += c;
    }
    return out;
  }

 private:
  std::vector<std::uint8_t> ask() {
    const unsigned address = addresses_[at_];
    command_ = step_ == kAnalog ? "analogue values (0x42)" : step_ == kStatus ? "status (0x44)" : step_ == kHardware ? "hardware version (0xC1)" : "serial number (0xC2)";
    text_.clear();
    sent_ = pylontech::build_frame(kVersion, address, kBattery, step_, step_ == kAnalog || step_ == kStatus ? pylontech::hex(address, 2) : std::string());
    return std::vector<std::uint8_t>(sent_.begin(), sent_.end());
  }
  // The identity is asked once, of the first pack; a board that never answers it is not asked for ever.
  Rx after_status(std::vector<std::uint8_t>& next) {
    if (at_ == 0 && version_.empty() && identity_tries_ < 3) {
      ++identity_tries_;
      step_ = kHardware;
      next = ask();
      return Rx::kNext;
    }
    return next_pack(next);
  }
  Rx finish_identity(std::vector<std::uint8_t>& next) { return next_pack(next); }
  Rx failed(const char* why, std::vector<std::uint8_t>& next) {
    if (step_ == kAnalog) { last_error_ = why; return next_pack(next); }
    if (step_ == kStatus) return after_status(next);
    return finish_identity(next);
  }
  Rx next_pack(std::vector<std::uint8_t>& next) {
    step_ = kAnalog;
    if (++at_ >= addresses_.size()) {
      at_ = 0;
      if (out_.modules.empty()) return bad(last_error_);
      // the identity belongs to the pack it was asked of: the first one
      if (out_.modules.front().number == 1) {
        out_.modules.front().board_version = version_;
        out_.modules.front().plate.serial = serial_;
        for (char& c : out_.modules.front().plate.serial) if (c == '.') c = '-';
      }
      return Rx::kDone;
    }
    next = ask();
    return Rx::kNext;
  }

  std::vector<unsigned> addresses_{kFirst};
  std::size_t at_ = 0;
  unsigned step_ = kAnalog;
  int identity_tries_ = 0;
  const char* last_error_ = "timeout";
  std::string text_, sent_, version_, serial_;
};

}  // namespace armor::solar::drivers
