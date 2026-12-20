// ARMOR-NODE-SOLAR - host tests of the decoder of the JK BMS Bluetooth frames (core/jk_ble.hpp). The transport is not wired, so these are the only proof it has.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
// The frames are built here from the layout of the public protocol note (the places of each number); no battery was read.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../core/jk_ble.hpp"
#include "../core/json.hpp"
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

using namespace armor;
using namespace armor::solar;
using Bytes = std::vector<std::uint8_t>;

static bool near(double a, double b, double tolerance = 1e-9) { return std::fabs(a - b) <= tolerance; }

static Bytes blank(std::uint8_t type) {
  Bytes f(jkble::kFrameLength, 0);
  for (std::size_t i = 0; i < 4; ++i) f[i] = jkble::kStart[i];
  f[4] = type;
  return f;
}
static void put16(Bytes& f, std::size_t at, std::uint32_t v) { f[at] = static_cast<std::uint8_t>(v); f[at + 1] = static_cast<std::uint8_t>(v >> 8); }
static void put32(Bytes& f, std::size_t at, std::uint32_t v) { put16(f, at, v & 0xFFFF); put16(f, at + 2, v >> 16); }
static void seal(Bytes& f) { f[jkble::kFrameLength - 1] = jkble::checksum(f.data(), jkble::kFrameLength - 1); }
static void put_text(Bytes& f, std::size_t at, const std::string& text) { for (std::size_t i = 0; i < text.size(); ++i) f[at + i] = static_cast<std::uint8_t>(text[i]); }

// A cell information frame of a 8-cell battery: 26.4 V, discharging 12.5 A, 69 % of 100 Ah.
static Bytes cell_frame() {
  Bytes f = blank(jkble::kCellInfo);
  const std::uint32_t cells[8] = {3287, 3291, 3285, 3327, 3328, 3285, 3284, 3296};
  for (std::size_t i = 0; i < 8; ++i) put16(f, 6 + 2 * i, cells[i]);
  put32(f, 70, 0xFF);
  put16(f, 144, 361);                 // the board: 36.1 C
  put32(f, 150, 26381);
  put32(f, 158, static_cast<std::uint32_t>(-12500));
  put16(f, 162, 297); put16(f, 164, 298);
  put32(f, 166, 0);
  put16(f, 170, static_cast<std::uint32_t>(-2019));
  f[172] = 2;
  f[173] = 69;
  put32(f, 174, 69554); put32(f, 178, 100000); put32(f, 182, 12);
  f[190] = 98;
  f[198] = 1; f[199] = 1;
  seal(f);
  return f;
}

static void test_frames_and_checksum() {
  Bytes f = cell_frame();
  CHECK(jkble::frame_ok(f.data(), f.size()));
  CHECK(jkble::checksum(f.data(), 3) == static_cast<std::uint8_t>(0x55 + 0xAA + 0xEB));
  Bytes broken = f;
  broken[100] ^= 1;
  CHECK(!jkble::frame_ok(broken.data(), broken.size()));
  Bytes header = f;
  header[0] = 0xAA;
  seal(header);
  CHECK(!jkble::frame_ok(header.data(), header.size()));
  CHECK(!jkble::frame_ok(f.data(), f.size() - 1));
  // decoding refuses a frame that is damaged or of another kind
  pylontech::Module m;
  CHECK(!jkble::decode_cell_info(broken.data(), broken.size(), m));
  Bytes settings = blank(jkble::kSettings);
  seal(settings);
  CHECK(!jkble::decode_cell_info(settings.data(), settings.size(), m));
}

static void test_assembler() {
  const Bytes f = cell_frame();
  // the notifications of the Bluetooth link: 20 bytes each, with the text the module sends on its own and the acknowledgement of a command in between
  jkble::Assembler a;
  const std::string at = "AT\r\n";
  for (const char c : at) CHECK(!a.feed(static_cast<std::uint8_t>(c)));
  const Bytes ack = {0xAA, 0x55, 0x90, 0xEB, 0xC8, 0x01, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x44};
  std::size_t used = 0;
  CHECK(!a.feed(ack.data(), ack.size(), &used) && used == ack.size());
  unsigned completed = 0;
  for (std::size_t at_byte = 0; at_byte < f.size(); at_byte += 20) {
    const std::size_t n = f.size() - at_byte < 20 ? f.size() - at_byte : 20;
    if (a.feed(f.data() + at_byte, n)) ++completed;
    if (at_byte == 120) {   // text between two pieces of a frame is part of the frame as far as the stream goes
      for (const char c : at) a.feed(static_cast<std::uint8_t>(c));
    }
  }
  // the AT text in the middle of the frame spoils its checksum: nothing is delivered, and it is counted
  CHECK(completed == 0 && a.bad_checksum() == 1);
  // the same without the text in the middle: one frame, whole
  jkble::Assembler b;
  completed = 0;
  for (std::size_t at_byte = 0; at_byte < f.size(); at_byte += 20) {
    const std::size_t n = f.size() - at_byte < 20 ? f.size() - at_byte : 20;
    if (b.feed(f.data() + at_byte, n)) ++completed;
  }
  CHECK(completed == 1 && b.type() == jkble::kCellInfo && b.bad_checksum() == 0 && jkble::frame_ok(b.frame(), jkble::kFrameLength));
  // the text and the acknowledgement BEFORE the frame, and the start of the next frame in the same notification as the end of the first
  jkble::Assembler c;
  Bytes stream;
  for (const char ch : at) stream.push_back(static_cast<std::uint8_t>(ch));
  stream.insert(stream.end(), ack.begin(), ack.end());
  stream.insert(stream.end(), f.begin(), f.end());
  Bytes second = blank(jkble::kDeviceInfo);
  put_text(second, 6, "JK_B2A8S20P");
  seal(second);
  stream.insert(stream.end(), second.begin(), second.end());
  unsigned frames = 0, kinds = 0;
  for (const std::uint8_t byte : stream) if (c.feed(byte)) { ++frames; kinds = kinds * 10 + c.type(); }
  CHECK(frames == 2 && kinds == 23 && c.bad_checksum() == 0);
  // a frame cut short by the start of the next one: the next is whole, the cut one is not delivered
  jkble::Assembler d;
  Bytes cut(f.begin(), f.begin() + 150);
  cut.insert(cut.end(), second.begin(), second.end());
  frames = 0;
  for (const std::uint8_t byte : cut) if (d.feed(byte)) { ++frames; CHECK(d.type() == jkble::kDeviceInfo); }
  CHECK(frames == 1 && d.restarts() == 1);
  // a damaged frame is thrown away and the next one still comes
  jkble::Assembler e;
  Bytes damaged = f;
  damaged[200] ^= 0x10;
  frames = 0;
  for (const std::uint8_t byte : damaged) CHECK(!e.feed(byte));
  for (const std::uint8_t byte : f) if (e.feed(byte)) ++frames;
  CHECK(frames == 1 && e.bad_checksum() == 1);
  // noise that never holds the start sequence delivers nothing
  jkble::Assembler g;
  for (int i = 0; i < 2000; ++i) CHECK(!g.feed(static_cast<std::uint8_t>((i * 7) & 0x7F)));
}

static void test_cell_info() {
  const Bytes f = cell_frame();
  pylontech::Module m;
  jkble::CellInfo info;
  CHECK(jkble::decode_cell_info(f.data(), f.size(), m, &info));
  CHECK(m.present && m.number == 1 && m.cell_count == 8 && m.cells_v.size() == 8);
  CHECK(near(m.cells_v[0], 3.287) && near(m.cells_v[7], 3.296) && near(m.cell_low_v, 3.284) && near(m.cell_high_v, 3.328));
  CHECK(near(m.voltage_v, 26.381) && near(m.current_a, -12.5) && m.has_power && near(m.power_w, 26.381 * -12.5, 1e-6));
  CHECK(m.base_state == "Dischg");
  CHECK(m.temperatures_c.size() == 3 && near(m.temperatures_c[0], 29.7) && near(m.temperatures_c[1], 29.8) && near(m.temperatures_c[2], 36.1) && m.has_temperature);
  CHECK(near(m.temperature_low_c, 29.7) && near(m.temperature_high_c, 36.1));
  CHECK(m.soc_percent == 69 && near(m.capacity_ah, 69.554) && near(m.full_capacity_ah, 100.0) && m.cycles == 12 && m.health_percent == 98);
  CHECK(!m.protecting && m.system_alarm_state == "Normal" && m.fault_code.empty() && m.manufacturer == "JK" && m.manufacturer_deduced);
  CHECK(info.balance_action == 2 && near(info.balance_current_a, -2.019) && info.has_mos_temperature && near(info.mos_temperature_c, 36.1));
  // a probe that says "no reading" is not a temperature; the board's own may be the same
  Bytes none = f;
  put16(none, 162, 0xF830); put16(none, 164, 0xF830); put16(none, 144, 0xF830);   // -2000
  seal(none);
  CHECK(jkble::decode_cell_info(none.data(), none.size(), m) && m.temperatures_c.empty() && !m.has_temperature);
  // charging, and only some cells enabled: the others are not cells of the battery
  Bytes charging = f;
  put32(charging, 158, 8000);
  put32(charging, 70, 0x0F);
  seal(charging);
  CHECK(jkble::decode_cell_info(charging.data(), charging.size(), m) && m.cells_v.size() == 4 && m.cell_count == 4 && near(m.current_a, 8.0) && m.base_state == "Charge" && m.power_w > 0);
  // no cell enabled: not a reading
  Bytes empty = f;
  put32(empty, 70, 0);
  seal(empty);
  CHECK(!jkble::decode_cell_info(empty.data(), empty.size(), m));
  // errors: "fully charged" alone is not a fault; any other bit is, and its code is told
  Bytes full = f;
  put32(full, 166, jkble::kErrorFullyCharged);
  seal(full);
  CHECK(jkble::decode_cell_info(full.data(), full.size(), m, &info) && !m.protecting && m.fault_code.empty() && info.errors == jkble::kErrorFullyCharged);
  Bytes fault = f;
  put32(fault, 166, (1u << 5) | (1u << 11) | (1u << 4));
  seal(fault);
  CHECK(jkble::decode_cell_info(fault.data(), fault.size(), m) && m.protecting && m.system_alarm_state == "Alarm" && m.fault_code == "0x00000830");
  // impossible numbers are left out by the message, as for every battery: a state of charge above 100 is not told
  Bytes odd = f;
  odd[173] = 250; odd[190] = 250;
  seal(odd);
  CHECK(jkble::decode_cell_info(odd.data(), odd.size(), m) && m.soc_percent == -1 && m.health_percent == -1);
}

static void test_message_from_the_frame() {
  pylontech::Module m;
  CHECK(jkble::decode_cell_info(cell_frame().data(), jkble::kFrameLength, m));
  Bytes info = blank(jkble::kDeviceInfo);
  put_text(info, 6, "JK_B2A8S20P"); put_text(info, 22, "11.XW"); put_text(info, 30, "11.17");
  put_text(info, 62, "SECRETPASS");   // the passcode of the frame: never read
  put_text(info, 86, "SERIAL1234");   // the serial number: never read
  put32(info, 38, 3600); put32(info, 42, 5);
  seal(info);
  jkble::DeviceInfo device;
  CHECK(jkble::decode_device_info(info.data(), info.size(), device));
  CHECK(device.model == "JK_B2A8S20P" && device.hardware == "11.XW" && device.software == "11.17" && device.uptime_s == 3600 && device.power_ons == 5);
  jkble::apply_device_info(device, m);
  Bytes settings = blank(jkble::kSettings);
  put32(settings, 50, 100000); put32(settings, 62, 150000);
  seal(settings);
  CHECK(jkble::decode_limits(settings.data(), settings.size(), m) && near(m.max_charge_a, 100.0) && near(m.max_discharge_a, 150.0));
  const std::string message = battery_json("solar-1", "jk-1", 1700000000000ULL, {m});
  CHECK(message.find("SECRETPASS") == std::string::npos && message.find("SERIAL1234") == std::string::npos);
  json::Value doc;
  CHECK(json::parse(message, doc) && doc.get("kind") != nullptr && doc.get("kind")->text == "battery" && doc.get("modules") != nullptr && doc.get("modules")->number == 1);
  CHECK(doc.get("model") != nullptr && doc.get("model")->text == "JK_B2A8S20P" && doc.get("manufacturer") != nullptr && doc.get("manufacturer")->text == "JK");
  CHECK(doc.get("voltage_v") != nullptr && near(doc.get("voltage_v")->number, 26.38, 0.006) && doc.get("soc_percent") != nullptr && doc.get("soc_percent")->number == 69);
  CHECK(doc.get("current_a") != nullptr && near(doc.get("current_a")->number, -12.5, 0.006));
  // the layout of the board is told by its software version: the newer one is decoded, the older one is not
  CHECK(jkble::layout_is_32s("11.17") && jkble::layout_is_32s("11.XW") && jkble::layout_is_32s("12.0") && !jkble::layout_is_32s("10.07") && !jkble::layout_is_32s("7.1.0H") && !jkble::layout_is_32s("") && !jkble::layout_is_32s("XW"));
  CHECK(!jkble::decode_device_info(settings.data(), settings.size(), device));
  CHECK(!jkble::decode_limits(info.data(), info.size(), m));
}

int main() {
  test_frames_and_checksum();
  test_assembler();
  test_cell_info();
  test_message_from_the_frame();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
