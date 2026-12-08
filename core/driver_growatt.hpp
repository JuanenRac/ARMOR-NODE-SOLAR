// ARMOR-NODE-SOLAR - a Growatt inverter read over Modbus RTU (9600 8N1, slave 1). Read only: the one request this driver can build is function 0x04 (read input registers).
//
// Source: the maker's public "Growatt Inverter Modbus RTU Protocol II", version 1.39, first group of input registers (0..124). That revision lists this group for the
// TL3-X types (MAX, MID, MAC), MAX 1500V and MAX-X LV, the storage types MIX and SPH, and WIT TL3. The TL-X / TL-XH (MIN) types keep their input registers from 3000 on and
// SPA from 1000 on: they are NOT read by this driver, and neither is the off-grid SPF family, which that document does not describe.
// Registers used: 0 state (0 waiting, 1 normal, 3 fault); 1-2 PV power (0.1 W); 3, 4, 5-6 PV1 voltage (0.1 V), current (0.1 A), power (0.1 W); 7, 8, 9-10 the same for PV2;
// 35-36 output power (0.1 W); 37 grid frequency (0.01 Hz); 38 grid voltage (0.1 V); 39 Iac1, the current fed into the grid (0.1 A); 40-41 output apparent power (0.1 VA); 91-92 PV energy in all (0.1 kWh); 93 temperature
// (0.1 C). 32-bit values are high word first. No fault list is read, so none is told. No Growatt inverter has been connected: verified with the simulator only.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
#pragma once
#include <array>

#include "driver_modbus.hpp"

namespace armor::solar::drivers {

class GrowattDriver final : public Driver {
 public:
  static constexpr std::uint8_t kReadInput = 0x04;

  explicit GrowattDriver(std::uint8_t address = 1) : address_(address) {}
  bool inverter() const override { return true; }

  std::vector<std::uint8_t> begin() override {
    out_ = Out();
    error_ = "";
    at_ = 0;
    return request();
  }

  Rx feed(std::uint8_t byte, std::vector<std::uint8_t>& next) override {
    if (length_ == 0 && byte != address_) return Rx::kMore;
    if (length_ >= frame_.size()) { length_ = 0; return Rx::kMore; }
    frame_[length_++] = byte;
    if (length_ < 3) return Rx::kMore;
    const bool refusal = frame_[1] == (kReadInput | 0x80);
    if (!refusal && (frame_[1] != kReadInput || frame_[2] != kBlocks[at_].count * 2)) { length_ = 0; return Rx::kMore; }
    const std::size_t whole = refusal ? 5 : 5u + frame_[2];
    if (length_ < whole) return Rx::kMore;
    length_ = 0;
    const std::uint16_t crc = crc16_modbus(frame_.data(), whole - 2);
    if (frame_[whole - 2] != static_cast<std::uint8_t>(crc) || frame_[whole - 1] != static_cast<std::uint8_t>(crc >> 8)) return bad("crc");
    if (refusal) return at_ == 0 ? bad("nak") : Rx::kDone;   // the second block (energy and temperature) is an extra
    take(frame_.data() + 3);
    if (++at_ >= kBlocks.size()) return Rx::kDone;
    next = request();
    return Rx::kNext;
  }

  Rx timeout(std::vector<std::uint8_t>&) override { length_ = 0; return at_ == 0 ? bad("timeout") : Rx::kDone; }

 private:
  struct Block { std::uint16_t first, count; const char* name; };
  static constexpr std::array<Block, 2> kBlocks{{{0, 42, "input registers 0..41"}, {91, 3, "input registers 91..93"}}};

  std::vector<std::uint8_t> request() {
    length_ = 0;
    command_ = kBlocks[at_].name;
    const Block& b = kBlocks[at_];
    std::vector<std::uint8_t> out{address_, kReadInput, static_cast<std::uint8_t>(b.first >> 8), static_cast<std::uint8_t>(b.first), 0, static_cast<std::uint8_t>(b.count)};
    const std::uint16_t crc = crc16_modbus(out.data(), out.size());
    out.push_back(static_cast<std::uint8_t>(crc));
    out.push_back(static_cast<std::uint8_t>(crc >> 8));
    return out;
  }

  void take(const std::uint8_t* data) {
    const std::uint16_t first = kBlocks[at_].first;
    const auto word = [data, first](int reg) { return static_cast<double>(detail::be16(data + 2 * (reg - first))); };
    const auto dword = [data, first](int reg) { return static_cast<double>(detail::be32(data + 2 * (reg - first))); };
    voltronic::Status& s = out_.status;
    if (at_ == 1) {
      out_.has_energy = true;
      out_.energy_total_wh = dword(91) * 100.0;
      s.heatsink_c = detail::bounded(word(93) * 0.1, 0, 200);
      return;
    }
    const int state = static_cast<int>(word(0));
    out_.mode = state == 3 ? 'F' : state == 1 ? 'L' : state == 0 ? 'S' : 0;
    s.pv_v = detail::bounded(word(3) * 0.1, 0, 1500);
    s.pv_a = detail::bounded(word(4) * 0.1, 0, 500);
    s.pv_w = detail::bounded(dword(5) * 0.1, 0, 100000);
    s.has_pv_w = true;
    out_.pv2.voltage_v = detail::bounded(word(7) * 0.1, 0, 1500);
    out_.pv2.current_a = detail::bounded(word(8) * 0.1, 0, 500);
    out_.pv2.power_w = detail::bounded(dword(9) * 0.1, 0, 100000);
    out_.has_pv2 = out_.pv2.voltage_v > 0 || out_.pv2.power_w > 0;   // a second input that shows nothing is not told apart
    s.out_w = detail::bounded(dword(35) * 0.1, 0, 100000);
    s.grid_hz = detail::bounded(word(37) * 0.01, 0, 100);
    s.grid_v = detail::bounded(word(38) * 0.1, 0, 500);
    s.grid_a = detail::bounded(word(39) * 0.1, 0, 2000);   // Iac1: the current the inverter feeds into the grid (it is the grid current, not that of an output of its own)
    s.out_va = detail::bounded(dword(40) * 0.1, 0, 100000);
    s.has_grid_w = true;
    s.grid_w = -s.out_w;   // what it gives, it feeds into the grid: negative in the message
    // these registers say nothing of a battery, of an output voltage or frequency of its own or of a load: those numbers go as 0 and are named, never shown as measured
    s.not_reported = {"battery_v", "battery_a", "battery_percent", "out_v", "out_hz", "load_percent"};
  }

  std::uint8_t address_;
  std::array<std::uint8_t, 5 + 2 * 42> frame_{};
  std::size_t length_ = 0, at_ = 0;
};

}  // namespace armor::solar::drivers
