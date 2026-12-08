// ARMOR-NODE-SOLAR - a low-voltage battery that talks only CAN, read by the node itself: the frames a battery sends towards an inverter in the Pylontech layout, and the raw view of
// everything heard, to find out what an unknown battery says. Standard (11-bit) identifiers, usually 500 kbit/s, numbers little-endian.
//   0x351 charge voltage (u16, 0.1 V), charge current limit (s16, 0.1 A), discharge current limit (s16, 0.1 A), discharge voltage (u16, 0.1 V, when the frame has eight bytes)
//   0x355 state of charge (u16, %), state of health (u16, %)
//   0x356 voltage (s16, 0.01 V), current (s16, 0.1 A, positive charging), temperature (s16, 0.1 C)
//   0x359 byte 0 protections: bit 1 over voltage, 2 under voltage, 3 over temperature, 4 under temperature, 7 discharge over current; byte 1: bit 0 charge over current, 3 system error;
//         bytes 2 and 3 the same as warnings; byte 4 the number of modules
//   0x35C byte 0 requests: bit 7 charge allowed, bit 6 discharge allowed, bits 5 and 4 charge now
//   0x35E the maker's name, ASCII
// Source: the publicly circulated Pylontech low-voltage CAN layout as the OpenDTU-OnBattery project decodes it; written again here. NOTHING has been read from a battery, and other
// revisions of the layout exist (they drop 0x359 and 0x35C): a frame that is not here is only shown raw, never guessed.
// The node sends nothing but, when the owner asks for it, the keepalive 0x305 (eight zero bytes) that some batteries wait for.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

#include "json.hpp"
#include "pylontech.hpp"

namespace armor::solar::can {

struct Frame {
  std::uint32_t id = 0;
  bool extended = false;
  std::uint8_t length = 0;
  std::array<std::uint8_t, 8> data{};
};

constexpr std::uint32_t kLimits = 0x351, kCharge = 0x355, kMeasures = 0x356, kAlarms = 0x359, kRequests = 0x35C, kMaker = 0x35E, kKeepaliveId = 0x305;
constexpr std::uint64_t kKeepaliveEveryMs = 1000;
constexpr std::uint64_t kFreshMs = 10000;       // the battery says everything about once a second: older than this is not told
constexpr std::size_t kRawIdentifiers = 48;     // how many different identifiers the raw view keeps; later ones are only counted

inline Frame keepalive() {
  Frame f;
  f.id = kKeepaliveId;
  f.length = 8;
  return f;
}

class Battery {
 public:
  void on_frame(const Frame& f, std::uint64_t now_ms) {
    ++frames_;
    keep_raw(f, now_ms);
    if (f.extended) return;
    const auto u16 = [&f](int at) { return static_cast<unsigned>(f.data[at] | (f.data[at + 1] << 8)); };
    const auto s16 = [&u16](int at) { return static_cast<int>(static_cast<std::int16_t>(u16(at))); };
    if (f.id == kLimits && f.length >= 6) {
      max_charge_a_ = s16(2) * 0.1; max_discharge_a_ = s16(4) * 0.1; limits_at_ = now_ms + 1;
      charge_v_ = u16(0) * 0.1;
      discharge_v_ = f.length >= 8 ? u16(6) * 0.1 : -1;
    } else if (f.id == kRequests && f.length >= 1) {
      requests_ = f.data[0]; requests_at_ = now_ms + 1;
    } else if (f.id == kCharge && f.length >= 2) {
      soc_ = static_cast<int>(u16(0)); soh_ = f.length >= 4 ? static_cast<int>(u16(2)) : -1; charge_at_ = now_ms + 1;
    } else if (f.id == kMeasures && f.length >= 6) {
      voltage_ = s16(0) * 0.01; current_ = s16(2) * 0.1; temperature_ = s16(4) * 0.1; measures_at_ = now_ms + 1;
    } else if (f.id == kAlarms && f.length >= 4) {
      for (int i = 0; i < 4; ++i) alarms_[i] = f.data[i];
      modules_ = f.length >= 5 ? f.data[4] : -1;
      alarms_at_ = now_ms + 1;
    } else if (f.id == kMaker && f.length > 0) {
      std::string name;
      for (int i = 0; i < f.length && i < 8; ++i) if (f.data[i] >= 0x20 && f.data[i] < 0x7F) name += static_cast<char>(f.data[i]);
      while (!name.empty() && name.back() == ' ') name.pop_back();
      if (!name.empty()) maker_ = name;
    }
  }

  // The whole battery as one module of the battery message. False while neither its measures nor its charge have been heard lately: nothing is then published.
  bool module(std::uint64_t now_ms, pylontech::Module& m) const {
    const bool measures = fresh(measures_at_, now_ms), charge = fresh(charge_at_, now_ms);
    if (!measures && !charge) return false;
    m = pylontech::Module();
    m.number = 1;
    m.present = true;
    m.has_voltage = measures;
    m.has_current = measures;
    m.has_temperature = measures;
    if (measures) {
      m.voltage_v = voltage_;
      m.current_a = current_;
      m.temperature_c = m.temperature_low_c = m.temperature_high_c = temperature_;
      m.base_state = current_ > 0.5 ? "Charge" : current_ < -0.5 ? "Dischg" : "Idle";
    }
    if (charge && soc_ >= 0 && soc_ <= 100) m.soc_percent = soc_;
    if (charge && soh_ >= 0 && soh_ <= 100) m.health_percent = soh_;
    if (fresh(limits_at_, now_ms)) {
      if (max_charge_a_ >= 0) m.max_charge_a = max_charge_a_;
      if (max_discharge_a_ >= 0) m.max_discharge_a = max_discharge_a_;
    }
    m.manufacturer = maker_;
    if (fresh(alarms_at_, now_ms)) {
      const unsigned protect1 = alarms_[0], protect2 = alarms_[1], warn1 = alarms_[2], warn2 = alarms_[3];
      // a protection is the console's word of an alarm, a warning its notice ("High", "Low")
      m.voltage_state = (protect1 & 0x02) ? "OV" : (protect1 & 0x04) ? "UV" : (warn1 & 0x02) ? "High" : (warn1 & 0x04) ? "Low" : "Normal";
      m.temperature_state = (protect1 & 0x08) ? "OT" : (protect1 & 0x10) ? "UT" : (warn1 & 0x08) ? "High" : (warn1 & 0x10) ? "Low" : "Normal";
      m.current_state = ((protect1 & 0x80) || (protect2 & 0x01)) ? "OC" : ((warn1 & 0x80) || (warn2 & 0x01)) ? "High" : "Normal";
      if (protect2 & 0x08) m.system_alarm_state = "SysError";
      m.protecting = protect1 != 0 || protect2 != 0;
    }
    return true;
  }

  // What the battery says of the whole stack: its charge and discharge voltages and currents (0x351), how many modules (0x359) and its requests (0x35C). False when none of it
  // was heard lately.
  bool system(std::uint64_t now_ms, pylontech::SystemSheet& out) const {
    out = pylontech::SystemSheet();
    if (fresh(limits_at_, now_ms)) {
      if (charge_v_ > 0 && charge_v_ <= 1000) out.charge_voltage_v = charge_v_;
      if (discharge_v_ > 0 && discharge_v_ <= 1000) out.discharge_voltage_v = discharge_v_;
      if (max_charge_a_ >= 0 && max_charge_a_ <= 16000) out.charge_current_a = max_charge_a_;
      if (max_discharge_a_ >= 0 && max_discharge_a_ <= 16000) out.discharge_current_a = max_discharge_a_;
      out.valid = true;
    }
    if (fresh(alarms_at_, now_ms) && modules_ >= 1 && modules_ <= 64) { out.modules_total = modules_; out.valid = true; }
    if (fresh(requests_at_, now_ms)) {
      out.charge_allowed = (requests_ & 0x80) ? 1 : 0;
      out.discharge_allowed = (requests_ & 0x40) ? 1 : 0;
      out.force_charge = (requests_ & 0x30) ? 1 : 0;
      out.valid = true;
    }
    return out.valid;
  }

  std::uint32_t frames() const { return frames_; }
  bool heard_lately(std::uint64_t now_ms) const { return frames_ > 0 && now_ms - last_ms_ < kFreshMs; }

  // The raw view: every identifier heard, its last bytes, how many times and how often.
  std::string raw_json(std::uint64_t now_ms) const {
    json::Writer w;
    w.begin_object().key("frames_total").integer(static_cast<long long>(frames_)).key("not_listed").integer(static_cast<long long>(not_listed_)).key("ids").begin_array();
    for (std::size_t i = 0; i < used_; ++i) {
      const Seen& s = raw_[i];
      char id[12], bytes[24] = "";
      std::snprintf(id, sizeof id, s.frame.extended ? "0x%08X" : "0x%03X", static_cast<unsigned>(s.frame.id));
      for (int b = 0; b < s.frame.length && b < 8; ++b) std::snprintf(bytes + b * 2, 3, "%02X", static_cast<unsigned>(s.frame.data[b]));
      w.begin_object().field("id", id).field("length", static_cast<int>(s.frame.length)).field("data", bytes);
      w.key("count").integer(static_cast<long long>(s.count)).key("age_ms").integer(static_cast<long long>(now_ms - s.at_ms)).key("period_ms").integer(static_cast<long long>(s.period_ms)).end_object();
    }
    w.end_array().end_object();
    return w.str();
  }

 private:
  struct Seen {
    Frame frame;
    std::uint32_t count = 0;
    std::uint64_t at_ms = 0, period_ms = 0;
  };
  // the times of the decoded frames are kept plus one, so that 0 means never
  static bool fresh(std::uint64_t at, std::uint64_t now_ms) { return at != 0 && now_ms - (at - 1) < kFreshMs; }

  void keep_raw(const Frame& f, std::uint64_t now_ms) {
    last_ms_ = now_ms;
    for (std::size_t i = 0; i < used_; ++i) {
      Seen& s = raw_[i];
      if (s.frame.id != f.id || s.frame.extended != f.extended) continue;
      s.period_ms = now_ms - s.at_ms;
      s.at_ms = now_ms;
      s.frame = f;
      ++s.count;
      return;
    }
    if (used_ == raw_.size()) { ++not_listed_; return; }
    raw_[used_++] = Seen{f, 1, now_ms, 0};
  }

  std::array<Seen, kRawIdentifiers> raw_{};
  std::size_t used_ = 0;
  std::uint32_t frames_ = 0, not_listed_ = 0;
  std::uint64_t last_ms_ = 0;
  std::uint64_t limits_at_ = 0, charge_at_ = 0, measures_at_ = 0, alarms_at_ = 0, requests_at_ = 0;
  double max_charge_a_ = -1, max_discharge_a_ = -1, voltage_ = 0, current_ = 0, temperature_ = 0, charge_v_ = -1, discharge_v_ = -1;
  int soc_ = -1, soh_ = -1, modules_ = -1;
  std::uint8_t requests_ = 0;
  std::array<std::uint8_t, 4> alarms_{};
  std::string maker_;
};

}  // namespace armor::solar::can
