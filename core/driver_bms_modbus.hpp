// =============================================================================
// ARMOR-NODE-SOLAR - core/driver_bms_modbus.hpp
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// ARMOR-NODE-SOLAR - four battery management systems read over Modbus RTU: PACE, DALY (the Modbus map), JK (the Modbus map) and Seplos V3. Read only: request() builds
// function 0x03 or 0x04 and nothing else, whatever it is given. Only one battery is asked, at the address named below.
// Registers and scales, from public documents (nothing is guessed; what they do not say is not read):
//   PACE: "PACE BMS Modbus Protocol for RS485" V1.3 (2017-06-27), function 03, 9600 8N1, address 1, registers 0..36 (current, voltage, state of charge and health, remaining and
//     full capacity, cycles, protection flag, 16 cells, 4 temperatures). A copy is in the Apache-2.0 project syssi/esphome-pace-bms.
//   DALY: the maker's "Modbus protocol" sheet (docs/dalyModbusProtocol.xlsx of the Apache-2.0 project syssi/esphome-daly-bms), function 03, 9600 8N1, address 0xD2, registers
//     0x00..0x3D. The sheet gives the current as (value - 30000) x 0.1 A; positive is taken as charging, as that project does.
//   JK: "Jikong BMS RS485 Modbus general protocol" V1.1 (2024-02), function 03, 115200 8N1, address 1; a register address is the block base plus the byte offset of the table.
//     Cells from 0x1200, figures from 0x128A. The document does not say the sign of the current: positive is taken as charging. The BMS has to have its port set to this protocol.
//   Seplos V3: function 04, 19200 8N1, address 0 (all switches off), pack block 0x1000 and cell block 0x1100, as in the Apache-2.0 project syssi/esphome-seplos-bms and the
//     MIT project rolandfiege69-svg/seplos-v3-ha-modbus (positive current: charging). The maker's own Modbus document was not available.
// No battery of any of these four has been connected: tried with the simulator only.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

#include "driver_modbus.hpp"

namespace armor::solar::drivers {

enum class BmsMap : std::uint8_t { kPace, kDaly, kJk, kSeplosV3 };

class BmsModbusDriver final : public Driver {
 public:
  explicit BmsModbusDriver(BmsMap map) : map_(map) {}
  bool inverter() const override { return false; }

  std::uint8_t address() const { return map_ == BmsMap::kDaly ? 0xD2 : map_ == BmsMap::kSeplosV3 ? 0x00 : 0x01; }
  std::uint8_t function() const { return map_ == BmsMap::kSeplosV3 ? 0x04 : 0x03; }

  // A read of `count` registers; empty for any function that is not one of the two that read.
  static std::vector<std::uint8_t> request(std::uint8_t address, std::uint8_t function, std::uint16_t first, std::uint16_t count) {
    if (function != 0x03 && function != 0x04) return {};
    std::vector<std::uint8_t> out{address, function, static_cast<std::uint8_t>(first >> 8), static_cast<std::uint8_t>(first), static_cast<std::uint8_t>(count >> 8), static_cast<std::uint8_t>(count)};
    const std::uint16_t crc = crc16_modbus(out.data(), out.size());
    out.push_back(static_cast<std::uint8_t>(crc));
    out.push_back(static_cast<std::uint8_t>(crc >> 8));
    return out;
  }

  std::vector<std::uint8_t> begin() override {
    out_ = Out();
    error_ = "";
    module_ = pylontech::Module();
    module_.has_temperature = false;
    at_ = 0;
    return ask();
  }

  Rx feed(std::uint8_t byte, std::vector<std::uint8_t>& next) override {
    if (length_ >= frame_.size()) length_ = 0;
    frame_[length_++] = byte;
    // the start of the answer is found by sliding: an address of 0 would otherwise be taken from any zero on the line
    while (length_ > 0 && !plausible()) std::memmove(frame_.data(), frame_.data() + 1, --length_);
    if (length_ < 3) return Rx::kMore;
    const bool refusal = frame_[1] == static_cast<std::uint8_t>(function() | 0x80);
    const std::size_t whole = refusal ? 5 : 5u + frame_[2];
    if (length_ < whole) return Rx::kMore;
    length_ = 0;
    const std::uint16_t crc = crc16_modbus(frame_.data(), whole - 2);
    if (frame_[whole - 2] != static_cast<std::uint8_t>(crc) || frame_[whole - 1] != static_cast<std::uint8_t>(crc >> 8)) return bad("crc");
    if (refusal) return bad("nak");
    decode(frame_.data() + 3);
    if (++at_ < blocks()) {
      next = ask();
      return Rx::kNext;
    }
    return finish();
  }

  // Every block is needed for a whole reading.
  Rx timeout(std::vector<std::uint8_t>&) override { length_ = 0; return bad("timeout"); }

 private:
  struct Block { std::uint16_t first, count; const char* name; };

  std::size_t blocks() const { return map_ == BmsMap::kPace || map_ == BmsMap::kDaly ? 1 : 2; }
  Block block() const {
    if (map_ == BmsMap::kPace) return {0, 37, "registers 0..36"};
    if (map_ == BmsMap::kDaly) return {0, 62, "registers 0x00..0x3D"};
    if (map_ == BmsMap::kJk) return at_ == 0 ? Block{0x1200, 32, "cells from 0x1200"} : Block{0x128A, 24, "figures from 0x128A"};
    return at_ == 0 ? Block{0x1000, 17, "pack from 0x1000"} : Block{0x1100, 26, "cells from 0x1100"};
  }
  std::vector<std::uint8_t> ask() {
    length_ = 0;
    command_ = block().name;
    return request(address(), function(), block().first, block().count);
  }
  bool plausible() const {
    if (frame_[0] != address()) return false;
    if (length_ >= 2 && frame_[1] != function() && frame_[1] != static_cast<std::uint8_t>(function() | 0x80)) return false;
    return length_ < 3 || frame_[1] != function() || frame_[2] == block().count * 2;
  }

  void add_cell(std::uint16_t millivolts) {
    // a place is kept for a register with no reading, so that the cells after it keep their numbers (the ones at the end are dropped in finish)
    if (module_.cells_v.size() < 32) module_.cells_v.push_back(millivolts < 10000 ? millivolts * 0.001 : 0.0);
  }
  void add_temperature(double celsius) {
    if (celsius > -50 && celsius < 200) module_.temperatures_c.push_back(celsius);
  }
  void set_current(double amps) { module_.current_a = detail::bounded(amps, -1000, 1000); }
  void set_soc(double percent) { module_.soc_percent = static_cast<int>(detail::bounded(percent + 0.5, 0, 100)); }
  void set_alarm(bool any) { module_.system_alarm_state = any ? "Alarm" : "Normal"; }

  void decode(const std::uint8_t* d) {
    const auto reg = [d](std::size_t n) { return detail::be16(d + 2 * n); };
    if (map_ == BmsMap::kPace) {
      set_current(detail::be16s(d) * 0.01);
      module_.voltage_v = reg(1) * 0.01;
      set_soc(reg(2));
      module_.health_percent = static_cast<int>(detail::bounded(reg(3), 0, 100));
      module_.capacity_ah = reg(4) * 0.01;
      module_.full_capacity_ah = reg(5) * 0.01;
      module_.cycles = reg(7);
      module_.protecting = reg(10) != 0;
      set_alarm(module_.protecting);
      for (std::size_t i = 15; i < 31; ++i) add_cell(reg(i));
      for (std::size_t i = 31; i < 35; ++i) add_temperature(detail::be16s(d + 2 * i) * 0.1);
    } else if (map_ == BmsMap::kDaly) {
      const std::size_t cells = reg(0x31) < 32 ? reg(0x31) : 32, sensors = reg(0x32) < 8 ? reg(0x32) : 8;
      for (std::size_t i = 0; i < cells; ++i) add_cell(reg(i));
      for (std::size_t i = 0; i < sensors; ++i) add_temperature(static_cast<double>(reg(0x20 + i)) - 40);
      module_.voltage_v = reg(0x28) * 0.1;
      set_current((static_cast<int>(reg(0x29)) - 30000) * 0.1);
      set_soc(reg(0x2A) * 0.1);
      module_.base_state = reg(0x2F) == 1 ? "Charge" : reg(0x2F) == 2 ? "Dischg" : "Idle";
      module_.capacity_ah = reg(0x30) * 0.1;
      module_.cycles = reg(0x33);
      set_alarm((reg(0x3A) | reg(0x3B) | reg(0x3C) | reg(0x3D)) != 0);
    } else if (map_ == BmsMap::kJk) {
      if (at_ == 0) {
        for (std::size_t i = 0; i < 32; ++i) add_cell(reg(i));
        return;
      }
      // `at`: the byte offset the document gives, less 0x8A
      const auto s32 = [d](std::size_t at) { return static_cast<double>(static_cast<std::int32_t>(detail::be32(d + at))); };
      module_.voltage_v = detail::bounded(detail::be32(d + 6) * 0.001, 0, 1000);
      set_current(s32(14) * 0.001);
      add_temperature(detail::be16s(d + 18) * 0.1);
      add_temperature(detail::be16s(d + 20) * 0.1);
      module_.protecting = detail::be32(d + 22) != 0;
      set_alarm(module_.protecting);
      set_soc(d[29]);
      module_.capacity_ah = detail::bounded(s32(30) * 0.001, 0, 100000);
      module_.full_capacity_ah = detail::bounded(detail::be32(d + 34) * 0.001, 0, 100000);
      module_.cycles = static_cast<int>(detail::bounded(detail::be32(d + 38), 0, 1000000));
      module_.health_percent = d[46] <= 100 ? d[46] : 100;
    } else if (at_ == 0) {   // Seplos V3, pack block
      module_.voltage_v = reg(0) * 0.01;
      set_current(detail::be16s(d + 2) * 0.01);
      module_.capacity_ah = reg(2) * 0.01;
      module_.full_capacity_ah = reg(3) * 0.01;
      set_soc(reg(5) * 0.1);
      module_.health_percent = static_cast<int>(detail::bounded(reg(6) * 0.1 + 0.5, 0, 100));
      module_.cycles = reg(7);
    } else {   // Seplos V3, cell block: temperatures in tenths of a kelvin
      for (std::size_t i = 0; i < 16; ++i) add_cell(reg(i));
      for (std::size_t i = 16; i < 20; ++i) add_temperature(reg(i) * 0.1 - 273.15);
    }
  }

  Rx finish() {
    module_.has_temperature = !module_.temperatures_c.empty();
    while (!module_.cells_v.empty() && module_.cells_v.back() <= 0) module_.cells_v.pop_back();   // registers past the pack's last cell
    module_.cells_unread.clear();
    for (std::size_t i = 0; i < module_.cells_v.size(); ++i) if (module_.cells_v[i] <= 0) module_.cells_unread.push_back(static_cast<int>(i));
    module_.cell_count = module_.cells_v.empty() ? -1 : static_cast<int>(module_.cells_v.size());
    module_.manufacturer = map_ == BmsMap::kPace ? "PACE" : map_ == BmsMap::kDaly ? "Daly" : map_ == BmsMap::kJk ? "JK" : "Seplos";
    module_.manufacturer_deduced = true;
    detail::finish_module(module_);
    pylontech::keep_plausible(module_);
    out_.modules.assign(1, module_);
    return Rx::kDone;
  }

  BmsMap map_;
  std::size_t at_ = 0, length_ = 0;
  std::array<std::uint8_t, 5 + 2 * 62> frame_{};
  pylontech::Module module_;
};

}  // namespace armor::solar::drivers
