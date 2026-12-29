// ARMOR-NODE-SOLAR - a Pylontech stack asked over its RS485 port: the analogue values (command 0x42) and the limits the master asks of its charger (command 0x92); and, when the
// further readings are on, the alarms (0x44) and the serial number (0x93) of EVERY module, the system parameters (0x47) and the maker's information (0x51), laid out as the public
// "protocol RS485 low voltage" V3.3 document says. Read only: ask() refuses every command that is not in kReadOnly, and the write commands of that document (0x94 charge management,
// 0x95 shut down) are in no list here. Off unless a Pylontech port is set to the "rs485" dialect (the default is the console).
//
// The batteries asked are the port's addresses (config::parse_addresses): the master at address 2 by default, which answers for its whole stack ("FF"); or each battery at its own
// address, as its DIP switches set it, one 0x42 per address (a battery that does not answer is left out of that reading, the others go). The profile "dyness" is for a Dyness B4850
// or a Turbo Energy, which know only 0x42 and 0x47: nothing else is asked of them.
// The frame and the layouts are in pylontech.hpp. No battery of this project has been read this way, and nothing has run on a board.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <cstdlib>
#include <map>
#include <set>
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
  static constexpr int kGiveUp = 2;            // a further question that is refused or not answered this many times in a row is not asked for a while; one that was answered once is always asked
  static constexpr unsigned kAskAgainEvery = 60;   // ... and is tried again every this many cycles
  static constexpr std::size_t kMostText = 4096;   // sixteen modules take about 2,000 characters
  static constexpr std::size_t kMostAddresses = 16;

  bool inverter() const override { return false; }

  void set_extended(bool wanted) override { extended_ = wanted; }
  // The addresses asked (empty keeps the master at 2) and whether the battery only knows 0x42 and 0x47 (a Dyness B4850, a Turbo Energy).
  void set_bus(const std::vector<int>& addresses, bool values_and_parameters_only) override {
    addresses_.clear();
    for (const int a : addresses) if (a >= 1 && a <= 254 && addresses_.size() < kMostAddresses) addresses_.push_back(static_cast<unsigned>(a));
    if (addresses_.empty()) addresses_.push_back(kMaster);
    lite_ = values_and_parameters_only;
  }
  const std::vector<unsigned>& addresses() const { return addresses_; }

  std::vector<std::uint8_t> begin() override {
    out_ = Out();
    error_ = "";
    module_address_.clear();
    queue_.clear();
    at_ = 0;
    answered_ = 0;
    identity_due_ = cycle_ % kIdentityEvery == 0;
    retry_due_ = cycle_ % kAskAgainEvery == 0;
    ++cycle_;
    // the whole stack of the master ("FF"), or each battery at its own address
    // (a battery of the "dyness" profile knows only the question with its OWN address as the info, also when it is the only one)
    const bool whole = addresses_.size() == 1 && !lite_;
    for (const unsigned a : addresses_) queue_.push_back(Ask{kAnalog, a, whole ? std::string("FF") : pylontech::hex(a, 2), -1});
    return ask_current();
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
    if (whole == sent_ || at_ >= queue_.size()) return Rx::kMore;   // our own request, heard back on the half-duplex line; or a late answer after the cycle
    pylontech::Frame frame;
    const Ask& now = queue_[at_];
    if (!pylontech::parse_frame(whole, frame)) return now.command == kAnalog ? analog_failed("crc", next) : missed(next);
    if (frame.cid1 != kBattery || frame.address != now.address) return Rx::kMore;   // the answer of somebody else on the bus
    if (now.command == kAnalog) return take_analog(frame, next);
    if (now.command == kManagement) take_management(frame, whole);
    else if (frame.cid2 != 0 || !take_extra(frame, whole)) return missed(next);
    else {
      misses_.erase(key(now.command, now.module));
      heard_.insert(key(now.command, now.module));
    }
    return advance(next);
  }

  // The limits and the further readings are extras: without them the reading goes out as it is. A battery of several that does not answer its values is left out.
  Rx timeout(std::vector<std::uint8_t>& next) override {
    text_.clear();
    if (at_ >= queue_.size()) return Rx::kDone;
    return queue_[at_].command == kAnalog ? analog_failed("timeout", next) : missed(next);
  }

 private:
  struct Ask {
    unsigned command, address;
    std::string info;
    int module;   // the module (index in out_.modules) a per-module question is about; -1 for the stack
  };
  // one count per question and battery (the number of the module; 0 for the stack), so that one battery that does not answer does not silence the others
  unsigned key(unsigned command, int module) const {
    const int number = module >= 0 && static_cast<std::size_t>(module) < out_.modules.size() ? out_.modules[static_cast<std::size_t>(module)].number : 0;
    return command * 100u + static_cast<unsigned>(number);
  }
  static const char* name_of(unsigned command) {
    switch (command) {
      case kAnalog: return "RS485 analogue values (0x42)";
      case kManagement: return "RS485 charge limits (0x92)";
      case kParameters: return "RS485 system parameters (0x47)";
      case kMakerInfo: return "RS485 maker information (0x51)";
      case kSerial: return "RS485 serial number (0x93)";
      default: return "RS485 alarms (0x44)";
    }
  }
  // Whether a further question may still be asked (not refused kGiveUp times in a row) and is due in this cycle.
  bool wanted(unsigned command, int module, bool identity) const {
    const auto found = misses_.find(key(command, module));
    return (found == misses_.end() || found->second < kGiveUp || retry_due_ || heard_.count(key(command, module)) != 0) && (!identity || identity_due_);
  }

  // The questions that follow the values, once it is known which modules answered: the limits of the master, then (further readings on) the parameters and the maker of the stack, and
  // the serial number and the alarms of every module. A battery of the "dyness" profile is asked only its parameters.
  void plan_after_values() {
    if (out_.modules.empty()) return;
    const unsigned master = module_address_.front();
    if (!lite_) queue_.push_back(Ask{kManagement, master, pylontech::hex(master, 2), -1});
    if (!extended_) return;
    if (wanted(kParameters, -1, true)) queue_.push_back(Ask{kParameters, master, "", -1});
    if (lite_) return;
    if (wanted(kMakerInfo, -1, true)) queue_.push_back(Ask{kMakerInfo, master, "", -1});
    const bool whole = addresses_.size() == 1;
    for (std::size_t i = 0; i < out_.modules.size(); ++i) {
      // in a stack the master answers for, module n is asked by its place counted from the master's address; a battery asked at its own address by that address
      const unsigned asked = whole ? master + static_cast<unsigned>(i) : module_address_[i];
      const unsigned frame_address = whole ? master : module_address_[i];
      if (wanted(kSerial, static_cast<int>(i), true)) queue_.push_back(Ask{kSerial, frame_address, pylontech::hex(asked & 0xFF, 2), static_cast<int>(i)});
      if (wanted(kAlarms, static_cast<int>(i), false)) queue_.push_back(Ask{kAlarms, frame_address, pylontech::hex(asked & 0xFF, 2), static_cast<int>(i)});
    }
  }

  // The next question, or the end of the cycle.
  Rx advance(std::vector<std::uint8_t>& next) {
    ++at_;
    // the values of the last address are in: what follows them is planned now
    if (at_ == addresses_.size()) {
      if (answered_ == 0) return bad(last_analog_error_);
      plan_after_values();
    }
    while (at_ < queue_.size() && queue_[at_].command != kAnalog && !wanted(queue_[at_].command, queue_[at_].module, false)) ++at_;   // given up on during this cycle
    if (at_ >= queue_.size()) {
      finish();
      return Rx::kDone;
    }
    next = ask_current();
    return Rx::kNext;
  }
  // A further question that was not answered well: the reading goes out all the same.
  Rx missed(std::vector<std::uint8_t>& next) {
    const unsigned command = queue_[at_].command;
    if (command != kManagement) ++misses_[key(command, queue_[at_].module)];
    return advance(next);
  }
  // The values of one address did not come: with one address that is the end of the reading; with several, that battery is left out.
  Rx analog_failed(const char* why, std::vector<std::uint8_t>& next) {
    last_analog_error_ = why;
    if (addresses_.size() == 1) return bad(why);
    return advance(next);
  }

  bool take_extra(const pylontech::Frame& frame, const std::string& whole) {
    const Ask& now = queue_[at_];
    if (now.command == kParameters) {
      pylontech::SystemParameters p;
      if (!pylontech::read_parameters(frame.info, p)) return false;
      replies_.put("RS485 0x47", whole.substr(1, whole.size() - 2) + "\n" + pylontech::describe(p));
      parameters_ = p;
      has_parameters_ = true;
    } else if (now.command == kMakerInfo) {
      pylontech::MakerInfo info;
      if (!pylontech::read_maker(frame.info, info)) return false;
      maker_ = info;
      replies_.put("RS485 0x51", info.name + " " + info.maker + " " + info.version);
    } else if (now.command == kSerial) {
      std::string serial;
      if (!pylontech::read_serial(frame.info, serial)) return false;
      if (now.module == 0) replies_.put("RS485 0x93", serial);
      if (now.module >= 0 && static_cast<std::size_t>(now.module) < out_.modules.size()) remember_serial(out_.modules[static_cast<std::size_t>(now.module)].number - 1, serial);   // the module's serial number (private: the message is never retained), and with it and the model, its chip
    } else {
      pylontech::AlarmInfo alarms;
      if (!pylontech::read_alarms(frame.info, alarms)) return false;
      if (now.module < 0 || static_cast<std::size_t>(now.module) >= out_.modules.size()) return false;
      pylontech::Module& m = out_.modules[static_cast<std::size_t>(now.module)];
      pylontech::apply_alarms(alarms, m);
      pylontech::apply_alarm_details(alarms, m);
      if (now.module == 0) replies_.put("RS485 0x44", whole.substr(1, whole.size() - 2));
    }
    return true;
  }
  void remember_serial(int module, const std::string& serial) {
    if (module < 0 || module >= 16) return;
    if (serials_.size() < static_cast<std::size_t>(module) + 1) serials_.resize(static_cast<std::size_t>(module) + 1);
    serials_[static_cast<std::size_t>(module)] = serial;
  }

  // What the cycle adds up to: the maker and the identity of every module, and the limits of the parameters when the stack did not give those of 0x92.
  void finish() {
    if (out_.modules.empty()) return;
    for (std::size_t i = 0; i < out_.modules.size(); ++i) {
      pylontech::Module& m = out_.modules[i];
      if (i == 0) {
        if (m.manufacturer.empty() && !maker_.maker.empty()) m.manufacturer = maker_.maker;
        if (m.model.empty() && !maker_.name.empty()) m.model = maker_.name;
        if (m.soft_version.empty() && !maker_.version.empty()) m.soft_version = maker_.version;
      }
      const std::size_t place = static_cast<std::size_t>(m.number - 1);
      const std::string serial = place < serials_.size() ? serials_[place] : std::string();
      if (!serial.empty() && m.plate.chip == nullptr) {
        battery::Identity id;
        const std::string& model = m.model.empty() ? out_.modules.front().model : m.model;
        id.valid = !model.empty();
        id.model = model;
        id.serial = serial;
        const battery::Chip chip = battery::chip_of(id);
        m.plate.chip = chip == battery::Chip::kOlder ? "older" : chip == battery::Chip::kNewer ? "newer" : chip == battery::Chip::kTm4c123 ? "tm4c123" : "unknown";
        m.plate.serial = pylontech::detail::carried(serial, 24, true);
      }
      pylontech::keep_plausible(m);
    }
    if (has_parameters_) apply_parameters(parameters_, out_.modules.front(), out_.system);
  }
  // The protection limits of 0x47 stand for the charge limits when 0x92 did not give them (a battery that does not know 0x92): the module's highest and lowest voltage and its
  // charge and discharge currents.
  static void apply_parameters(const pylontech::SystemParameters& p, pylontech::Module& master, pylontech::SystemSheet& system) {
    const double high_v = p.module_high_mv / 1000.0, low_v = p.module_low_mv / 1000.0, charge_a = p.charge_current_da / 10.0, discharge_a = std::abs(p.discharge_current_da) / 10.0;
    if (system.charge_voltage_v < 0 && pylontech::within(high_v, 1, 1000)) { system.charge_voltage_v = high_v; system.valid = true; }
    if (system.discharge_voltage_v < 0 && pylontech::within(low_v, 1, 1000)) { system.discharge_voltage_v = low_v; system.valid = true; }
    if (system.charge_current_a < 0 && pylontech::within(charge_a, 0.1, 1000)) { system.charge_current_a = charge_a; system.valid = true; }
    if (system.discharge_current_a < 0 && pylontech::within(discharge_a, 0.1, 1000)) { system.discharge_current_a = discharge_a; system.valid = true; }
    if (master.max_charge_a < 0 && pylontech::within(charge_a, 0.1, 1000)) master.max_charge_a = charge_a;
    if (master.max_discharge_a < 0 && pylontech::within(discharge_a, 0.1, 1000)) master.max_discharge_a = discharge_a;
  }

  std::vector<std::uint8_t> ask_current() {
    const Ask& a = queue_[at_];
    if (!read_only(a.command)) { sent_.clear(); return {}; }
    command_ = name_of(a.command);
    text_.clear();
    sent_ = pylontech::build_frame(kVersion, a.address, kBattery, a.command, a.info);
    return std::vector<std::uint8_t>(sent_.begin(), sent_.end());
  }

  Rx take_analog(const pylontech::Frame& frame, std::vector<std::uint8_t>& next) {
    if (frame.cid2 != 0) return analog_failed("nak", next);
    const bool whole = addresses_.size() == 1 && !lite_;   // asked with FF (see begin())
    std::vector<pylontech::AnalogModule> read;
    if (!pylontech::read_analog(frame.info, whole, read)) return analog_failed("format", next);
    for (std::size_t i = 0; i < read.size() && out_.modules.size() < 16; ++i) {
      // several batteries asked one by one are numbered by the place of their address, so that a silent one leaves a gap; a stack behind one address by its order
      const std::size_t place = addresses_.size() > 1 ? at_ : out_.modules.size();
      out_.modules.push_back(module_of(read[i], static_cast<int>(place) + 1));
      module_address_.push_back(queue_[at_].address);
    }
    ++answered_;
    return advance(next);
  }

  void take_management(const pylontech::Frame& frame, const std::string& whole) {
    pylontech::ManagementInfo info;
    if (frame.cid2 != 0 || out_.modules.empty() || !pylontech::read_management(frame.info, info)) return;
    pylontech::Module& master = out_.modules.front();
    master.max_charge_a = info.charge_current_da / 10.0;
    master.max_discharge_a = std::abs(info.discharge_current_da) / 10.0;   // sent negative
    pylontech::keep_plausible(master);
    // the limits and the permissions go in the message as the stack's own
    pylontech::SystemSheet& system = out_.system;
    system.valid = true;
    if (pylontech::within(info.charge_voltage_mv / 1000.0, 0, 1000)) system.charge_voltage_v = info.charge_voltage_mv / 1000.0;
    if (pylontech::within(info.discharge_voltage_mv / 1000.0, 0, 1000)) system.discharge_voltage_v = info.discharge_voltage_mv / 1000.0;
    if (pylontech::within(master.max_charge_a, 0, 1000)) system.charge_current_a = master.max_charge_a;
    if (pylontech::within(master.max_discharge_a, 0, 1000)) system.discharge_current_a = master.max_discharge_a;
    system.charge_allowed = info.charge_enable ? 1 : 0;
    system.discharge_allowed = info.discharge_enable ? 1 : 0;
    system.force_charge = info.charge_immediately_1 || info.charge_immediately_2 || info.full_charge_request ? 1 : 0;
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
    m.cell_count = static_cast<int>(m.cells_v.size());   // the battery says how many cells it has by the cells it sends (15 or 16 alike); the screens show it as "cells in series"
    pylontech::label_rs485_temperatures(m);
    pylontech::keep_plausible(m);
    return m;
  }

  std::vector<unsigned> addresses_{kMaster};
  bool lite_ = false;
  std::vector<Ask> queue_;
  std::size_t at_ = 0;
  int answered_ = 0;                    // the addresses whose values came in this cycle
  const char* last_analog_error_ = "timeout";
  std::vector<unsigned> module_address_;   // the address each module of out_.modules answered from
  std::string text_, sent_;
  bool extended_ = false, identity_due_ = false;
  std::uint32_t cycle_ = 0;
  bool retry_due_ = false;
  std::map<unsigned, int> misses_;   // by key()
  std::set<unsigned> heard_;          // the questions that have been answered at least once
  pylontech::MakerInfo maker_;
  std::vector<std::string> serials_;    // the serial number each module answered to 0x93 ("" until then), kept between cycles
  pylontech::SystemParameters parameters_;
  bool has_parameters_ = false;
};

}  // namespace armor::solar::drivers
