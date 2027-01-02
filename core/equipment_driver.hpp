// ARMOR-NODE-SOLAR - the interface of a protocol driver: what to ask, how to read the answer, what it adds up to.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// A driver touches no hardware and no clock: the poller gives it the bytes and tells it when a question was not answered, and sends the bytes it asks for. Only reading
// requests exist in any driver. The families spoken here are binary (Modbus RTU, DALY, JBD, JK) or a passive text stream (VE.Direct); the ASCII families of Voltronic stay in
// core/voltronic*.hpp. A driver holds one frame at most, so it costs a few hundred bytes of RAM.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "pylontech.hpp"
#include "reply_book.hpp"
#include "voltronic.hpp"

namespace armor::solar::drivers {

// What a finished cycle holds: an inverter (or solar charger) fills `status`, a battery fills `modules`.
struct Out {
  voltronic::Status status;
  char mode = 0;                       // the letters of voltronic::mode_name; 0: unknown
  const char* reported_mode = nullptr; // the finer mode the equipment says (contract `reported_mode`), or nullptr
  std::vector<std::string> warnings;
  bool warnings_known = false;         // false: the equipment was not asked for them, or did not answer
  std::vector<pylontech::Module> modules;
  bool has_pv2 = false;                // an inverter that tells its second panel input apart (status.pv_* is then the first)
  voltronic::Pv2 pv2;
  bool has_energy = false;             // the energy the panels have made in all, in Wh
  double energy_total_wh = 0;
  pylontech::SystemSheet system;       // the limits a battery asks of its charger (valid = false: not told)
};

enum class Rx {
  kMore,   // the frame is not whole yet
  kNext,   // the answer was good: `next` holds the following question
  kDone,   // the cycle is over: out() holds the reading
  kBad,    // the cycle failed: error() says why
};

class Driver {
 public:
  virtual ~Driver() = default;
  virtual bool inverter() const = 0;                       // which of the two messages the readings become
  virtual std::vector<std::uint8_t> begin() = 0;           // starts a cycle: the first question, or nothing for a stream that talks on its own
  virtual Rx feed(std::uint8_t byte, std::vector<std::uint8_t>& next) = 0;
  // The question was not answered in time: an optional one is skipped (kNext or kDone), an essential one gives the cycle up (kBad).
  virtual Rx timeout(std::vector<std::uint8_t>& next) = 0;
  const Out& out() const { return out_; }
  const char* error() const { return error_; }             // "", "crc", "nak", "format", "timeout"
  const char* command() const { return command_; }         // what is being asked, for the panel
  // Equipment of a family with several register maps: ask first which one it has, and read nothing from one that is not known here.
  virtual void set_layout_guard(bool) {}
  virtual bool layout_unsupported() const { return false; }
  // Further questions that only read (who the equipment is, its limits and alarms): off until the poller turns them on.
  virtual void set_extended(bool) {}
  // Whether what the equipment answers about its model is kept as it came, in the book of replies (off until the poller turns it on from the port's switch `keep_replies`; read only).
  virtual void set_keep_replies(bool) {}
  // A battery on a bus: the addresses to ask and whether it knows only its values and parameters (see PylontechRs485Driver). Ignored by the others.
  virtual void set_bus(const std::vector<int>&, bool) {}
  // The lowest address a battery of this protocol may be at (1 for most).
  virtual int lowest_address() const { return 1; }
  // What the equipment answered about itself, for the copy the owner can export.
  const ReplyBook& replies() const { return replies_; }

 protected:
  Rx bad(const char* why) { error_ = why; return Rx::kBad; }
  Out out_;
  ReplyBook replies_;
  const char* error_ = "";
  const char* command_ = "";
};

namespace detail {
inline std::uint16_t be16(const std::uint8_t* p) { return static_cast<std::uint16_t>((p[0] << 8) | p[1]); }
inline std::int16_t be16s(const std::uint8_t* p) { return static_cast<std::int16_t>(be16(p)); }
inline std::uint32_t be32(const std::uint8_t* p) { return (static_cast<std::uint32_t>(be16(p)) << 16) | be16(p + 2); }
inline double bounded(double v, double low, double high) { return v < low ? low : (v > high ? high : v); }

// The extremes of a module worked out from its cells and sensors.
inline void finish_module(pylontech::Module& m) {
  m.number = 1;
  m.present = true;
  if (!m.cells_v.empty()) {
    m.cell_low_v = m.cell_high_v = m.cells_v.front();
    for (const double v : m.cells_v) { if (v < m.cell_low_v) m.cell_low_v = v; if (v > m.cell_high_v) m.cell_high_v = v; }
  }
  if (!m.temperatures_c.empty()) {
    m.temperature_low_c = m.temperature_high_c = m.temperatures_c.front();
    for (const double t : m.temperatures_c) { if (t < m.temperature_low_c) m.temperature_low_c = t; if (t > m.temperature_high_c) m.temperature_high_c = t; }
    m.temperature_c = m.temperatures_c.front();
  } else {
    m.temperature_low_c = m.temperature_high_c = m.temperature_c;
  }
  if (m.base_state.empty()) m.base_state = m.current_a > 0.5 ? "Charge" : m.current_a < -0.5 ? "Dischg" : "Idle";
}

// Each bit set of a battery's protection or alarm word becomes a flag of the whole module (column `system`, no cell) with the bit's name; at most eight of them.
inline void name_bits(pylontech::Module& m, std::uint32_t bits, const char* const* names, std::size_t count) {
  for (std::size_t bit = 0; bit < count && bit < 32; ++bit) {
    if (((bits >> bit) & 1u) == 0 || names[bit] == nullptr || *names[bit] == 0) continue;
    if (m.cell_flags.size() >= 8) break;
    m.cell_flags.push_back(pylontech::CellFlag{-1, "system", names[bit]});
  }
}
// A temperature with what it measures, for the module's sensors.
inline void add_sensor(pylontech::Module& m, double c, const char* kind, const char* label) {
  if (m.temperature_sensors.size() >= 8) return;
  pylontech::TempSensor t;
  t.kind = kind;
  t.label = label;
  t.c = static_cast<float>(c);
  m.temperature_sensors.push_back(t);
}
}  // namespace detail

}  // namespace armor::solar::drivers
