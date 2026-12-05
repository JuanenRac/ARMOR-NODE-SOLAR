// ARMOR-NODE-SOLAR - a Seplos battery management system (protocol 2.0) asked for its telemetry (command 0x42) over RS485 or RS232, 9600 baud. Read only: that is the only
// request this driver can build. The frame is the one of the Pylontech protocol (pylontech.hpp); the layout of the answer is the one of the public Apache-2.0 project
// syssi/esphome-seplos-bms, whose published captured answer the tests read; written again here. Only the first battery (address 0) is asked.
// No Seplos battery of this project has been read this way: tried with the simulator only.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
#pragma once
#include <string>
#include <vector>

#include "equipment_driver.hpp"

namespace armor::solar::drivers {

class SeplosDriver final : public Driver {
 public:
  static constexpr unsigned kVersion = 0x20, kAddress = 0x00, kBattery = 0x46, kTelemetry = 0x42;
  static constexpr std::size_t kMostText = 1024;

  bool inverter() const override { return false; }

  std::vector<std::uint8_t> begin() override {
    out_ = Out();
    error_ = "";
    command_ = "telemetry (0x42)";
    text_.clear();
    sent_ = pylontech::build_frame(kVersion, kAddress, kBattery, kTelemetry, "00");
    return std::vector<std::uint8_t>(sent_.begin(), sent_.end());
  }

  Rx feed(std::uint8_t byte, std::vector<std::uint8_t>&) override {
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
    if (!pylontech::parse_frame(whole, frame)) return bad("crc");
    if (frame.cid1 != kBattery || frame.address != kAddress) return Rx::kMore;
    if (frame.cid2 != 0) return bad("nak");
    pylontech::Module m;
    if (!decode(frame.info, m)) return bad("format");
    out_.modules.push_back(m);
    return Rx::kDone;
  }

  Rx timeout(std::vector<std::uint8_t>&) override { text_.clear(); return bad("timeout"); }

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

 private:
  std::string text_, sent_;
};

}  // namespace armor::solar::drivers
