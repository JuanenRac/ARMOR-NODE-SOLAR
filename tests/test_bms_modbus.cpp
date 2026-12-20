// ARMOR-NODE-SOLAR - the four Modbus battery readers (PACE, DALY, JK, Seplos V3) and the guard that none of them can build a write.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// Every answer is built here from the register tables of the public documents named in core/driver_bms_modbus.hpp. No equipment has been connected.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../core/poller.hpp"

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::printf("FAIL line %d: %s\n", __LINE__, #condition); ++failures; } } while (0)

using namespace armor;
using namespace armor::solar;
using Bytes = std::vector<std::uint8_t>;
using Registers = std::vector<unsigned>;
using drivers::BmsMap;
using drivers::BmsModbusDriver;
using drivers::Rx;

static bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }

static Bytes sealed(Bytes out) {
  const std::uint16_t crc = drivers::crc16_modbus(out.data(), out.size());
  out.push_back(static_cast<std::uint8_t>(crc));
  out.push_back(static_cast<std::uint8_t>(crc >> 8));
  return out;
}
static Bytes reply(const BmsModbusDriver& d, const Registers& registers) {
  Bytes out{d.address(), d.function(), static_cast<std::uint8_t>(registers.size() * 2)};
  for (const unsigned r : registers) { out.push_back(static_cast<std::uint8_t>(r >> 8)); out.push_back(static_cast<std::uint8_t>(r)); }
  return sealed(out);
}
static Rx give(drivers::Driver& d, const Bytes& frame, Bytes& next) {
  Rx last = Rx::kMore;
  for (const std::uint8_t b : frame) {
    const Rx r = d.feed(b, next);
    if (r != Rx::kMore) last = r;
  }
  return last;
}
static Bytes expected(const BmsModbusDriver& d, unsigned first, unsigned count) {
  return sealed({d.address(), d.function(), static_cast<std::uint8_t>(first >> 8), static_cast<std::uint8_t>(first), static_cast<std::uint8_t>(count >> 8), static_cast<std::uint8_t>(count)});
}

static void test_pace() {
  BmsModbusDriver d(BmsMap::kPace);
  Bytes next;
  CHECK(!d.inverter() && d.begin() == expected(d, 0, 37));
  Registers r(37, 0);
  r[0] = 0xFD5C; r[1] = 5280; r[2] = 79; r[3] = 99; r[4] = 13390; r[5] = 17000; r[7] = 70; r[10] = 1;
  for (int i = 15; i < 31; ++i) r[static_cast<std::size_t>(i)] = 3300;
  r[31] = 251; r[32] = 0xFFCE; r[33] = 200; r[34] = 3000;
  CHECK(give(d, reply(d, r), next) == Rx::kDone);
  const pylontech::Module& m = d.out().modules.front();
  CHECK(near(m.current_a, -6.76) && near(m.voltage_v, 52.80) && m.soc_percent == 79 && m.health_percent == 99 && m.cycles == 70);
  CHECK(near(m.capacity_ah, 133.90) && near(m.full_capacity_ah, 170.00) && m.cells_v.size() == 16 && m.cell_count == 16);
  CHECK(m.temperatures_c.size() == 3 && near(m.temperatures_c[1], -5.0) && m.protecting && m.manufacturer == "PACE");
}

static void test_daly() {
  BmsModbusDriver d(BmsMap::kDaly);
  Bytes next;
  CHECK(d.begin() == expected(d, 0, 62) && d.address() == 0xD2);
  Registers r(62, 0);
  for (int i = 0; i < 16; ++i) r[static_cast<std::size_t>(i)] = 3290;
  r[0x20] = 65; r[0x21] = 30; r[0x28] = 528; r[0x29] = 29900; r[0x2A] = 755; r[0x2F] = 2; r[0x30] = 1000; r[0x31] = 16; r[0x32] = 2; r[0x33] = 12;
  CHECK(give(d, reply(d, r), next) == Rx::kDone);
  const pylontech::Module& m = d.out().modules.front();
  CHECK(near(m.voltage_v, 52.8) && near(m.current_a, -10.0) && m.soc_percent == 76 && m.cycles == 12 && near(m.capacity_ah, 100.0));
  CHECK(m.cells_v.size() == 16 && m.temperatures_c.size() == 2 && near(m.temperatures_c[1], -10) && m.base_state == "Dischg" && m.system_alarm_state == "Normal");
  // more cells and sensors than there can be, charging, and a fault
  d.begin();
  r[0x2F] = 1; r[0x31] = 200; r[0x32] = 50; r[0x3D] = 4;
  CHECK(give(d, reply(d, r), next) == Rx::kDone);
  CHECK(d.out().modules.front().base_state == "Charge" && d.out().modules.front().system_alarm_state == "Alarm");
  d.begin();
  r[0x2F] = 0;
  CHECK(give(d, reply(d, r), next) == Rx::kDone && d.out().modules.front().base_state == "Idle");
}

static void test_jk() {
  BmsModbusDriver d(BmsMap::kJk);
  Bytes next;
  CHECK(d.begin() == expected(d, 0x1200, 32));
  Registers cells(32, 0);
  for (int i = 0; i < 16; ++i) cells[static_cast<std::size_t>(i)] = 3310;
  CHECK(give(d, reply(d, cells), next) == Rx::kNext && next == expected(d, 0x128A, 24));
  // bytes 0x8A..0xB9 of the document, two per register
  Registers r(24, 0);
  r[3] = 0; r[4] = 52960;                     // 0x90: total voltage, mV
  r[7] = 0xFFFF; r[8] = 0xEC78;               // 0x98: current, -5000 mA
  r[9] = 251; r[10] = 0xFFCE;                 // 0x9C, 0x9E: temperatures
  r[12] = 0x0010;                             // 0xA0: alarms
  r[14] = 0x0048;                             // 0xA6: balance state, state of charge 72
  r[15] = 3; r[16] = 0x0D40;                  // 0xA8: remaining, 200000 mAh
  r[17] = 4; r[18] = 0x45C0;                  // 0xAC: full, 280000 mAh
  r[20] = 25;                                 // 0xB0: cycles
  r[23] = 0x6300;                             // 0xB8: state of health 99
  CHECK(give(d, reply(d, r), next) == Rx::kDone);
  const pylontech::Module& m = d.out().modules.front();
  CHECK(near(m.voltage_v, 52.96) && near(m.current_a, -5.0) && m.soc_percent == 72 && m.health_percent == 99 && m.cycles == 25);
  CHECK(near(m.capacity_ah, 200.0) && near(m.full_capacity_ah, 280.0) && m.cells_v.size() == 16 && m.temperatures_c.size() == 2 && m.protecting && m.manufacturer == "JK");
}

static void test_seplos_v3() {
  BmsModbusDriver d(BmsMap::kSeplosV3);
  Bytes next;
  CHECK(d.begin() == expected(d, 0x1000, 17) && d.address() == 0 && d.function() == 0x04);
  Registers pack(17, 0);
  pack[0] = 5280; pack[1] = 0xFE0C; pack[2] = 13440; pack[3] = 28000; pack[5] = 480; pack[6] = 999; pack[7] = 25;
  Bytes noisy{0x00, 0x00, 0x00, 0x04, 0x07};
  for (const std::uint8_t b : reply(d, pack)) noisy.push_back(b);
  CHECK(give(d, noisy, next) == Rx::kNext && next == expected(d, 0x1100, 26));
  Registers cells(26, 0);
  for (int i = 0; i < 16; ++i) cells[static_cast<std::size_t>(i)] = 3300;
  cells[16] = 2982; cells[17] = 3031;
  CHECK(give(d, reply(d, cells), next) == Rx::kDone);
  const pylontech::Module& m = d.out().modules.front();
  CHECK(near(m.voltage_v, 52.8) && near(m.current_a, -5.0) && near(m.capacity_ah, 134.4) && near(m.full_capacity_ah, 280.0));
  CHECK(m.soc_percent == 48 && m.health_percent == 100 && m.cycles == 25 && m.cells_v.size() == 16 && m.temperatures_c.size() == 2 && near(m.temperatures_c[0], 25.05));
}

static void test_refused_and_cut_answers() {
  for (const BmsMap map : {BmsMap::kPace, BmsMap::kDaly, BmsMap::kJk, BmsMap::kSeplosV3}) {
    BmsModbusDriver d(map);
    Bytes next;
    const Bytes asked = d.begin();
    CHECK(give(d, asked, next) == Rx::kMore);   // its own request, heard back
    d.begin();
    CHECK(give(d, sealed({d.address(), static_cast<std::uint8_t>(d.function() | 0x80), 0x02}), next) == Rx::kBad && std::string(d.error()) == "nak");
    d.begin();
    Bytes broken = sealed({d.address(), static_cast<std::uint8_t>(d.function() | 0x80), 0x02});
    broken.back() ^= 0xFF;
    CHECK(give(d, broken, next) == Rx::kBad && std::string(d.error()) == "crc");
    d.begin();
    CHECK(d.timeout(next) == Rx::kBad && std::string(d.error()) == "timeout");
    d.begin();
    CHECK(give(d, Bytes(600, 0x5A), next) == Rx::kMore);
  }
}

// The guard: no function that writes can be built, and every request of every map reads.
static void test_never_writes() {
  for (unsigned function = 0; function < 256; ++function)
    CHECK(BmsModbusDriver::request(1, static_cast<std::uint8_t>(function), 0, 1).empty() == (function != 0x03 && function != 0x04));
  for (const BmsMap map : {BmsMap::kPace, BmsMap::kDaly, BmsMap::kJk, BmsMap::kSeplosV3}) {
    BmsModbusDriver d(map);
    for (int cycle = 0; cycle < 20; ++cycle) {
      Bytes request = d.begin(), next;
      for (int guard = 0; guard < 4; ++guard) {
        CHECK(request.size() == 8 && (request[1] == 0x03 || request[1] == 0x04));
        const Registers zeros(static_cast<std::size_t>(request[4] * 256 + request[5]), 0);
        if (give(d, reply(d, zeros), next) != Rx::kNext) break;
        request = next;
      }
    }
  }
}

// What a port asks: the four dialects give their driver, and the speed of the port is the one of the protocol.
static void test_ports() {
  const struct { config::Kind kind; const char* id; const char* dialect; int baud; unsigned first_byte, function; } ports[] = {
      {config::Kind::kPace, "pace", "modbus", 9600, 0x01, 0x03},
      {config::Kind::kDaly, "daly", "modbus", 9600, 0xD2, 0x03},
      {config::Kind::kJk, "jk", "modbus", 115200, 0x01, 0x03},
      {config::Kind::kSeplos, "seplos", "v3", 19200, 0x00, 0x04}};
  for (const auto& port : ports) {
    Poller poller(port.kind, "n1", "bms", 5, 0, port.dialect);
    const Bytes tx = poller.next_tx(1000);
    CHECK(tx.size() == 8 && tx[0] == port.first_byte && tx[1] == port.function);
    config::PortConfig settings;
    settings.kind = port.id;
    settings.dialect = port.dialect;
    CHECK(config::effective_baud(settings) == port.baud);
  }
  config::PortConfig plain;
  plain.kind = "seplos";
  CHECK(config::effective_baud(plain) == 9600);
}

int main() {
  test_pace();
  test_daly();
  test_jk();
  test_seplos_v3();
  test_refused_and_cut_answers();
  test_never_writes();
  test_ports();
  if (failures == 0) std::printf("bms_modbus: all checks passed\n");
  return failures == 0 ? 0 : 1;
}
