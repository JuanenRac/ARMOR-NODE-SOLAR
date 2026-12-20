// ARMOR-NODE-SOLAR - the frames of a JK BMS read over Bluetooth LE (decoder only; the node does not open that link yet).
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// Written from the public description of the protocol (a published JK BMS Bluetooth protocol note with captured frames). Read only: it never builds a command, so there is nothing
// here that could change what the battery does. The frames are 300 bytes long, arrive cut in pieces by the Bluetooth packet size, start with 55 AA EB 90 and end with the sum of all
// the other bytes. Three kinds are told apart by the fifth byte: 1 the settings, 2 the cell information (the readings) and 3 the device information. The layout decoded here is the
// one of the newer boards (software version 11 or later, "JK02_32S"); a board with an older version has the same frames with other places and is not decoded (see layout_is_32s).
//
// The transport is not wired: a node that reads this needs the Bluetooth stack in the central role, which costs memory the configuration mode already uses. Until then the decoder
// is tested with frames built from the description and with the shape of a real capture. Nothing here has run against a battery.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include "equipment_driver.hpp"
#include "pylontech.hpp"

namespace armor::solar::jkble {

constexpr std::size_t kFrameLength = 300;
constexpr std::uint8_t kStart[4] = {0x55, 0xAA, 0xEB, 0x90};
enum FrameType : std::uint8_t { kSettings = 1, kCellInfo = 2, kDeviceInfo = 3 };

// The sum of the bytes, modulo 256.
inline std::uint8_t checksum(const std::uint8_t* data, std::size_t length) {
  std::uint8_t sum = 0;
  for (std::size_t i = 0; i < length; ++i) sum = static_cast<std::uint8_t>(sum + data[i]);
  return sum;
}

inline std::uint16_t le16(const std::uint8_t* p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }
inline std::int16_t le16s(const std::uint8_t* p) { return static_cast<std::int16_t>(le16(p)); }
inline std::uint32_t le32(const std::uint8_t* p) { return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) | (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24); }
inline std::int32_t le32s(const std::uint8_t* p) { return static_cast<std::int32_t>(le32(p)); }

// A whole frame: the start sequence, the length and the checksum.
inline bool frame_ok(const std::uint8_t* frame, std::size_t length) {
  if (length != kFrameLength) return false;
  for (std::size_t i = 0; i < 4; ++i) if (frame[i] != kStart[i]) return false;
  return checksum(frame, kFrameLength - 1) == frame[kFrameLength - 1];
}

// Puts the notifications together: whatever arrives (pieces of a frame, the "AT" text the module sends on its own, the acknowledgement of a command) is searched for the start sequence,
// which begins a frame wherever it is and drops what was waiting. A frame of 300 bytes whose checksum is wrong is counted and thrown away. Fixed memory: one frame.
class Assembler {
 public:
  // One byte; true when a whole, valid frame is now in frame().
  bool feed(std::uint8_t byte) {
    window_ = (window_ << 8) | byte;
    if (window_ == 0x55AAEB90u) {   // the start sequence, wherever it is: a frame begins
      if (filled_ > 4) ++restarts_;                // a frame was cut by the next one
      buffer_[0] = kStart[0]; buffer_[1] = kStart[1]; buffer_[2] = kStart[2]; buffer_[3] = kStart[3];
      filled_ = 4;
      return false;
    }
    if (filled_ == 0) return false;                // bytes outside a frame are dropped
    buffer_[filled_++] = byte;
    if (filled_ < kFrameLength) return false;
    filled_ = 0;
    if (!frame_ok(buffer_.data(), kFrameLength)) { ++bad_checksum_; return false; }
    return true;
  }
  // A notification; true when it completed a frame (the first one: feed the rest again if a notification can hold more than one).
  bool feed(const std::uint8_t* data, std::size_t length, std::size_t* used = nullptr) {
    for (std::size_t i = 0; i < length; ++i) {
      if (feed(data[i])) { if (used != nullptr) *used = i + 1; return true; }
    }
    if (used != nullptr) *used = length;
    return false;
  }
  const std::uint8_t* frame() const { return buffer_.data(); }
  std::uint8_t type() const { return buffer_[4]; }
  unsigned bad_checksum() const { return bad_checksum_; }
  unsigned restarts() const { return restarts_; }

 private:
  std::array<std::uint8_t, kFrameLength> buffer_{};
  std::size_t filled_ = 0;
  std::uint32_t window_ = 0;
  unsigned bad_checksum_ = 0, restarts_ = 0;
};

// ---- the device information (frame 3): what the battery is, never its passcodes --------------------------------------------------------

struct DeviceInfo {
  std::string model;      // bytes 6 to 21, the vendor id text (JK_B2A8S20P ...)
  std::string hardware;   // bytes 22 to 29
  std::string software;   // bytes 30 to 37 (11.XW ...)
  std::uint32_t uptime_s = 0;
  std::uint32_t power_ons = 0;
};

inline std::string text_at(const std::uint8_t* frame, std::size_t at, std::size_t size) {
  std::string out;
  for (std::size_t i = 0; i < size && frame[at + i] >= 0x20 && frame[at + i] < 0x7F; ++i) out += static_cast<char>(frame[at + i]);   // up to the first byte that is not text
  return out;
}

inline bool decode_device_info(const std::uint8_t* frame, std::size_t length, DeviceInfo& out) {
  if (!frame_ok(frame, length) || frame[4] != kDeviceInfo) return false;
  DeviceInfo info;
  info.model = text_at(frame, 6, 16);
  info.hardware = text_at(frame, 22, 8);
  info.software = text_at(frame, 30, 8);
  info.uptime_s = le32(frame + 38);
  info.power_ons = le32(frame + 42);
  out = info;   // the device name, the serial number and the passcodes of the frame are not read: they are private and no reading needs them
  return true;
}

// The newer layout is that of the boards whose software version is 11 or later; an older board has the same frames with other places. An unreadable version is not 32S.
inline bool layout_is_32s(const std::string& software) {
  int major = 0, digits = 0;
  for (const char c : software) {
    if (c < '0' || c > '9') break;
    if (++digits > 4) return false;
    major = major * 10 + (c - '0');
  }
  return digits > 0 && major >= 11;
}

// ---- the cell information (frame 2): the readings ------------------------------------------------------------------------------------

struct CellInfo {
  std::uint32_t errors = 0;     // the bitmask of the battery's own errors (bit 4, "fully charged", is not a fault)
  int balance_action = -1;      // 0 off, 1 charging balancer, 2 discharging balancer
  double balance_current_a = 0;
  double mos_temperature_c = 0;
  bool has_mos_temperature = false;
};

constexpr std::uint32_t kErrorFullyCharged = 1u << 4;

// Fills a module from a cell information frame of the newer layout. False when the frame is not whole, is not of that kind, or has no enabled cell.
inline bool decode_cell_info(const std::uint8_t* frame, std::size_t length, pylontech::Module& out, CellInfo* extra = nullptr) {
  if (!frame_ok(frame, length) || frame[4] != kCellInfo) return false;
  const std::uint32_t enabled = le32(frame + 70);
  if (enabled == 0) return false;
  pylontech::Module m;
  for (std::size_t i = 0; i < 32; ++i) {
    if (!((enabled >> i) & 1u)) continue;
    m.cells_v.push_back(le16(frame + 6 + 2 * i) * 0.001);
  }
  m.cell_count = static_cast<int>(m.cells_v.size());
  CellInfo info;
  const std::int16_t mos = le16s(frame + 144);
  if (mos != -2000) { info.mos_temperature_c = mos * 0.1; info.has_mos_temperature = true; }   // -2000 is the board's "no reading"
  m.voltage_v = static_cast<double>(le32(frame + 150)) * 0.001;
  m.current_a = static_cast<double>(le32s(frame + 158)) * 0.001;   // positive while charging
  m.has_power = true;
  m.power_w = m.voltage_v * m.current_a;
  // The probes of the battery (1 and 2); the board's own temperature goes after them. A probe that says -2000 is not there. The others (3 to 5) are not read: which of them are fitted is not clear.
  const std::int16_t probes[2] = {le16s(frame + 162), le16s(frame + 164)};
  for (const std::int16_t p : probes) if (p != -2000) m.temperatures_c.push_back(p * 0.1);
  if (info.has_mos_temperature) m.temperatures_c.push_back(info.mos_temperature_c);
  m.has_temperature = !m.temperatures_c.empty();
  info.errors = le32(frame + 166);
  info.balance_current_a = le16s(frame + 170) * 0.001;
  info.balance_action = frame[172] <= 2 ? frame[172] : -1;
  if (frame[173] <= 100) m.soc_percent = frame[173];
  m.capacity_ah = static_cast<double>(le32(frame + 174)) * 0.001;
  m.full_capacity_ah = static_cast<double>(le32(frame + 178)) * 0.001;
  m.cycles = le32(frame + 182) <= 1000000u ? static_cast<int>(le32(frame + 182)) : -1;
  if (frame[190] <= 100) m.health_percent = frame[190];
  const bool protecting = (info.errors & ~kErrorFullyCharged) != 0;
  m.protecting = protecting;
  m.system_alarm_state = protecting ? "Alarm" : "Normal";
  if (protecting) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string code = "0x";
    for (int shift = 28; shift >= 0; shift -= 4) code += kHex[(info.errors >> shift) & 0xF];
    m.fault_code = code;
  }
  m.manufacturer = "JK";
  m.manufacturer_deduced = true;
  drivers::detail::finish_module(m);
  out = m;
  if (extra != nullptr) *extra = info;
  return true;
}

// ---- the settings (frame 1): only the limits the battery says of itself -------------------------------------------------------------

// The limits of the battery that a reading may carry: the most it takes and gives, and how many cells it has. False when the frame is not whole or not of that kind.
inline bool decode_limits(const std::uint8_t* frame, std::size_t length, pylontech::Module& module) {
  if (!frame_ok(frame, length) || frame[4] != kSettings) return false;
  const double charge = static_cast<double>(le32(frame + 50)) * 0.001, discharge = static_cast<double>(le32(frame + 62)) * 0.001;
  if (charge >= 0 && charge <= 1000) module.max_charge_a = charge;
  if (discharge >= 0 && discharge <= 1000) module.max_discharge_a = discharge;
  return true;
}

// The model and the software of the device information go into the module's own fields.
inline void apply_device_info(const DeviceInfo& info, pylontech::Module& module) {
  if (!info.model.empty()) module.model = info.model;
  if (!info.software.empty()) module.soft_version = info.software;
  if (!info.hardware.empty()) module.board_version = info.hardware;
}

}  // namespace armor::solar::jkble
