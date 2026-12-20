// ARMOR-NODE-SOLAR - the further reading questions (Pylontech RS485, Voltronic), the Seplos and Growatt readers, the copy of the equipment and the guard that none of them can write.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// The Seplos answer is the one published by syssi/esphome-seplos-bms (a capture of somebody else's battery); every other frame is built here from the layout the public documents
// describe. No equipment has been connected.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "../core/equipment_backup.hpp"
#include "../core/poller.hpp"
#include "../core/solar_system.hpp"

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::printf("FAIL line %d: %s\n", __LINE__, #condition); ++failures; } } while (0)

using namespace armor;
using namespace armor::solar;
using Bytes = std::vector<std::uint8_t>;
namespace p = armor::solar::pylontech;

static bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }
static bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
static Bytes bytes(const std::string& text) { return Bytes(text.begin(), text.end()); }

static drivers::Rx give(drivers::Driver& d, const Bytes& frame, Bytes& next) {
  drivers::Rx last = drivers::Rx::kMore;
  for (const std::uint8_t b : frame) {
    const drivers::Rx r = d.feed(b, next);
    if (r != drivers::Rx::kMore) last = r;
  }
  return last;
}

static std::string word(unsigned v) { return p::hex(v, 4); }
static std::string byte_of(unsigned v) { return p::hex(v, 2); }
static std::string text_bytes(const std::string& text, std::size_t width) {
  std::string out;
  for (std::size_t i = 0; i < width; ++i) out += byte_of(i < text.size() ? static_cast<unsigned char>(text[i]) : 0x20u);
  return out;
}
static Bytes reply(unsigned address, const std::string& info) { return bytes(p::build_frame(0x20, address, 0x46, 0x00, info)); }

// the answers of a stack of one module of two cells
static std::string analog_info() {
  return std::string("0001") + "02" + word(3300) + word(3310) + "01" + word(2981) + word(0xFFF6) + word(6600) + word(5000) + "02" + word(10000) + word(7);
}
static std::string management_info() { return std::string("02") + word(53200) + word(47000) + word(250) + word(0xFF06) + "C0"; }
static std::string parameter_info() {
  return std::string("00") + word(3650) + word(3000) + word(2900) + word(3231) + word(2731) + word(250) + word(54000) + word(45000) + word(44000) + word(3331) + word(2531) + word(0xFF06);
}
static std::string maker_info() { return text_bytes("US3000", 10) + "01" + "02" + text_bytes("Pylon", 20); }
static std::string serial_info() { return std::string("02") + text_bytes("SIMSERIAL0000001", 16); }
static std::string alarm_info() { return std::string("00") + "02" + "02" + "02" + "00" + "01" + "00" + "00" + "00" + "00" + "40" + "00" + "00" + "00" + "00"; }

static unsigned cid2_of(const Bytes& request) {
  p::Frame f;
  return p::parse_frame(std::string(request.begin(), request.end()), f) ? f.cid2 : 0xFFFF;
}

// Runs one cycle against the stack; `silent`: a command that gets no answer. Returns the commands asked, in order.
static std::vector<unsigned> cycle(drivers::PylontechRs485Driver& d, unsigned silent = 0) {
  std::vector<unsigned> asked;
  Bytes request = d.begin(), next;
  for (int guard = 0; guard < 12; ++guard) {
    const unsigned command = cid2_of(request);
    asked.push_back(command);
    drivers::Rx r;
    if (command == silent) r = d.timeout(next);
    else {
      const std::string info = command == 0x42 ? analog_info() : command == 0x92 ? management_info() : command == 0x47 ? parameter_info() : command == 0x51 ? maker_info()
                               : command == 0x93 ? serial_info() : alarm_info();
      r = give(d, reply(2, info), next);
    }
    if (r != drivers::Rx::kNext) break;
    request = next;
  }
  return asked;
}

// The questions an inverter may be asked, written out: reading by reading. A new one is added here by hand, after checking in the protocol that it sets nothing.
static bool is_a_known_reading(const std::string& command) {
  for (const char* known : {"QPI", "QPIGS", "QPIGS2", "QMOD", "QPIWS", "QPIRI", "QID", "QSID", "QMN", "QGMN", "QVFW", "QVFW3", "QBEQI", "QBMS", "QDI", "QFLAG", "QMCHGCR", "QMUCHGCR", "QT", "QET", "QLT"})
    if (command == known) return true;
  // the ones that carry a number: a unit of a parallel system, or the date of an energy counter
  for (const char* stem : {"QPGS", "QEY", "QEM", "QED", "QLY", "QLM", "QLD"}) {
    const std::size_t length = std::strlen(stem);
    if (command.size() > length && command.compare(0, length, stem) == 0 && command.find_first_not_of("0123456789", length) == std::string::npos) return true;
  }
  return false;
}

static void test_rs485_further() {
  drivers::PylontechRs485Driver plain;
  CHECK((cycle(plain) == std::vector<unsigned>{0x42, 0x92}));
  CHECK(plain.out().system.valid && near(plain.out().system.charge_voltage_v, 53.2) && near(plain.out().system.discharge_current_a, 25.0));

  drivers::PylontechRs485Driver d;
  d.set_extended(true);
  CHECK((cycle(d) == std::vector<unsigned>{0x42, 0x92, 0x47, 0x51, 0x93, 0x44}));
  const p::Module& m = d.out().modules.front();
  CHECK(m.manufacturer == "Pylon" && m.model == "US3000" && m.soft_version == "1.2");
  CHECK(m.temperature_state == "OT" && m.cell_voltage_state == "High" && m.voltage_state == "Normal" && m.protecting);
  CHECK(d.replies().size() == 5);
  CHECK(has(d.replies().json(), "SIMSERIAL0000001") && has(d.replies().json(), "cell_high_mv=3650") && has(d.replies().json(), "charge_enable=1"));
  // what does not change is not asked again at every cycle
  CHECK((cycle(d) == std::vector<unsigned>{0x42, 0x92, 0x44}));
  // a question never answered is left alone after two tries, and the reading goes out all the same
  drivers::PylontechRs485Driver deaf;
  deaf.set_extended(true);
  cycle(deaf, 0x44);
  CHECK(!deaf.out().modules.empty());
  cycle(deaf, 0x44);
  CHECK((cycle(deaf, 0x44) == std::vector<unsigned>{0x42, 0x92}));
}

// The guard: whatever the stack answers, only reading commands are ever on the wire.
static void test_rs485_never_writes() {
  CHECK(!drivers::PylontechRs485Driver::read_only(0x94) && !drivers::PylontechRs485Driver::read_only(0x95) && !drivers::PylontechRs485Driver::read_only(0x99) && !drivers::PylontechRs485Driver::read_only(0x91));
  const std::set<unsigned> allowed{0x42, 0x44, 0x47, 0x51, 0x92, 0x93};
  drivers::PylontechRs485Driver d;
  d.set_extended(true);
  for (int i = 0; i < 400; ++i)
    for (const unsigned command : cycle(d, i % 3 == 0 ? 0x47 : 0)) CHECK(allowed.count(command) == 1);
}

static void test_voltronic_further() {
  Poller poller(config::Kind::kVoltronic, "n1", "inverter", 5, 0, "pi30");
  poller.set_identity(true);
  poller.set_extended(true);
  const auto answer = [](const std::string& text) {
    Bytes out(1, '(');
    out.insert(out.end(), text.begin(), text.end());
    const auto crc = voltronic::wire_crc(out.data(), out.size());
    out.push_back(crc[0]);
    out.push_back(crc[1]);
    out.push_back('\r');
    return out;
  };
  std::set<std::string> asked;
  std::uint64_t now = 0;
  for (int i = 0; i < 4000; ++i) {
    now += 100;
    const Bytes tx = poller.next_tx(now);
    if (!tx.empty()) {
      const std::string command(tx.begin(), tx.end() - 3);
      asked.insert(command);
      CHECK(is_a_known_reading(command));             // every question on the wire is one of the list above, not just anything that starts with Q
      const std::string text = command == "QPIGS" ? "230.0 50.0 230.0 50.0 0100 0090 002 400 52.00 000 080 0030 0000 000.0 00.00 00000 00010000 00 00 00000 010"
                               : command == "QMOD" ? "L" : command == "QPIWS" ? "00000000000000000000000000000000" : command == "QSID" ? "14SIM00000000000000000" : command == "QMN" ? "VMIII-3000"
                               : command == "QGMN" ? "037" : command == "QVFW3" ? "VERFW:00004.20" : "NAK";
      const Bytes back = answer(text);
      poller.on_rx(back.data(), back.size(), now + 10);
    }
    std::string topic, payload;
    poller.take_message(now, topic, payload);
  }
  for (const char* command : {"QSID", "QMN", "QGMN", "QVFW3", "QBEQI"}) CHECK(asked.count(command) == 1);
  const std::string kept = poller.replies().json();
  CHECK(has(kept, "\"QMN\"") && has(kept, "VMIII-3000") && has(kept, "VERFW:00004.20") && !has(kept, "QBEQI"));
}

static void test_the_list_of_readings_is_a_list() {
  for (const char* command : {"QPIGS", "QPIRI", "QMOD", "QPGS3", "QED20260101"}) CHECK(is_a_known_reading(command));
  for (const char* command : {"QXYZ", "QPIGSX", "POP02", "PCP01", "PBCV48.0", "MCHGC030", "PEa", "PF", "Q", "", "QPGS"}) CHECK(!is_a_known_reading(command));
}

static void test_seplos() {
  drivers::SeplosDriver d;
  const Bytes request = d.begin();
  CHECK(cid2_of(request) == 0x42 && !d.inverter());
  const std::string info =
      "0001100CD70CE90CF40CD60CEF0CE50CE10CDC0CE90CF00CE80CEF0CEA0CDA0CDE0CD8060BA60BA00B970BA60BA50BA2FD5C14A0344E0A426803134650004603E8149F0000000000000000";
  Bytes next;
  CHECK(give(d, bytes(p::build_frame(0x20, 0x00, 0x46, 0x00, info)), next) == drivers::Rx::kNext && cid2_of(next) == 0x44);
  CHECK(d.timeout(next) == drivers::Rx::kDone);   // the alarms are an extra
  const p::Module& m = d.out().modules.front();
  CHECK(m.cells_v.size() == 16 && near(m.cells_v.front(), 3.287) && near(m.current_a, -6.76) && near(m.voltage_v, 52.80));
  CHECK(near(m.capacity_ah, 133.90) && near(m.full_capacity_ah, 170.00) && m.soc_percent == 79 && m.cycles == 70 && m.health_percent == 100);
  CHECK(m.temperatures_c.size() == 6 && near(m.temperatures_c[0], 25.1) && m.manufacturer == "Seplos");
  d.begin();
  CHECK(give(d, bytes(p::build_frame(0x20, 0x00, 0x46, 0x00, "0001")), next) == drivers::Rx::kBad);
}

static Bytes modbus_reply(const std::vector<unsigned>& registers) {
  Bytes out{1, 0x04, static_cast<std::uint8_t>(registers.size() * 2)};
  for (const unsigned r : registers) { out.push_back(static_cast<std::uint8_t>(r >> 8)); out.push_back(static_cast<std::uint8_t>(r)); }
  const std::uint16_t crc = drivers::crc16_modbus(out.data(), out.size());
  out.push_back(static_cast<std::uint8_t>(crc));
  out.push_back(static_cast<std::uint8_t>(crc >> 8));
  return out;
}

static void test_growatt() {
  drivers::GrowattDriver d;
  Bytes request = d.begin(), next;
  CHECK(request.size() == 8 && request[1] == 0x04 && request[3] == 0 && request[5] == 42);
  std::vector<unsigned> first(42, 0);
  first[0] = 1; first[3] = 3501; first[4] = 42; first[6] = 14700; first[7] = 3000; first[8] = 20; first[10] = 6000;
  first[36] = 19800; first[37] = 5001; first[38] = 2305; first[41] = 20000;
  CHECK(give(d, modbus_reply(first), next) == drivers::Rx::kNext && next.size() == 8 && next[1] == 0x04 && next[3] == 42 && next[5] == 23);
  std::vector<unsigned> more(23, 0);                      // registers 42 to 64
  more[0] = 2310; more[1] = 21; more[3] = 4800; more[4] = 2290; more[5] = 22; more[7] = 4900;   // phases 2 and 3
  more[59 - 42 + 1] = 123; more[63 - 42 + 1] = 45;        // PV1 and PV2 today, low words, 0.1 kWh
  CHECK(give(d, modbus_reply(more), next) == drivers::Rx::kNext && next[1] == 0x04 && next[3] == 91 && next[5] == 3);
  CHECK(give(d, modbus_reply({0, 1234, 415}), next) == drivers::Rx::kNext && next[1] == 0x04 && next[3] == 105 && next[5] == 3);
  CHECK(give(d, modbus_reply({30, 0, 2}), next) == drivers::Rx::kDone);
  const drivers::Out& o = d.out();
  CHECK(o.mode == 'L' && near(o.status.pv_v, 350.1) && near(o.status.pv_a, 4.2) && near(o.status.pv_w, 1470) && o.has_pv2 && near(o.pv2.power_w, 600));
  CHECK(near(o.status.out_w, 1980) && near(o.status.grid_hz, 50.01) && near(o.status.grid_v, 230.5) && near(o.status.out_va, 2000));
  CHECK(o.has_energy && near(o.energy_total_wh, 123400) && near(o.status.heatsink_c, 41.5));
  CHECK(o.warnings_known && o.warnings.size() == 2 && o.warnings[0] == "fault_code_30" && o.warnings[1] == "fault_subcode_2");
  CHECK(o.status.phases == 3 && near(o.status.phase[0].v, 230.5) && near(o.status.phase[1].v, 231.0) && near(o.status.phase[1].a, 2.1) && near(o.status.phase[1].va, 480));
  CHECK(near(o.status.phase[2].v, 229.0) && near(o.status.phase[2].va, 490) && near(o.status.pv_today_wh, 16800));
  InverterExtras extras;
  const std::string said = inverter_json("n1", "inverter", 1, o.mode, o.status, o.warnings, &extras);
  CHECK(has(said, "\"energy\":{\"pv_today_wh\":16800}") && has(said, "\"phases\":[{\"n\":1,") && has(said, "fault_code_30"));
  // a type that refuses a further block is read without it
  d.begin();
  CHECK(give(d, modbus_reply(first), next) == drivers::Rx::kNext);
  CHECK(give(d, Bytes{1, 0x84, 0x02, 0xC2, 0xC1}, next) == drivers::Rx::kNext && next[3] == 91);
  CHECK(d.timeout(next) == drivers::Rx::kNext && next[3] == 105);
  CHECK(d.timeout(next) == drivers::Rx::kDone && d.out().status.phases == 0 && !d.out().warnings_known);
  // a write function in an answer is nothing the driver takes, and a refusal ends the cycle
  d.begin();
  CHECK(give(d, Bytes{1, 0x84, 0x02, 0xC2, 0xC1}, next) == drivers::Rx::kBad);
  // the guard: every request of many cycles reads input registers and nothing else
  for (int i = 0; i < 50; ++i) {
    request = d.begin();
    CHECK(request[1] == 0x04);
    if (give(d, modbus_reply(first), next) == drivers::Rx::kNext) CHECK(next[1] == 0x04);
  }
}

static void test_reported_mode() {
  CHECK(std::string(voltronic::reported_qmod("Y", false)) == "bypass" && std::string(voltronic::reported_qmod("C", false)) == "charging" && std::string(voltronic::reported_qmod("E", false)) == "eco");
  CHECK(voltronic::reported_qmod("L", false) == nullptr && voltronic::reported_qmod("T", false) == nullptr && std::string(voltronic::reported_qmod("T", true)) == "battery_test");
  CHECK(std::string(voltronic::pi18::reported_mod("02")) == "bypass" && std::string(voltronic::pi18::reported_mod("05")) == "hybrid" && voltronic::pi18::reported_mod("03") == nullptr);
  CHECK(std::string(voltronic::pi17::reported_mod("06")) == "charging" && std::string(voltronic::pi17::reported_mod("02")) == "bypass");
  voltronic::Status s;
  InverterExtras extras;
  const std::string plain = inverter_json("n1", "inverter", 1, 'L', s, {}, &extras);
  CHECK(!has(plain, "reported_mode") && !has(plain, "out_a"));
  extras.reported_mode = "bypass";
  s.out_a = 8.6;
  const std::string said = inverter_json("n1", "inverter", 1, 'L', s, {}, &extras);
  CHECK(has(said, "\"mode\":\"line\"") && has(said, "\"reported_mode\":\"bypass\"") && has(said, "\"out_a\":8.6"));
}

static void test_copy_has_no_secrets() {
  config::Settings s;
  s.ap.password = "SECRET-ap"; s.sta.password = "SECRET-sta"; s.mqtt.password = "SECRET-mqtt"; s.battery.service_password = "SECRET-battery"; s.battery.command_key = "SECRET-key";
  s.ports[0].enabled = true; s.ports[0].name = "stack";
  backup::Port port;
  port.number = 1; port.name = s.ports[0].name; port.kind = s.ports[0].kind; port.dialect = s.ports[0].dialect; port.baud = 2400; port.state = "reporting";
  ReplyBook book;
  book.put("QPIRI", "230.0 13.0\x01");
  const std::string text = backup::head("n1", "1.0.0", 0) + backup::port(port, "", book.json()) + "," + backup::port(port, "{\"a\":1}", "") + backup::tail("");
  CHECK(!has(text, "SECRET") && !has(text, "password"));
  json::Value value;
  CHECK(json::parse(text, value));
  CHECK(has(text, "\"reading\":null") && has(text, "\"replies\":[]") && has(text, "\"can\":null") && !has(text, "created_ms"));
}

static void test_reply_book_is_bounded() {
  ReplyBook book;
  for (int i = 0; i < 100; ++i) book.put("q" + std::to_string(i), std::string(5000, 'x'));
  CHECK(book.size() == ReplyBook::kMost && book.json().size() < ReplyBook::kMost * (ReplyBook::kMostText + 64));
  const std::uint32_t version = book.version();
  book.put("q1", std::string(5000, 'x'));
  CHECK(book.version() == version);
  // an answer that changes its length leaves the ones kept after it as they were
  book.put("q0", "short");
  book.put("q0", "a longer answer than before");
  const std::string kept = book.json();
  CHECK(book.version() != version && kept.find("\"ask\":\"q0\",\"answer\":\"a longer answer than before\"") != std::string::npos);
  CHECK(kept.find("\"ask\":\"q1\",\"answer\":\"xxx") != std::string::npos);
}

static void test_can_battery_in_the_summary() {
  SystemSummary summary;
  config::SummarySettings settings;
  settings.alerts = true;
  summary.configure(settings);
  p::Module m;
  m.number = 1; m.present = true; m.soc_percent = 5; m.has_temperature = false;
  summary.note_battery(SystemSummary::kCanSlot, "battery-can", {m}, 1000);
  CHECK(summary.totals(1000).batteries == 1);
  const std::vector<Alert> alerts = summary.evaluate(1000);
  CHECK(alerts.size() == 1 && alerts[0].code == "soc_low" && alerts[0].port == SystemSummary::kCanSlot);
}

// The answers that are refused, cut short or not for us: each is told apart and none gives a reading.
static void test_refused_answers() {
  Bytes next;
  drivers::SeplosDriver seplos;
  const Bytes asked = seplos.begin();
  CHECK(give(seplos, asked, next) == drivers::Rx::kMore);   // its own request, heard back
  CHECK(give(seplos, bytes("noise\r"), next) == drivers::Rx::kMore);
  CHECK(give(seplos, bytes("~" + std::string(2000, '0')), next) == drivers::Rx::kMore);
  CHECK(give(seplos, bytes("~zz\r"), next) == drivers::Rx::kBad);
  CHECK(give(seplos, bytes(p::build_frame(0x20, 0x00, 0x47, 0x00, "00")), next) == drivers::Rx::kMore);
  CHECK(give(seplos, bytes(p::build_frame(0x20, 0x01, 0x46, 0x00, "00")), next) == drivers::Rx::kMore);
  CHECK(give(seplos, bytes(p::build_frame(0x20, 0x00, 0x46, 0x04, "")), next) == drivers::Rx::kBad);
  CHECK(seplos.timeout(next) == drivers::Rx::kBad && std::string(seplos.error()) == "timeout");
  p::Module m;
  for (const char* info : {"000100", "000121", "00010111", "000101" "0CE4" "11", "000101" "0CE4" "00"}) CHECK(!drivers::SeplosDriver::decode(info, m));
  // without temperatures, capacity, cycles and health
  p::Module bare;
  CHECK(drivers::SeplosDriver::decode("000101" "0CE4" "00" "0000" "14A0" "0000" "02" "0000" "01F4" "0000", bare));
  CHECK(!bare.has_temperature && bare.soc_percent == 50);

  p::SystemParameters parameters;
  CHECK(!p::read_parameters("00", parameters) && !p::read_parameters(std::string(50, 'z'), parameters));
  CHECK(p::read_parameters(parameter_info(), parameters) && has(p::describe(parameters), "module_high_mv=54000"));
  p::MakerInfo maker;
  CHECK(!p::read_maker("00", maker) && !p::read_maker(std::string(64, 'z'), maker));
  std::string serial;
  CHECK(!p::read_serial("00", serial) && !p::read_serial(std::string(34, 'z'), serial) && !p::read_serial("02" + text_bytes("", 16), serial));
  p::AlarmInfo alarms;
  for (const char* info : {"", "000200", "000221", "0002010011", "000201000100", "0002010000"}) CHECK(!p::read_alarms(info, alarms));

  const auto words = [](int status, int level, int voltage, int current) {
    p::AlarmInfo a;
    a.status1 = status;
    a.cells = {level};
    a.temperatures = {level};
    a.module_voltage = voltage;
    a.charge_current = current;
    p::Module out;
    p::apply_alarms(a, out);
    return std::string(out.voltage_state) + " " + std::string(out.current_state) + " " + std::string(out.temperature_state) + " " + std::string(out.cell_voltage_state);
  };
  CHECK(words(0, 0, 0, 0) == "Normal Normal Normal Normal");
  CHECK(words(0, 1, 1, 0) == "Low Normal Low Low");
  CHECK(words(0, 2, 2, 2) == "High High High High");
  CHECK(words(0x01 | 0x04 | 0x20 | 0x02, 0, 0, 0) == "OV OC OT UV");
  CHECK(words(0x80, 0, 0, 0) == "UV Normal Normal Normal");
}

static void test_growatt_refused_answers() {
  drivers::GrowattDriver d;
  Bytes next;
  d.begin();
  CHECK(give(d, Bytes{9, 9, 1, 0x03, 2}, next) == drivers::Rx::kMore);   // noise and another function
  d.begin();
  Bytes broken = modbus_reply(std::vector<unsigned>(42, 0));
  broken.back() ^= 0xFF;
  CHECK(give(d, broken, next) == drivers::Rx::kBad && std::string(d.error()) == "crc");
  d.begin();
  CHECK(d.timeout(next) == drivers::Rx::kBad);
  for (const unsigned state : {0u, 3u, 7u}) {
    d.begin();
    std::vector<unsigned> first(42, 0);
    first[0] = state;
    CHECK(give(d, modbus_reply(first), next) == drivers::Rx::kNext);
    CHECK(d.out().mode == (state == 0 ? 'S' : state == 3 ? 'F' : 0) && !d.out().has_pv2);
    CHECK(d.timeout(next) == drivers::Rx::kNext && d.timeout(next) == drivers::Rx::kNext);   // the other extra blocks
    CHECK(d.timeout(next) == drivers::Rx::kDone && !d.out().has_energy);
  }
  d.begin();
  CHECK(give(d, modbus_reply(std::vector<unsigned>(42, 0)), next) == drivers::Rx::kNext);
  const std::uint16_t crc = drivers::crc16_modbus(Bytes{1, 0x84, 0x02}.data(), 3);
  CHECK(give(d, Bytes{1, 0x84, 0x02, static_cast<std::uint8_t>(crc), static_cast<std::uint8_t>(crc >> 8)}, next) == drivers::Rx::kNext);   // a refused extra block is skipped
}

static void test_copy_and_modes_edges() {
  CHECK(has(backup::head("n1", "1.0.0", 5), "\"created_ms\":5"));
  CHECK(has(backup::tail("{\"a\":1}"), "\"can\":{\"a\":1}"));
  CHECK(std::string(voltronic::reported_qmod("T", true)) == "battery_test" && voltronic::reported_qmod("X", true) == nullptr);
  CHECK(voltronic::pi17::reported_mod("01") == nullptr && std::string(voltronic::pi17::reported_mod("05")) == "hybrid");
  ReplyBook book;
  CHECK(book.empty() && book.json() == "[]");
  book.put("q", std::string("a\x01\x7f\nb"));
  CHECK(has(book.json(), "a\\nb"));
  config::Settings s;
  s.can.enabled = true;
  s.can.led = 1;
  const std::size_t before = config::validate(s).size();
  s.ports[0].enabled = true;
  CHECK(config::validate(s).size() > before);
}


// The model name (QMN): a good answer reaches the message as `model_name`; a damaged one (a wrong CRC, a frame that is cut or has no start) never does, and never spoils the reading.
static void test_voltronic_model_name() {
  const auto frame = [](const std::string& text, int damage) {
    Bytes out(1, '(');
    out.insert(out.end(), text.begin(), text.end());
    const auto crc = voltronic::wire_crc(out.data(), out.size());
    out.push_back(crc[0]);
    out.push_back(crc[1]);
    out.push_back('\r');
    if (damage == 1) out[out.size() - 3] ^= 0x01;                       // the CRC no longer fits
    if (damage == 2) out.erase(out.begin() + 3);                        // a byte lost on the way: the length is wrong
    if (damage == 3) out[0] = '#';                                      // the start of the reply is damaged
    return out;
  };
  for (int damage = 0; damage <= 3; ++damage) {
    Poller poller(config::Kind::kVoltronic, "n1", "inverter", 5, 0, "pi30");
    poller.set_identity(true);
    poller.set_extended(true);
    std::uint64_t now = 0;
    bool named = false, reading = false;
    for (int i = 0; i < 4000; ++i) {
      now += 100;
      const Bytes tx = poller.next_tx(now);
      if (!tx.empty()) {
        const std::string command(tx.begin(), tx.end() - 3);
        const std::string text = command == "QPIGS" ? "230.0 50.0 230.0 50.0 0100 0090 002 400 52.00 000 080 0030 0000 000.0 00.00 00000 00010000 00 00 00000 010"
                                 : command == "QMOD" ? "L" : command == "QPIWS" ? "00000000000000000000000000000000" : command == "QMN" ? "VMIII-3000" : "NAK";
        const Bytes back = frame(text, command == "QMN" ? damage : 0);
        poller.on_rx(back.data(), back.size(), now + 10);
      }
      std::string topic, payload;
      if (poller.take_message(now, topic, payload)) {
        reading = true;
        if (has(payload, "\"model_name\":\"VMIII-3000\"")) named = true;
      }
    }
    CHECK(reading);
    CHECK(named == (damage == 0));
  }
}

int main() {
  test_refused_answers();
  test_growatt_refused_answers();
  test_copy_and_modes_edges();
  test_rs485_further();
  test_rs485_never_writes();
  test_voltronic_further();
  test_voltronic_model_name();
  test_the_list_of_readings_is_a_list();
  test_seplos();
  test_growatt();
  test_reported_mode();
  test_copy_has_no_secrets();
  test_reply_book_is_bounded();
  test_can_battery_in_the_summary();
  if (failures == 0) std::printf("readonly: all checks passed\n");
  return failures == 0 ? 0 : 1;
}
