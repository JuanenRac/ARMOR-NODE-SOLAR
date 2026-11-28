// ARMOR-NODE-SOLAR - a Pylontech stack asked over its RS485 port: the analogue values of the whole stack (command 0x42) and the limits the master asks of its charger
// (command 0x92). Read only: these two requests are the only ones it can build. Off unless a Pylontech port is set to the "rs485" dialect (the default is the console).
// The frame and the layouts are in pylontech.hpp. No battery of this project has been read this way, and nothing has run on a board.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
#pragma once
#include <cstdlib>
#include <string>
#include <vector>

#include "equipment_driver.hpp"

namespace armor::solar::drivers {

class PylontechRs485Driver final : public Driver {
 public:
  static constexpr unsigned kVersion = 0x20, kMaster = 2, kBattery = 0x46, kAnalog = 0x42, kManagement = 0x92;
  static constexpr std::size_t kMostText = 4096;   // sixteen modules take about 2,000 characters

  bool inverter() const override { return false; }

  std::vector<std::uint8_t> begin() override {
    out_ = Out();
    error_ = "";
    return ask(kAnalog, "FF", "RS485 analogue values (0x42)");
  }

  Rx feed(std::uint8_t byte, std::vector<std::uint8_t>& next) override {
    if (byte == '~') text_.clear();
    else if (text_.empty()) return Rx::kMore;   // noise before a frame
    text_ += static_cast<char>(byte);
    if (byte != '\r') {
      if (text_.size() >= kMostText) text_.clear();
      return Rx::kMore;
    }
    const std::string whole = text_;
    text_.clear();
    if (whole == sent_) return Rx::kMore;   // our own request, heard back on the half-duplex line
    pylontech::Frame frame;
    if (!pylontech::parse_frame(whole, frame)) return step_ == kManagement ? Rx::kDone : bad("crc");
    if (frame.cid1 != kBattery || frame.address != kMaster) return Rx::kMore;   // the answer to somebody else
    if (step_ == kAnalog) return take_analog(frame, next);
    take_management(frame);
    return Rx::kDone;
  }

  // The limits are an extra: without them the reading goes out as it is.
  Rx timeout(std::vector<std::uint8_t>&) override {
    text_.clear();
    return step_ == kManagement ? Rx::kDone : bad("timeout");
  }

 private:
  std::vector<std::uint8_t> ask(unsigned command, const char* info, const char* name) {
    step_ = command;
    command_ = name;
    text_.clear();
    sent_ = pylontech::build_frame(kVersion, kMaster, kBattery, command, info);
    return std::vector<std::uint8_t>(sent_.begin(), sent_.end());
  }

  Rx take_analog(const pylontech::Frame& frame, std::vector<std::uint8_t>& next) {
    if (frame.cid2 != 0) return bad("nak");
    std::vector<pylontech::AnalogModule> read;
    if (!pylontech::read_analog(frame.info, true, read)) return bad("format");
    for (std::size_t i = 0; i < read.size(); ++i) out_.modules.push_back(module_of(read[i], static_cast<int>(i) + 1));
    next = ask(kManagement, "02", "RS485 charge limits (0x92)");
    return Rx::kNext;
  }

  void take_management(const pylontech::Frame& frame) {
    pylontech::ManagementInfo info;
    if (frame.cid2 != 0 || out_.modules.empty() || !pylontech::read_management(frame.info, info)) return;
    pylontech::Module& master = out_.modules.front();
    master.max_charge_a = info.charge_current_da / 10.0;
    master.max_discharge_a = std::abs(info.discharge_current_da) / 10.0;   // sent negative
    pylontech::keep_plausible(master);
  }

  static pylontech::Module module_of(const pylontech::AnalogModule& in, int number) {
    pylontech::Module m;
    for (const int mv : in.cells_mv) m.cells_v.push_back(mv / 1000.0);
    for (const int dc : in.temperatures_dc) m.temperatures_c.push_back(dc / 10.0);
    m.current_a = in.current_da / 10.0;
    m.voltage_v = in.voltage_mv / 1000.0;
    detail::finish_module(m);
    m.number = number;
    m.cycles = in.cycles;
    if (in.total_mah > 0) {
      m.capacity_ah = in.remaining_mah / 1000.0;
      m.full_capacity_ah = in.total_mah / 1000.0;
      m.soc_percent = static_cast<int>((in.remaining_mah * 100 + in.total_mah / 2) / in.total_mah);
    }
    pylontech::keep_plausible(m);
    return m;
  }

  unsigned step_ = kAnalog;
  std::string text_, sent_;
};

}  // namespace armor::solar::drivers
