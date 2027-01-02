// ARMOR-NODE-SOLAR - the serial protocol of Voltronic and MPP Solar inverters (Axpert, PIP, InfiniSolar and the many clones that use it).
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// Source: the public "communication protocol" document of these inverters, written from what it says; NOTHING here has been connected to an inverter.
//
//   Serial 2400 baud 8N1 on the RS232 port. The USB port of these units is usually a HID device carrying the same frames: the node can be its host (core/usb_hid_link.hpp, off by default).
//   Command:  ASCII text (QPIGS, QPIRI, QMOD, QPIWS ...), then a CRC-16 of two bytes, then CR.
//   Reply:    '(' + text + CRC-16 of two bytes + CR. "(NAK" + CRC + CR when the command is refused, "(ACK" for a setting that was accepted.
//   CRC-16:   XMODEM (polynomial 0x1021, start 0) over every byte before the CRC; if either byte of the result is 0x28, 0x0D or 0x0A it is
//             increased by one, so the CRC can never be taken for a delimiter.
//
// Dialects of this protocol (see the poller): the standard one (PI30: Axpert, PIP, MKS, InfiniSolar clones ...), the REVO one (the same frames, another arrangement of QPIGS, and
// replies that may end with a one-byte checksum instead of the CRC) and PI18 (core/voltronic_pi18.hpp: other frames altogether). Sources: the mpp-solar and esphome-pipsolar projects.
// PI00 is the oldest form: the question is the text and CR, with NO CRC, and so are the replies of the units that document it (some answer with one anyway: both are taken). Its own
// QPIGS, QMOD and QPIWS are decoded too (a unit that answers the PI30 arrangement to a question without CRC is read as PI30).
//
// Only reading commands are built here (Q...): a setting command (PCP, POP, PBT ...) changes how the inverter charges and feeds the house, and is
// not something to send from an untested library.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace armor::solar::voltronic {

// CRC-16/XMODEM.
inline std::uint16_t crc16_xmodem(const std::uint8_t* data, std::size_t length) {
  std::uint16_t crc = 0;
  for (std::size_t i = 0; i < length; ++i) {
    crc = static_cast<std::uint16_t>(crc ^ (static_cast<std::uint16_t>(data[i]) << 8));
    for (int bit = 0; bit < 8; ++bit) crc = static_cast<std::uint16_t>((crc & 0x8000) ? ((crc << 1) ^ 0x1021) : (crc << 1));
  }
  return crc;
}

// The two CRC bytes as they go on the wire (high first), with the delimiter rule applied.
inline std::array<std::uint8_t, 2> wire_crc(const std::uint8_t* data, std::size_t length) {
  const std::uint16_t crc = crc16_xmodem(data, length);
  std::array<std::uint8_t, 2> bytes{static_cast<std::uint8_t>(crc >> 8), static_cast<std::uint8_t>(crc & 0xFF)};
  for (std::uint8_t& b : bytes) if (b == 0x28 || b == 0x0D || b == 0x0A) ++b;
  return bytes;
}

// A reading command as bytes: the text, the CRC and CR. Only the commands that read are accepted (the letter Q, then capitals and digits, at most 12 characters).
inline bool build_command(std::string_view text, std::vector<std::uint8_t>& out) {
  out.clear();
  if (text.size() < 2 || text.size() > 12 || text[0] != 'Q') return false;
  for (char c : text) if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
  out.assign(text.begin(), text.end());
  const std::array<std::uint8_t, 2> crc = wire_crc(out.data(), out.size());
  out.push_back(crc[0]);
  out.push_back(crc[1]);
  out.push_back('\r');
  return true;
}

// The same question as PI00 asks it: the text and CR, with no CRC. The same rule says what may be asked (only what reads).
inline bool build_plain_command(std::string_view text, std::vector<std::uint8_t>& out) {
  if (!build_command(text, out)) return false;
  out.resize(text.size());
  out.push_back('\r');
  return true;
}

// A reply with no CRC: '(' + text + CR. Nothing guards its integrity, so only printable ASCII is taken, and the text must then read as what was asked.
inline bool parse_reply_plain(const std::uint8_t* frame, std::size_t length, std::string& text) {
  text.clear();
  if (length < 3 || frame[0] != '(' || frame[length - 1] != '\r') return false;
  for (std::size_t i = 1; i + 1 < length; ++i) if (frame[i] < 0x20 || frame[i] > 0x7E) return false;
  text.assign(reinterpret_cast<const char*>(frame) + 1, length - 2);
  return true;
}

// A reply checked and cut open: the text between '(' and the CRC. False when the frame is not a whole reply, starts wrong, or its CRC is wrong.
inline bool parse_reply(const std::uint8_t* frame, std::size_t length, std::string& text) {
  text.clear();
  if (length < 4 || frame[0] != '(' || frame[length - 1] != '\r') return false;
  const std::size_t body = length - 3;   // '(' ... text, then two CRC bytes, then CR
  const std::array<std::uint8_t, 2> crc = wire_crc(frame, body);
  if (frame[body] != crc[0] || frame[body + 1] != crc[1]) return false;
  text.assign(reinterpret_cast<const char*>(frame) + 1, body - 1);
  return true;
}

// A reply of the REVO dialect: the CRC of the standard one, or a one-byte checksum (the sum of every byte before it, plus one) and CR. False when neither fits.
inline bool parse_reply_revo(const std::uint8_t* frame, std::size_t length, std::string& text) {
  if (parse_reply(frame, length, text)) return true;
  text.clear();
  if (length < 4 || frame[0] != '(' || frame[length - 1] != '\r') return false;
  unsigned sum = 1;
  for (std::size_t i = 0; i + 2 < length; ++i) sum += frame[i];
  if ((sum & 0xFF) != frame[length - 2]) return false;
  text.assign(reinterpret_cast<const char*>(frame) + 1, length - 3);
  return true;
}

// Finds replies in a byte stream: bytes go in one at a time, a whole frame (from '(' to CR) comes out. A '(' inside a frame starts over.
class ReplyFramer {
 public:
  bool feed(std::uint8_t byte, std::vector<std::uint8_t>& frame) {
    // The REVO checksum may be 0x28, the very byte that opens a frame: when the sum of what has come says so, it is taken as the checksum if a CR follows, and as a new frame otherwise.
    if (maybe_checksum_ && byte != '\r') { buffer_.assign(1, '('); }
    maybe_checksum_ = false;
    if (byte == '(') {
      if (revo_ && buffer_.size() >= 2 && buffer_.size() < kMaxReply && buffer_.back() != '(') {
        unsigned sum = 1;
        for (const std::uint8_t b : buffer_) sum += b;
        if ((sum & 0xFF) == '(') { buffer_.push_back(byte); maybe_checksum_ = true; return false; }
      }
      buffer_.assign(1, byte);
      return false;
    }
    if (buffer_.empty()) return false;
    if (buffer_.size() >= kMaxReply) { buffer_.clear(); return false; }
    buffer_.push_back(byte);
    if (byte != '\r') return false;
    // The REVO checksum is a plain byte and may itself be 0x0D: the frame is not over at that byte. A frame with a good CRC ends here; otherwise, when the sum of what has come so far
    // (plus one) is 0x0D, this CR is the checksum and the real one is still to come (about two replies in 256 were lost before).
    if (revo_ && buffer_.size() >= 3) {
      std::string ignored;
      if (!parse_reply(buffer_.data(), buffer_.size(), ignored)) {
        unsigned sum = 1;
        for (std::size_t i = 0; i + 1 < buffer_.size(); ++i) sum += buffer_[i];
        if ((sum & 0xFF) == 0x0D) return false;
      }
    }
    frame = buffer_;
    buffer_.clear();
    return true;
  }
  // The REVO dialect puts a one-byte checksum before the CR; with it on, a CR that is the checksum does not end the frame.
  void set_revo(bool revo) { revo_ = revo; }
 private:
  static constexpr std::size_t kMaxReply = 256;
  bool revo_ = false;
  bool maybe_checksum_ = false;
  std::vector<std::uint8_t> buffer_;
};

// ---- the fields of a reply ---------------------------------------------------------------------------------------------------------

inline std::vector<std::string> split_fields(const std::string& text) {
  std::vector<std::string> fields;
  std::string current;
  for (char c : text) {
    if (c == ' ') { if (!current.empty()) { fields.push_back(current); current.clear(); } }
    else current += c;
  }
  if (!current.empty()) fields.push_back(current);
  return fields;
}

namespace detail {
// A plain decimal number ("230.0", "-12", "0161"): digits with at most one point and an optional sign; false for anything else.
inline bool number(const std::string& text, double& out) {
  if (text.empty() || text.size() > 12) return false;
  std::size_t i = 0;
  bool negative = false;
  if (text[0] == '-' || text[0] == '+') { negative = text[0] == '-'; i = 1; }
  if (i >= text.size()) return false;
  double whole = 0, fraction = 0, scale = 1;
  bool point = false, digits = false;
  for (; i < text.size(); ++i) {
    const char c = text[i];
    if (c == '.') { if (point) return false; point = true; continue; }
    if (c < '0' || c > '9') return false;
    digits = true;
    if (point) { scale /= 10; fraction += (c - '0') * scale; } else whole = whole * 10 + (c - '0');
  }
  if (!digits) return false;
  out = negative ? -(whole + fraction) : whole + fraction;
  return true;
}
inline bool bits(const std::string& text, std::size_t count, std::uint32_t& out) {
  if (text.size() != count) return false;
  out = 0;
  for (char c : text) { if (c != '0' && c != '1') return false; out = (out << 1) | (c == '1' ? 1u : 0u); }
  return true;
}
}  // namespace detail

// ---- QPIGS: the general status ---------------------------------------------------------------------------------------------------

struct Status {
  double grid_v = 0, grid_hz = 0, out_v = 0, out_hz = 0;
  double out_va = 0, out_w = 0, load_percent = 0, bus_v = 0;
  double battery_v = 0, battery_charge_a = 0, battery_percent = 0, heatsink_c = 0;
  double pv_a = 0, pv_v = 0, battery_v_scc = 0, battery_discharge_a = 0;
  // The device status bits b7..b0: the last eight characters of the reply's status field, most significant first.
  bool ac_charging = false, scc_charging = false, charging = false, battery_steady = false, load_on = false, config_changed = false, scc_updated = false, sbu_priority = false;
  double out_a = -1;               // the output current, only when the equipment says it (-1: not told); never worked out from power and voltage
  double pv_w = 0;                 // absent on old models of the standard dialect: then the charger's battery voltage times its PV current for the battery
  bool has_pv_w = false;
  std::vector<std::string> clamped;   // the names (as in the message) of the numbers that were absurd and were held at a limit by hold_limits
  // The two panel inputs apart, for the dialects whose one answer carries both (PI18, PI17): pv_w is their sum and pv_v the one that works harder until the poller splits them.
  double input_v[3] = {0, 0, 0}, input_w[3] = {0, 0, 0};
  double input_a[2] = {-1, -1};    // the panel currents of the two inputs, only when the protocol says them (PI17); -1: not told
  bool three_inputs = false;       // PI00/PI16: the answer carries three panel inputs apart (input_v/input_w 0..2), published as pv_*, pv2_* and pv3_*
  bool pv_a_calculated = false;    // pv_a is the power over the voltage because the protocol has no panel current (the message says so)
  double grid_a = -1;              // the grid current, only when the equipment says it (-1: not told)
  bool has_grid_w = false;         // the grid power, only when the equipment says it: positive while taking from the grid
  double grid_w = 0;
  int grid_flow = -1;              // which way the power goes at the grid when the equipment says it without a figure (PI18): 0 neither, 1 from the grid, 2 to the grid; -1: not told
  double pv_today_wh = -1;         // the energy the panels have made today as the unit counts it (-1: not told)
  struct Phase { double v = 0, a = 0, va = 0; };
  Phase phase[3];
  int phases = 0;                  // 3 for a unit that tells its three phases apart, 0 otherwise
  bool has_battery_w = false;      // the battery power the equipment says (positive while charging)
  double battery_w = 0;
  std::vector<const char*> not_reported;   // the required numbers of the message this equipment does not have (a grid-tie inverter has no battery): sent as 0 and named
  // Battery current with sign: positive charging, negative discharging.
  double battery_a() const { return battery_charge_a - battery_discharge_a; }
};

// The server throws a whole message away when one number is beyond what is possible (an overload above 200 %, a sensor that sends 255 for "no reading"), and the inverter then went
// quiet exactly when it was failing. A number that is read but absurd is held at the limit the server accepts, so the message still arrives with the warnings and the fault.
inline double hold(double value, double low, double high) { return value < low ? low : (value > high ? high : value); }
inline void hold_limits(Status& s) {
  // A number held at a limit is named in `clamped`, so the server can tell a real 200 % from an absurd value that was cut to 200 %.
  const auto limit = [&s](double& value, double low, double high, const char* name) {
    const double held = hold(value, low, high);
    if (held != value) {
      value = held;
      for (const std::string& known : s.clamped) if (known == name) return;
      s.clamped.push_back(name);
    }
  };
  limit(s.grid_v, 0, 600, "grid_v"); limit(s.out_v, 0, 600, "out_v"); limit(s.grid_hz, 0, 100, "grid_hz"); limit(s.out_hz, 0, 100, "out_hz");
  limit(s.out_va, 0, 100000, "out_va"); limit(s.out_w, 0, 100000, "out_w"); limit(s.load_percent, 0, 200, "load_percent"); limit(s.battery_v, 0, 1000, "battery_v");
  limit(s.battery_percent, 0, 100, "battery_percent"); limit(s.pv_v, 0, 1500, "pv_v"); limit(s.pv_a, 0, 500, "pv_a"); limit(s.pv_w, 0, 100000, "pv_w");
  limit(s.heatsink_c, -50, 200, "heatsink_c");
  limit(s.battery_charge_a, 0, 1000, "battery_a"); limit(s.battery_discharge_a, 0, 1000, "battery_a");
}

inline bool parse_qpigs(const std::string& text, Status& out) {
  const std::vector<std::string> f = split_fields(text);
  if (f.size() < 17) return false;
  Status s;
  // The thirteenth field is, as the document names it, the "PV input current for battery": the current the PV charger puts on the battery side, not the one of the panels (at
  // 110 V of panels and a 27 V battery it is four times as much). It is never published as pv_a.
  double pv_battery_a = 0;
  double* into[16] = {&s.grid_v, &s.grid_hz, &s.out_v, &s.out_hz, &s.out_va, &s.out_w, &s.load_percent, &s.bus_v,
                      &s.battery_v, &s.battery_charge_a, &s.battery_percent, &s.heatsink_c, &pv_battery_a, &s.pv_v, &s.battery_v_scc, &s.battery_discharge_a};
  for (std::size_t i = 0; i < 16; ++i) if (!detail::number(f[i], *into[i])) return false;
  std::uint32_t bits = 0;
  if (!detail::bits(f[16], 8, bits)) return false;
  s.sbu_priority = bits & 0x80; s.config_changed = bits & 0x40; s.scc_updated = bits & 0x20; s.load_on = bits & 0x10;
  s.battery_steady = bits & 0x08; s.charging = bits & 0x04; s.scc_charging = bits & 0x02; s.ac_charging = bits & 0x01;
  if (f.size() >= 20 && detail::number(f[19], s.pv_w)) s.has_pv_w = true;
  else s.pv_w = (s.battery_v_scc > 0 ? s.battery_v_scc : s.battery_v) * pv_battery_a;
  s.pv_a = s.pv_v > 1.0 ? s.pv_w / s.pv_v : 0.0;   // the current of the panels: the power over their voltage
  s.pv_a_calculated = true;
  hold_limits(s);
  out = s;
  return true;
}

// The REVO arrangement of QPIGS: the same until the twelfth field, then the PV power in watts (not the current into the battery), the PV voltage, the charger's battery voltage and the
// energy made today in Wh (there is no discharge current in it). The status bits are read like the standard ones.
inline bool parse_qpigs_revo(const std::string& text, Status& out) {
  const std::vector<std::string> f = split_fields(text);
  if (f.size() < 17) return false;
  Status s;
  double* into[12] = {&s.grid_v, &s.grid_hz, &s.out_v, &s.out_hz, &s.out_va, &s.out_w, &s.load_percent, &s.bus_v, &s.battery_v, &s.battery_charge_a, &s.battery_percent, &s.heatsink_c};
  for (std::size_t i = 0; i < 12; ++i) if (!detail::number(f[i], *into[i])) return false;
  double energy = 0;
  if (!detail::number(f[12], s.pv_w) || !detail::number(f[13], s.pv_v) || !detail::number(f[14], s.battery_v_scc) || !detail::number(f[15], energy)) return false;
  std::uint32_t bits = 0;
  if (!detail::bits(f[16], 8, bits)) return false;
  s.sbu_priority = bits & 0x80; s.config_changed = bits & 0x40; s.scc_updated = bits & 0x20; s.load_on = bits & 0x10;
  s.battery_steady = bits & 0x08; s.charging = bits & 0x04; s.scc_charging = bits & 0x02; s.ac_charging = bits & 0x01;
  s.has_pv_w = true;
  s.pv_a = s.pv_v > 1.0 ? s.pv_w / s.pv_v : 0.0;
  s.pv_a_calculated = true;
  hold_limits(s);
  out = s;
  return true;
}

// The PI41 family (LV5048 and its relatives) answers QPIGS with the same fields as PI30 but gives the status bits another meaning:
// b6 charging from the mains, b5 charging from the panels, b1 load on, b0 configuration changed.
inline bool parse_qpigs_pi41(const std::string& text, Status& out) {
  Status s;
  if (!parse_qpigs(text, s)) return false;
  std::uint32_t bits = 0;
  if (!detail::bits(split_fields(text)[16], 8, bits)) return false;
  s.sbu_priority = false; s.scc_updated = false; s.battery_steady = false;
  s.ac_charging = bits & 0x40; s.scc_charging = bits & 0x20; s.load_on = bits & 0x02; s.config_changed = bits & 0x01;
  s.charging = s.ac_charging || s.scc_charging;
  out = s;
  return true;
}

// PI34 is a solar charge controller (MPPT), not an inverter: QPIGS says the panel voltage, the battery voltage, the charging current (and each of two outputs), the charging power,
// the temperature, a remote battery voltage and temperature, a reserved field and eight status bits (b6: the charger is working). The AC side of the message stays at zero.
inline bool parse_qpigs_pi34(const std::string& text, Status& out) {
  const std::vector<std::string> f = split_fields(text);
  if (f.size() < 11) return false;
  Status s;
  double charge = 0, temperature = 0;
  if (!detail::number(f[0], s.pv_v) || !detail::number(f[1], s.battery_v) || !detail::number(f[2], charge) || !detail::number(f[5], s.pv_w) || !detail::number(f[6], temperature)) return false;
  std::uint32_t bits = 0;
  if (!detail::bits(f[10], 8, bits)) return false;
  s.battery_charge_a = charge;
  s.heatsink_c = temperature;
  s.has_pv_w = true;
  s.pv_a = s.pv_v > 1.0 ? s.pv_w / s.pv_v : 0.0;
  s.scc_charging = bits & 0x40; s.charging = s.scc_charging; s.config_changed = bits & 0x80;
  s.pv_a_calculated = true;
  // a charge controller has no AC side and does not say its state of charge or its load: those numbers go as 0 and are named, never shown as measured
  s.not_reported = {"grid_v", "grid_hz", "out_v", "out_hz", "out_va", "out_w", "load_percent", "battery_percent"};
  hold_limits(s);
  out = s;
  return true;
}

// The QPIGS of the PI00 document (a hybrid inverter with up to three panel inputs): grid V, grid power (a sign digit, 0 positive, then the watts), grid Hz, grid current (same sign
// digit), output V, W, Hz, A, load %, the two bus voltages, the two battery voltages, capacity %, the power of three panel inputs, their voltages, the temperature and ten status
// digits (b7..b0, a0, a1). Its worked example carries one more number after the capacity (a battery current): it is taken when the reply has 23 fields instead of 22.
// PI16 (the "SUNNY" form of the same hybrids) sends the same arrangement, with dashes where a model has no such value and ten status characters whose first one is not a flag: both are
// read here, and `pi16` is set when the reply carries either mark (its first warning flag then means "the device has a fault").
inline bool parse_qpigs_pi00(const std::string& text, Status& out, bool* pi16 = nullptr) {
  const std::vector<std::string> f = split_fields(text);
  if (f.size() != 22 && f.size() != 23) return false;
  const std::size_t extra = f.size() - 22;
  const std::string& bits = f.back();
  if (bits.size() != 10) return false;
  const bool lettered = (bits[0] >= 'A' && bits[0] <= 'Z');
  bool dashes = lettered;
  if (!lettered && bits[0] != '0' && bits[0] != '1' && bits[0] != '-') return false;
  for (std::size_t i = 1; i < 10; ++i) {
    if (bits[i] != '0' && bits[i] != '1' && bits[i] != '2' && bits[i] != '-') return false;
    if (bits[i] == '-') dashes = true;
  }
  double v[23] = {};
  bool none[23] = {};
  for (std::size_t i = 0; i + 1 < f.size(); ++i) {
    if (f[i].find_first_not_of("-.") == std::string::npos) { dashes = true; none[i] = true; continue; }   // "---.-": this model has no such value
    if (!detail::number(f[i], v[i])) return false;
  }
  // The grid power and the grid current start with a sign digit (0 positive, 1 negative) before the number: read apart, so that the sign is not taken for a digit.
  const auto signed_field = [&](std::size_t i, double& value) {
    const std::string& text = f[i];
    if (none[i] || text.size() < 2 || (text[0] != '0' && text[0] != '1')) return false;
    double magnitude = 0;
    if (!detail::number(text.substr(1), magnitude)) return false;
    value = text[0] == '1' ? -magnitude : magnitude;
    return true;
  };
  Status s;
  s.grid_v = v[0]; s.grid_hz = v[2]; s.out_v = v[4]; s.out_w = v[5]; s.out_hz = v[6];
  s.out_va = v[4] * v[7];                                // the document gives the current, not the apparent power
  if (!none[7]) s.out_a = v[7];
  double grid_power = 0, grid_current = 0;
  if (signed_field(1, grid_power)) { s.has_grid_w = true; s.grid_w = grid_power; }   // positive while the inverter takes from the grid, as the document's sign digit says
  if (signed_field(3, grid_current)) s.grid_a = grid_current < 0 ? -grid_current : grid_current;
  s.load_percent = v[8]; s.bus_v = v[9]; s.battery_v = v[11]; s.battery_percent = v[13];
  const std::size_t pv = 14 + extra;
  std::size_t busiest = 0;
  for (std::size_t i = 1; i < 3; ++i) if (v[pv + i] > v[pv + busiest]) busiest = i;
  s.pv_w = v[pv] + v[pv + 1] + v[pv + 2]; s.has_pv_w = true;
  s.pv_v = v[pv + 3 + busiest];                          // the input that works harder is the one shown
  s.pv_a = s.pv_v > 1.0 ? s.pv_w / s.pv_v : 0.0;
  s.pv_a_calculated = true;
  for (std::size_t i = 0; i < 3; ++i) { s.input_w[i] = v[pv + i]; s.input_v[i] = v[pv + 3 + i]; }
  s.three_inputs = (v[pv + 1] > 0 || v[pv + 4] > 0 || v[pv + 2] > 0 || v[pv + 5] > 0);   // a unit with one input keeps a single field
  s.heatsink_c = v[pv + 6];
  // what this model marks with dashes is not reported: it goes as 0 and is named
  struct Named { std::size_t at; const char* name; };
  const Named named[] = {{0, "grid_v"}, {2, "grid_hz"}, {4, "out_v"}, {5, "out_w"}, {6, "out_hz"}, {8, "load_percent"}, {11, "battery_v"}, {13, "battery_percent"}, {pv + 6, "heatsink_c"}};
  for (const Named& n : named) if (none[n.at]) s.not_reported.push_back(n.name);
  if (none[4] || none[7]) s.not_reported.push_back("out_va");
  if (none[pv] && none[pv + 1] && none[pv + 2]) { s.not_reported.push_back("pv_w"); s.not_reported.push_back("pv_a"); }
  if (none[pv + 3] && none[pv + 4] && none[pv + 5]) s.not_reported.push_back("pv_v");
  // b3 load on; b2 b1: 00 nothing, 01 charging, 10 discharging; b0: 0 DC to AC, 1 AC to DC
  const bool charging = bits[5] == '0' && bits[6] == '1';
  s.load_on = bits[4] == '1';
  s.charging = charging;
  s.ac_charging = charging && bits[7] == '1';
  s.scc_charging = charging && s.pv_w > 0;
  if (extra != 0) {
    if (charging) s.battery_charge_a = v[14];
    else if (bits[5] == '1' && bits[6] == '0') s.battery_discharge_a = v[14];
  }
  hold_limits(s);
  out = s;
  if (pi16 != nullptr) *pi16 = dashes;
  return true;
}

// ---- QMOD: the mode ----------------------------------------------------------------------------------------------------------------

// The letter of the reply: P power on, S standby, L line, B battery, F fault, H power saving, D shutdown. The PIP-GK and MK documents add C (charging from the line) and Y
// (bypass), both told as line, and E (ECO), told as power saving. False for anything else.
inline bool parse_qmod(const std::string& text, char& mode) {
  if (text.size() != 1) return false;
  char c = text[0];
  if (c == 'C' || c == 'Y') c = 'L';
  else if (c == 'E') c = 'H';
  if (c != 'P' && c != 'S' && c != 'L' && c != 'B' && c != 'F' && c != 'H' && c != 'D') return false;
  mode = c;
  return true;
}
// PI00 and PI16 have two letters more: G grid (the line passes through: 'L') and T battery test ('B').
inline bool parse_qmod_pi00(const std::string& text, char& mode);
// The finer mode a QMOD letter says beyond `mode` (contract field `reported_mode`), or nullptr: Y bypass, C charging, E eco (the PIP-GK/MK document); T battery test (PI00 and PI16 only).
inline const char* reported_qmod(const std::string& text, bool pi00) {
  if (text == "Y") return "bypass";
  if (text == "C") return "charging";
  if (text == "E") return "eco";
  return pi00 && text == "T" ? "battery_test" : nullptr;
}
inline bool parse_qmod_pi00(const std::string& text, char& mode) {
  if (parse_qmod(text, mode)) return true;
  if (text == "G") { mode = 'L'; return true; }
  if (text == "T") { mode = 'B'; return true; }
  return false;
}

// ---- QPIGS2: the second PV input of an inverter that has two --------------------------------------------------------------------------
// "(03.1 327.3 01026 ": the current (A), the voltage (V) and the power (W) of the second input. An inverter with one input answers NAK.
struct Pv2 { double current_a = 0, voltage_v = 0, power_w = 0; };
inline bool parse_qpigs2(const std::string& text, Pv2& out) {
  const std::vector<std::string> f = split_fields(text);
  if (f.size() < 3) return false;
  Pv2 v;
  if (!detail::number(f[0], v.current_a) || !detail::number(f[1], v.voltage_v) || !detail::number(f[2], v.power_w)) return false;
  if (v.current_a < 0 || v.current_a > 500 || v.voltage_v < 0 || v.voltage_v > 1500 || v.power_w < 0 || v.power_w > 100000) return false;
  out = v;
  return true;
}

inline const char* mode_name(char mode) {
  switch (mode) { case 'P': return "power_on"; case 'S': return "standby"; case 'L': return "line"; case 'B': return "battery"; case 'F': return "fault"; case 'H': return "power_saving"; case 'D': return "shutdown"; }
  return "unknown";
}

// ---- QPGS<n>: one unit of a parallel system ---------------------------------------------------------------------------------------------------
// "(1 92931701100510 B 00 000.0 00.00 230.6 50.00 0275 0141 005 51.4 001 100 083.3 002 00574 00312 003 10100110 1 2 060 120 10 04 000": whether the unit is there (1), its serial
// number, its work mode, its fault code, the grid (V, Hz), the output (V, Hz, VA, W, load %), the battery (V, charging A, %), the PV voltage, the totals of the whole system
// (charging A, VA, W, load %), then status bits, the output mode and the charger settings, which are not used here. Firmware versions add fields at the end.
struct ParallelUnit {
  int number = 0;                  // the n of QPGSn
  std::string serial;
  char mode = 0;
  std::string fault;               // two digits, "00": none
  double grid_v = 0, grid_hz = 0, out_v = 0, out_hz = 0, out_va = 0, out_w = 0, load_percent = 0;
  double battery_v = 0, charging_a = 0, battery_percent = 0, pv_v = 0;
  double total_charging_a = 0, total_out_va = 0, total_out_w = 0, total_load_percent = 0;
};
// False when the text is not a whole answer, or when the unit is not there (the first field is 0).
inline bool parse_qpgs(const std::string& text, ParallelUnit& out) {
  const std::vector<std::string> f = split_fields(text);
  if (f.size() < 19 || f[0] != "1") return false;
  ParallelUnit u;
  u.serial = f[1];
  if (u.serial.empty() || u.serial.size() > 24 || f[2].size() != 1 || f[3].size() != 2 || !(f[3][0] >= '0' && f[3][0] <= '9') || !(f[3][1] >= '0' && f[3][1] <= '9')) return false;
  u.mode = f[2][0];
  u.fault = f[3];
  double* into[15] = {&u.grid_v, &u.grid_hz, &u.out_v, &u.out_hz, &u.out_va, &u.out_w, &u.load_percent, &u.battery_v, &u.charging_a, &u.battery_percent, &u.pv_v,
                      &u.total_charging_a, &u.total_out_va, &u.total_out_w, &u.total_load_percent};
  for (std::size_t i = 0; i < 15; ++i) if (!detail::number(f[4 + i], *into[i])) return false;
  const bool sane = u.grid_v <= 600 && u.out_v <= 600 && u.out_va <= 100000 && u.out_w <= 100000 && u.load_percent <= 200 && u.battery_v <= 1000 && u.battery_percent <= 100 && u.pv_v <= 1500 &&
                    u.charging_a <= 1000 && u.total_charging_a <= 10000 && u.total_out_va <= 1000000 && u.total_out_w <= 1000000 && u.total_load_percent <= 200 &&
                    u.grid_v >= 0 && u.out_v >= 0 && u.out_va >= 0 && u.out_w >= 0 && u.load_percent >= 0 && u.battery_v >= 0 && u.battery_percent >= 0 && u.pv_v >= 0 && u.charging_a >= 0 &&
                    u.total_charging_a >= 0 && u.total_out_va >= 0 && u.total_out_w >= 0 && u.total_load_percent >= 0;
  if (!sane) return false;
  out = u;
  return true;
}

// ---- QPIWS: warnings and faults ----------------------------------------------------------------------------------------------------

// The names of the flags by bit position (the first character of the reply is bit 0). "" marks a reserved bit. The names follow the public document.
inline const char* warning_name(std::size_t bit) {
  static const char* const kNames[36] = {
      "pv_loss", "inverter_fault", "bus_over", "bus_under", "bus_soft_fail", "line_fail", "opv_short", "inverter_voltage_low",
      "inverter_voltage_high", "over_temperature", "fan_locked", "battery_voltage_high", "battery_low", "", "battery_under_shutdown", "battery_derating",
      "overload", "eeprom_fault", "inverter_over_current", "inverter_soft_fail", "self_test_fail", "op_dc_voltage_over", "battery_open", "current_sensor_fail",
      "battery_short", "power_limit", "pv_voltage_high", "mppt_overload_fault", "mppt_overload_warning", "battery_too_low_to_charge", "", "battery_weak",
      "battery_weak", "battery_weak", "", "battery_equalisation"};
  return bit < 36 ? kNames[bit] : "";
}

// The active flags of a reply of 32 to 36 '0' and '1' (some models send fewer: the missing ones are off). Names that repeat (the three battery_weak bits) are given once.
// False when the text is not flags.
inline bool parse_qpiws(const std::string& text, std::vector<std::string>& active) {
  active.clear();
  if (text.empty() || text.size() > 64) return false;   // some firmwares add flags after the thirty-six the documents name: they are not read
  // the MAX, GK and MK documents put the two digits of a fault code among the flags (places 31 to 33): any digit is let through there and only a '1' counts as a flag
  for (std::size_t i = 0; i < text.size(); ++i) if (text[i] != '0' && text[i] != '1' && !(i >= 31 && i <= 33 && text[i] >= '2' && text[i] <= '9')) return false;
  for (std::size_t bit = 0; bit < text.size() && bit < 36; ++bit) {
    if (text[bit] != '1' || warning_name(bit)[0] == '\0') continue;
    const std::string name = warning_name(bit);
    bool seen = false;
    for (const std::string& known : active) if (known == name) seen = true;
    if (!seen) active.push_back(name);
  }
  return true;
}

// The flags of the PI00 document (up to 128 characters, a0 first; the names of the first 25 are given, the rest are not documented).
// PI16 writes '-' for a flag a model does not have, and its first flag is "the device has a fault".
inline bool parse_qpiws_pi00(const std::string& text, std::vector<std::string>& active, bool pi16 = false) {
  static const char* const kNames[25] = {
      "pv_fail", "auto_adjusting", "external_flash_fail", "pv_loss", "pv_low", "islanding", "initial_fail", "grid_voltage_high", "grid_voltage_low", "grid_frequency_high",
      "grid_frequency_low", "feeding_voltage_high", "power_from_grid", "grid_fault", "battery_under", "battery_low", "battery_open", "battery_discharge_low", "overload",
      "emergency_power_off", "pv1_loss", "pv2_loss", "over_temperature", "ground_loss", "fan_locked"};
  active.clear();
  if (text.empty() || text.size() > 128) return false;
  for (char c : text) if (c != '0' && c != '1' && c != '-') return false;
  for (std::size_t bit = 0; bit < text.size() && bit < 25; ++bit) if (text[bit] == '1') active.push_back(bit == 0 && pi16 ? "inverter_fault" : kNames[bit]);
  return true;
}

// ---- QPIRI: the ratings and settings -----------------------------------------------------------------------------------------------

struct Ratings {
  double grid_rating_v = 0, grid_rating_a = 0, out_rating_v = 0, out_rating_hz = 0, out_rating_a = 0, out_rating_va = 0, out_rating_w = 0;
  double battery_rating_v = 0, battery_recharge_v = 0, battery_under_v = 0, battery_bulk_v = 0, battery_float_v = 0;
  int battery_type = -1;                // 0 AGM, 1 flooded, 2 user
  double max_ac_charge_a = 0, max_charge_a = 0;
  int input_range = -1;                 // 0 appliance, 1 UPS
  int output_priority = -1;             // 0 utility first, 1 solar first, 2 SBU
  int charger_priority = -1;            // 0 utility first, 1 solar first, 2 solar and utility, 3 solar only
};

inline bool parse_qpiri(const std::string& text, Ratings& out) {
  const std::vector<std::string> f = split_fields(text);
  if (f.size() < 18) return false;
  Ratings r;
  double* into[12] = {&r.grid_rating_v, &r.grid_rating_a, &r.out_rating_v, &r.out_rating_hz, &r.out_rating_a, &r.out_rating_va, &r.out_rating_w,
                      &r.battery_rating_v, &r.battery_recharge_v, &r.battery_under_v, &r.battery_bulk_v, &r.battery_float_v};
  for (std::size_t i = 0; i < 12; ++i) if (!detail::number(f[i], *into[i])) return false;
  double v = 0;
  if (!detail::number(f[12], v)) return false;
  r.battery_type = static_cast<int>(v);
  if (!detail::number(f[13], r.max_ac_charge_a) || !detail::number(f[14], r.max_charge_a)) return false;
  if (!detail::number(f[15], v)) return false;
  r.input_range = static_cast<int>(v);
  if (!detail::number(f[16], v)) return false;
  r.output_priority = static_cast<int>(v);
  if (!detail::number(f[17], v)) return false;
  r.charger_priority = static_cast<int>(v);
  out = r;
  return true;
}

// ---- QID, QVFW, QET: the serial number, the firmware and the energy the panels have made in all -------------------------------------------

// QID answers the serial number: 8 to 20 digits (some units use letters too, and some mask all but the last digits with asterisks: "**********0024").
inline bool parse_qid(const std::string& text, std::string& serial) {
  if (text.size() < 8 || text.size() > 20) return false;
  bool real_character = false;
  for (const char c : text) {
    if (c == '*') continue;
    if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))) return false;
    real_character = true;
  }
  if (!real_character) return false;
  serial = text;
  return true;
}

// QVFW answers "VERFW:00041.54": the firmware is what follows the colon.
inline bool parse_qvfw(const std::string& text, std::string& firmware) {
  const std::size_t colon = text.find(':');
  if (colon == std::string::npos) return false;
  const std::string value = text.substr(colon + 1);
  if (value.empty() || value.size() > 24) return false;
  for (const char c : value) if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '-' || c == '_')) return false;
  firmware = value;
  return true;
}

// QMN answers the model name of the inverter, "VMIII-3000": 1 to 24 letters, digits, dashes, dots or underscores. The refusal "NAK" is not a name.
inline bool parse_qmn(const std::string& text, std::string& model) {
  if (text.empty() || text.size() > 24 || text == "NAK") return false;
  for (const char c : text) if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '-' || c == '_')) return false;
  model = text;
  return true;
}

// QET answers the energy the panels have made since the unit was new: up to 12 digits, in Wh (the protocol's own unit; not confirmed on a real inverter).
inline bool parse_qet(const std::string& text, double& watt_hours) {
  if (text.empty() || text.size() > 12) return false;
  double value = 0;
  for (const char c : text) { if (c < '0' || c > '9') return false; value = value * 10 + (c - '0'); }
  watt_hours = value;
  return true;
}

// ---- the energy counters, the flags, the defaults, the current lists and the battery as the inverter sees it (all questions that only read) --------------------------------
// The commands and the layouts are those of the public MIT-licensed catalogue of jblance/mpp-solar; none has been tried on a real inverter, and many units do not know all of them.

// What the energy counters are called in the message, in the order of Extended::energy_wh.
inline constexpr std::array<const char*, 7> kEnergyNames{"pv_today_wh", "pv_month_wh", "pv_year_wh", "load_today_wh", "load_month_wh", "load_year_wh", "load_total_wh"};

struct Bms {
  bool connected = false, force_charge = false, stop_discharge = false, stop_charge = false;
  int soc_percent = 0;
  double bulk_v = 0, float_v = 0, cutoff_v = 0, max_charge_a = 0, max_discharge_a = 0;
};

struct Extended {
  std::string day;                                  // the inverter's own date (QT), "20261128": the counters of the day, month and year are those of this date
  std::array<double, 7> energy_wh{-1, -1, -1, -1, -1, -1, -1};   // -1: not told
  std::string model_name;                           // QMN: the model name the inverter gives, "" until it has said it
  bool has_flags = false, has_defaults = false, has_bms = false;
  std::vector<const char*> on, off;                 // the flags that are switched on and off (QFLAG)
  Ratings defaults;                                 // QDI: only the members a default has
  std::vector<int> charge_options, ac_charge_options;   // QMCHGCR and QMUCHGCR: the currents the unit accepts, in amperes
  Bms bms;                                          // QBMS
};

// QT answers "20210726122606": the date is the first eight digits. A date that cannot be one is refused.
inline bool parse_qt(const std::string& text, std::string& day) {
  if (text.size() != 14) return false;
  for (const char c : text) if (c < '0' || c > '9') return false;
  const int year = std::stoi(text.substr(0, 4)), month = std::stoi(text.substr(4, 2)), date = std::stoi(text.substr(6, 2));
  if (year < 2000 || year > 2099 || month < 1 || month > 12 || date < 1) return false;
  static constexpr int kDaysOfMonth[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const bool leap = year % 4 == 0;   // 2000..2099: every fourth year, 2000 included
  if (date > kDaysOfMonth[month - 1] + (month == 2 && leap ? 1 : 0)) return false;
  day = text.substr(0, 8);
  return true;
}

// QFLAG answers "EakxyDbjuvz": the letters after E are on, those after D are off.
inline bool parse_qflag(const std::string& text, std::vector<const char*>& on, std::vector<const char*>& off) {
  if (text.size() < 2 || text.size() > 32 || text.front() != 'E' || text.find('D') == std::string::npos) return false;
  struct Flag { char letter; const char* name; };
  static constexpr Flag kFlags[] = {{'a', "buzzer"}, {'b', "overload_bypass"}, {'d', "feed_to_grid"}, {'j', "power_saving"}, {'k', "lcd_return_default"}, {'u', "overload_restart"},
                                    {'v', "temperature_restart"}, {'x', "lcd_backlight"}, {'y', "source_interrupt_alarm"}, {'z', "fault_record"}};
  std::vector<const char*> yes, no;
  bool enabled = true;
  std::uint32_t seen = 0;
  for (std::size_t i = 1; i < text.size(); ++i) {
    const char c = text[i];
    if (c == 'D') { enabled = false; continue; }
    if (c < 'a' || c > 'z') return false;
    if (seen & (1u << (c - 'a'))) return false;
    seen |= 1u << (c - 'a');
    for (const Flag& flag : kFlags) if (flag.letter == c) (enabled ? yes : no).push_back(flag.name);
  }
  on = yes;
  off = no;
  return true;
}

// QMCHGCR and QMUCHGCR answer a list of currents: "010 020 030 ...".
inline bool parse_current_list(const std::string& text, std::vector<int>& out) {
  const std::vector<std::string> f = split_fields(text);
  if (f.empty() || f.size() > 32) return false;
  std::vector<int> values;
  for (const std::string& field : f) {
    double v = 0;
    if (!detail::number(field, v) || v < 0 || v > 2000) return false;
    values.push_back(static_cast<int>(v));
  }
  out = values;
  return true;
}

// QDI answers the settings the unit leaves the factory with: output voltage and frequency, AC charge current, under, float, bulk and recharge voltages, charge current,
// input range, output priority, charger priority, battery type, and flags that QFLAG already tells.
inline bool parse_qdi(const std::string& text, Ratings& out) {
  const std::vector<std::string> f = split_fields(text);
  if (f.size() < 12) return false;
  double v[12];
  for (std::size_t i = 0; i < 12; ++i) if (!detail::number(f[i], v[i]) || v[i] < 0 || v[i] > 2000) return false;
  Ratings r;
  r.out_rating_v = v[0]; r.out_rating_hz = v[1]; r.max_ac_charge_a = v[2]; r.battery_under_v = v[3]; r.battery_float_v = v[4]; r.battery_bulk_v = v[5];
  r.battery_recharge_v = v[6]; r.max_charge_a = v[7];
  r.input_range = static_cast<int>(v[8]); r.output_priority = static_cast<int>(v[9]); r.charger_priority = static_cast<int>(v[10]); r.battery_type = static_cast<int>(v[11]);
  out = r;
  return true;
}

// QBMS answers what the inverter hears from its lithium battery: "0 100 0 0 1 532 532 450 0000 0030" (connected is 0, the voltages are tenths of a volt).
inline bool parse_qbms(const std::string& text, Bms& out) {
  const std::vector<std::string> f = split_fields(text);
  if (f.size() < 10) return false;
  double v[10];
  for (std::size_t i = 0; i < 10; ++i) if (!detail::number(f[i], v[i]) || v[i] < 0 || v[i] > 100000) return false;
  if (v[0] > 1 || v[1] > 100 || v[2] > 1 || v[3] > 1 || v[4] > 1) return false;
  Bms b;
  b.connected = v[0] == 0;
  b.soc_percent = static_cast<int>(v[1]);
  b.force_charge = v[2] == 1; b.stop_discharge = v[3] == 1; b.stop_charge = v[4] == 1;
  b.bulk_v = v[5] / 10.0; b.float_v = v[6] / 10.0; b.cutoff_v = v[7] / 10.0;
  b.max_charge_a = v[8]; b.max_discharge_a = v[9];
  out = b;
  return true;
}

// The names the ratings' numbers stand for (empty for a number that is not one of them).
inline const char* battery_type_name(int v) { return v == 0 ? "agm" : v == 1 ? "flooded" : v == 2 ? "user" : ""; }
inline const char* input_range_name(int v) { return v == 0 ? "appliance" : v == 1 ? "ups" : ""; }
inline const char* output_priority_name(int v) { return v == 0 ? "utility_first" : v == 1 ? "solar_first" : v == 2 ? "sbu" : ""; }
inline const char* charger_priority_name(int v) { return v == 0 ? "utility_first" : v == 1 ? "solar_first" : v == 2 ? "solar_and_utility" : v == 3 ? "solar_only" : ""; }

}  // namespace armor::solar::voltronic
