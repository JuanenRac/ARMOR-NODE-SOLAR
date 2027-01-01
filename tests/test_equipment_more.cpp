// ARMOR-NODE-SOLAR host tests - what the further readings of the batteries and inverters tell (evidence: simulator). Every frame is built here from the layout the public documents
// describe; no equipment has been connected, except where a real console capture is named.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>

#include "../core/can_battery.hpp"
#include "../core/poller.hpp"
#include "ant_frames.hpp"
#include "pylontech_real.hpp"

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::printf("FAIL line %d: %s\n", __LINE__, #condition); ++failures; } } while (0)

using namespace armor;
using namespace armor::solar;
using Bytes = std::vector<std::uint8_t>;
namespace p = armor::solar::pylontech;

static bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }
static bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
static std::string word(unsigned v) { return p::hex(v, 4); }
static std::string byte_of(unsigned v) { return p::hex(v, 2); }
static bool flagged(const p::Module& m, const char* name) {
  for (const p::CellFlag& f : m.cell_flags) if (f.word == name) return true;
  return false;
}
static drivers::Rx give(drivers::Driver& d, const Bytes& frame, Bytes& next) {
  drivers::Rx last = drivers::Rx::kMore;
  for (const std::uint8_t b : frame) {
    const drivers::Rx r = d.feed(b, next);
    if (r != drivers::Rx::kMore) last = r;
  }
  return last;
}
static Bytes text_frame(unsigned version, unsigned address, const std::string& info) {
  const std::string f = p::build_frame(version, address, 0x46, 0x00, info);
  return Bytes(f.begin(), f.end());
}
static unsigned asked(const Bytes& request) {
  p::Frame f;
  return p::parse_frame(std::string(request.begin(), request.end()), f) ? f.cid2 : 0;
}
static unsigned address_of(const Bytes& request) {
  p::Frame f;
  return p::parse_frame(std::string(request.begin(), request.end()), f) ? f.address : 0xFF;
}

// ---- Daly ----------------------------------------------------------------------------------------------------------------------------

static Bytes daly_frame(std::uint8_t id, std::initializer_list<int> data) {
  Bytes out{0xA5, 0x01, id, 0x08};
  for (const int b : data) out.push_back(static_cast<std::uint8_t>(b));
  out.resize(12, 0);
  unsigned sum = 0;
  for (const std::uint8_t b : out) sum += b;
  out.push_back(static_cast<std::uint8_t>(sum));
  return out;
}

static void test_daly_names_and_temperatures() {
  drivers::DalyDriver d;
  Bytes request = d.begin(), next;
  CHECK(give(d, daly_frame(0x90, {0x02, 0x08, 0, 0, 0x75, 0x30, 0x02, 0xBC}), next) == drivers::Rx::kNext && next[2] == 0x93);
  CHECK(give(d, daly_frame(0x93, {1, 1, 1, 0, 0, 0, 0xC3, 0x50}), next) == drivers::Rx::kNext && next[2] == 0x94);
  CHECK(give(d, daly_frame(0x94, {0, 2, 0, 0}), next) == drivers::Rx::kNext && next[2] == 0x96);
  CHECK(give(d, daly_frame(0x96, {1, 65, 62}), next) == drivers::Rx::kNext && next[2] == 0x98);
  // byte 0 bit 1: cell over voltage (level two); byte 1 bit 0: charge temperature high (level one); byte 6 bit 2: short circuit
  CHECK(give(d, daly_frame(0x98, {0x02, 0x01, 0, 0, 0, 0, 0x04}), next) == drivers::Rx::kNext && next[2] == 0x91);
  CHECK(d.timeout(next) == drivers::Rx::kDone);
  const p::Module& m = d.out().modules.front();
  CHECK(m.system_alarm_state == "Alarm" && m.protecting && m.cell_flags.size() == 3);
  CHECK(flagged(m, "CellOverVolt") && flagged(m, "ShortCircuit") && flagged(m, "ChgTempHigh") && !flagged(m, "CellVoltHigh"));
  CHECK(m.temperature_sensors.size() == 2 && m.temperature_sensors[0].label == "T1" && m.temperature_sensors[1].label == "T2" && near(m.temperature_sensors[0].c, 25));
  // nothing set: nothing named
  int names = 0;
  const std::uint8_t quiet[7] = {};
  bms_faults::daly(quiet, [&](const char*) { ++names; }, [&](const char*) { ++names; });
  CHECK(names == 0);
  for (const bms_faults::DalyLevel& l : bms_faults::kDalyLevels) CHECK(std::string(l.warning).size() <= 16 && std::string(l.protection).size() <= 16);
  for (const bms_faults::DalySingle& s : bms_faults::kDalySingles) CHECK(std::string(s.name).size() <= 16);
}

// The 0x90 current sign is checked against the 0x93 state: a contradiction is said, agreement is not.
static void test_daly_current_sign_against_state() {
  const auto flags_for = [](int low_current, int state) {
    drivers::DalyDriver d;
    Bytes request = d.begin(), next;
    give(d, daly_frame(0x90, {0x02, 0x08, 0, 0, 0x75, low_current, 0x02, 0xBC}), next);   // 0x7530 = 30000 = 0 A, in 0.1 A
    give(d, daly_frame(0x93, {state, 1, 1, 0, 0, 0, 0xC3, 0x50}), next);
    give(d, daly_frame(0x94, {0, 0, 0, 0}), next);
    give(d, daly_frame(0x98, {0, 0, 0, 0, 0, 0, 0}), next);
    d.timeout(next);
    d.timeout(next);
    return d.out().modules.empty() ? false : flagged(d.out().modules.front(), "CurrentSignDiff");
  };
  CHECK(flags_for(0x30 + 100, 2));    // +10 A while the board says discharging
  CHECK(flags_for(0x30 - 40, 1));     // -4 A while it says charging
  CHECK(!flags_for(0x30 + 100, 1));   // +10 A charging
  CHECK(!flags_for(0x30 - 40, 2));    // -4 A discharging
  CHECK(!flags_for(0x30, 2));         // no current, nothing to judge
}

// ---- JBD and JK ------------------------------------------------------------------------------------------------------------------------

static Bytes jbd_frame(std::uint8_t command, const Bytes& data) {
  Bytes out{0xDD, command, 0x00, static_cast<std::uint8_t>(data.size())};
  unsigned sum = static_cast<unsigned>(data.size());
  for (const std::uint8_t b : data) { out.push_back(b); sum += b; }
  const std::uint16_t check = static_cast<std::uint16_t>(0x10000u - sum);
  out.push_back(static_cast<std::uint8_t>(check >> 8));
  out.push_back(static_cast<std::uint8_t>(check));
  out.push_back(0x77);
  return out;
}
static Bytes jbd_basic(unsigned date) {
  Bytes d(25, 0);
  d[0] = 0x14; d[1] = 0x50;   // 52.00 V
  d[10] = static_cast<std::uint8_t>(date >> 8); d[11] = static_cast<std::uint8_t>(date);
  d[19] = 80; d[20] = 3; d[21] = 16; d[22] = 1; d[23] = 0x0B; d[24] = 0xA5;
  return d;
}

static void test_jbd_date() {
  drivers::JbdDriver d;
  Bytes next;
  d.begin();
  CHECK(give(d, jbd_frame(0x03, jbd_basic((22u << 9) | (3u << 5) | 28u)), next) == drivers::Rx::kNext);
  CHECK(d.timeout(next) == drivers::Rx::kDone);
  CHECK(d.out().modules.front().manufacture_date == "2022-03-28");
  const std::string said = battery_json("n1", "battery", 1, d.out().modules);
  CHECK(has(said, "\"manufacture_date\":\"2022-03-28\""));
  d.begin();
  CHECK(give(d, jbd_frame(0x03, jbd_basic(0)), next) == drivers::Rx::kNext);
  d.timeout(next);
  CHECK(d.out().modules.front().manufacture_date.empty());
}

static void test_jk_identity() {
  Bytes data;
  const auto item = [&](std::uint8_t id, const Bytes& value) { data.push_back(id); data.insert(data.end(), value.begin(), value.end()); };
  const auto text = [](const std::string& t, std::size_t width) { Bytes out(t.begin(), t.end()); out.resize(width, 0); return out; };
  item(0x83, {0x14, 0x50});
  item(0x89, {0x00, 0x00, 0x04, 0xD2});
  item(0xB4, text("PACK 7", 8));
  item(0xBA, text("BT3072020120000200521001", 24));
  Bytes frame{0x4E, 0x57, 0, 0, 0, 0, 0, 0, 0x06, 0x00, 0x01};
  frame.insert(frame.end(), data.begin(), data.end());
  frame.insert(frame.end(), {0, 0, 0, 0, 0x68});
  const std::size_t whole = frame.size() + 4;
  frame[2] = static_cast<std::uint8_t>((whole - 2) >> 8);
  frame[3] = static_cast<std::uint8_t>(whole - 2);
  unsigned sum = 0;
  for (const std::uint8_t b : frame) sum += b;
  frame.insert(frame.end(), {0, 0, static_cast<std::uint8_t>(sum >> 8), static_cast<std::uint8_t>(sum)});
  drivers::JkDriver d;
  Bytes next;
  d.begin();
  CHECK(give(d, frame, next) == drivers::Rx::kDone);
  const p::Module& m = d.out().modules.front();
  CHECK(m.plate.specification == "PACK7" && m.plate.serial == "BT3072020120000200521001");
  CHECK(m.counters.size() == 1 && m.counters[0].first == "cycle_capacity_ah" && m.counters[0].second == 1234);
  const std::string said = battery_json("n1", "battery", 1, d.out().modules);
  CHECK(has(said, "\"serial\":\"BT3072020120000200521001\"") && has(said, "\"cycle_capacity_ah\":1234") && !has(said, "\"chip\""));
}

// ---- Seplos --------------------------------------------------------------------------------------------------------------------------

static std::string seplos_values() {
  return std::string("0001") + "02" + word(3300) + word(3310) + "06" + word(2981) + word(2981) + word(2981) + word(2981) + word(2991) + word(3001) + word(0xFD5C) + word(5280) + word(13390) + "0A" +
         word(17000) + word(790) + word(17000) + word(70) + word(1000) + word(5280);
}
static std::string seplos_alarms() {
  std::string events;
  for (int i = 0; i < 20; ++i) {
    unsigned v = 0;
    if (i == 1) v = 0x02;   // cell over voltage protection
    if (i == 6) v = 0x01;   // the discharge switch on, the charge switch off
    if (i == 7) v = 0x02;   // cell 2 is balancing
    events += byte_of(v);
  }
  return std::string("0000") + "02" + "00" + "02" + "06" + "000000000001" + "00" + "00" + "14" + events;
}

static void test_seplos_alarms_and_packs() {
  drivers::SeplosDriver d;
  d.set_bus({1, 2}, false);
  Bytes request = d.begin(), next;
  CHECK(asked(request) == 0x42 && address_of(request) == 1);
  CHECK(give(d, text_frame(0x20, 1, seplos_values()), next) == drivers::Rx::kNext && asked(next) == 0x44 && address_of(next) == 1);
  CHECK(give(d, text_frame(0x20, 1, seplos_alarms()), next) == drivers::Rx::kNext && asked(next) == 0x42 && address_of(next) == 2);
  CHECK(d.timeout(next) == drivers::Rx::kDone);   // the second pack is silent: the first one goes out
  CHECK(d.out().modules.size() == 1);
  const p::Module& m = d.out().modules.front();
  CHECK(flagged(m, "CellOverVolt") && flagged(m, "High") && flagged(m, "Low") && m.protecting && m.system_alarm_state == "Alarm");
  CHECK(m.discharge_mos == 1 && m.charge_mos == 0 && m.balancing == 1 && m.cells_balancing[0] == 1);
  CHECK(m.temperature_sensors.size() == 6 && m.temperature_sensors[4].label == "ENV" && m.temperature_sensors[5].label == "MOS" && m.temperature_sensors[5].state == "Low");
  p::Module untouched;
  CHECK(!drivers::SeplosDriver::decode_alarms("0000", untouched) && untouched.cell_flags.empty());
  // no pack answers: the cycle is lost
  d.begin();
  CHECK(d.timeout(next) == drivers::Rx::kNext);
  CHECK(d.timeout(next) == drivers::Rx::kBad);
  // with no addresses set, the pack at address 0
  drivers::SeplosDriver alone;
  alone.set_bus({}, false);
  CHECK(address_of(alone.begin()) == 0);
}

// ---- PACE ----------------------------------------------------------------------------------------------------------------------------

static std::string pace_values() {
  return std::string("0001") + "02" + word(3300) + word(3310) + "06" + word(2981) + word(2981) + word(2981) + word(2981) + word(3001) + word(2951) + word(0xFF1F) + word(52429) + word(4819) + "03" +
         word(10346) + word(140) + word(10000);
}
static std::string pace_status() {
  return std::string("0001") + "02" + "00" + "01" + "06" + "000000000000" + "00" + "00" + "00" + "40" + "00" + "06" + "00" + "04" + "0001" + "00" + "00";
}
static std::string hex_text(const std::string& t, std::size_t width) {
  std::string out;
  for (std::size_t i = 0; i < width; ++i) out += byte_of(i < t.size() ? static_cast<unsigned char>(t[i]) : 0x20u);
  return out;
}

static void test_pace() {
  drivers::PaceDriver d;
  d.set_bus({}, false);
  Bytes request = d.begin(), next;
  CHECK(request.front() == '~' && std::string(request.begin() + 1, request.begin() + 3) == "25" && asked(request) == 0x42 && address_of(request) == 1);
  CHECK(give(d, text_frame(0x25, 1, pace_values()), next) == drivers::Rx::kNext && asked(next) == 0x44);
  CHECK(give(d, text_frame(0x25, 1, pace_status()), next) == drivers::Rx::kNext && asked(next) == 0xC1);
  CHECK(give(d, text_frame(0x25, 1, hex_text("P16S100A-1.0", 20)), next) == drivers::Rx::kNext && asked(next) == 0xC2);
  CHECK(give(d, text_frame(0x25, 1, hex_text("SIMPACE0001", 20)), next) == drivers::Rx::kDone);
  const p::Module& m = d.out().modules.front();
  CHECK(near(m.current_a, -2.25) && near(m.voltage_v, 52.429) && near(m.capacity_ah, 48.19) && near(m.full_capacity_ah, 103.46) && m.cycles == 140 && m.soc_percent == 47 && m.health_percent == 100);
  CHECK(m.manufacturer == "PACE" && m.board_version == "P16S100A-1.0" && m.plate.serial == "SIMPACE0001");
  CHECK(flagged(m, "ShortCircuit") && flagged(m, "TempSensorError") && flagged(m, "Low") && m.protecting && m.charge_mos == 1 && m.discharge_mos == 1 && m.balancing == 1);
  CHECK(m.temperature_sensors.size() == 6 && m.temperature_sensors[4].label == "MOS" && m.temperature_sensors[5].label == "ENV");
  // the identity is kept and not asked again
  d.begin();
  CHECK(give(d, text_frame(0x25, 1, pace_values()), next) == drivers::Rx::kNext);
  CHECK(give(d, text_frame(0x25, 1, pace_status()), next) == drivers::Rx::kDone && d.out().modules.front().plate.serial == "SIMPACE0001");
  // only reading questions
  for (const unsigned command : drivers::PaceDriver::kReadOnly) CHECK(command == 0x42 || command == 0x44 || command == 0xC1 || command == 0xC2);
  d.begin();
  CHECK(d.timeout(next) == drivers::Rx::kBad);
}

// ---- the Pylontech system --------------------------------------------------------------------------------------------------------------

static std::string system_values() {
  std::string out = word(52100) + word(0xFF38) + byte_of(77) + word(100) + word(120) + byte_of(99) + byte_of(98) + word(3350) + word(0x0102) + word(3290) + word(0x0201);
  for (int i = 0; i < 3; ++i) out += word(2981) + word(3001) + word(0x0101) + word(2961) + word(0x0201);
  return out;
}

static void test_pylontech_system() {
  drivers::PylontechSystemDriver d;
  Bytes request = d.begin(), next;
  CHECK(asked(request) == 0x61 && address_of(request) == 0x12);
  CHECK(give(d, text_frame(0x20, 0x12, system_values()), next) == drivers::Rx::kNext && asked(next) == 0x62);
  CHECK(give(d, text_frame(0x20, 0x12, "80002000"), next) == drivers::Rx::kNext && asked(next) == 0x63);
  CHECK(give(d, text_frame(0x20, 0x12, word(53200) + word(47000) + word(250) + word(1000) + "C0"), next) == drivers::Rx::kDone);
  const p::Module& m = d.out().modules.front();
  CHECK(near(m.voltage_v, 52.1) && near(m.current_a, -2.0) && m.soc_percent == 77 && m.cycles == 120 && m.health_percent == 98);
  CHECK(near(m.cell_low_v, 3.29) && near(m.cell_high_v, 3.35) && flagged(m, "PackVoltHigh") && flagged(m, "CellOverVolt") && m.protecting);
  CHECK(d.out().system.valid && near(d.out().system.charge_voltage_v, 53.2) && near(d.out().system.charge_current_a, 25) && near(d.out().system.discharge_current_a, 100));
  CHECK(d.out().system.charge_allowed == 1 && d.out().system.discharge_allowed == 1 && d.out().system.force_charge == 0);
  // the extras may be missing
  d.begin();
  CHECK(give(d, text_frame(0x20, 0x12, system_values()), next) == drivers::Rx::kNext);
  CHECK(d.timeout(next) == drivers::Rx::kNext && d.timeout(next) == drivers::Rx::kDone && !d.out().system.valid);
  d.begin();
  CHECK(give(d, text_frame(0x20, 0x12, "0000"), next) == drivers::Rx::kBad);
  for (const unsigned command : drivers::PylontechSystemDriver::kReadOnly) CHECK(command >= 0x61 && command <= 0x63);
  CHECK(protocols::make_driver(config::Kind::kPylontech, "rs485-system") != nullptr && protocols::make_driver(config::Kind::kPace, "auto") != nullptr);
}

// ---- the console of a Pylontech: the charge of every cell and the battery's clock ------------------------------------------------------

static void test_console_extras() {
  std::vector<double> cells;
  p::BatExtras extras;
  CHECK(p::parse_bat(kRealBat, cells, nullptr, nullptr, nullptr, &extras) > 0);
  CHECK(extras.mah.size() == cells.size() && extras.mah.front() > 1000);
  CHECK(p::clock_text("25-03-09", "19:01:42") == "2025-03-09 19:01:42" && p::clock_text("2025-03-09", "19:01:42") == "2025-03-09 19:01:42");
  CHECK(p::clock_text("25-13-09", "19:01:42").empty() && p::clock_text("25-03-09", "29:01:42").empty() && p::clock_text("-", "-").empty() && p::clock_text("1999-03-09", "19:01:42").empty());
  std::vector<p::Module> modules;
  p::parse_pwr("1 49500 -1200 21000 20000 22000 3290 3310 Dischg Normal Normal Normal 80% 2025-03-09 19:01:42 Normal Normal\r\n", modules);
  CHECK(modules.size() == 1 && modules[0].battery_time == "2025-03-09 19:01:42");
  modules[0].cells_mah = {33424, 33400};
  const std::string said = battery_json("n1", "stack", 1, modules);
  CHECK(has(said, "\"battery_time\":\"2025-03-09 19:01:42\"") && has(said, "\"cells_capacity_mah\":[33424,33400]"));
}

// ---- PI18: which way the power goes at the grid --------------------------------------------------------------------------------------

static void test_pi18_direction() {
  const auto gs = [](const char* line) {
    return std::string("2300,500,2300,500,0500,0400,010,520,520,520,000,010,080,030,030,030,0500,0000,3000,0000,0,2,0,1,1,2,") + line + ",0";
  };
  for (const auto& c : {std::pair<const char*, const char*>{"0", "idle"}, {"1", "import"}, {"2", "export"}}) {
    voltronic::Status s;
    CHECK(voltronic::pi18::parse_gs(gs(c.first), s));
    const std::string said = inverter_json("n1", "inverter", 1, 'L', s, {});
    CHECK(has(said, (std::string("\"grid_direction\":\"") + c.second + "\"").c_str()) && !has(said, "\"grid_w\""));
  }
  voltronic::Status s;
  CHECK(voltronic::pi18::parse_gs(gs("7"), s) && s.grid_flow == -1);
}

// ---- CAN: the pairs of 0x35A and the extremes ----------------------------------------------------------------------------------------

static can::Frame frame(std::uint32_t id, std::initializer_list<int> bytes) {
  can::Frame f;
  f.id = id;
  for (const int b : bytes) f.data[f.length++] = static_cast<std::uint8_t>(b);
  return f;
}

static void test_can_extremes() {
  can::Battery battery;
  battery.on_frame(frame(0x356, {0x03, 0x14, 0x00, 0x00, 0xD7, 0x00}), 0);
  // 3.290 V and 3.350 V, 293 K and 298 K
  battery.on_frame(frame(0x373, {0xDA, 0x0C, 0x16, 0x0D, 0x25, 0x01, 0x2A, 0x01}), 0);
  battery.on_frame(frame(0x371, {3, 0, 1, 0, 2, 0, 4, 0}), 0);
  battery.on_frame(frame(0x372, {3, 0, 0, 0, 0, 0, 1, 0}), 0);
  // alarm pair 1 (high voltage) raised, pair 4 (low temperature) not; warning pair 12 (imbalance) raised
  battery.on_frame(frame(0x35A, {0x04, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01}), 0);
  p::Module m;
  CHECK(battery.module(100, m) && near(m.cell_low_v, 3.290) && near(m.cell_high_v, 3.350));
  CHECK(std::fabs(m.temperature_low_c - 19.85) < 1e-6 && std::fabs(m.temperature_high_c - 24.85) < 1e-6);
  CHECK(flagged(m, "OverVolt") && flagged(m, "ImbalanceWarn") && !flagged(m, "UnderTemp") && m.protecting);
  CHECK(m.temperature_sensors.size() == 2 && m.temperature_sensors[0].label == "min M1" && m.temperature_sensors[1].label == "max M3");
  p::SystemSheet system;
  CHECK(battery.system(100, system) && system.modules_present == 3 && system.modules_total == 4);
  // the other layout: highest and lowest temperature in tenths, then the cells in millivolts
  can::Battery other;
  other.on_frame(frame(0x356, {0x03, 0x14, 0x00, 0x00, 0xD7, 0x00}), 0);
  other.on_frame(frame(0x370, {0xFA, 0x00, 0xC8, 0x00, 0x16, 0x0D, 0xDA, 0x0C}), 0);
  CHECK(other.module(100, m) && near(m.cell_low_v, 3.290) && near(m.temperature_low_c, 20.0) && near(m.temperature_high_c, 25.0));
  // numbers that cannot be cells are not taken
  can::Battery junk;
  junk.on_frame(frame(0x356, {0x03, 0x14, 0x00, 0x00, 0xD7, 0x00}), 0);
  junk.on_frame(frame(0x373, {'B', 'a', 'n', 'k', ' ', '1', ' ', ' '}), 0);
  CHECK(junk.module(100, m) && m.cell_high_v == 0);
}

// ---- the owner's own labels, and the ANT-BMS that says what it is ----------------------------------------------------------------------

static void test_labels() {
  Poller poller(config::Kind::kJbd, "n1", "battery", 10, 0, "auto", 0);
  poller.set_label("Turbo Energy", "TE 2.4");
  const config::CellLimits lto{1800, 2000, 2700, 2800, 50, 100, 0, 50};
  poller.set_chemistry("lto", 48, lto);
  std::string topic, payload;
  for (std::uint64_t now = 0; now < 30000 && payload.empty(); now += 10) {
    const Bytes out = poller.next_tx(now);
    if (out.size() == 7 && out[2] == 0x03) { const Bytes f = jbd_frame(0x03, jbd_basic(0)); poller.on_rx(f.data(), f.size(), now); }
    else if (out.size() == 7 && out[2] == 0x04) { const Bytes f = jbd_frame(0x04, {0x0C, 0xE4, 0x0C, 0xEE}); poller.on_rx(f.data(), f.size(), now); }
    else if (out.size() == 7) { const Bytes f = jbd_frame(0x05, {'V', '1'}); poller.on_rx(f.data(), f.size(), now); }
    poller.take_message(1700000000000ULL + now, topic, payload);
  }
  CHECK(has(payload, "\"manufacturer\":\"Turbo Energy\",\"manufacturer_source\":\"configured\"") && has(payload, "\"model\":\"TE 2.4\"") && !has(payload, "\"deduced\""));
  CHECK(has(payload, "\"chemistry\":\"lto\",\"nominal_v\":48,\"cell_limits\":{\"low_alarm_v\":1.8"));
  // the usual chemistry with nothing set says nothing: the message of a node with default settings is what it always was
  const BatteryChemistry usual{"lfp", 0, 2800, 3000, 3550, 3650};
  CHECK(!has(battery_json("n1", "battery", 1, {}, 0, nullptr, 0, &usual), "chemistry"));
}

static void test_ant_identity() {
  Poller poller(config::Kind::kAnt, "n1", "battery", 5, 0, "auto", 0);
  poller.set_identity(true);
  Bytes info{0x7E, 0xA1, 0x12, 0x6C, 0x02, 0x20};
  for (const char* part : {"24BHUB00-24100A", "24BHUB00-10"}) {
    const std::string t = part;
    for (std::size_t i = 0; i < 16; ++i) info.push_back(i < t.size() ? static_cast<std::uint8_t>(t[i]) : 0);
  }
  info.insert(info.end(), {0, 0, 0xAA, 0x55});
  std::string topic, payload;
  bool asked_info = false;
  for (std::uint64_t now = 0; now < 30000 && payload.empty(); now += 10) {
    const Bytes out = poller.next_tx(now);
    if (out.size() >= 10 && out[2] == 0x02 && out[3] == 0x6C && out[4] == 0x02) { asked_info = true; poller.on_rx(info.data(), info.size(), now); }
    else if (out.size() >= 10 && out[0] == 0x7E && out[2] == 0x01) poller.on_rx(kNew16S.data(), kNew16S.size(), now);
    poller.take_message(1700000000000ULL + now, topic, payload);
  }
  CHECK(asked_info && has(payload, "\"model\":\"24BHUB00-24100A\"") && has(payload, "\"soft_version\":\"24BHUB00-10\""));
}

// A driver that overrides only what every driver must: the optional hooks of the base keep their defaults (no layout guard, nothing unsupported, nothing extended, no bus).
namespace {
class BareDriver : public drivers::Driver {
 public:
  bool inverter() const override { return false; }
  Bytes begin() override { return {}; }
  drivers::Rx feed(std::uint8_t, Bytes&) override { return drivers::Rx::kMore; }
  drivers::Rx timeout(Bytes&) override { return bad("timeout"); }
};
}  // namespace

static void test_driver_defaults() {
  BareDriver d;
  d.set_layout_guard(true);
  CHECK(!d.layout_unsupported());
  d.set_extended(true);
  d.set_bus({1, 2, 3}, true);
  CHECK(d.begin().empty() && !d.inverter());
  Bytes next;
  CHECK(d.feed(0x55, next) == drivers::Rx::kMore);
  CHECK(d.timeout(next) == drivers::Rx::kBad);
  CHECK(std::string(d.error()) == "timeout");
}

int main() {
  test_driver_defaults();
  test_daly_names_and_temperatures();
  test_daly_current_sign_against_state();
  test_jbd_date();
  test_jk_identity();
  test_seplos_alarms_and_packs();
  test_pace();
  test_pylontech_system();
  test_console_extras();
  test_pi18_direction();
  test_can_extremes();
  test_labels();
  test_ant_identity();
  if (failures == 0) { std::printf("equipment_more: all checks passed\n"); return 0; }
  std::printf("equipment_more: %d checks failed\n", failures);
  return 1;
}
