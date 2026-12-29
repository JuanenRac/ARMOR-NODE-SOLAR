// ARMOR-NODE-SOLAR - a battery that answers the Growatt BMS protocol over RS485 (a Dyness B4850 or a Turbo Energy with its DIP switches set to "Growatt SPF"), read only.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// The public Growatt BMS RS485 protocol (Rev 2.01) is plain Modbus RTU: 9600 baud 8N1, the inverter is the master and the battery the slave, the slave address comes from the
// battery's DIP switches (0x00 to 0x0F), a request is function 0x03 (read holding registers) and a reply is [address, 03, byte count, registers (big endian), CRC (low byte first)].
// This driver asks two blocks of sixteen registers per battery, at the address of the port's "addresses" setting (address 1 when it is empty):
//   0x0010..0x001F  the readings: gauge current, status (0x0013), error (0x0014), state of charge % (0x0015), voltage in 10 mV (0x0016), current in 10 mA (0x0017, 0x0000..0x7FFF positive,
//                   0x8000..0xFFFF negative), temperature in degrees (0x0018), the charge current limit (0x0019), remaining and full capacity in 10 mAh (0x001A, 0x001B), cycles (0x001E);
//   0x0020..0x002F  the rest: health (0x0020, bits 0 to 6), the charge voltage (0x0021, 10 mV), the warnings (0x0022), the discharge current limit (0x0023, 10 mA), the extended error
//                   (0x0024), the highest and the lowest cell voltage in mV (0x0025, 0x0026) and the cells in series (0x0029).
// The first block is the reading; the second only adds to it (a battery that does not answer it twice in a row is left with the first one, and asked again now and then).
// Only function 0x03 is ever built: the document also has function 0x10 ("preset multiple registers") and registers to write, and none of that is here.
// What the document does not say is not guessed (see the notes at each figure); nothing here has run against a battery, it is checked with answers made by hand from the document.
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "driver_modbus.hpp"

namespace armor::solar::drivers {

class GrowattBmsDriver final : public Driver {
 public:
  static constexpr std::uint16_t kReadings = 0x0010, kMoreBlock = 0x0020, kCount = 16;   // the two blocks and the registers of each
  static constexpr std::uint8_t kFirstAddress = 1;                                  // the address of a lone battery
  static constexpr std::size_t kMostBatteries = 16;
  static constexpr int kGiveUp = 2;               // the second block not answered this many times in a row is not asked in the next cycles ...
  static constexpr unsigned kAskAgainEvery = 60;  // ... except in every this many cycles

  bool inverter() const override { return false; }

  // The question this driver can build: function 0x03 and nothing else, one of its two blocks, a battery address of 1 to 16. Empty for everything else.
  static std::vector<std::uint8_t> request(std::uint8_t address, std::uint8_t function, std::uint16_t first, std::uint16_t count) {
    if (function != 0x03 || address < 1 || address > kMostBatteries || count != kCount || (first != kReadings && first != kMoreBlock)) return {};
    return modbus_read(address, first, count);
  }

  // The addresses asked (empty: the battery at address 1) as the port's list gives them, 1 to 16, sixteen at most.
  void set_bus(const std::vector<int>& addresses, bool) override {
    addresses_.clear();
    for (const int a : addresses) if (a >= 1 && a <= static_cast<int>(kMostBatteries) && addresses_.size() < kMostBatteries) addresses_.push_back(static_cast<std::uint8_t>(a));
    if (addresses_.empty()) addresses_.push_back(kFirstAddress);
  }
  const std::vector<std::uint8_t>& addresses() const { return addresses_; }

  std::vector<std::uint8_t> begin() override {
    out_ = Out();
    error_ = "";
    last_error_ = "timeout";
    at_ = 0;
    step_ = Step::kReadings;
    length_ = 0;
    status_known_ = false;
    more_wanted_ = misses_ < kGiveUp || cycle_ % kAskAgainEvery == 0;
    ++cycle_;
    return ask();
  }

  Rx feed(std::uint8_t byte, std::vector<std::uint8_t>& next) override {
    if (length_ >= frame_.size()) length_ = 0;
    frame_[length_++] = byte;
    // the start of the answer is found by sliding: the request heard back on a half-duplex line, or noise, is dropped from the front
    while (length_ > 0 && !plausible()) std::memmove(frame_.data(), frame_.data() + 1, --length_);
    if (length_ < 3) return Rx::kMore;
    const bool refusal = frame_[1] == 0x83;
    const std::size_t whole = refusal ? 5 : 5u + frame_[2];
    if (length_ < whole) return Rx::kMore;
    length_ = 0;
    const std::uint16_t crc = crc16_modbus(frame_.data(), whole - 2);
    if (frame_[whole - 2] != static_cast<std::uint8_t>(crc) || frame_[whole - 1] != static_cast<std::uint8_t>(crc >> 8)) return missed("crc", next);
    if (refusal) return missed("nak", next);
    if (step_ == Step::kReadings) {
      read_readings(frame_.data() + 3);
    } else {
      read_more(frame_.data() + 3);
      misses_ = 0;
    }
    return advance(true, next);
  }

  Rx timeout(std::vector<std::uint8_t>& next) override {
    length_ = 0;
    return missed("timeout", next);
  }

  // The names of the bits of the error word (0x0014, valid when bit 2 of the status is set), of the warnings (0x0022, bits 0 to 13) and of the extended error (0x0024, bits 0 to 4), at
  // most sixteen characters each (a flag of a module).
  static constexpr const char* kErrorNames[15] = {"OverCurrentDsg", "ShortCircuitDsg", "OverVoltage", "UnderVoltage", "OverTempDsg", "OverTempChg", "UnderTempDsg", "UnderTempChg",
                                                  "SoftStartFail", "PermanentFault", "DeltaVFail", "OverCurrentChg", "MosOverTemp", "EnvOverTemp", "EnvUnderTemp"};
  static constexpr const char* kWarningNames[14] = {"CellVoltHigh", "CellVoltLow", "PackVoltHigh", "PackVoltLow", "DsgCurrentHigh", "ChgCurrentHigh", "DsgTempHigh", "DsgTempLow",
                                                    "ChgTempHigh", "ChgTempLow", "MosTempHigh", "EnvTempHigh", "EnvTempLow", "PreShutdownLow"};
  static constexpr const char* kExtendedNames[5] = {"ParallelMode", "SoftwareMismatch", "NoSerial", "LmuLostMaster", "LmuLostSlave"};

 private:
  enum class Step : std::uint8_t { kReadings, kExtra };

  std::uint8_t address() const { return addresses_[at_]; }
  std::uint16_t first() const { return step_ == Step::kReadings ? kReadings : kMoreBlock; }

  std::vector<std::uint8_t> ask() {
    length_ = 0;
    command_ = step_ == Step::kReadings ? "Growatt BMS registers 0x0010..0x001F" : "Growatt BMS registers 0x0020..0x002F";
    return request(address(), 0x03, first(), kCount);
  }

  bool plausible() const {
    if (frame_[0] != address()) return false;
    if (length_ >= 2 && frame_[1] != 0x03 && frame_[1] != 0x83) return false;
    return length_ < 3 || frame_[1] != 0x03 || frame_[2] == kCount * 2;
  }

  // The next question, or the end of the cycle. `answered`: the question just asked was answered whole.
  Rx advance(bool answered, std::vector<std::uint8_t>& next) {
    if (step_ == Step::kReadings && answered && more_wanted_) {
      step_ = Step::kExtra;
      next = ask();
      return Rx::kNext;
    }
    step_ = Step::kReadings;
    if (++at_ >= addresses_.size()) return finish();
    next = ask();
    return Rx::kNext;
  }

  // A question that was not answered whole. The readings of a lone battery are the reading of the cycle: without them it fails; of several, that battery is left out. The second
  // block only adds to the readings: the cycle goes on without it.
  Rx missed(const char* why, std::vector<std::uint8_t>& next) {
    if (step_ == Step::kExtra) {
      if (misses_ < kGiveUp) ++misses_;
      return advance(false, next);
    }
    last_error_ = why;
    if (addresses_.size() == 1) return bad(why);
    return advance(false, next);
  }

  Rx finish() {
    if (out_.modules.empty()) return bad(last_error_);
    // the limits and the permissions of the first battery stand for the system, as those of the master of a Pylontech stack do
    const pylontech::Module& first_module = out_.modules.front();
    pylontech::SystemSheet& system = out_.system;
    if (pylontech::within(first_module.max_charge_a, 0.1, 1000)) { system.charge_current_a = first_module.max_charge_a; system.valid = true; }
    if (pylontech::within(first_module.max_discharge_a, 0.1, 1000)) { system.discharge_current_a = first_module.max_discharge_a; system.valid = true; }
    if (charge_voltage_v_ > 0 && pylontech::within(charge_voltage_v_, 1, 1000)) { system.charge_voltage_v = charge_voltage_v_; system.valid = true; }
    if (status_known_) {
      system.charge_allowed = charge_allowed_;
      system.discharge_allowed = discharge_allowed_;
      system.force_charge = force_charge_;
      system.valid = true;
    }
    return Rx::kDone;
  }

  static std::string hex(const std::uint8_t* d, std::size_t first_register, std::size_t from) {
    static const char kDigits[] = "0123456789ABCDEF";
    std::string out;
    for (std::size_t i = 0; i < kCount; ++i) {
      if (i != 0) out += ' ';
      out += "0x00";
      out += kDigits[((first_register + i) >> 4) & 15];
      out += kDigits[(first_register + i) & 15];
      out += '=';
      for (int shift = 12; shift >= 0; shift -= 4) out += kDigits[(detail::be16(d + 2 * (from + i)) >> shift) & 15];
    }
    return out;
  }

  // 0x0010..0x001F
  void read_readings(const std::uint8_t* d) {
    const auto reg = [d](std::size_t n) { return static_cast<unsigned>(detail::be16(d + 2 * n)); };
    pylontech::Module m;
    m.number = static_cast<int>(at_) + 1;   // the place of the address in the port's list: a silent battery leaves a gap
    const unsigned status = reg(3), error = reg(4);
    // state of charge, 0 to 100 (the first byte is 0): more than that is no state of charge
    m.soc_percent = reg(5) <= 100 ? static_cast<int>(reg(5)) : -1;
    m.voltage_v = reg(6) * 0.01;                                               // 10 mV
    // 10 mA; the document says only that 0x0000..0x7FFF is positive and 0x8000..0xFFFF negative, so a 16-bit two's complement number is taken, and positive as charging
    m.current_a = detail::be16s(d + 2 * 7) * 0.01;
    // -127 to 127 degrees: the low byte as a signed byte (a two's complement register and a byte that was sign-extended read the same)
    m.temperature_c = static_cast<double>(static_cast<std::int8_t>(reg(8) & 0xFF));
    // the charge current limit, "must be used to limit the charge current"; the document gives no unit for it: 10 mA, like the current beside it and the discharge limit, is taken
    m.max_charge_a = reg(9) * 0.01;
    // remaining and full capacity, 10 mAh
    if (reg(11) > 0) { m.full_capacity_ah = reg(11) * 0.01; m.capacity_ah = reg(10) * 0.01; }
    m.cycles = static_cast<int>(reg(14));
    // the status word: bits 0 and 1 the state (soft start, standby, charging, discharging), bit 2 "the error byte is valid", bits 5 and 6 the discharge and the charge output, bit 12 a
    // request to charge by force
    const unsigned state = status & 3;
    m.base_state = state == 2 ? "Charge" : state == 3 ? "Dischg" : "Idle";
    const bool error_valid = (status & 4) != 0;
    const unsigned faults = error_valid ? error & 0x7FFF : 0;
    m.protecting = faults != 0;
    m.system_alarm_state = m.protecting ? "Alarm" : "Normal";
    detail::name_bits(m, faults, kErrorNames, 15);
    m.manufacturer_deduced = false;
    detail::finish_module(m);
    m.number = static_cast<int>(at_) + 1;   // the place of the address in the port's list: a silent battery leaves a gap
    m.cell_count = -1;
    pylontech::keep_plausible(m);
    if (out_.modules.empty()) {
      charge_allowed_ = (status & 0x40) != 0 ? 1 : 0;
      discharge_allowed_ = (status & 0x20) != 0 ? 1 : 0;
      force_charge_ = (status & 0x1000) != 0 ? 1 : 0;
      status_known_ = true;
      charge_voltage_v_ = -1;
      replies_.put("Growatt BMS 0x0010", hex(d, kReadings, 0));
    }
    out_.modules.push_back(m);
  }

  // 0x0020..0x002F: what is added to the battery whose readings came just before
  void read_more(const std::uint8_t* d) {
    if (out_.modules.empty()) return;
    const bool first_battery = out_.modules.size() == 1;
    const auto reg = [d](std::size_t n) { return static_cast<unsigned>(detail::be16(d + 2 * n)); };
    pylontech::Module& m = out_.modules.back();
    // bits 0 to 6 are the health counter, bit 7 a flag the document does not explain: the counter, as a percentage, when it is one
    if ((reg(0) & 0x7F) > 0 && (reg(0) & 0x7F) <= 100) m.health_percent = static_cast<int>(reg(0) & 0x7F);
    if (first_battery && reg(1) > 0) charge_voltage_v_ = reg(1) * 0.01;                    // the charge (CV) voltage, 10 mV
    m.max_discharge_a = reg(3) * 0.01;                                                      // 10 mA, positive
    detail::name_bits(m, reg(2) & 0x3FFF, kWarningNames, 14);                                // bits 14 and 15 are the kind of cell, not a warning
    detail::name_bits(m, reg(4) & 0x1F, kExtendedNames, 5);
    if (reg(5) > 0 && reg(6) > 0 && reg(5) >= reg(6)) { m.cell_high_v = reg(5) * 0.001; m.cell_low_v = reg(6) * 0.001; }   // mV
    if (reg(9) >= 1 && reg(9) <= 32) m.cell_count = static_cast<int>(reg(9));                // the cells in series
    if ((reg(2) & 0x3FFF) != 0 && !m.protecting) m.system_alarm_state = "Alarm";
    if (first_battery) replies_.put("Growatt BMS 0x0020", hex(d, kMoreBlock, 0));
    pylontech::keep_plausible(m);
  }

  std::vector<std::uint8_t> addresses_{kFirstAddress};
  std::size_t at_ = 0, length_ = 0;
  Step step_ = Step::kReadings;
  std::array<std::uint8_t, 5 + 2 * kCount> frame_{};
  const char* last_error_ = "timeout";
  unsigned cycle_ = 0;
  int misses_ = 0;
  bool more_wanted_ = true;
  bool status_known_ = false;
  int charge_allowed_ = -1, discharge_allowed_ = -1, force_charge_ = -1;
  double charge_voltage_v_ = -1;
};

}  // namespace armor::solar::drivers
