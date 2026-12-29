// ARMOR-NODE-SOLAR - host tests of the battery read in the Growatt BMS protocol over RS485 (core/driver_growatt_bms.hpp): the frames with their CRC, the figures of every register the
// driver takes, the refusals, the short and damaged answers, a battery that is silent, and a fuzz run of a fixed seed. Read only: nothing but function 0x03 ever comes out of it.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
// The answers are made by hand from the public Growatt BMS RS485 protocol; nothing here has run on a real battery or a real line.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "../core/poller.hpp"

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
using drivers::GrowattBmsDriver;
using drivers::Rx;
using Bytes = std::vector<std::uint8_t>;
using Registers = std::vector<unsigned>;

static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
static bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }

static Bytes sealed(Bytes out) {
  const std::uint16_t crc = drivers::crc16_modbus(out.data(), out.size());
  out.push_back(static_cast<std::uint8_t>(crc));
  out.push_back(static_cast<std::uint8_t>(crc >> 8));
  return out;
}
// The answer of the battery at `address` to a question of sixteen registers.
static Bytes answer(unsigned address, const Registers& registers) {
  Bytes out{static_cast<std::uint8_t>(address), 0x03, static_cast<std::uint8_t>(registers.size() * 2)};
  for (const unsigned r : registers) { out.push_back(static_cast<std::uint8_t>(r >> 8)); out.push_back(static_cast<std::uint8_t>(r)); }
  return sealed(out);
}
static Bytes question(unsigned address, unsigned first) { return sealed({static_cast<std::uint8_t>(address), 0x03, static_cast<std::uint8_t>(first >> 8), static_cast<std::uint8_t>(first), 0x00, 0x10}); }
static Rx give(drivers::Driver& d, const Bytes& frame, Bytes& next) {
  Rx last = Rx::kMore;
  for (const std::uint8_t b : frame) {
    const Rx r = d.feed(b, next);
    if (r != Rx::kMore) last = r;
  }
  return last;
}

// 0x0010..0x001F: a battery charging at 12.50 A, 87 %, 52.80 V, 25 degrees, 50.00 A allowed in, 140.00 of 160.00 Ah, 33 cycles
static Registers readings() {
  Registers r(16, 0);
  r[0] = 120;                       // 0x0010 gauge current, 10 mA
  r[3] = 0x6A;                      // 0x0013 status: charging (2), balanced (8), discharge output (0x20) and charge output (0x40) on
  r[4] = 0;                         // 0x0014 error
  r[5] = 87;                        // 0x0015 state of charge
  r[6] = 5280;                      // 0x0016 voltage, 10 mV
  r[7] = 1250;                      // 0x0017 current, 10 mA
  r[8] = 25;                        // 0x0018 temperature
  r[9] = 5000;                      // 0x0019 charge current limit
  r[10] = 14000; r[11] = 16000;     // 0x001A, 0x001B remaining and full capacity, 10 mAh
  r[12] = 0x0102;                   // 0x001C hardware and software version
  r[14] = 33;                       // 0x001E cycles
  return r;
}
// 0x0020..0x002F: health 98, charge voltage 57.60 V, no warning, 100.00 A allowed out, the cells between 3301 and 3345 mV, sixteen in series
static Registers more() {
  Registers r(16, 0);
  r[0] = 98; r[1] = 5760; r[2] = 0; r[3] = 10000; r[4] = 0; r[5] = 3345; r[6] = 3301; r[7] = 3; r[8] = 11; r[9] = 16;
  return r;
}

static void test_the_questions() {
  GrowattBmsDriver d;
  d.set_bus({}, false);
  CHECK(d.addresses() == std::vector<std::uint8_t>{1});
  CHECK(!d.inverter());
  const Bytes first = d.begin();
  CHECK((first == Bytes{0x01, 0x03, 0x00, 0x10, 0x00, 0x10, 0x45, 0xC3}));   // 0x0010, sixteen registers, with its CRC
  CHECK((question(1, 0x0020) == Bytes{0x01, 0x03, 0x00, 0x20, 0x00, 0x10, 0x45, 0xCC}));
  Bytes next;
  CHECK(give(d, answer(1, readings()), next) == Rx::kNext && next == question(1, 0x0020));
  CHECK(std::string(d.command()) == "Growatt BMS registers 0x0020..0x002F");
  // an address of the list is the slave address as it stands
  d.set_bus({16, 3}, false);
  CHECK((d.begin() == Bytes{0x10, 0x03, 0x00, 0x10, 0x00, 0x10, 0x46, 0x82}));
  d.set_bus({0, 17, -1, 5}, false);
  CHECK(d.addresses() == std::vector<std::uint8_t>{5});
  // the guard: only function 0x03, one of the two blocks, sixteen registers, a battery of 1 to 16
  for (unsigned function = 0; function < 256; ++function)
    for (const unsigned address : {0u, 1u, 16u, 17u})
      CHECK(GrowattBmsDriver::request(static_cast<std::uint8_t>(address), static_cast<std::uint8_t>(function), 0x0010, 16).empty() == (function != 0x03 || address == 0 || address == 17));
  CHECK(GrowattBmsDriver::request(1, 0x03, 0x0013, 1).empty() && GrowattBmsDriver::request(1, 0x03, 0x0010, 17).empty() && GrowattBmsDriver::request(1, 0x03, 0x0030, 16).empty());
  CHECK(GrowattBmsDriver::request(1, 0x10, 0x0013, 1).empty() && GrowattBmsDriver::request(1, 0x06, 0x0013, 1).empty());
  CHECK(GrowattBmsDriver::request(2, 0x03, 0x0020, 16) == question(2, 0x0020));
}

static void test_a_whole_reading() {
  GrowattBmsDriver d;
  d.set_bus({}, false);
  Bytes next;
  d.begin();
  CHECK(give(d, answer(1, readings()), next) == Rx::kNext);
  CHECK(give(d, answer(1, more()), next) == Rx::kDone);
  CHECK(d.out().modules.size() == 1);
  const pylontech::Module& m = d.out().modules.front();
  CHECK(m.present && m.number == 1);
  CHECK(m.soc_percent == 87 && near(m.voltage_v, 52.80) && near(m.current_a, 12.50) && near(m.temperature_c, 25.0));
  CHECK(near(m.max_charge_a, 50.0) && near(m.max_discharge_a, 100.0));
  CHECK(near(m.capacity_ah, 140.0) && near(m.full_capacity_ah, 160.0) && m.cycles == 33 && m.health_percent == 98 && m.cell_count == 16);
  CHECK(near(m.cell_high_v, 3.345) && near(m.cell_low_v, 3.301));
  CHECK(m.base_state == "Charge" && m.system_alarm_state == "Normal" && !m.protecting && m.cell_flags.empty());
  CHECK(m.has_voltage && m.has_current && m.has_temperature && m.left_out.empty());
  const pylontech::SystemSheet& s = d.out().system;
  CHECK(s.valid && near(s.charge_voltage_v, 57.60) && near(s.charge_current_a, 50.0) && near(s.discharge_current_a, 100.0));
  CHECK(s.charge_allowed == 1 && s.discharge_allowed == 1 && s.force_charge == 0);
  // what the battery said, as it came, for the copy the owner can export
  CHECK(d.replies().size() == 2 && has(d.replies().json(), "0x0015=0057") && has(d.replies().json(), "0x0016=14A0") && has(d.replies().json(), "0x0021=1680"));
  // the message of the node
  const std::string json = battery_json("sim", "growatt", 1000, d.out().modules, 0, &d.out().system);
  CHECK(has(json, "\"modules\":1") && has(json, "\"soc_percent\":87") && has(json, "\"cycles\":33") && has(json, "\"health_percent\":98") && has(json, "\"cell_count\":16"));
  CHECK(has(json, "\"voltage_v\":52.8") && has(json, "\"cell_min_v\":3.301") && has(json, "\"cell_max_v\":3.345") && has(json, "\"max_charge_a\":50") && has(json, "\"max_discharge_a\":100"));
  CHECK(has(json, "\"charge_voltage_v\":57.6") && has(json, "\"alarm\":false") && has(json, "\"state\":\"Charge\""));
}

static void test_signs_and_states() {
  GrowattBmsDriver d;
  d.set_bus({}, false);
  Bytes next;
  Registers r = readings();
  r[3] = 0x23;                      // discharging (3), discharge output on, charge output off
  r[7] = 0x10000 - 1250;            // 0xFB1E: -12.50 A
  r[8] = 0xFFFB;                    // -5 degrees as a 16-bit two's complement register
  r[9] = 0;
  d.begin();
  give(d, answer(1, r), next);
  give(d, answer(1, more()), next);
  pylontech::Module m = d.out().modules.front();
  CHECK(near(m.current_a, -12.50) && near(m.temperature_c, -5.0) && m.base_state == "Dischg");
  CHECK(d.out().system.charge_allowed == 0 && d.out().system.discharge_allowed == 1 && near(m.max_charge_a, 0.0));
  r[8] = 0x00FB;                    // the same temperature in a register with a zero first byte
  r[3] = 0x01;                      // stand by
  r[3] |= 0x1000;                   // and asking to be charged by force
  d.begin();
  give(d, answer(1, r), next);
  give(d, answer(1, more()), next);
  m = d.out().modules.front();
  CHECK(near(m.temperature_c, -5.0) && m.base_state == "Idle" && d.out().system.force_charge == 1);
  r[3] = 0x00;                      // soft start
  d.begin();
  give(d, answer(1, r), next);
  give(d, answer(1, more()), next);
  CHECK(d.out().modules.front().base_state == "Idle");
  // a state of charge above 100, a full capacity of zero and 0x8000 as a current: the first two are left out, the third is the lowest number of its kind, and the rest of the reading goes
  r = readings();
  r[5] = 200; r[6] = 0xFFFF; r[11] = 0; r[7] = 0x8000;
  d.begin();
  give(d, answer(1, r), next);
  give(d, answer(1, more()), next);
  m = d.out().modules.front();
  CHECK(m.soc_percent == -1 && m.full_capacity_ah < 0 && m.capacity_ah < 0 && m.cycles == 33 && near(m.current_a, -327.68));
}

static void test_errors_warnings_and_health() {
  GrowattBmsDriver d;
  d.set_bus({}, false);
  Bytes next;
  Registers r = readings();
  r[3] = 0x6A | 0x04;              // the error byte is valid
  r[4] = 0x0001 | 0x0008 | 0x4000;  // over current on discharge, under voltage, environment under temperature
  Registers extra = more();
  extra[0] = 0x80 | 97;             // bit 7 is a flag of the document, bits 0 to 6 the health
  extra[2] = 0x0010 | 0x4000;       // a warning of high discharge current; bit 14 is the kind of cell, not a warning
  extra[4] = 0x0004;                // no serial number
  d.begin();
  give(d, answer(1, r), next);
  CHECK(give(d, answer(1, extra), next) == Rx::kDone);
  pylontech::Module m = d.out().modules.front();
  CHECK(m.protecting && m.system_alarm_state == "Alarm" && m.health_percent == 97);
  const auto flagged = [&m](const char* word) { for (const auto& f : m.cell_flags) if (f.word == word) return true; return false; };
  CHECK(flagged("OverCurrentDsg") && flagged("UnderVoltage") && flagged("EnvUnderTemp") && flagged("DsgCurrentHigh") && flagged("NoSerial") && m.cell_flags.size() == 5);
  const std::string json = battery_json("sim", "growatt", 1000, d.out().modules, 0, &d.out().system);
  CHECK(has(json, "\"alarm\":true") && has(json, "OverCurrentDsg") && has(json, "NoSerial"));
  // the error word does not count when the status does not say it is valid
  r[3] = 0x6A;
  extra[2] = 0;
  extra[4] = 0;
  d.begin();
  give(d, answer(1, r), next);
  give(d, answer(1, extra), next);
  m = d.out().modules.front();
  CHECK(!m.protecting && m.system_alarm_state == "Normal" && m.cell_flags.empty());
  // a warning alone raises the alarm of the module, and all the names fit a flag
  extra[2] = 0x3FFF;
  d.begin();
  give(d, answer(1, r), next);
  give(d, answer(1, extra), next);
  m = d.out().modules.front();
  CHECK(!m.protecting && m.system_alarm_state == "Alarm" && m.cell_flags.size() == 8);
  for (const char* name : GrowattBmsDriver::kErrorNames) CHECK(std::string(name).size() <= 16 && name[0] != 0);
  for (const char* name : GrowattBmsDriver::kWarningNames) CHECK(std::string(name).size() <= 16 && name[0] != 0);
  for (const char* name : GrowattBmsDriver::kExtendedNames) CHECK(std::string(name).size() <= 16 && name[0] != 0);
}

static void test_refused_short_and_damaged_answers() {
  Bytes next;
  {   // a refusal (the exception of Modbus: function 0x83), a damaged CRC and silence end the cycle of a lone battery
    GrowattBmsDriver d;
    d.set_bus({}, false);
    d.begin();
    CHECK(give(d, sealed({0x01, 0x83, 0x02}), next) == Rx::kBad && std::string(d.error()) == "nak");
    d.begin();
    Bytes broken = answer(1, readings());
    broken[10] ^= 0x40;
    CHECK(give(d, broken, next) == Rx::kBad && std::string(d.error()) == "crc");
    d.begin();
    Bytes bad_tail = answer(1, readings());
    bad_tail.back() ^= 0xFF;
    CHECK(give(d, bad_tail, next) == Rx::kBad && std::string(d.error()) == "crc");
    d.begin();
    CHECK(d.timeout(next) == Rx::kBad && std::string(d.error()) == "timeout");
    // a short answer (the line was cut) is no answer: it times out
    d.begin();
    Bytes cut = answer(1, readings());
    cut.resize(30);
    CHECK(give(d, cut, next) == Rx::kMore && d.timeout(next) == Rx::kBad && std::string(d.error()) == "timeout");
    // a byte count that is not that of sixteen registers is not this question's answer
    d.begin();
    Bytes wrong = sealed({0x01, 0x03, 0x1E});
    CHECK(give(d, wrong, next) == Rx::kMore && d.timeout(next) == Rx::kBad);
    // the answer of another address is not for this battery
    d.begin();
    CHECK(give(d, answer(2, readings()), next) == Rx::kMore && d.timeout(next) == Rx::kBad);
    // our own question heard back on the half-duplex line is dropped, and so is noise before the answer
    const Bytes asked = d.begin();
    CHECK(give(d, asked, next) == Rx::kMore);
    Bytes noisy{0x55, 0x00, 0xFF};
    for (const std::uint8_t b : answer(1, readings())) noisy.push_back(b);
    CHECK(give(d, noisy, next) == Rx::kNext && next == question(1, 0x0020));
    CHECK(give(d, question(1, 0x0020), next) == Rx::kMore);
    CHECK(give(d, Bytes(600, 0x5A), next) == Rx::kMore);
  }
  {   // the second block only adds: refused, the reading goes out without it, and after two such cycles it is not asked until much later
    GrowattBmsDriver d;
    d.set_bus({}, false);
    int cycles_with_more = 0;
    for (int cycle = 0; cycle < 130; ++cycle) {
      next.clear();
      d.begin();
      CHECK(give(d, answer(1, readings()), next) != Rx::kMore);
      if (next == question(1, 0x0020)) {
        ++cycles_with_more;
        CHECK(give(d, sealed({0x01, 0x83, 0x02}), next) == Rx::kDone);
        CHECK(d.out().modules.size() == 1 && d.out().modules.front().health_percent == -1 && d.out().modules.front().max_discharge_a < 0);
      } else {
        CHECK(d.out().modules.size() == 1);
      }
    }
    CHECK(cycles_with_more == 4);   // the first two, and the cycles 60 and 120 that ask again
  }
  {   // and when the second block answers again at the cycle that asks, it is back in every cycle after it
    GrowattBmsDriver d;
    d.set_bus({}, false);
    for (int cycle = 0; cycle < 63; ++cycle) {
      next.clear();
      d.begin();
      give(d, answer(1, readings()), next);
      const bool asked_more = next == question(1, 0x0020);
      CHECK(asked_more == (cycle < 2 || cycle >= 60));
      if (!asked_more) continue;
      give(d, cycle == 60 || cycle > 60 ? answer(1, more()) : sealed({0x01, 0x83, 0x02}), next);
      CHECK((d.out().modules.front().health_percent == 98) == (cycle >= 60));
    }
  }
  {   // several batteries: the one that is silent is left out, the others are read; if none answers the cycle fails
    GrowattBmsDriver d;
    d.set_bus({3, 4}, false);
    CHECK(d.begin() == question(3, 0x0010));
    CHECK(d.timeout(next) == Rx::kNext && next == question(4, 0x0010));
    CHECK(give(d, answer(4, readings()), next) == Rx::kNext && next == question(4, 0x0020));
    CHECK(give(d, answer(4, more()), next) == Rx::kDone);
    CHECK(d.out().modules.size() == 1 && d.out().modules.front().number == 2 && d.out().modules.front().health_percent == 98);   // the silent first one leaves a gap
    d.begin();
    CHECK(give(d, answer(3, readings()), next) == Rx::kNext && give(d, answer(3, more()), next) == Rx::kNext && next == question(4, 0x0010));
    CHECK(give(d, answer(4, readings()), next) == Rx::kNext && give(d, answer(4, more()), next) == Rx::kDone && d.out().modules.size() == 2 && d.out().modules[1].number == 2);
    d.begin();
    CHECK(d.timeout(next) == Rx::kNext);
    CHECK(d.timeout(next) == Rx::kBad && std::string(d.error()) == "timeout");
  }
}

// A made-up battery at address 1 behind a Poller: the questions that go out, the message that comes out.
static void test_the_poller_and_the_settings() {
  Poller poller(config::Kind::kPylontech, "n1", "bms", 5, 0, "growatt-bms");
  poller.set_bus("", "pylontech");
  Bytes tx = poller.next_tx(1000);
  CHECK(tx == question(1, 0x0010));
  const Bytes a = answer(1, readings());
  poller.on_rx(a.data(), a.size(), 1100);
  tx = poller.next_tx(1100);
  CHECK(tx == question(1, 0x0020));
  const Bytes b = answer(1, more());
  poller.on_rx(b.data(), b.size(), 1200);
  CHECK(poller.ready() && poller.is_inverter() == false);
  std::string topic, payload;
  CHECK(poller.take_message(5000, topic, payload) && !topic.empty());
  CHECK(has(payload, "\"kind\":\"battery\"") && has(payload, "\"soc_percent\":87") && has(payload, "\"cell_count\":16") && has(payload, "\"cycles\":33"));
  CHECK(poller.state(1300) == "reporting" && poller.stats().replies_ok == 2);
  // the addresses of the port
  Poller two(config::Kind::kPylontech, "n1", "bms", 5, 0, "growatt-bms");
  two.set_bus("6,7", "pylontech");
  CHECK(two.next_tx(1000) == question(6, 0x0010));
  // the port settings: the speed of the protocol, the frames on RS485, and the driver
  config::PortConfig port;
  port.kind = "pylontech";
  port.dialect = "growatt-bms";
  CHECK(config::effective_baud(port) == 9600 && config::pylontech_on_rs485(port.dialect));
  port.dialect = "rs485";
  CHECK(config::effective_baud(port) == 115200);
  port.dialect = "auto";
  CHECK(config::effective_baud(port) == 115200 && !config::pylontech_on_rs485(port.dialect));
  port.dialect = "growatt-bms";
  port.baud = 19200;
  CHECK(config::effective_baud(port) == 19200);
  CHECK(protocols::make_driver(config::Kind::kPylontech, "growatt-bms") != nullptr && protocols::make_driver(config::Kind::kPylontech, "growatt-bms")->inverter() == false);
  CHECK(std::string("growatt-bms").size() <= 12);   // what the settings keep of a dialect
}

// A fixed seed: whatever comes back (silence, noise, frames of the right shape with a wrong figure or a wrong CRC), nothing but a reading question goes out and every figure is held to its limits.
struct Rng {
  std::uint64_t state = 0x2545F4914F6CDD1DULL;
  std::uint64_t next() {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
  }
  std::uint32_t below(std::uint32_t n) { return static_cast<std::uint32_t>(next() % n); }
};

static bool is_a_reading_question(const Bytes& f) {
  if (f.size() != 8 || f[1] != 0x03 || f[0] < 1 || f[0] > 16 || f[2] != 0x00 || f[4] != 0x00 || f[5] != 0x10 || (f[3] != 0x10 && f[3] != 0x20)) return false;
  const std::uint16_t crc = drivers::crc16_modbus(f.data(), 6);
  return f[6] == static_cast<std::uint8_t>(crc) && f[7] == static_cast<std::uint8_t>(crc >> 8);
}

static void test_fuzz_with_a_fixed_seed() {
  Rng rng;
  std::size_t done = 0, bad = 0, questions = 0;
  for (int round = 0; round < 3000; ++round) {
    GrowattBmsDriver d;
    std::vector<int> list;
    for (std::uint32_t i = 0, n = 1 + rng.below(3); i < n; ++i) list.push_back(static_cast<int>(1 + rng.below(16)));
    d.set_bus(list, false);
    for (int cycle = 0; cycle < 3; ++cycle) {
      Bytes asked = d.begin(), next;
      CHECK(is_a_reading_question(asked));
      for (int step = 0; step < 60; ++step) {
        Rx result = Rx::kMore;
        switch (rng.below(5)) {
          case 0: result = d.timeout(next); break;
          case 1: {   // noise
            for (std::uint32_t i = 0, n = 1 + rng.below(50); i < n && result == Rx::kMore; ++i) result = d.feed(static_cast<std::uint8_t>(rng.next()), next);
            break;
          }
          default: {   // a frame of the right shape, with random registers, maybe the wrong address, a refusal or a damaged CRC
            Registers r(16);
            for (unsigned& v : r) v = rng.below(4) == 0 ? rng.below(0x10000) : rng.below(200);
            Bytes frame = rng.below(6) == 0 ? sealed({asked[0], 0x83, static_cast<std::uint8_t>(rng.below(5))}) : answer(rng.below(8) == 0 ? rng.below(20) : asked[0], r);
            if (rng.below(7) == 0) frame[rng.below(static_cast<std::uint32_t>(frame.size()))] ^= static_cast<std::uint8_t>(1 + rng.below(255));
            if (rng.below(9) == 0) frame.resize(rng.below(static_cast<std::uint32_t>(frame.size())));
            for (std::size_t i = 0; i < frame.size() && result == Rx::kMore; ++i) result = d.feed(frame[i], next);
            break;
          }
        }
        if (result == Rx::kNext) {
          ++questions;
          CHECK(is_a_reading_question(next));
          asked = next;
        } else if (result == Rx::kDone) {
          ++done;
          const auto& modules = d.out().modules;
          CHECK(!modules.empty() && modules.size() <= list.size());
          for (const pylontech::Module& m : modules) {
            CHECK(m.soc_percent >= -1 && m.soc_percent <= 100 && m.cycles >= -1 && m.cycles <= 1000000 && m.health_percent >= -1 && m.health_percent <= 100);
            CHECK(pylontech::within(m.voltage_v, 0, 1000) && pylontech::within(m.current_a, -1000, 1000) && pylontech::within(m.temperature_c, -50, 200));
            CHECK(m.cell_flags.size() <= 8 && m.cell_count >= -1 && m.cell_count <= 32);
            CHECK(m.max_charge_a == -1 || pylontech::within(m.max_charge_a, 0, 1000));
          }
          break;
        } else if (result == Rx::kBad) {
          ++bad;
          CHECK(d.error()[0] != 0);
          break;
        }
      }
    }
  }
  std::printf("growatt bms fuzz: %zu readings, %zu failed cycles, %zu follow-up questions\n", done, bad, questions);
  CHECK(done > 0 && bad > 0 && questions > 0);
}

int main() {
  test_the_questions();
  test_a_whole_reading();
  test_signs_and_states();
  test_errors_warnings_and_health();
  test_refused_short_and_damaged_answers();
  test_the_poller_and_the_settings();
  test_fuzz_with_a_fixed_seed();
  std::printf("growatt_bms: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
