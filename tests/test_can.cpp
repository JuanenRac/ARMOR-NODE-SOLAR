// ARMOR-NODE-SOLAR host tests - the battery on the CAN bus with made-up frames (evidence: simulator): the decoding, the age of what was heard, the raw view, the keepalive and the settings.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <string>

#include "../core/can_battery.hpp"
#include "../core/solar_config.hpp"
#include "../core/solar_json.hpp"

using namespace armor;
using namespace armor::solar;

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::printf("FAIL line %d: %s\n", __LINE__, #condition); ++failures; } } while (0)

static can::Frame frame(std::uint32_t id, std::initializer_list<int> bytes) {
  can::Frame f;
  f.id = id;
  for (const int b : bytes) f.data[f.length++] = static_cast<std::uint8_t>(b);
  return f;
}
static bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

int main() {
  can::Battery battery;
  pylontech::Module m;
  CHECK(!battery.module(0, m));
  // 53.2 V charge, 50.0 A in, 100.0 A out; 76 % and 98 %; 51.23 V, -12.5 A, 21.5 C
  battery.on_frame(frame(0x351, {0x14, 0x02, 0xF4, 0x01, 0xE8, 0x03}), 0);
  CHECK(!battery.module(0, m));   // limits alone are not a reading
  battery.on_frame(frame(0x355, {76, 0, 98, 0}), 0);
  battery.on_frame(frame(0x356, {0x03, 0x14, 0x83, 0xFF, 0xD7, 0x00}), 0);
  battery.on_frame(frame(0x35E, {'P', 'Y', 'L', 'O', 'N', ' ', ' ', ' '}), 5);
  CHECK(battery.module(100, m) && std::fabs(m.voltage_v - 51.23) < 1e-9 && std::fabs(m.current_a + 12.5) < 1e-9 && std::fabs(m.temperature_c - 21.5) < 1e-9);
  CHECK(m.soc_percent == 76 && m.health_percent == 98 && std::fabs(m.max_charge_a - 50) < 1e-9 && std::fabs(m.max_discharge_a - 100) < 1e-9 && m.manufacturer == "PYLON" && !m.protecting);
  const std::string payload = battery_json("solar-1", "battery-can", 1000, {m}, 1);
  CHECK(has(payload, "\"modules\":1") && has(payload, "\"soc_percent\":76") && has(payload, "51.23") && has(payload, "\"alarm\":false"));
  // a protection and a warning
  battery.on_frame(frame(0x359, {0x02, 0x00, 0x08, 0x00, 1}), 200);
  CHECK(battery.module(300, m) && m.voltage_state == "OV" && m.temperature_state == "High" && m.protecting && has(battery_json("solar-1", "battery-can", 1000, {m}, 1), "\"alarm\":true"));
  // too old: nothing is told
  CHECK(!battery.module(can::kFreshMs + 1000, m) && !battery.heard_lately(can::kFreshMs + 1000));
  // an unknown battery: raw only, with its period and an extended identifier
  can::Battery other;
  can::Frame extended = frame(0x18FF50E5, {1, 2, 3});
  extended.extended = true;
  other.on_frame(extended, 1000);
  other.on_frame(extended, 1250);
  other.on_frame(frame(0x123, {0xAB}), 1300);
  CHECK(!other.module(1300, m) && other.frames() == 3);
  const std::string raw = other.raw_json(1500);
  CHECK(has(raw, "\"id\":\"0x18FF50E5\"") && has(raw, "\"data\":\"010203\"") && has(raw, "\"count\":2") && has(raw, "\"period_ms\":250") && has(raw, "\"id\":\"0x123\""));
  for (std::uint32_t i = 0; i < 60; ++i) other.on_frame(frame(0x400 + i, {0}), 2000);
  CHECK(has(other.raw_json(2000), "\"not_listed\":14"));
  // short frames are not decoded
  can::Battery short_ones;
  short_ones.on_frame(frame(0x356, {1, 2}), 0);
  CHECK(!short_ones.module(1, m));
  // the only frame the node can send
  const can::Frame alive = can::keepalive();
  CHECK(alive.id == 0x305 && alive.length == 8 && alive.data[0] == 0 && alive.data[7] == 0);
  // the settings: off by default, listening only, and a keepalive needs the node to be allowed to send
  config::Settings s;
  CHECK(!s.can.enabled && s.can.listen_only && !s.can.keepalive && s.can.bitrate == 500000 && s.can.tx == 12 && s.can.rx == 13 && s.can.silent == 14);
  const auto says = [](const config::Settings& settings, const char* field) {
    for (const auto& problem : config::validate(settings)) if (problem.path == field) return true;
    return false;
  };
  s.can.enabled = true;
  CHECK(!says(s, "can.tx") && !says(s, "can.keepalive") && !says(s, "can.bitrate"));
  s.can.keepalive = true;
  CHECK(says(s, "can.keepalive"));
  s.can.listen_only = false;
  CHECK(!says(s, "can.keepalive"));
  s.can.bitrate = 300000;
  CHECK(says(s, "can.bitrate"));
  s.can.rx = 12;
  CHECK(says(s, "can.rx"));
  if (failures == 0) std::printf("CAN_TEST=PASS\n");
  return failures == 0 ? 0 : 1;
}
