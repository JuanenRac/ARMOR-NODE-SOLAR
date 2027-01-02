// ARMOR-NODE-SOLAR host tests - cases of the readers, of the settings and of a write check that once gave a wrong answer (evidence: simulator). NOT VERIFIED ON A BOARD OR ON A BATTERY.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "../core/battery_ops.hpp"
#include "../core/battery_runner.hpp"
#include "../core/can_battery.hpp"
#include "../core/console_probe.hpp"
#include "../core/driver_bms_modbus.hpp"
#include "../core/driver_seplos.hpp"
#include "../core/driver_vedirect.hpp"
#include "../core/poller.hpp"
#include "../core/solar_config.hpp"
#include "../core/usb_hid_link.hpp"
#include "../core/voltronic.hpp"

using namespace armor;
using namespace armor::solar;
using Bytes = std::vector<std::uint8_t>;

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::printf("FAIL line %d: %s\n", __LINE__, #condition); ++failures; } } while (0)

// A REVO reply: '(' text, the one-byte checksum and CR.
static Bytes revo(const std::string& text) {
  Bytes out{'('};
  out.insert(out.end(), text.begin(), text.end());
  unsigned sum = 1;
  for (const std::uint8_t b : out) sum += b;
  out.push_back(static_cast<std::uint8_t>(sum));
  out.push_back('\r');
  return out;
}
// A text of digits whose checksum is the wanted byte.
static std::string with_sum(std::uint8_t wanted) {
  for (int a = 0; a < 100000; ++a) {
    const std::string text = std::to_string(a) + " " + std::to_string(a % 97);
    if (revo(text)[text.size() + 1] == wanted) return text;
  }
  return "";
}

static void test_revo_checksum_that_is_a_bracket_or_a_cr() {
  for (const std::uint8_t wanted : {std::uint8_t{'('}, std::uint8_t{'\r'}}) {
    const std::string text = with_sum(wanted);
    CHECK(!text.empty());
    const Bytes wire = revo(text);
    voltronic::ReplyFramer framer;
    framer.set_revo(true);
    Bytes frame;
    int frames = 0;
    for (const std::uint8_t b : wire) if (framer.feed(b, frame)) ++frames;
    std::string got;
    CHECK(frames == 1 && voltronic::parse_reply_revo(frame.data(), frame.size(), got) && got == text);
  }
  // a '(' that is not the checksum still starts over
  voltronic::ReplyFramer framer;
  framer.set_revo(true);
  Bytes wire = {'(', '1', '2'}, frame;
  const Bytes good = revo("230");
  wire.insert(wire.end(), good.begin(), good.end());
  int frames = 0;
  for (const std::uint8_t b : wire) if (framer.feed(b, frame)) ++frames;
  CHECK(frames == 1 && frame == good);
}

static void test_usb_report_with_a_cr_checksum() {
  usbhid::Link link;
  usbhid::DeviceInfo info;
  info.present = true;
  info.hid = true;
  link.connected(info);
  const std::uint8_t report[8] = {'(', 'A', '\r', '\r', 0, 0, 0, 0};
  link.on_report(report, sizeof report);
  std::uint8_t out[16];
  CHECK(link.read(out, sizeof out) == 4);
}

static void test_victron_charger_states() {
  for (const int cs : {245, 247, 252, 2}) {
    drivers::VedirectDriver d(drivers::VedirectUse::kCharger);
    Bytes next;
    d.begin();
    std::string block = "\r\nV\t26000\r\nVPV\t80000\r\nPPV\t200\r\nCS\t" + std::to_string(cs) + "\r\nChecksum\t";
    unsigned sum = 0;
    for (const char c : block) sum += static_cast<std::uint8_t>(c);
    block += static_cast<char>((256 - sum % 256) % 256);
    drivers::Rx last = drivers::Rx::kMore;
    for (const char c : block) { const drivers::Rx r = d.feed(static_cast<std::uint8_t>(c), next); if (r != drivers::Rx::kMore) last = r; }
    CHECK(last == drivers::Rx::kDone && d.out().status.scc_charging == (cs != 2));
  }
}

static void test_modbus_keeps_the_place_of_a_cell_with_no_reading() {
  drivers::BmsModbusDriver d(drivers::BmsMap::kPace);
  Bytes next;
  d.begin();
  std::vector<unsigned> r(37, 0);
  r[1] = 5280;
  for (int i = 15; i < 31; ++i) r[static_cast<std::size_t>(i)] = 3300;
  r[17] = 0xFFFF;   // the third cell says nothing
  r[30] = 0;        // and there is no sixteenth
  Bytes frame{d.address(), d.function(), static_cast<std::uint8_t>(r.size() * 2)};
  for (const unsigned v : r) { frame.push_back(static_cast<std::uint8_t>(v >> 8)); frame.push_back(static_cast<std::uint8_t>(v)); }
  const std::uint16_t crc = drivers::crc16_modbus(frame.data(), frame.size());
  frame.push_back(static_cast<std::uint8_t>(crc));
  frame.push_back(static_cast<std::uint8_t>(crc >> 8));
  drivers::Rx last = drivers::Rx::kMore;
  for (const std::uint8_t b : frame) { const drivers::Rx x = d.feed(b, next); if (x != drivers::Rx::kMore) last = x; }
  CHECK(last == drivers::Rx::kDone);
  if (last != drivers::Rx::kDone) return;
  const pylontech::Module& m = d.out().modules.front();
  CHECK(m.cells_v.size() == 15 && m.cells_unread == std::vector<int>{2});
}

static can::Frame can_frame(std::uint32_t id, std::initializer_list<int> bytes) {
  can::Frame f;
  f.id = id;
  f.length = static_cast<std::uint8_t>(bytes.size());
  std::size_t i = 0;
  for (const int b : bytes) f.data[i++] = static_cast<std::uint8_t>(b);
  return f;
}

static void test_can_name_is_not_a_cell_voltage() {
  can::Battery battery;
  battery.on_frame(can_frame(0x355, {76, 0, 98, 0}), 0);
  battery.on_frame(can_frame(0x356, {0x03, 0x14, 0x83, 0xFF, 0xD7, 0x00}), 0);
  battery.on_frame(can_frame(0x370, {'P', 'Y', 'L', 'O', 'N', 'T', 'E', 'C'}), 0);
  pylontech::Module m;
  CHECK(battery.module(10, m) && m.cell_high_v == 0 && m.cell_low_v == 0);
  battery.on_frame(can_frame(0x370, {0xFA, 0x00, 0xF0, 0x00, 0xF0, 0x0C, 0xE4, 0x0C}), 20);
  CHECK(battery.module(30, m) && m.cell_high_v > 3.3 && m.cell_high_v < 3.32 && m.cell_low_v > 3.29);
}

static void test_alarms_of_a_broken_sensor_and_the_charge_of_a_stack() {
  pylontech::AlarmInfo a;
  a.cells = {0, 0xF0};
  a.temperatures = {0xF0};
  pylontech::Module m;
  pylontech::apply_alarms(a, m);
  CHECK(m.temperature_state == "Error" && m.cell_voltage_state == "Error");
  pylontech::Module big, small;
  big.present = small.present = true;
  big.voltage_v = small.voltage_v = 50;
  big.soc_percent = 20; big.capacity_ah = 20; big.full_capacity_ah = 100;
  small.soc_percent = 80; small.capacity_ah = 40; small.full_capacity_ah = 50;
  CHECK(pylontech::summarise({big, small}).soc_percent == 40);
  small.full_capacity_ah = 0;
  CHECK(pylontech::summarise({big, small}).soc_percent == 50);   // a capacity is missing: the plain mean
}

static void test_seplos_address_zero() {
  std::vector<int> list;
  CHECK(!config::parse_addresses("0,1", list));
  CHECK(config::parse_addresses("0,1", list, 0) && list.size() == 2 && list[0] == 0);
  drivers::SeplosDriver d;
  d.set_bus(list, false);
  CHECK(d.lowest_address() == 0);
  const Bytes first = d.begin();
  CHECK(first.size() > 5 && first[3] == '0' && first[4] == '0');
}

static void test_a_very_long_console_answer_ends() {
  console::Probe probe;
  std::string why;
  CHECK(probe.start("pwr", 0, why));
  probe.next_tx(0);
  const std::string answer = std::string(console::Probe::kMaxAnswer + 300, 'x') + "\r\n$$\r\npylon>";
  probe.on_rx(reinterpret_cast<const std::uint8_t*>(answer.data()), answer.size(), 100);
  CHECK(std::string(probe.state()) == "done" && probe.truncated());
}

static void test_who_uses_the_boot_button_pin() {
  const std::unique_ptr<config::Settings> s(new config::Settings());
  CHECK(!config::uses_gpio(*s, 0));   // the defaults leave it free
  s->status_led.enabled = true;
  s->status_led.pin = 0;
  CHECK(config::uses_gpio(*s, 0));
  s->status_led.enabled = false;
  s->can.enabled = true;
  s->can.silent = 0;
  CHECK(config::uses_gpio(*s, 0));
}

static std::string verify_clock(const std::string& answered) {
  battery::Request request;
  request.op = battery::Op::kSetClock;
  request.identity.valid = true;
  request.identity.model = "US3000";
  request.identity.serial = "P22TESTA00000001";
  request.identity.soft_version = "V1.0";
  request.local_year = 2027; request.local_month = 3; request.local_day = 4; request.local_hour = 10; request.local_minute = 59; request.local_second = 50;
  battery::Plan plan;
  std::string why;
  if (!battery::build_plan(request, plan, why)) return "no plan: " + why;
  return plan.verify({{"time", battery::kPhaseVerify, "Time           : " + answered + "\r\n"}});
}

static void test_the_clock_read_back_may_have_run() {
  CHECK(verify_clock("27-03-04 10:59:51") == "");
  CHECK(verify_clock("27-03-04 11:00:05") == "");   // past the end of the minute
  CHECK(verify_clock("27-03-04 11:05:00").rfind("clock_differs", 0) == 0);
  CHECK(verify_clock("yesterday").rfind("clock_differs", 0) == 0);
}

static void test_a_short_password_does_not_spoil_the_check() {
  battery::Plan plan;
  battery::Step read;
  read.label = "totalcoul";
  read.phase = battery::kPhaseVerify;
  read.send = "totalcoul";
  read.prompt = ">";
  plan.steps = {read};
  plan.verify = [](const std::vector<battery::Capture>& caps) { return caps.at(0).text.find("74000") != std::string::npos ? std::string() : std::string("capacity_differs"); };
  battery::Runner runner(plan, "40");
  runner.start(0);
  runner.next_tx(0);
  const std::string answer = "totalcoul\r\n74000\r\npylon>";
  runner.on_rx(reinterpret_cast<const std::uint8_t*>(answer.data()), answer.size(), 5);
  runner.next_tx(10);
  CHECK(runner.result().outcome == "ok");
  CHECK(runner.result().after.find("74000") == std::string::npos && runner.captures().at(0).text.find("***") != std::string::npos);
}

int main() {
  test_revo_checksum_that_is_a_bracket_or_a_cr();
  test_usb_report_with_a_cr_checksum();
  test_victron_charger_states();
  test_modbus_keeps_the_place_of_a_cell_with_no_reading();
  test_can_name_is_not_a_cell_voltage();
  test_alarms_of_a_broken_sensor_and_the_charge_of_a_stack();
  test_seplos_address_zero();
  test_a_very_long_console_answer_ends();
  test_who_uses_the_boot_button_pin();
  test_the_clock_read_back_may_have_run();
  test_a_short_password_does_not_spoil_the_check();
  std::printf("%s\n", failures ? "NODE_FIXES=FAIL" : "NODE_FIXES=PASS");
  return failures ? 1 : 0;
}
