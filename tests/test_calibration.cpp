// ARMOR-NODE-SOLAR - host tests of the calibration factors of an inverter port: the settings (limits, round trip, old documents) and what the poller does with them.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
// The replies are typical ones of the public documents of these protocols; no inverter was read.
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "../core/calibration.hpp"
#include "../core/json.hpp"
#include "../core/poller.hpp"
#include "../core/solar_config.hpp"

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

using namespace armor;
using namespace armor::solar;
using Bytes = std::vector<std::uint8_t>;

static bool near(double a, double b, double tolerance = 1e-6) { return std::fabs(a - b) <= tolerance; }
static bool has_problem(const config::Problems& problems, const std::string& path, const char* code) {
  for (const config::Problem& problem : problems) if (problem.path == path && problem.code == code) return true;
  return false;
}
static Bytes reply(const std::string& text) {
  Bytes f{'('};
  f.insert(f.end(), text.begin(), text.end());
  const auto crc = voltronic::wire_crc(f.data(), f.size());
  f.push_back(crc[0]); f.push_back(crc[1]); f.push_back('\r');
  return f;
}
static double number_of(const json::Value& doc, const char* name) {
  const json::Value* member = doc.get(name);
  return member != nullptr && member->is_number() ? member->number : -12345.0;
}
static json::Value parse(const std::string& text) {
  json::Value doc;
  if (!json::parse(text, doc)) std::printf("FAIL not json: %s\n", text.c_str());
  return doc;
}

// 12 A into the battery, 14 A from the panels, 161 VA and 119 W out, 856 W of PV
static const char kQpigs[] = "232.0 50.0 230.0 50.0 0161 0119 003 460 57.50 012 100 0069 0014 103.8 57.45 00000 00110110 00 00 00856";

// A stand-in inverter of the standard dialect: every question of the table is answered with its reply; the first whole message is returned.
static std::string reading(Poller& poller, const std::map<std::string, std::string>& answers) {
  for (std::uint64_t now = 0; now < 30000; now += 10) {
    const Bytes out = poller.next_tx(now);
    if (out.size() > 3) {
      const auto answer = answers.find(std::string(out.begin(), out.end() - 3));
      if (answer != answers.end()) { const Bytes frame = reply(answer->second); poller.on_rx(frame.data(), frame.size(), now); }
    }
    std::string topic, payload;
    if (poller.take_message(1700000000000ULL + now, topic, payload)) return payload;
  }
  return "";
}
static std::map<std::string, std::string> inverter_answers(const std::string& qpigs) {
  return {{"QPIGS", qpigs}, {"QMOD", "L"}, {"QPIWS", "00000100000000000000000000000000"}};
}

// ---- the settings -------------------------------------------------------------------------------------------------------------

static config::Settings base_settings() {
  config::Settings s = config::default_settings("a1b2c3");
  s.sta.enabled = true; s.sta.ssid = "casa"; s.sta.password = "una-clave-larga";
  return s;
}
static std::string port_doc(const std::string& extra) {
  return std::string(R"({"ports":[{"enabled":true,"kind":"voltronic","name":"inv-1","rx":4,"tx":5)") + extra + "}]}";
}

static void test_settings() {
  const config::Settings base = base_settings();
  config::Settings out;
  config::Problems problems;
  // an older document has no factors: both stay at 1.00, which changes nothing
  CHECK(config::PortConfig().current_factor == 1.0 && config::PortConfig().power_factor == 1.0);
  CHECK(config::load(port_doc(""), base, out, problems) && out.ports[0].current_factor == 1.0 && out.ports[0].power_factor == 1.0);
  // set, kept with two decimals, and written back (for the panel and for flash)
  problems.clear();
  CHECK(config::load(port_doc(R"(,"current_factor":1.234,"power_factor":0.5)"), base, out, problems));
  CHECK(near(out.ports[0].current_factor, 1.23) && near(out.ports[0].power_factor, 0.5));
  const std::string stored = config::to_json(out, true);
  CHECK(stored.find("\"current_factor\":1.23") != std::string::npos && stored.find("\"power_factor\":0.5") != std::string::npos);
  config::Settings again;
  problems.clear();
  CHECK(config::load(stored, config::default_settings("a1b2c3"), again, problems) && near(again.ports[0].current_factor, 1.23) && near(again.ports[0].power_factor, 0.5));
  CHECK(config::to_json(again, true) == stored);   // the round trip is exact
  CHECK(config::to_json(again, false).find("\"current_factor\":1.23") != std::string::npos);   // the panel sees the same numbers
  // a document that leaves them out keeps what is stored
  problems.clear();
  config::Settings kept;
  CHECK(config::load(port_doc(""), again, kept, problems) && near(kept.ports[0].current_factor, 1.23));
  // the limits: 0.50 and 2.00 are the ends, nothing beyond
  problems.clear();
  CHECK(config::load(port_doc(R"(,"current_factor":2.0,"power_factor":0.50)"), base, out, problems) && out.ports[0].current_factor == 2.0 && out.ports[0].power_factor == 0.5);
  problems.clear();
  CHECK(!config::load(port_doc(R"(,"current_factor":2.01)"), base, out, problems) && has_problem(problems, "ports.0.current_factor", "range"));
  problems.clear();
  CHECK(!config::load(port_doc(R"(,"power_factor":0.49)"), base, out, problems) && has_problem(problems, "ports.0.power_factor", "range"));
  problems.clear();
  CHECK(!config::load(port_doc(R"(,"power_factor":0)"), base, out, problems) && has_problem(problems, "ports.0.power_factor", "range"));
  problems.clear();
  CHECK(!config::load(port_doc(R"(,"current_factor":-1)"), base, out, problems) && has_problem(problems, "ports.0.current_factor", "range"));
  problems.clear();
  CHECK(!config::load(port_doc(R"(,"current_factor":"1.1")"), base, out, problems) && has_problem(problems, "ports.0.current_factor", "invalid"));
  problems.clear();
  CHECK(!config::load(port_doc(R"(,"power_factor":true)"), base, out, problems) && has_problem(problems, "ports.0.power_factor", "invalid"));
  // a factor on a port that is not an inverter makes no sense
  problems.clear();
  const std::string battery = R"({"ports":[{"enabled":true,"kind":"pylontech","name":"bat-1","rx":4,"tx":5,"current_factor":1.1}]})";
  CHECK(!config::load(battery, base, out, problems) && has_problem(problems, "ports.0.current_factor", "invalid"));
  problems.clear();
  const std::string modbus = R"({"ports":[{"enabled":true,"kind":"modbus","name":"inv-2","rx":4,"tx":5,"dialect":"smg2","power_factor":0.9}]})";
  CHECK(config::load(modbus, base, out, problems) && near(out.ports[0].power_factor, 0.9));
  // the inverter on the USB socket is port 11 and takes the factors like any other inverter port: read, checked and written back
  problems.clear();
  const std::string empty_ten = R"({},{},{},{},{},{},{},{},{},{},)";
  const std::string usb_doc = R"({"usb_host":{"enabled":true},"ports":[)" + empty_ten + R"({"current_factor":1.1,"power_factor":0.95}]})";
  CHECK(config::load(usb_doc, base, out, problems) && near(out.ports[config::kUsbSlot].current_factor, 1.1) && near(out.ports[config::kUsbSlot].power_factor, 0.95));
  problems.clear();
  config::Settings usb_again;
  CHECK(config::load(config::to_json(out, true), config::default_settings("a1b2c3"), usb_again, problems) && near(usb_again.ports[config::kUsbSlot].current_factor, 1.1)
        && near(usb_again.ports[config::kUsbSlot].power_factor, 0.95));
  problems.clear();
  CHECK(!config::load(R"({"usb_host":{"enabled":true},"ports":[)" + empty_ten + R"({"power_factor":2.5}]})", base, out, problems) && has_problem(problems, "ports.10.power_factor", "range"));
  // the helpers
  CHECK(calibration::valid_factor(0.5) && calibration::valid_factor(2.0) && calibration::valid_factor(1.0) && !calibration::valid_factor(0.4999) && !calibration::valid_factor(2.0001));
  CHECK(!calibration::valid_factor(std::nan("")) && !calibration::valid_factor(INFINITY));
  CHECK(near(calibration::rounded(1.005), 1.0, 0.0101) && near(calibration::rounded(0.994), 0.99) && near(calibration::rounded(1.996), 2.0));
}

// ---- the readings -------------------------------------------------------------------------------------------------------------

static void test_unit_factors_change_nothing() {
  Poller plain(config::Kind::kVoltronic, "solar-1", "inv-1", 5, 0, "pi30");
  Poller unit(config::Kind::kVoltronic, "solar-1", "inv-1", 5, 0, "pi30");
  unit.set_calibration(1.0, 1.0);
  const std::string a = reading(plain, inverter_answers(kQpigs)), b = reading(unit, inverter_answers(kQpigs));
  CHECK(!a.empty() && a == b);   // byte for byte
  voltronic::Status status;
  CHECK(voltronic::parse_qpigs(kQpigs, status));
  voltronic::Status copy = status;
  calibration::apply(copy, calibration::Factors());
  CHECK(copy.battery_charge_a == status.battery_charge_a && copy.out_w == status.out_w && copy.pv_w == status.pv_w && copy.clamped.empty());
}

static void test_factors_are_applied_once() {
  Poller plain(config::Kind::kVoltronic, "solar-1", "inv-1", 5, 0, "pi30");
  const json::Value base = parse(reading(plain, inverter_answers(kQpigs)));
  Poller poller(config::Kind::kVoltronic, "solar-1", "inv-1", 5, 0, "pi30");
  poller.set_calibration(1.10, 0.90);
  const json::Value doc = parse(reading(poller, inverter_answers(kQpigs)));
  CHECK(near(number_of(base, "battery_a"), 12.0) && near(number_of(base, "pv_a"), 8.2) && near(number_of(base, "out_w"), 119) && near(number_of(base, "pv_w"), 856));
  CHECK(near(number_of(doc, "battery_a"), 13.2) && near(number_of(doc, "pv_a"), 9.1));             // current x 1.10 (856 W over 103.8 V is 8.25 A)
  CHECK(near(number_of(doc, "out_w"), 107) && near(number_of(doc, "out_va"), 145) && near(number_of(doc, "pv_w"), 770));   // power x 0.90 (119 -> 107.1, 161 -> 144.9, 856 -> 770.4)
  // what is not a current or a power is left alone
  for (const char* name : {"grid_v", "grid_hz", "out_v", "out_hz", "load_percent", "battery_v", "battery_percent", "pv_v", "heatsink_c"})
    CHECK(near(number_of(doc, name), number_of(base, name)));
  CHECK(doc.get("clamped") == nullptr);
  // the figures the node's own summary uses are the corrected ones too
  CHECK(near(poller.pv_power_w(), 770.4) && near(poller.out_power_w(), 107.1));
  CHECK(near(plain.pv_power_w(), 856) && near(plain.out_power_w(), 119));
  // a factor that is not valid is not used
  Poller again(config::Kind::kVoltronic, "solar-1", "inv-1", 5, 0, "pi30");
  again.set_calibration(7.0, 0.0);
  const json::Value kept = parse(reading(again, inverter_answers(kQpigs)));
  CHECK(near(number_of(kept, "battery_a"), 12.0) && near(number_of(kept, "out_w"), 119));
}

static void test_limits_hold_after_the_factors() {
  // 60000 VA and W at x2 is beyond the 100000 the contract takes: held there, and named in `clamped`
  const std::string big = "232.0 50.0 230.0 50.0 60000 60000 003 460 57.50 012 100 0069 0014 103.8 57.45 00000 00110110 00 00 00856";
  Poller poller(config::Kind::kVoltronic, "solar-1", "inv-1", 5, 0, "pi30");
  poller.set_calibration(1.0, 2.0);
  const json::Value doc = parse(reading(poller, inverter_answers(big)));
  CHECK(near(number_of(doc, "out_va"), 100000) && near(number_of(doc, "out_w"), 100000));
  const json::Value* clamped = doc.get("clamped");
  bool va = false, w = false;
  if (clamped != nullptr && clamped->is_array()) for (const json::Value& item : clamped->items) { if (item.text == "out_va") va = true; if (item.text == "out_w") w = true; }
  CHECK(va && w);
  // a current at x2 beyond 1000 A is held too
  voltronic::Status status;
  status.battery_charge_a = 800;
  calibration::apply(status, calibration::Factors{2.0, 1.0});
  CHECK(status.battery_charge_a == 1000 && status.clamped.size() == 1 && status.clamped[0] == "battery_a");
  // a raw value that was already absurd is held before the factor and again after it: never beyond the limits whatever the factor
  voltronic::Status absurd;
  CHECK(voltronic::parse_qpigs("232.0 50.0 230.0 50.0 99999 99999 255 460 57.50 999 100 0069 999 103.8 57.45 00000 00110110", absurd));
  calibration::apply(absurd, calibration::Factors{0.5, 0.5});
  CHECK(absurd.out_w <= 100000 && absurd.out_va <= 100000 && absurd.load_percent <= 200 && absurd.battery_charge_a <= 1000 && absurd.pv_a <= 500);
  // a lower factor never makes a value negative
  voltronic::Status zero;
  calibration::apply(zero, calibration::Factors{0.5, 0.5});
  CHECK(zero.out_w == 0 && zero.battery_charge_a == 0 && zero.clamped.empty());
}

static void test_second_pv_input_and_parallel_units() {
  std::map<std::string, std::string> answers = inverter_answers(kQpigs);
  answers["QPIGS2"] = "03.1 327.3 01026";
  answers["QPGS0"] = "1 92931701100510 B 00 000.0 00.00 230.6 50.00 0275 0141 005 51.4 001 100 083.3 002 00574 00312 003 10100110 1 2 060 120 10 04 000";
  answers["QPGS1"] = "1 92931701100511 L 00 231.0 50.00 230.6 50.00 0299 0171 006 51.4 001 100 084.0 002 00574 00312 003 10100110 1 2 060 120 10 04 000";
  Poller plain(config::Kind::kVoltronic, "solar-1", "inv-1", 5, 0, "pi30");
  plain.set_optional(true, 2);
  const json::Value base = parse(reading(plain, answers));
  Poller poller(config::Kind::kVoltronic, "solar-1", "inv-1", 5, 0, "pi30");
  poller.set_optional(true, 2);
  poller.set_calibration(1.10, 0.90);
  const json::Value doc = parse(reading(poller, answers));
  CHECK(near(number_of(base, "pv2_w"), 1026) && near(number_of(base, "pv2_a"), 3.1));
  CHECK(near(number_of(doc, "pv2_a"), 3.4, 0.05) && near(number_of(doc, "pv2_w"), 923));
  CHECK(near(number_of(doc, "pv_w"), 1694));   // the sum of both inputs, each corrected once: 770.4 + 923.4
  CHECK(near(number_of(doc, "pv2_v"), number_of(base, "pv2_v")));
  const json::Value* units = doc.get("units");
  const json::Value* base_units = base.get("units");
  CHECK(units != nullptr && base_units != nullptr && units->items.size() == 2 && base_units->items.size() == 2);
  if (units != nullptr && base_units != nullptr && units->items.size() == 2 && base_units->items.size() == 2) {
    CHECK(near(number_of(units->items[1], "out_w"), std::floor(number_of(base_units->items[1], "out_w") * 0.9 + 0.5)));
    CHECK(near(number_of(units->items[0], "battery_v"), number_of(base_units->items[0], "battery_v")));
  }
  CHECK(near(number_of(doc, "total_out_w"), std::floor(number_of(base, "total_out_w") * 0.9 + 0.5)));
}

// A hybrid inverter that speaks Modbus: the same factors, applied once, whatever the dialect.
static Bytes modbus_reply(const std::vector<int>& registers) {
  Bytes f{1, 3, static_cast<std::uint8_t>(registers.size() * 2)};
  for (const int r : registers) { f.push_back(static_cast<std::uint8_t>((r >> 8) & 0xFF)); f.push_back(static_cast<std::uint8_t>(r & 0xFF)); }
  const std::uint16_t crc = drivers::crc16_modbus(f.data(), f.size());
  f.push_back(static_cast<std::uint8_t>(crc)); f.push_back(static_cast<std::uint8_t>(crc >> 8));
  return f;
}
static std::string modbus_reading(Poller& poller) {
  std::vector<int> dc(15, 0), ac(18, 0);
  dc[0] = 55; dc[1] = 512; dc[2] = 0x10000 - 200; dc[7] = 3000; dc[8] = 40; dc[9] = 1200;
  ac[0] = 5; ac[6] = 2300; ac[8] = 5000; ac[11] = 700; ac[12] = 760; ac[15] = 14; ac[16] = 350; ac[17] = 400;
  const Bytes q_dc = drivers::modbus_read(1, 0x0100, 15), q_ac = drivers::modbus_read(1, 0x0210, 18), q_fault = drivers::modbus_read(1, 0x0204, 4);
  for (std::uint64_t now = 0; now < 30000; now += 10) {
    const Bytes out = poller.next_tx(now);
    if (!out.empty()) {
      Bytes answer;
      if (out == q_dc) answer = modbus_reply(dc); else if (out == q_ac) answer = modbus_reply(ac); else if (out == q_fault) answer = modbus_reply({1, 14, 0, 0});
      if (!answer.empty()) poller.on_rx(answer.data(), answer.size(), now);
    }
    std::string topic, payload;
    if (poller.take_message(1700000000000ULL + now, topic, payload)) return payload;
  }
  return "";
}
static void test_modbus_inverter() {
  Poller plain(config::Kind::kModbus, "solar-1", "srne-1", 5, 0, "srne-hybrid");
  const json::Value base = parse(modbus_reading(plain));
  Poller poller(config::Kind::kModbus, "solar-1", "srne-1", 5, 0, "srne-hybrid");
  poller.set_calibration(1.5, 0.8);
  const json::Value doc = parse(modbus_reading(poller));
  CHECK(near(number_of(base, "out_w"), 700) && near(std::fabs(number_of(base, "battery_a")), 20));
  CHECK(near(number_of(doc, "out_w"), 560) && near(number_of(doc, "battery_a"), number_of(base, "battery_a") * 1.5, 0.06));
  CHECK(near(number_of(doc, "out_v"), number_of(base, "out_v")) && near(number_of(doc, "battery_v"), number_of(base, "battery_v")));
}

int main() {
  test_settings();
  test_unit_factors_change_nothing();
  test_factors_are_applied_once();
  test_limits_hold_after_the_factors();
  test_second_pv_input_and_parallel_units();
  test_modbus_inverter();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
