// ARMOR-NODE-SOLAR host tests - the decoding of the frames a battery on CAN sends towards an inverter in the Pylontech low-voltage layout (core/can_battery.hpp), frame by frame, with
// vectors made by hand from the layout (evidence: simulator; nothing has been read from a battery). Also: the node only listens (the gate lets nothing out while listening only or with
// the switch off) and the frames that are too short, extended or too old are not decoded.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>

#include "../core/can_battery.hpp"
#include "../core/can_transmit.hpp"
#include "../core/solar_config.hpp"

using namespace armor;
using namespace armor::solar;

static int failures = 0;
static int checks = 0;
#define CHECK(condition)                                                              \
  do {                                                                                \
    ++checks;                                                                         \
    if (!(condition)) {                                                               \
      ++failures;                                                                     \
      std::printf("FAIL line %d: %s\n", __LINE__, #condition);                        \
    }                                                                                 \
  } while (0)

static can::Frame frame(std::uint32_t id, std::initializer_list<int> bytes) {
  can::Frame f;
  f.id = id;
  for (const int b : bytes) f.data[f.length++] = static_cast<std::uint8_t>(b);
  return f;
}
static bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }
static bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

// The measures every module test starts from: 53.45 V, -10.0 A (discharging), 25.0 C.
static const can::Frame kMeasures = frame(0x356, {0xE1, 0x14, 0x9C, 0xFF, 0xFA, 0x00});

static void test_limits_0x351() {
  can::Battery b;
  pylontech::SystemSheet sheet;
  // 0x0214 = 532 -> 53.2 V; 0x01F4 = 500 -> 50.0 A; 0x03E8 = 1000 -> 100.0 A; 0x0190 = 400 -> 40.0 V (the discharge voltage, only when the frame has eight bytes)
  b.on_frame(frame(0x351, {0x14, 0x02, 0xF4, 0x01, 0xE8, 0x03, 0x90, 0x01}), 0);
  CHECK(b.system(100, sheet) && sheet.valid);
  CHECK(near(sheet.charge_voltage_v, 53.2) && near(sheet.charge_current_a, 50.0) && near(sheet.discharge_current_a, 100.0) && near(sheet.discharge_voltage_v, 40.0));
  // with six bytes there is no discharge voltage
  can::Battery six;
  six.on_frame(frame(0x351, {0x14, 0x02, 0xF4, 0x01, 0xE8, 0x03}), 0);
  CHECK(six.system(100, sheet) && near(sheet.charge_voltage_v, 53.2) && sheet.discharge_voltage_v == -1);
  // a negative limit (0xFFF6 = -10) is not a limit
  can::Battery negative;
  negative.on_frame(frame(0x351, {0x14, 0x02, 0xF6, 0xFF, 0xF6, 0xFF}), 0);
  CHECK(negative.system(100, sheet) && sheet.charge_current_a == -1 && sheet.discharge_current_a == -1 && near(sheet.charge_voltage_v, 53.2));
  // the limits go to the module too, once there are measures
  can::Battery module;
  module.on_frame(frame(0x351, {0x14, 0x02, 0xF4, 0x01, 0xE8, 0x03, 0x90, 0x01}), 0);
  module.on_frame(kMeasures, 0);
  pylontech::Module m;
  CHECK(module.module(100, m) && near(m.max_charge_a, 50.0) && near(m.max_discharge_a, 100.0));
}

static void test_state_of_charge_0x355() {
  can::Battery b;
  pylontech::Module m;
  b.on_frame(frame(0x355, {100, 0, 95, 0}), 0);
  CHECK(b.module(100, m) && m.soc_percent == 100 && m.health_percent == 95 && !m.has_voltage);   // a charge alone is a reading, with no measures
  can::Battery zero;
  zero.on_frame(frame(0x355, {0, 0, 0, 0}), 0);
  CHECK(zero.module(100, m) && m.soc_percent == 0 && m.health_percent == 0);
  can::Battery over;
  over.on_frame(frame(0x355, {101, 0, 101, 0}), 0);   // more than 100 % is not a state of charge
  CHECK(over.module(100, m) && m.soc_percent == -1 && m.health_percent == -1);
  can::Battery two;
  two.on_frame(frame(0x355, {50, 0}), 0);             // two bytes: the state of charge without the health
  CHECK(two.module(100, m) && m.soc_percent == 50 && m.health_percent == -1);
}

static void test_measures_0x356() {
  can::Battery b;
  pylontech::Module m;
  b.on_frame(kMeasures, 0);
  CHECK(b.module(100, m) && m.has_voltage && m.has_current && m.has_temperature);
  CHECK(near(m.voltage_v, 53.45) && near(m.current_a, -10.0) && near(m.temperature_c, 25.0) && m.base_state == "Dischg");
  // +10.0 A is charging, +0.6 A too, +0.5 A is idle, -20.0 C is a signed value
  can::Battery charging;
  charging.on_frame(frame(0x356, {0xE1, 0x14, 0x64, 0x00, 0x38, 0xFF}), 0);
  CHECK(charging.module(100, m) && near(m.current_a, 10.0) && near(m.temperature_c, -20.0) && m.base_state == "Charge");
  can::Battery edge;
  edge.on_frame(frame(0x356, {0xE1, 0x14, 0x06, 0x00, 0xFA, 0x00}), 0);
  CHECK(edge.module(100, m) && m.base_state == "Charge");
  edge.on_frame(frame(0x356, {0xE1, 0x14, 0x05, 0x00, 0xFA, 0x00}), 10);
  CHECK(edge.module(100, m) && m.base_state == "Idle");
}

static void test_protections_0x359() {
  can::Battery b;
  pylontech::Module m;
  pylontech::SystemSheet sheet;
  b.on_frame(kMeasures, 0);
  CHECK(b.module(100, m) && m.voltage_state.empty() && !m.protecting);   // nothing heard of the protections yet
  // byte 0: 0x84 = bit 2 (under voltage) and bit 7 (discharge over current); byte 1: 0x08 = bit 3 (system error); byte 4: two modules
  b.on_frame(frame(0x359, {0x84, 0x08, 0x00, 0x00, 2}), 1);
  CHECK(b.module(100, m) && m.voltage_state == "UV" && m.temperature_state == "Normal" && m.current_state == "OC" && m.system_alarm_state == "SysError" && m.protecting);
  CHECK(b.system(100, sheet) && sheet.modules_total == 2);
  // over voltage 0x02, over temperature 0x08, under temperature 0x10, charge over current 0x01 of byte 1
  b.on_frame(frame(0x359, {0x0A, 0x01, 0x00, 0x00, 3}), 2);
  CHECK(b.module(100, m) && m.voltage_state == "OV" && m.temperature_state == "OT" && m.current_state == "OC" && m.protecting && m.system_alarm_state.empty());
  b.on_frame(frame(0x359, {0x10, 0x00, 0x00, 0x00, 3}), 3);
  CHECK(b.module(100, m) && m.temperature_state == "UT" && m.current_state == "Normal");
  // warnings (bytes 2 and 3) are notices, not protections: high voltage 0x02, high temperature 0x08, high current 0x01 of byte 3
  b.on_frame(frame(0x359, {0x00, 0x00, 0x0A, 0x01, 4}), 4);
  CHECK(b.module(100, m) && m.voltage_state == "High" && m.temperature_state == "High" && m.current_state == "High" && !m.protecting);
  b.on_frame(frame(0x359, {0x00, 0x00, 0x04, 0x00, 4}), 5);
  CHECK(b.module(100, m) && m.voltage_state == "Low" && m.temperature_state == "Normal");
  // all quiet
  b.on_frame(frame(0x359, {0x00, 0x00, 0x00, 0x00, 4}), 6);
  CHECK(b.module(100, m) && m.voltage_state == "Normal" && m.temperature_state == "Normal" && m.current_state == "Normal" && !m.protecting && m.system_alarm_state.empty());
  // four bytes: the protections without the number of modules
  can::Battery four;
  four.on_frame(frame(0x359, {0x00, 0x00, 0x00, 0x00}), 0);
  CHECK(!four.system(100, sheet));
}

static void test_requests_0x35C() {
  pylontech::SystemSheet sheet;
  can::Battery b;
  b.on_frame(frame(0x35C, {0xC0}), 0);   // bit 7 charge allowed, bit 6 discharge allowed
  CHECK(b.system(100, sheet) && sheet.charge_allowed == 1 && sheet.discharge_allowed == 1 && sheet.force_charge == 0);
  can::Battery force;
  force.on_frame(frame(0x35C, {0x30}), 0);   // bits 5 and 4: charge now, and neither allowed
  CHECK(force.system(100, sheet) && sheet.charge_allowed == 0 && sheet.discharge_allowed == 0 && sheet.force_charge == 1);
  can::Battery one;
  one.on_frame(frame(0x35C, {0x10}), 0);     // bit 4 alone is also a request to charge
  CHECK(one.system(100, sheet) && sheet.force_charge == 1);
  can::Battery blocked;
  blocked.on_frame(frame(0x35C, {0x80}), 0);   // charge allowed, discharge not
  CHECK(blocked.system(100, sheet) && sheet.charge_allowed == 1 && sheet.discharge_allowed == 0);
  can::Battery silent;
  CHECK(!silent.system(100, sheet));
}

static void test_alarm_pairs_0x35A() {
  can::Battery b;
  pylontech::Module m;
  b.on_frame(kMeasures, 0);
  // the pair 1 of the alarms (over voltage) is bits 2 and 3 of byte 0, the pair 4 (under temperature) bits 0 and 1 of byte 1; a pair reading 01 is raised
  b.on_frame(frame(0x35A, {0x04, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}), 1);
  CHECK(b.module(100, m) && m.cell_flags.size() == 2 && m.cell_flags[0].word == "OverVolt" && m.cell_flags[1].word == "UnderTemp");
  CHECK(m.system_alarm_state == "Alarm" && m.protecting);
  // a pair that reads 10 is not raised
  can::Battery not_raised;
  not_raised.on_frame(kMeasures, 0);
  not_raised.on_frame(frame(0x35A, {0x08, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}), 1);
  CHECK(not_raised.module(100, m) && m.cell_flags.empty() && !m.protecting && m.system_alarm_state.empty());
  // a warning (bytes 4 to 7): the pair 2 (low voltage) is bits 4 and 5 of byte 4; it raises the alarm state but is not a protection
  can::Battery warning;
  warning.on_frame(kMeasures, 0);
  warning.on_frame(frame(0x35A, {0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00}), 1);
  CHECK(warning.module(100, m) && m.cell_flags.size() == 1 && m.cell_flags[0].word == "VoltLow" && m.system_alarm_state == "Alarm" && !m.protecting);
  // four bytes are enough, the warnings read as zero
  can::Battery four;
  four.on_frame(kMeasures, 0);
  four.on_frame(frame(0x35A, {0x04, 0x00, 0x00, 0x00}), 1);
  CHECK(four.module(100, m) && m.cell_flags.size() == 1 && m.cell_flags[0].word == "OverVolt");
}

static void test_cell_extremes_0x370_to_0x373() {
  pylontech::Module m;
  // 0x370: highest temperature 0x0131 = 305 -> 30.5 C, lowest 0x00C8 = 200 -> 20.0 C, highest cell 0x0D16 = 3350 mV, lowest cell 0x0CE4 = 3300 mV
  can::Battery b;
  b.on_frame(kMeasures, 0);
  b.on_frame(frame(0x370, {0x31, 0x01, 0xC8, 0x00, 0x16, 0x0D, 0xE4, 0x0C}), 1);
  CHECK(b.module(100, m) && near(m.cell_low_v, 3.3) && near(m.cell_high_v, 3.35) && near(m.temperature_low_c, 20.0) && near(m.temperature_high_c, 30.5) && m.has_temperature_range);
  CHECK(m.temperature_sensors.size() == 2 && m.temperature_sensors[0].label == "min" && m.temperature_sensors[1].label == "max");
  CHECK(std::fabs(m.temperature_sensors[0].c - 20.0f) < 1e-3f && std::fabs(m.temperature_sensors[1].c - 30.5f) < 1e-3f);
  // 0x371: the module of the highest (3) and of the lowest (1) temperature
  b.on_frame(frame(0x371, {0x03, 0x00, 0x01, 0x00}), 2);
  CHECK(b.module(100, m) && m.temperature_sensors.size() == 2 && m.temperature_sensors[0].label == "min M1" && m.temperature_sensors[1].label == "max M3");
  // 0x373: lowest cell 3300 mV, highest 3350 mV, lowest temperature 0x0125 = 293 K = 19.85 C, highest 0x012F = 303 K = 29.85 C
  can::Battery k;
  k.on_frame(kMeasures, 0);
  k.on_frame(frame(0x373, {0xE4, 0x0C, 0x16, 0x0D, 0x25, 0x01, 0x2F, 0x01}), 1);
  CHECK(k.module(100, m) && near(m.cell_low_v, 3.3) && near(m.cell_high_v, 3.35) && near(m.temperature_low_c, 19.85) && near(m.temperature_high_c, 29.85));
  // a range that cannot be one (the lowest above the highest, or a "cell" of 12 V: not this layout) is not taken
  can::Battery upside_down;
  upside_down.on_frame(kMeasures, 0);
  upside_down.on_frame(frame(0x373, {0x16, 0x0D, 0xE4, 0x0C, 0x25, 0x01, 0x2F, 0x01}), 1);
  CHECK(upside_down.module(100, m) && m.cell_low_v == 0 && m.cell_high_v == 0 && !m.has_temperature_range);
  can::Battery twelve_volts;
  twelve_volts.on_frame(kMeasures, 0);
  twelve_volts.on_frame(frame(0x373, {0xE4, 0x0C, 0xE0, 0x2E, 0x25, 0x01, 0x2F, 0x01}), 1);   // 0x2EE0 = 12000 mV
  CHECK(twelve_volts.module(100, m) && m.cell_high_v == 0);
  // 0x372: four modules online, one offline: five in all
  can::Battery online;
  pylontech::SystemSheet sheet;
  online.on_frame(frame(0x372, {4, 0, 0, 0, 0, 0, 1, 0}), 0);
  CHECK(online.system(100, sheet) && sheet.modules_present == 4 && sheet.modules_total == 5);
  can::Battery nobody;
  nobody.on_frame(frame(0x372, {0, 0, 0, 0, 0, 0, 0, 0}), 0);
  CHECK(!nobody.system(100, sheet));
  // 0x359 says how many modules there are: it keeps the total
  can::Battery both;
  both.on_frame(frame(0x359, {0x00, 0x00, 0x00, 0x00, 2}), 0);
  both.on_frame(frame(0x372, {4, 0, 0, 0, 0, 0, 1, 0}), 1);
  CHECK(both.system(100, sheet) && sheet.modules_total == 2 && sheet.modules_present == 4);
}

static void test_maker_0x35E() {
  pylontech::Module m;
  can::Battery b;
  b.on_frame(frame(0x355, {80, 0, 99, 0}), 0);
  b.on_frame(frame(0x35E, {'D', 'Y', 'N', 'E', 'S', 'S', ' ', ' '}), 1);
  CHECK(b.module(100, m) && m.manufacturer == "DYNESS" && !m.manufacturer_configured);
  can::Battery nul;
  nul.on_frame(frame(0x355, {80, 0, 99, 0}), 0);
  nul.on_frame(frame(0x35E, {'T', 'U', 'R', 'B', 'O', 0, 0, 0}), 1);   // bytes that are not text are left out
  CHECK(nul.module(100, m) && m.manufacturer == "TURBO");
  can::Battery empty;
  empty.on_frame(frame(0x355, {80, 0, 99, 0}), 0);
  empty.on_frame(frame(0x35E, {' ', ' ', 0, 0}), 1);
  CHECK(empty.module(100, m) && m.manufacturer.empty());
  can::Battery none;
  none.on_frame(frame(0x355, {80, 0, 99, 0}), 0);
  none.on_frame(frame(0x35E, {}), 1);
  CHECK(none.module(100, m) && m.manufacturer.empty());
}

static void test_what_is_not_decoded() {
  pylontech::Module m;
  pylontech::SystemSheet sheet;
  // an extended identifier that has the number of a decoded one is another thing
  can::Battery extended;
  can::Frame f = frame(0x355, {80, 0, 99, 0});
  f.extended = true;
  extended.on_frame(f, 0);
  CHECK(!extended.module(100, m) && !extended.system(100, sheet) && extended.frames() == 1);
  // every frame too short for its layout leaves the battery as it was
  struct Short { std::uint32_t id; std::vector<int> bytes; };
  const std::vector<Short> shorts = {{0x351, {1, 2, 3, 4, 5}}, {0x355, {80}}, {0x356, {1, 2, 3, 4, 5}}, {0x359, {1, 2, 3}}, {0x35C, {}}, {0x35A, {4, 0, 0}},
                          {0x370, {1, 2, 3, 4, 5, 6, 7}}, {0x371, {1, 0, 1}}, {0x372, {4, 0, 0, 0, 0, 0, 1}}, {0x373, {1, 2, 3, 4, 5, 6, 7}}};
  for (const Short& s : shorts) {
    can::Battery b;
    b.on_frame(kMeasures, 0);
    can::Frame cut;
    cut.id = s.id;
    for (const int byte : s.bytes) cut.data[cut.length++] = static_cast<std::uint8_t>(byte);
    b.on_frame(cut, 1);
    CHECK(b.frames() == 2);
    CHECK(b.module(100, m) && m.voltage_state.empty() && m.cell_flags.empty() && m.cell_low_v == 0 && m.soc_percent == -1 && m.max_charge_a == -1 && m.temperature_sensors.empty());
    CHECK(!b.system(100, sheet));
  }
  // a short 0x371 leaves the extremes without a module number
  can::Battery names;
  names.on_frame(kMeasures, 0);
  names.on_frame(frame(0x370, {0x31, 0x01, 0xC8, 0x00, 0x16, 0x0D, 0xE4, 0x0C}), 1);
  names.on_frame(frame(0x371, {3, 0, 1}), 2);
  CHECK(names.module(100, m) && m.temperature_sensors.size() == 2 && m.temperature_sensors[0].label == "min");
  // an identifier of another layout is only shown raw, never guessed
  can::Battery other;
  other.on_frame(frame(0x35F, {1, 2, 3, 4, 5, 6, 7, 8}), 0);
  other.on_frame(frame(0x3FF, {1}), 1);
  CHECK(!other.module(100, m) && !other.system(100, sheet) && other.frames() == 2 && has(other.raw_json(2), "\"id\":\"0x35F\"") && has(other.raw_json(2), "\"id\":\"0x3FF\""));
}

static void test_age_of_what_was_heard() {
  pylontech::Module m;
  pylontech::SystemSheet sheet;
  can::Battery b;
  b.on_frame(kMeasures, 0);
  b.on_frame(frame(0x35C, {0xC0}), 0);
  CHECK(b.module(can::kFreshMs - 1, m) && b.system(can::kFreshMs - 1, sheet) && b.heard_lately(can::kFreshMs - 1));
  CHECK(!b.module(can::kFreshMs, m) && !b.system(can::kFreshMs, sheet) && !b.heard_lately(can::kFreshMs));
  // a frame heard at 5 s keeps the battery alive until 15 s
  b.on_frame(kMeasures, 5000);
  CHECK(b.module(14999, m) && !b.module(15000, m));
}

static void test_raw_view_of_decoded_frames() {
  can::Battery b;
  b.on_frame(frame(0x351, {0x14, 0x02, 0xF4, 0x01, 0xE8, 0x03, 0x90, 0x01}), 1000);
  b.on_frame(frame(0x351, {0x14, 0x02, 0xF4, 0x01, 0xE8, 0x03, 0x90, 0x01}), 2000);
  const std::string raw = b.raw_json(2500);
  CHECK(has(raw, "\"frames_total\":2") && has(raw, "\"id\":\"0x351\"") && has(raw, "\"length\":8") && has(raw, "\"data\":\"1402F401E8039001\""));
  CHECK(has(raw, "\"count\":2") && has(raw, "\"age_ms\":500") && has(raw, "\"period_ms\":1000"));
}

static void test_the_node_only_listens() {
  // the settings of a node that has never been set: the bus is off, listening only, with no keepalive and no sending
  config::Settings s;
  CHECK(!s.can.enabled && s.can.listen_only && !s.can.keepalive && !s.can.transmit);
  // the gate made from those settings lets not one frame out, whatever it is
  can::TxGate gate;
  gate.configure(s.can.transmit, s.can.listen_only, static_cast<std::uint64_t>(s.can.transmit_min_ms));
  int on_the_bus = 0;
  const auto put = [&on_the_bus](const can::Frame&) { ++on_the_bus; return true; };
  CHECK(!gate.on());
  CHECK(gate.send(can::keepalive(), 1000, put) == can::TxVerdict::Off);
  for (std::uint32_t id = 0; id < 0x800; ++id) {
    can::Frame f;
    f.id = id;
    f.length = 8;
    CHECK(gate.send(f, 2000 + id, put) == can::TxVerdict::Off);
  }
  CHECK(on_the_bus == 0 && gate.sent() == 0);
  // the switch on but the bus listening only: still nothing
  can::TxGate listening;
  listening.configure(true, true, 1000);
  CHECK(!listening.on() && listening.send(can::keepalive(), 1000, put) == can::TxVerdict::ListenOnly && on_the_bus == 0);
  // the closed list has the keepalive and nothing else, and none of its identifiers is one a battery sends (the node never answers in the battery's own words)
  CHECK(can::kTxRuleCount == 1 && can::tx_rules()[0].id == can::kKeepaliveId && can::kKeepaliveId == 0x305);
  for (const std::uint32_t id : {can::kLimits, can::kCharge, can::kMeasures, can::kAlarms, can::kRequests, can::kMaker, can::kAlarmPairs, can::kExtremes, can::kExtremeModules, can::kModules, can::kCellRange})
    CHECK(id != can::tx_rules()[0].id);
  // with both switches on, only the keepalive leaves: a frame that looks like a battery's own is refused as not listed
  can::TxGate enabled_gate;
  enabled_gate.configure(true, false, 1000);
  CHECK(enabled_gate.on());
  CHECK(enabled_gate.send(frame(can::kLimits, {0x14, 0x02, 0xF4, 0x01, 0xE8, 0x03, 0x90, 0x01}), 5000, put) == can::TxVerdict::NotListed && on_the_bus == 0);
  CHECK(enabled_gate.send(frame(can::kRequests, {0xC0}), 5001, put) == can::TxVerdict::NotListed && on_the_bus == 0);
  CHECK(enabled_gate.send(can::keepalive(), 6000, put) == can::TxVerdict::Sent && on_the_bus == 1);
}

int main() {
  test_limits_0x351();
  test_state_of_charge_0x355();
  test_measures_0x356();
  test_protections_0x359();
  test_requests_0x35C();
  test_alarm_pairs_0x35A();
  test_cell_extremes_0x370_to_0x373();
  test_maker_0x35E();
  test_what_is_not_decoded();
  test_age_of_what_was_heard();
  test_raw_view_of_decoded_frames();
  test_the_node_only_listens();
  if (failures == 0) std::printf("CAN_DECODE=PASS %d checks\n", checks);
  return failures == 0 ? 0 : 1;
}
