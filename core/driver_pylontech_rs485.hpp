// ARMOR-NODE-SOLAR - a Pylontech stack asked over its RS485 port: the analogue values of the whole stack (command 0x42) and the limits the master asks of its charger
// (command 0x92); and, when the further readings are on, the alarms of the first battery (0x44), the system parameters (0x47), the maker's information (0x51) and the serial
// number (0x93), laid out as the public "protocol RS485 low voltage" V3.3 document says. Read only: ask() refuses every command that is not in kReadOnly, and the write
// commands of that document (0x94 charge management, 0x95 shut down) are in no list here. Off unless a Pylontech port is set to the "rs485" dialect (the default is the console).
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
  static constexpr unsigned kVersion = 0x20, kMaster = 2, kBattery = 0x46, kAnalog = 0x42, kAlarms = 0x44, kParameters = 0x47, kMakerInfo = 0x51, kManagement = 0x92, kSerial = 0x93;
  static constexpr unsigned kReadOnly[] = {kAnalog, kAlarms, kParameters, kMakerInfo, kManagement, kSerial};
  static bool read_only(unsigned command) {
    for (const unsigned allowed : kReadOnly) if (allowed == command) return true;
    return false;
  }
  static constexpr int kIdentityEvery = 180;   // the questions about what does not change are asked again after this many cycles
  static constexpr int kGiveUp = 2;            // a further question that is refused or not answered this many times is not asked again
  static constexpr std::size_t kMostText = 4096;   // sixteen modules take about 2,000 characters

  bool inverter() const override { return false; }

  void set_extended(bool wanted) override { extended_ = wanted; }

  std::vector<std::uint8_t> begin() override {
    out_ = Out();
    error_ = "";
    identity_due_ = cycle_ % kIdentityEvery == 0;
    ++cycle_;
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
    if (!pylontech::parse_frame(whole, frame)) return step_ == kAnalog ? bad("crc") : missed(next);
    if (frame.cid1 != kBattery || frame.address != kMaster) return Rx::kMore;   // the answer to somebody else
    if (step_ == kAnalog) return take_analog(frame, next);
    if (step_ == kManagement) { take_management(frame, whole); return after(kManagement, next); }
    if (frame.cid2 != 0 || !take_extra(frame, whole)) return missed(next);
    misses_[slot(step_)] = 0;
    return after(step_, next);
  }

  // The limits are an extra: without them the reading goes out as it is.
  Rx timeout(std::vector<std::uint8_t>& next) override {
    text_.clear();
    return step_ == kAnalog ? bad("timeout") : missed(next);
  }

 private:
  static std::size_t slot(unsigned command) { return command == kParameters ? 0 : command == kMakerInfo ? 1 : command == kSerial ? 2 : command == kAlarms ? 3 : 4; }

  // The further question that follows `done`, or the end of the cycle.
  Rx after(unsigned done, std::vector<std::uint8_t>& next) {
    if (!extended_ || out_.modules.empty()) return Rx::kDone;
    struct Further { unsigned command; const char* info; const char* name; bool identity; };
    static constexpr Further kFurther[] = {{kParameters, "", "RS485 system parameters (0x47)", true}, {kMakerInfo, "", "RS485 maker information (0x51)", true},
                                           {kSerial, "02", "RS485 serial number (0x93)", true}, {kAlarms, "02", "RS485 alarms (0x44)", false}};
    std::size_t from = done == kManagement ? 0 : slot(done) + 1;
    for (; from < 4; ++from) {
      const Further& f = kFurther[from];
      if (misses_[from] >= kGiveUp || (f.identity && !identity_due_)) continue;
      next = ask(f.command, f.info, f.name);
      return Rx::kNext;
    }
    return Rx::kDone;
  }
  // A question after the analogue values that was not answered well: the reading goes out all the same.
  Rx missed(std::vector<std::uint8_t>& next) {
    if (step_ != kManagement) ++misses_[slot(step_)];
    return after(step_, next);
  }

  bool take_extra(const pylontech::Frame& frame, const std::string& whole) {
    pylontech::Module& master = out_.modules.front();
    if (step_ == kParameters) {
      pylontech::SystemParameters p;
      if (!pylontech::read_parameters(frame.info, p)) return false;
      replies_.put("RS485 0x47", whole.substr(1, whole.size() - 2) + "\n" + pylontech::describe(p));
    } else if (step_ == kMakerInfo) {
      pylontech::MakerInfo info;
      if (!pylontech::read_maker(frame.info, info)) return false;
      maker_ = info;
      replies_.put("RS485 0x51", info.name + " " + info.maker + " " + info.version);
    } else if (step_ == kSerial) {
      std::string serial;
      if (!pylontech::read_serial(frame.info, serial)) return false;
      replies_.put("RS485 0x93", serial);
      serial_ = serial;   // the module's serial number (private: the message is never retained), and with it and the model, its chip
    } else {
      pylontech::AlarmInfo alarms;
      if (!pylontech::read_alarms(frame.info, alarms)) return false;
      pylontech::apply_alarms(alarms, master);
      replies_.put("RS485 0x44", whole.substr(1, whole.size() - 2));
    }
    apply_maker();
    return true;
  }
  void apply_maker() {
    if (out_.modules.empty()) return;
    pylontech::Module& master = out_.modules.front();
    if (master.manufacturer.empty() && !maker_.maker.empty()) master.manufacturer = maker_.maker;
    if (master.model.empty() && !maker_.name.empty()) master.model = maker_.name;
    if (master.soft_version.empty() && !maker_.version.empty()) master.soft_version = maker_.version;
    if (!serial_.empty() && master.plate.chip == nullptr) {
      battery::Identity id;
      id.valid = !master.model.empty();
      id.model = master.model;
      id.serial = serial_;
      const battery::Chip chip = battery::chip_of(id);
      master.plate.chip = chip == battery::Chip::kOlder ? "older" : chip == battery::Chip::kNewer ? "newer" : chip == battery::Chip::kTm4c123 ? "tm4c123" : "unknown";
      master.plate.serial = pylontech::detail::carried(serial_, 24, true);
    }
    pylontech::keep_plausible(master);
  }

  std::vector<std::uint8_t> ask(unsigned command, const char* info, const char* name) {
    if (!read_only(command)) { sent_.clear(); return {}; }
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
    apply_maker();
    next = ask(kManagement, "02", "RS485 charge limits (0x92)");
    return Rx::kNext;
  }

  void take_management(const pylontech::Frame& frame, const std::string& whole) {
    pylontech::ManagementInfo info;
    if (frame.cid2 != 0 || out_.modules.empty() || !pylontech::read_management(frame.info, info)) return;
    pylontech::Module& master = out_.modules.front();
    master.max_charge_a = info.charge_current_da / 10.0;
    master.max_discharge_a = std::abs(info.discharge_current_da) / 10.0;   // sent negative
    pylontech::keep_plausible(master);
    // the limits go in the message as the stack's own; the permissions, which have no field there, are kept for the copy
    pylontech::SystemSheet& system = out_.system;
    system.valid = true;
    if (pylontech::within(info.charge_voltage_mv / 1000.0, 0, 1000)) system.charge_voltage_v = info.charge_voltage_mv / 1000.0;
    if (pylontech::within(info.discharge_voltage_mv / 1000.0, 0, 1000)) system.discharge_voltage_v = info.discharge_voltage_mv / 1000.0;
    if (pylontech::within(master.max_charge_a, 0, 1000)) system.charge_current_a = master.max_charge_a;
    if (pylontech::within(master.max_discharge_a, 0, 1000)) system.discharge_current_a = master.max_discharge_a;
    replies_.put("RS485 0x92", whole.substr(1, whole.size() - 2) + "\ncharge_enable=" + (info.charge_enable ? "1" : "0") + " discharge_enable=" + (info.discharge_enable ? "1" : "0") +
                                   " charge_now_1=" + (info.charge_immediately_1 ? "1" : "0") + " charge_now_2=" + (info.charge_immediately_2 ? "1" : "0") +
                                   " full_charge_request=" + (info.full_charge_request ? "1" : "0"));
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
  bool extended_ = false, identity_due_ = false;
  std::uint32_t cycle_ = 0;
  int misses_[5] = {};
  pylontech::MakerInfo maker_;
  std::string serial_;   // the serial number the battery answered to 0x93, "" until then
};

}  // namespace armor::solar::drivers
