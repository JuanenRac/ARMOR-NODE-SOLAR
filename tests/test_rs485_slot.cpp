// ARMOR-NODE-SOLAR host tests - the RS-485 port of the base board, port 12 (evidence: simulator): its place after the USB inverter, its fixed pins, that it lives next to the ten
// multiplexer ports, that it is emulated in either profile, the migration of an older settings file and what is stored. The s3-eth board, which has none, is in test_board_eth.cpp.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdio>
#include <string>

#include "../core/solar_config.hpp"

using namespace armor;

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::printf("FAIL line %d: %s\n", __LINE__, #condition); ++failures; } } while (0)

static bool has(const config::Problems& problems, const std::string& path, const std::string& code) {
  for (const config::Problem& p : problems) if (p.path == path && p.code == code) return true;
  return false;
}
static bool has_path(const config::Problems& problems, const std::string& path) {
  for (const config::Problem& p : problems) if (p.path == path) return true;
  return false;
}
static std::size_t count_of(const std::string& text, const std::string& part) {
  std::size_t n = 0;
  for (std::size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + part.size())) ++n;
  return n;
}
// A document of `places` ports, each an empty object but the last one given by the caller.
static std::string ports_document(std::size_t places, const std::string& last) {
  std::string text = "{\"ports\":[";
  for (std::size_t i = 0; i + 1 < places; ++i) text += "{},";
  return text + last + "]}";
}

static config::Settings base_settings() {
  config::Settings s = config::default_settings("a1b2c3");
  s.sta.enabled = true;
  s.sta.ssid = "bench";
  return s;
}

// The place, the pins and the speed class of port 12.
static void the_place() {
  CHECK(config::kPortCount == 10 && config::kUsbSlot == 10 && config::kRs485Slot == 11 && config::kSlotCount == 12);
  CHECK(board::kRs485Slot == 11 && board::kSlotCount == 12 && board::kHasRs485Module && board::kRs485Tx == 9 && board::kRs485Rx == 10 && board::kRs485De == 11);
  const config::Settings s = base_settings();
  CHECK(s.ports.size() == 12);
  const config::PortConfig& p = s.ports[config::kRs485Slot];
  CHECK(!p.enabled && p.name == "rs485" && p.tx == 9 && p.rx == 10 && p.de == 11 && p.baud == 0 && !p.invert);
  CHECK(config::validate(s).empty());
  // emulated in the direct profile and in the multiplexer one; the ten ports follow the profile as before, and the USB inverter is no serial line
  CHECK(config::is_soft_port(11) && config::runs_soft(false, 11) && config::runs_soft(true, 11));
  CHECK(config::runs_soft(false, 5) && !config::runs_soft(true, 5) && !config::runs_soft(false, 2) && !config::runs_soft(true, 2) && !config::runs_soft(false, 10) && !config::runs_soft(true, 10));
  CHECK(config::has_fixed_pins(11) && !config::has_fixed_pins(0) && !config::has_fixed_pins(10));
  // the board table still has its ten ports: no default pin of the ten moves
  CHECK(board::kPortCount == 10 && board::kDefaultPins.size() == 10);
}

// Switched on with a battery on RS-485, in the direct profile.
static void direct_profile() {
  config::Settings s = base_settings();
  config::PortConfig& p = s.ports[config::kRs485Slot];
  p.enabled = true;
  p.kind = "pylontech";
  p.dialect = "rs485";
  p.name = "battery-rs485";
  CHECK(has(config::validate(s), "ports.11.baud", "too_fast_for_emulated"));   // the kind's own 115200 does not fit an emulated line
  p.baud = 9600;
  CHECK(config::validate(s).empty());
  p.baud = 19200;
  CHECK(config::validate(s).empty());
  p.baud = 38400;
  CHECK(has(config::validate(s), "ports.11.baud", "too_fast_for_emulated"));
  p.baud = 9600;
  // the pins are the board's and nothing else: any other one is refused, whatever else was said
  p.rx = 5;
  CHECK(has(config::validate(s), "ports.11.rx", "invalid"));
  p.rx = 10; p.tx = 6;
  CHECK(has(config::validate(s), "ports.11.tx", "invalid"));
  p.tx = 9; p.de = -1;
  CHECK(has(config::validate(s), "ports.11.de", "invalid"));
  p.de = 11;
  p.invert = true;
  CHECK(has(config::validate(s), "ports.11.invert", "invalid"));   // an emulated line is never inverted
  p.invert = false;
  CHECK(config::validate(s).empty());
  // the pins GPIO 9, 10 and 11 are also the defaults of port 4 and 5: switched on together they are told, on the later one
  s.ports[3].enabled = true;
  s.ports[3].name = "port-four";
  config::Problems problems = config::validate(s);
  CHECK(has(problems, "ports.11.tx", "conflict") && has(problems, "ports.11.rx", "conflict"));
  s.ports[3].enabled = false;
  s.ports[4].enabled = true;   // port 5: GPIO 11 and 12
  s.ports[4].name = "port-five";
  CHECK(has(config::validate(s), "ports.11.de", "conflict"));
  s.ports[4].enabled = false;
  CHECK(config::validate(s).empty());
  // a name and the CAN bus: the device name is unique among the ports, and the CAN pins 12 to 14 are no clash with 9 to 11
  s.can.enabled = true;
  CHECK(config::validate(s).empty());
  s.can.name = p.name;
  CHECK(has(config::validate(s), "can.name", "conflict"));
}

// The point of the port: it lives next to the ten multiplexer ports, and takes none of them.
static void next_to_the_multiplexers() {
  config::Settings s = base_settings();
  s.profile = "mux";
  CHECK(config::mux_port_count(s.mux) == 10);
  for (std::size_t i = 0; i < config::kPortCount; ++i) { s.ports[i].enabled = true; s.ports[i].kind = i % 2 ? "ant" : "voltronic"; s.ports[i].name = "device-" + std::to_string(i + 1); }
  CHECK(config::validate(s).empty());
  config::PortConfig& p = s.ports[config::kRs485Slot];
  p.enabled = true;
  p.kind = "pylontech";
  p.dialect = "rs485";
  p.name = "battery-rs485";
  p.baud = 9600;
  CHECK(config::validate(s).empty());   // all ten and the RS-485 port, in the multiplexer profile
  // it is not in the groups and is not refused for that, as a port beyond the ten places would be
  s.mux[2].channels = 1;   // nine places in the groups: port 10 falls out of the profile, port 12 does not
  config::Problems problems = config::validate(s);
  CHECK(has(problems, "ports.9.enabled", "not_in_profile") && !has_path(problems, "ports.11.enabled"));
  s.mux[2].channels = 2;
  // its pins are claimed in this profile too: a group that wants one of them is told
  s.mux[2].s0 = 9;
  CHECK(has_path(config::validate(s), "ports.11.tx") || has_path(config::validate(s), "mux.2.s0"));
  s.mux[2].s0 = 42;
  CHECK(config::validate(s).empty());
  // the speed class is the emulated one here as well, though the ten ports are hardware ones
  p.baud = 115200;
  CHECK(has(config::validate(s), "ports.11.baud", "too_fast_for_emulated"));
  s.ports[0].kind = "pylontech";
  s.ports[0].baud = 115200;
  CHECK(!has_path(config::validate(s), "ports.0.baud"));   // a multiplexer port keeps its hardware speeds
  // a document in the multiplexer profile reads it back
  p.baud = 9600;
  config::Settings back;
  config::Problems loaded;
  CHECK(config::validate(s).empty());
  CHECK(config::load(config::to_json(s, true), config::default_settings("000000"), back, loaded));
  CHECK(back.profile == "mux" && back.ports[config::kRs485Slot].enabled && back.ports[config::kRs485Slot].kind == "pylontech" && back.ports[config::kRs485Slot].dialect == "rs485" &&
        back.ports[config::kRs485Slot].baud == 9600 && back.ports[config::kRs485Slot].name == "battery-rs485" && back.ports[9].enabled);
}

// What a document may say about the pins of port 12: nothing. Older documents have eleven ports, or ten, and keep working.
static void documents() {
  const config::Settings base = base_settings();
  config::Settings out;
  config::Problems problems;
  // the pins and the inversion of a document are not read for this port
  const std::string tweaked = ports_document(12, R"({"enabled":true,"kind":"pylontech","dialect":"rs485","baud":9600,"name":"bat-rs485","rx":5,"tx":6,"de":7,"invert":true,"maker":"Dyness","model":"B4850"})");
  CHECK(config::load(tweaked, base, out, problems));
  const config::PortConfig& p = out.ports[config::kRs485Slot];
  CHECK(p.enabled && p.rx == 10 && p.tx == 9 && p.de == 11 && !p.invert && p.name == "bat-rs485" && p.maker == "Dyness" && p.model == "B4850" && p.baud == 9600);
  // a document of ten ports, and of eleven, from the firmware of before: loaded as always, the new place keeps its defaults
  problems.clear();
  config::Settings older;
  CHECK(config::load(ports_document(10, R"({"enabled":true,"kind":"voltronic","name":"inverter-x"})"), base, older, problems));
  CHECK(older.ports[9].enabled && older.ports[9].name == "inverter-x" && !older.ports[config::kRs485Slot].enabled && older.ports[config::kRs485Slot].name == "rs485" && older.ports[config::kRs485Slot].rx == 10);
  problems.clear();
  config::Settings eleven;
  CHECK(config::load(ports_document(11, R"({"kind":"voltronic","name":"usb-x"})"), base, eleven, problems));   // the eleventh place is the USB inverter: its name is read, its switch is usb_host's
  CHECK(eleven.ports[config::kUsbSlot].name == "usb-x" && !eleven.ports[config::kRs485Slot].enabled && eleven.ports[config::kRs485Slot].tx == 9);
  // thirteen places are too many
  problems.clear();
  CHECK(!config::load(ports_document(13, "{}"), base, out, problems) && has(problems, "ports", "invalid"));
  // the same document with a switched-on port 12 on the board without a multiplexer: ports 4 to 6 default pins are only claimed when switched on
  problems.clear();
  CHECK(config::load(ports_document(12, R"({"enabled":true,"kind":"seplos","name":"seplos-rs485"})"), base, out, problems) && out.ports[config::kRs485Slot].baud == 0);
  CHECK(config::effective_baud(out.ports[config::kRs485Slot]) == 9600);   // Seplos 2.0: the kind's own speed fits
  // a kind whose own speed is too fast is told
  config::Settings jk = out;
  jk.ports[config::kRs485Slot].kind = "jk";
  CHECK(has(config::validate(jk), "ports.11.baud", "too_fast_for_emulated"));
}

// What is stored: a node that never used port 12 keeps a document of eleven ports (an image from before still reads it), the panel always gets twelve.
static void what_is_stored() {
  config::Settings s = base_settings();
  const std::string untouched = config::to_json(s, true);
  CHECK(count_of(untouched, "\"addresses\":") == 11);
  CHECK(count_of(config::to_json(s, false), "\"addresses\":") == 12);   // the panel's copy
  // a document of eleven ports loads back to the very same settings
  config::Settings back;
  config::Problems problems;
  CHECK(config::load(untouched, base_settings(), back, problems) && config::to_json(back, true) == untouched);
  // anything set in port 12 is stored, switched on or not
  s.ports[config::kRs485Slot].name = "rs485-two";
  CHECK(!config::rs485_port_untouched(s.ports[config::kRs485Slot]) && count_of(config::to_json(s, true), "\"addresses\":") == 12);
  s.ports[config::kRs485Slot] = config::default_port(config::kRs485Slot);
  CHECK(config::rs485_port_untouched(s.ports[config::kRs485Slot]) && count_of(config::to_json(s, true), "\"addresses\":") == 11);
  s.ports[config::kRs485Slot].maker = "Dyness";
  CHECK(!config::rs485_port_untouched(s.ports[config::kRs485Slot]));
  s.ports[config::kRs485Slot] = config::default_port(config::kRs485Slot);
  s.ports[config::kRs485Slot].enabled = true;
  CHECK(!config::rs485_port_untouched(s.ports[config::kRs485Slot]));
  s.ports[config::kRs485Slot].kind = "seplos";
  s.ports[config::kRs485Slot].dialect = "v3";
  s.ports[config::kRs485Slot].name = "pack-rs485";
  CHECK(config::validate(s).empty());
  const std::string stored = config::to_json(s, true);
  CHECK(count_of(stored, "\"addresses\":") == 12);
  problems.clear();
  CHECK(config::load(stored, base_settings(), back, problems) && back.ports[config::kRs485Slot].enabled && back.ports[config::kRs485Slot].kind == "seplos" && back.ports[config::kRs485Slot].dialect == "v3" &&
        back.ports[config::kRs485Slot].name == "pack-rs485");
  CHECK(config::effective_baud(back.ports[config::kRs485Slot]) == 19200);   // Seplos V3: the fastest an emulated line keeps
  // the ten serial ports and the USB inverter are written as before
  for (std::size_t i = 0; i < config::kPortCount; ++i) CHECK(back.ports[i].name == "port" + std::to_string(i + 1));
}

int main() {
  the_place();
  direct_profile();
  next_to_the_multiplexers();
  documents();
  what_is_stored();
  if (failures == 0) std::printf("RS485_SLOT_TEST=PASS\n");
  return failures == 0 ? 0 : 1;
}
