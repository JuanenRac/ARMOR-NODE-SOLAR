// ARMOR-NODE-SOLAR - host tests: a Pylontech-style RS485 bus asked by address, the alarms and serial numbers of every module, the system parameters, the permissions of 0x92,
// and the profile of a Dyness B4850 / Turbo Energy that only knows 0x42 and 0x47.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
// The batteries here are made up from the layouts of the public "RS485 protocol low voltage" V3.3 document. Nothing here has run on a real battery or a real line.
#include <cstdio>
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "../core/driver_pylontech_rs485.hpp"
#include "../core/solar_json.hpp"

static int failures = 0;
static int checks = 0;
#define CHECK(condition)                                                              \
  do {                                                                                \
    ++checks;                                                                         \
    if (!(condition)) {                                                               \
      ++failures;                                                                     \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #condition);                \
    }                                                                                 \
  } while (0)

namespace p = armor::solar::pylontech;
namespace d = armor::solar::drivers;
using d::Rx;

static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// One made-up battery: its cells, its sensors (tenths of a degree), its alarms and its serial number.
struct Battery {
  std::vector<int> cells_mv = std::vector<int>(15, 3300);
  std::vector<int> temps_dc = {250, 240, 241, 242, 243};
  int current_da = -12, voltage_mv = 49500, remaining_mah = 40000, total_mah = 50000, cycles = 12;
  std::vector<int> cell_alarms, temp_alarms;   // 0x44: empty = all normal
  int status1 = 0;
  std::string serial = "PPTAP0123456789A";
};

static std::string hex(unsigned v, int digits) { return p::hex(v, digits); }
static std::string module_info(const Battery& b) {
  std::string s = hex(static_cast<unsigned>(b.cells_mv.size()), 2);
  for (const int mv : b.cells_mv) s += hex(static_cast<unsigned>(mv), 4);
  s += hex(static_cast<unsigned>(b.temps_dc.size()), 2);
  for (const int dc : b.temps_dc) s += hex(static_cast<unsigned>(dc + 2731), 4);
  s += hex(static_cast<unsigned>(b.current_da) & 0xFFFF, 4) + hex(static_cast<unsigned>(b.voltage_mv), 4) + hex(static_cast<unsigned>(b.remaining_mah), 4) + "02" +
       hex(static_cast<unsigned>(b.total_mah), 4) + hex(static_cast<unsigned>(b.cycles), 4);
  return s;
}
static std::string alarm_info(const Battery& b, unsigned asked) {
  std::string s = "00" + hex(asked, 2) + hex(static_cast<unsigned>(b.cells_mv.size()), 2);
  for (std::size_t i = 0; i < b.cells_mv.size(); ++i) s += hex(i < b.cell_alarms.size() ? static_cast<unsigned>(b.cell_alarms[i]) : 0, 2);
  s += hex(static_cast<unsigned>(b.temps_dc.size()), 2);
  for (std::size_t i = 0; i < b.temps_dc.size(); ++i) s += hex(i < b.temp_alarms.size() ? static_cast<unsigned>(b.temp_alarms[i]) : 0, 2);
  return s + "000000" + hex(static_cast<unsigned>(b.status1), 2) + "00000000";
}
static std::string serial_info(const Battery& b, unsigned asked) {
  std::string s = hex(asked, 2);
  for (std::size_t i = 0; i < 16; ++i) s += hex(i < b.serial.size() ? static_cast<unsigned char>(b.serial[i]) : ' ', 2);
  return s;
}
// 0x47: cell high/low/under, charge high/low temperature, charge current, module high/low/under, discharge high/low temperature, discharge current
static std::string parameters_info() {
  const auto t = [](int dc) { return hex(static_cast<unsigned>(dc + 2731), 4); };
  return "00" + hex(3650, 4) + hex(3000, 4) + hex(2800, 4) + t(500) + t(0) + hex(500, 4) + hex(54000, 4) + hex(46000, 4) + hex(44000, 4) + t(550) + t(-100) + hex(static_cast<unsigned>(-1000) & 0xFFFF, 4);
}

// The line: who sits at which address, and what each one answers. `whole`: one master answers for a stack of batteries (its own and the others').
struct Bus {
  std::map<unsigned, std::vector<Battery>> at;   // address -> the batteries that answer there (several for a master)
  bool knows_more = true;                         // false: a battery that only knows 0x42 and 0x47 (refuses the rest with a return code)
  bool parameters_silent = false;
  std::vector<p::Frame> asked;
  std::string answer(const std::vector<std::uint8_t>& request) {
    p::Frame f;
    const std::string text(request.begin(), request.end());
    if (!p::parse_frame(text, f)) return "";
    asked.push_back(f);
    const auto found = at.find(f.address);
    if (found == at.end() || found->second.empty()) return "";
    const std::vector<Battery>& here = found->second;
    const auto reply = [&](const std::string& info, unsigned code = 0) { return p::build_frame(0x20, f.address, 0x46, code, info); };
    if (f.cid2 == 0x42) {
      if (f.info == "FF") {
        std::string info = "00" + hex(static_cast<unsigned>(here.size()), 2);
        for (const Battery& b : here) info += module_info(b);
        return reply(info);
      }
      return reply("00" + f.info + module_info(here.front()));
    }
    if (f.cid2 == 0x47) return parameters_silent ? "" : reply(parameters_info());
    if (!knows_more) return reply("", 0x04);   // "command not supported"
    unsigned asked_address = 0;
    for (char c : f.info.substr(0, 2)) asked_address = asked_address * 16 + static_cast<unsigned>(c <= '9' ? c - '0' : c - 'A' + 10);
    const std::size_t index = here.size() > 1 ? asked_address - f.address : 0;
    if (index >= here.size()) return reply("", 0x02);
    if (f.cid2 == 0x92) return reply(f.info.substr(0, 2) + hex(56000, 4) + hex(46000, 4) + hex(500, 4) + hex(static_cast<unsigned>(-500) & 0xFFFF, 4) + "40");   // discharge only
    if (f.cid2 == 0x44) return reply(alarm_info(here[index], asked_address));
    if (f.cid2 == 0x93) return reply(serial_info(here[index], asked_address));
    if (f.cid2 == 0x51) return reply(hex('U', 2) + hex('S', 2) + hex('2', 2) + hex('0', 2) + hex('0', 2) + hex('0', 2) + "20202020" "0102" + std::string(40, '0'));
    return "";
  }
};

// One cycle of the driver on the bus: every request answered (or let time out). Returns how the cycle ended.
static Rx cycle(d::PylontechRs485Driver& driver, Bus& bus) {
  std::vector<std::uint8_t> request = driver.begin();
  for (int guard = 0; guard < 200; ++guard) {
    const std::string reply = bus.answer(request);
    std::vector<std::uint8_t> next;
    Rx rx = Rx::kMore;
    if (reply.empty()) rx = driver.timeout(next);
    else for (const char c : reply) { rx = driver.feed(static_cast<std::uint8_t>(c), next); if (rx != Rx::kMore) break; }
    if (rx == Rx::kNext) { request = next; continue; }
    return rx;
  }
  return Rx::kBad;
}
static std::vector<unsigned> commands_of(const Bus& bus) {
  std::vector<unsigned> out;
  for (const p::Frame& f : bus.asked) out.push_back(f.cid2);
  return out;
}

static void test_one_battery_per_address() {
  d::PylontechRs485Driver driver;
  driver.set_bus({1, 3, 16}, false);
  Bus bus;
  Battery a, b, c;
  b.voltage_mv = 49000;
  c.voltage_mv = 50100;
  bus.at[1] = {a};
  bus.at[3] = {b};
  bus.at[16] = {c};
  CHECK(cycle(driver, bus) == Rx::kDone);
  CHECK(bus.asked.size() == 4);
  if (bus.asked.size() == 4) {
    CHECK(bus.asked[0].address == 1 && bus.asked[0].cid2 == 0x42 && bus.asked[0].info == "01");
    CHECK(bus.asked[1].address == 3 && bus.asked[1].info == "03");
    CHECK(bus.asked[2].address == 16 && bus.asked[2].info == "10");
    CHECK(bus.asked[3].address == 1 && bus.asked[3].cid2 == 0x92);   // the charge limits of the first one
  }
  const std::vector<p::Module>& m = driver.out().modules;
  CHECK(m.size() == 3 && m[0].number == 1 && m[2].number == 3 && m[1].voltage_v == 49.0 && m[2].voltage_v == 50.1);
  // the permissions of 0x92 go in the stack's sheet
  CHECK(driver.out().system.valid && driver.out().system.charge_allowed == 0 && driver.out().system.discharge_allowed == 1 && driver.out().system.force_charge == 0);
  const std::string json = armor::solar::battery_json("n1", "bus", 1000, m, 0, &driver.out().system);
  CHECK(has(json, "\"charge_allowed\":false") && has(json, "\"discharge_allowed\":true"));
}

static void test_a_missing_address_and_a_stranger() {
  d::PylontechRs485Driver driver;
  driver.set_bus({2, 5}, false);
  Bus bus;
  bus.at[2] = {Battery{}};   // nobody at 5
  CHECK(cycle(driver, bus) == Rx::kDone && driver.out().modules.size() == 1);
  // an answer from an address that was not asked is not taken for the one that was
  d::PylontechRs485Driver one;
  one.set_bus({3}, false);
  std::vector<std::uint8_t> request = one.begin();
  p::Frame asked;
  CHECK(p::parse_frame(std::string(request.begin(), request.end()), asked) && asked.address == 3 && asked.info == "FF");
  const std::string stranger = p::build_frame(0x20, 4, 0x46, 0, "0001" + module_info(Battery{}));
  std::vector<std::uint8_t> next;
  Rx rx = Rx::kMore;
  for (const char c : stranger) rx = one.feed(static_cast<std::uint8_t>(c), next);
  CHECK(rx == Rx::kMore);
  // none of several answers: the reading fails, as one silent master does
  d::PylontechRs485Driver none;
  none.set_bus({7, 8}, false);
  Bus empty;
  CHECK(cycle(none, empty) == Rx::kBad && std::string(none.error()) == "timeout");
}

static void test_alarms_and_serials_of_every_module() {
  d::PylontechRs485Driver driver;
  driver.set_extended(true);
  Bus bus;
  Battery first, second, third;
  second.cell_alarms = {0, 0, 0, 2};          // cell 4 above its limit
  second.temp_alarms = {0, 2};                // the second sensor above its limit
  second.serial = "PPTBH0222222222B";
  third.serial = "PPTBH0333333333C";
  third.status1 = 0x01;                       // an over-voltage protection
  bus.at[2] = {first, second, third};
  CHECK(cycle(driver, bus) == Rx::kDone);
  const std::vector<unsigned> asked = commands_of(bus);
  // values, limits, parameters, maker, then serial and alarms of each of the three modules (asked as 02, 03 and 04)
  CHECK(asked == (std::vector<unsigned>{0x42, 0x92, 0x47, 0x51, 0x93, 0x44, 0x93, 0x44, 0x93, 0x44}));
  if (bus.asked.size() == 10) CHECK(bus.asked[6].info.substr(0, 2) == "03" && bus.asked[8].info.substr(0, 2) == "04" && bus.asked[8].address == 2);
  const std::vector<p::Module>& m = driver.out().modules;
  CHECK(m.size() == 3);
  if (m.size() == 3) {
    CHECK(m[0].cell_flags.empty() && m[1].cell_flags.size() == 1 && m[1].cell_flags[0].cell == 3 && m[1].cell_flags[0].word == "High");
    CHECK(m[1].temperature_sensors.size() == 5 && m[1].temperature_sensors[0].kind == std::string("bms") && m[1].temperature_sensors[1].state == "High" && m[1].temperature_sensors[0].state.empty());
    CHECK(m[1].cell_voltage_state == "High" && m[2].voltage_state == "OV" && m[2].protecting && !m[0].protecting);
    CHECK(m[0].plate.serial == "PPTAP0123456789A" && m[1].plate.serial == "PPTBH0222222222B" && m[2].plate.serial == "PPTBH0333333333C");
  }
  const std::string json = armor::solar::battery_json("n1", "stack", 1000, m, 0, &driver.out().system);
  CHECK(has(json, "PPTBH0333333333C") && has(json, "\"column\":\"voltage\",\"word\":\"High\",\"cell\":3") && has(json, "\"label\":\"T2\""));
  // the next cycle asks the alarms again, not the identity (asked every so many cycles), and the serial numbers stay
  bus.asked.clear();
  CHECK(cycle(driver, bus) == Rx::kDone);
  CHECK(commands_of(bus) == (std::vector<unsigned>{0x42, 0x92, 0x44, 0x44, 0x44}));
  CHECK(driver.out().modules.size() == 3 && driver.out().modules[2].plate.serial == "PPTBH0333333333C");
}

// A question that was answered is never given up, and the misses of one battery are its own.
static void test_alarms_come_back_after_a_bad_patch() {
  d::PylontechRs485Driver driver;
  driver.set_extended(true);
  driver.set_bus({1, 3}, false);
  Bus bus;
  Battery a, b;
  bus.at[1] = {a};
  bus.at[3] = {b};
  CHECK(cycle(driver, bus) == Rx::kDone);
  bus.knows_more = false;
  for (int i = 0; i < 3; ++i) CHECK(cycle(driver, bus) == Rx::kDone);
  bus.knows_more = true;
  bus.at[3][0].cell_alarms = {0, 2};
  bus.asked.clear();
  CHECK(cycle(driver, bus) == Rx::kDone);
  const std::vector<unsigned> commands = commands_of(bus);
  CHECK(std::count(commands.begin(), commands.end(), 0x44u) == 2);
  CHECK(driver.out().modules.size() == 2 && driver.out().modules[1].cell_voltage_state == "High");
}

static void test_dyness_profile() {
  d::PylontechRs485Driver driver;
  driver.set_extended(true);
  driver.set_bus({1}, true);
  Bus bus;
  bus.knows_more = false;
  Battery pack;
  pack.cells_mv = std::vector<int>(15, 3330);
  bus.at[1] = {pack};
  CHECK(cycle(driver, bus) == Rx::kDone);
  CHECK(commands_of(bus) == (std::vector<unsigned>{0x42, 0x47}));   // nothing else is asked, so nothing is missed
  const p::SystemSheet& s = driver.out().system;
  CHECK(s.valid && s.charge_voltage_v == 54.0 && s.discharge_voltage_v == 46.0 && s.charge_current_a == 50.0 && s.discharge_current_a == 100.0);
  CHECK(driver.out().modules.size() == 1 && driver.out().modules[0].max_charge_a == 50.0);
  // without its parameters the values still go; the next cycles keep the parameters of the last answer
  bus.asked.clear();
  bus.parameters_silent = true;
  CHECK(cycle(driver, bus) == Rx::kDone && driver.out().modules.size() == 1);
  CHECK(commands_of(bus) == (std::vector<unsigned>{0x42}) && driver.out().system.charge_voltage_v == 54.0);
  // the full profile against the same battery: what it refuses is given up after two cycles
  d::PylontechRs485Driver full;
  full.set_extended(true);
  full.set_bus({1}, false);
  Bus refusing;
  refusing.knows_more = false;
  refusing.at[1] = {pack};
  for (int i = 0; i < 3; ++i) CHECK(cycle(full, refusing) == Rx::kDone);
  refusing.asked.clear();
  CHECK(cycle(full, refusing) == Rx::kDone && commands_of(refusing) == (std::vector<unsigned>{0x42, 0x92}));
}

// SIMULATED capture of a Dyness B4850 / Turbo Energy answering 0x42 and 0x47 only (the frames are made up from the V3.3 layout, with the figures of the Battery above; no real unit
// was read): follows every field to the message the node publishes, for a pack of 15 and for one of 16 cells, and says which fields such a battery never gives.
static void test_dyness_message() {
  for (const std::size_t cells : {std::size_t{15}, std::size_t{16}}) {
    d::PylontechRs485Driver driver;
    driver.set_extended(true);
    driver.set_bus({2}, true);   // the default: the master at address 2 answers for "FF"
    Bus bus;
    bus.knows_more = false;
    Battery pack;
    pack.cells_mv = std::vector<int>(cells, 3330);
    pack.temps_dc = {250, 240, 241, 242};   // four sensors
    bus.at[2] = {pack};
    CHECK(cycle(driver, bus) == Rx::kDone && commands_of(bus) == (std::vector<unsigned>{0x42, 0x47}));
    const std::vector<p::Module>& m = driver.out().modules;
    CHECK(m.size() == 1 && m[0].cells_v.size() == cells && m[0].cell_count == static_cast<int>(cells) && m[0].cycles == 12 && m[0].soc_percent == 80);
    const std::string json = armor::solar::battery_json("sim", "dyness", 1000, m, 0, &driver.out().system);
    CHECK(has(json, "\"modules\":1") && has(json, "\"cell_count\":" + std::to_string(cells)) && has(json, "\"cycles\":12") && has(json, "\"soc_percent\":80") && has(json, "\"cells_v\":[3.33"));
    CHECK(has(json, "\"temperature_sensors\"") && has(json, "\"bms_system\"") && has(json, "\"charge_voltage_v\":54") && has(json, "\"max_charge_a\":50"));
    // what a battery that knows only 0x42 and 0x47 never says: its model, its maker, its serial number, its chip and its alarms (so "alarm" is false whatever the pack does)
    CHECK(!has(json, "\"model\"") && !has(json, "\"manufacturer\"") && !has(json, "\"serial\"") && !has(json, "\"chip\"") && !has(json, "\"flags\"") && has(json, "\"alarm\":false"));
  }
}

// The question of the first cycle, byte for byte: the full profile asks the master for its whole stack ("FF") when it is the only address, the "dyness" profile always asks with the
// battery's OWN address as the info (also when it is the only one); with several addresses both profiles ask each at its own.
static std::string first_question(const std::vector<int>& addresses, bool lite) {
  d::PylontechRs485Driver driver;
  driver.set_bus(addresses, lite);
  const std::vector<std::uint8_t> request = driver.begin();
  return std::string(request.begin(), request.end());
}
static void test_the_question_per_profile() {
  CHECK(first_question({2}, false) == "~20024642E002FFFD09\r");
  CHECK(first_question({2}, true) == "~20024642E00202FD33\r");
  CHECK(first_question({}, true) == "~20024642E00202FD33\r");     // the default address is 2
  CHECK(first_question({}, false) == "~20024642E002FFFD09\r");
  p::Frame parsed;
  CHECK(p::parse_frame(first_question({3}, true), parsed) && parsed.address == 3 && parsed.cid2 == 0x42 && parsed.info == "03");
  CHECK(first_question({3}, false).substr(13, 2) == "FF");
  for (const bool lite : {false, true}) {
    const std::string two = first_question({2, 3}, lite);
    CHECK(two.substr(13, 2) == "02");
  }
  // the checksum of every frame built is the one of the layout (sum of the characters between "~" and the checksum, negated, 16 bits)
  for (const bool lite : {false, true}) {
    const std::string q = first_question({5}, lite);
    unsigned sum = 0;
    for (std::size_t i = 1; i + 5 < q.size(); ++i) sum += static_cast<unsigned char>(q[i]);
    CHECK(q.substr(q.size() - 5, 4) == p::hex((~sum + 1) & 0xFFFF, 4));
  }
}

static void test_only_reading_commands() {
  // whatever the addresses and the profile, nothing but a reading command is ever built
  for (const bool lite : {false, true}) {
    d::PylontechRs485Driver driver;
    driver.set_extended(true);
    driver.set_bus({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}, lite);
    CHECK(driver.addresses().size() == 16);
    Bus bus;
    for (unsigned a = 1; a <= 16; ++a) bus.at[a] = {Battery{}};
    CHECK(cycle(driver, bus) == Rx::kDone && driver.out().modules.size() == 16);
    for (const p::Frame& f : bus.asked) CHECK(d::PylontechRs485Driver::read_only(f.cid2));
  }
  d::PylontechRs485Driver defaults;
  defaults.set_bus({}, false);
  CHECK(defaults.addresses() == std::vector<unsigned>{2});
}

int main() {
  test_one_battery_per_address();
  test_a_missing_address_and_a_stranger();
  test_alarms_and_serials_of_every_module();
  test_alarms_come_back_after_a_bad_patch();
  test_dyness_profile();
  test_dyness_message();
  test_the_question_per_profile();
  test_only_reading_commands();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
