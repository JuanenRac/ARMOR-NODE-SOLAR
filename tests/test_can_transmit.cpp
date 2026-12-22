// ARMOR-NODE-SOLAR host tests - what the node may send on the CAN bus of a battery, with a recording bus in place of the controller (evidence: simulator): the switch, the closed list,
// the pace, the cap per minute, the audit trail and the settings. NOT VERIFIED ON A BOARD OR ON A BATTERY.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "../core/can_battery.hpp"
#include "../core/can_transmit.hpp"
#include "../core/solar_config.hpp"

using namespace armor;
using namespace armor::solar;

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::printf("FAIL line %d: %s\n", __LINE__, #condition); ++failures; } } while (0)

// The bus of the host: it keeps every frame it was asked to send, and can be made to fail.
struct RecordingBus {
  std::vector<can::Frame> sent;
  bool fail = false;
  bool operator()(const can::Frame& f) {
    if (fail) return false;
    sent.push_back(f);
    return true;
  }
};

static bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

static can::TxVerdict ask(can::TxGate& gate, RecordingBus& bus, const can::Frame& f, std::uint64_t now) {
  return gate.send(f, now, [&bus](const can::Frame& frame) { return bus(frame); });
}

static std::uint32_t lcg_state = 12345;
static std::uint32_t next_random() {
  lcg_state = lcg_state * 1664525u + 1013904223u;
  return lcg_state >> 8;
}

int main() {
  // a gate nobody configured sends nothing
  {
    can::TxGate gate;
    RecordingBus bus;
    CHECK(!gate.on());
    CHECK(ask(gate, bus, can::keepalive(), 0) == can::TxVerdict::Off);
    CHECK(bus.sent.empty() && gate.sent() == 0 && gate.refused() == 1);
  }
  // the switch is off by default in the settings, and a document cannot turn it on while listening only
  {
    config::Settings defaults;
    CHECK(!defaults.can.transmit && defaults.can.transmit_min_ms == 1000 && defaults.can.listen_only && !defaults.can.keepalive);
  }
  // the switch off: nothing leaves, whatever is asked, and every refusal is counted
  {
    can::TxGate gate;
    gate.configure(false, false, 1000);
    RecordingBus bus;
    for (std::uint64_t t = 0; t < 5000; t += 1000) CHECK(ask(gate, bus, can::keepalive(), t) == can::TxVerdict::Off);
    CHECK(bus.sent.empty() && gate.refused() == 5);
  }
  // the switch on but the bus listening only: nothing leaves either
  {
    can::TxGate gate;
    gate.configure(true, true, 1000);
    RecordingBus bus;
    CHECK(!gate.on());
    CHECK(ask(gate, bus, can::keepalive(), 0) == can::TxVerdict::ListenOnly);
    CHECK(bus.sent.empty());
  }
  // on: the keepalive leaves, once a second and not sooner
  {
    can::TxGate gate;
    gate.configure(true, false, 1000);
    RecordingBus bus;
    CHECK(gate.on());
    CHECK(ask(gate, bus, can::keepalive(), 100) == can::TxVerdict::Sent);
    CHECK(ask(gate, bus, can::keepalive(), 600) == can::TxVerdict::TooSoon);
    CHECK(ask(gate, bus, can::keepalive(), 1099) == can::TxVerdict::TooSoon);
    CHECK(ask(gate, bus, can::keepalive(), 1100) == can::TxVerdict::Sent);
    CHECK(bus.sent.size() == 2 && bus.sent[0].id == 0x305 && bus.sent[0].length == 8 && !bus.sent[0].extended);
    for (int i = 0; i < 8; ++i) CHECK(bus.sent[0].data[static_cast<std::size_t>(i)] == 0);
    CHECK(gate.sent() == 2 && gate.refused() == 2);
  }
  // the owner's minimum slows it down and can never speed it up; out-of-range values are clamped
  {
    can::TxGate gate;
    gate.configure(true, false, 5000);
    RecordingBus bus;
    CHECK(ask(gate, bus, can::keepalive(), 0) == can::TxVerdict::Sent);
    CHECK(ask(gate, bus, can::keepalive(), 4999) == can::TxVerdict::TooSoon);
    CHECK(ask(gate, bus, can::keepalive(), 5000) == can::TxVerdict::Sent);
    gate.configure(true, false, 10);   // below the floor: the entry's own minimum of one second holds
    CHECK(ask(gate, bus, can::keepalive(), 5500) == can::TxVerdict::TooSoon);
    CHECK(ask(gate, bus, can::keepalive(), 6000) == can::TxVerdict::Sent);
    gate.configure(true, false, 9000000);   // above the ceiling: 60 s
    CHECK(ask(gate, bus, can::keepalive(), 65999) == can::TxVerdict::TooSoon);
    CHECK(ask(gate, bus, can::keepalive(), 66000) == can::TxVerdict::Sent);
  }
  // a frame not on the list is refused: every standard and extended identifier, with a few payloads (nothing but the keepalive passes)
  {
    can::TxGate gate;
    gate.configure(true, false, 1000);
    RecordingBus bus;
    std::uint64_t now = 0;
    std::uint32_t passed = 0;
    for (int extended = 0; extended < 2; ++extended)
      for (std::uint32_t id = 0; id < 0x800; ++id) {
        for (int payload = 0; payload < 4; ++payload) {
          can::Frame f;
          f.id = id;
          f.extended = extended != 0;
          f.length = payload == 0 ? 0 : 8;
          for (int b = 0; b < f.length; ++b) f.data[static_cast<std::size_t>(b)] = payload == 1 ? 0 : payload == 2 ? 0xFF : static_cast<std::uint8_t>(b);
          now += 1100;   // far from the pace and the cap, so only the list can refuse
          const can::TxVerdict v = ask(gate, bus, f, now);
          if (v == can::TxVerdict::Sent) {
            ++passed;
            CHECK(id == 0x305 && !f.extended && payload == 1);
          } else {
            CHECK(v == can::TxVerdict::NotListed || v == can::TxVerdict::MinuteFull);
          }
        }
      }
    CHECK(passed == 1 && bus.sent.size() == 1);
  }
  // the identifiers and payloads of the writing of a battery (Pylontech and others) are refused, the keepalive with one byte changed or a length changed too
  {
    can::TxGate gate;
    gate.configure(true, false, 1000);
    RecordingBus bus;
    can::Frame f = can::keepalive();
    f.data[7] = 1;
    CHECK(ask(gate, bus, f, 0) == can::TxVerdict::NotListed);
    f = can::keepalive();
    f.length = 7;
    CHECK(ask(gate, bus, f, 2000) == can::TxVerdict::NotListed);
    f = can::keepalive();
    f.extended = true;
    CHECK(ask(gate, bus, f, 4000) == can::TxVerdict::NotListed);
    for (std::uint32_t id : {0x351u, 0x355u, 0x356u, 0x359u, 0x35Cu, 0x35Eu, 0x4200u, 0x4210u, 0x7DFu, 0x7E0u}) {
      can::Frame g;
      g.id = id;
      g.length = 8;
      CHECK(ask(gate, bus, g, 10000 + id) == can::TxVerdict::NotListed);
    }
    CHECK(bus.sent.empty());
  }
  // a seeded random storm: whatever is asked, the only frames that reach the bus are keepalives, and never more than the cap per minute
  {
    can::TxGate gate;
    gate.configure(true, false, 1000);
    RecordingBus bus;
    std::uint64_t now = 0;
    for (int i = 0; i < 20000; ++i) {
      now += next_random() % 400;
      can::Frame f = (next_random() % 3 == 0) ? can::keepalive() : can::Frame();
      if (f.length == 0) {
        f.id = next_random() % 0x800;
        f.length = static_cast<std::uint8_t>(next_random() % 9);
        for (int b = 0; b < f.length; ++b) f.data[static_cast<std::size_t>(b)] = static_cast<std::uint8_t>(next_random());
      }
      ask(gate, bus, f, now);
    }
    for (const can::Frame& s : bus.sent) CHECK(s.id == 0x305 && s.length == 8 && !s.extended && s.data[0] == 0 && s.data[7] == 0);
    CHECK(gate.sent() == bus.sent.size());
  }
  // the cap per minute: with a pace far under it the cap never bites, and a bus error does not count as sent and does not move the pace
  {
    can::TxGate gate;
    gate.configure(true, false, 1000);
    RecordingBus bus;
    bus.fail = true;
    CHECK(ask(gate, bus, can::keepalive(), 0) == can::TxVerdict::BusError);
    CHECK(gate.sent() == 0);
    bus.fail = false;
    CHECK(ask(gate, bus, can::keepalive(), 10) == can::TxVerdict::Sent);   // not TooSoon: the failed frame never left
    std::uint64_t now = 10;
    for (int i = 0; i < 300; ++i) {
      now += 1000;
      CHECK(ask(gate, bus, can::keepalive(), now) == can::TxVerdict::Sent);   // a frame a second is 60 a minute, under 120
    }
  }
  // the audit trail: the same decision is one line with a count, a different one a new line, and the oldest line goes first
  {
    can::TxGate gate;
    gate.configure(true, false, 1000);
    RecordingBus bus;
    for (int i = 0; i < 5; ++i) ask(gate, bus, can::keepalive(), static_cast<std::uint64_t>(i) * 1000);
    std::string status = gate.status_json();
    CHECK(has(status, "\"on\":true") && has(status, "\"sent\":5") && has(status, "\"refused\":0") && has(status, "\"verdict\":\"sent\",\"count\":5"));
    CHECK(has(status, "\"allowed\":[{\"name\":\"keepalive\",\"id\":\"0x305\",\"length\":8}]") && has(status, "\"max_per_minute\":120"));
    can::Frame other;
    other.id = 0x351;
    other.length = 8;
    ask(gate, bus, other, 5000);
    ask(gate, bus, other, 5001);
    status = gate.status_json();
    CHECK(has(status, "\"id\":\"0x351\",\"length\":8,\"verdict\":\"not_listed\",\"count\":2") && has(status, "\"refused\":2"));
    CHECK(!has(status, "data"));   // the bytes of a frame that is not on the list are never kept
    for (std::uint32_t id = 0x400; id < 0x400 + 60; ++id) {   // more different lines than the trail holds
      can::Frame g;
      g.id = id;
      g.length = 1;
      ask(gate, bus, g, 6000 + id);
    }
    status = gate.status_json();
    CHECK(!has(status, "\"verdict\":\"sent\""));   // the oldest lines, the sends, are gone
    CHECK(has(status, "\"id\":\"0x43B\""));
    // the number of lines never passes the size of the trail
    std::size_t lines = 0;
    for (std::size_t at = status.find("\"first_ms\""); at != std::string::npos; at = status.find("\"first_ms\"", at + 1)) ++lines;
    CHECK(lines == can::kTxAuditEntries);
  }
  // the settings: the document keeps the switch off unless it says otherwise, and refuses it with the bus listening only
  {
    const config::Settings base = config::default_settings("a1b2c3");
    CHECK(!base.can.transmit && base.can.transmit_min_ms == 1000);
    const auto says = [](const config::Settings& settings, const char* field) {
      for (const auto& problem : config::validate(settings)) if (problem.path == field) return true;
      return false;
    };
    config::Settings s = base;
    s.can.enabled = true;
    CHECK(!says(s, "can.transmit"));
    s.can.transmit = true;   // the bus still listens only
    CHECK(says(s, "can.transmit"));
    s.can.listen_only = false;
    CHECK(!says(s, "can.transmit") && !says(s, "can.transmit_min_ms"));
    // the stored document carries both and reads them back; a minimum out of range is refused
    s.can.transmit_min_ms = 2500;
    const std::string stored = config::to_json(s, true);
    CHECK(has(stored, "\"transmit\":true") && has(stored, "\"transmit_min_ms\":2500"));
    config::Settings back;
    config::Problems problems;
    config::load(stored, base, back, problems);
    for (const auto& problem : problems) CHECK(problem.path.rfind("can.", 0) != 0);
    CHECK(back.can.transmit && back.can.transmit_min_ms == 2500 && !back.can.listen_only);
    config::Problems wrong;
    config::Settings refused;
    CHECK(!config::load("{\"can\":{\"transmit_min_ms\":10}}", base, refused, wrong));
    wrong.clear();
    CHECK(!config::load("{\"can\":{\"transmit_min_ms\":600000}}", base, refused, wrong));
    wrong.clear();
    CHECK(!config::load("{\"can\":{\"transmit\":\"yes\"}}", base, refused, wrong));
    // a document that does not mention the switch leaves it off
    wrong.clear();
    config::load("{\"can\":{\"enabled\":false}}", base, refused, wrong);
    CHECK(!refused.can.transmit);
    // the factory state is listen only and silent: the stored and the shown document both say so, and an empty document or a stored one without the key keeps it
    CHECK(base.can.listen_only && !base.can.keepalive);
    CHECK(has(config::to_json(base, true), "\"transmit\":false") && has(config::to_json(base, false), "\"transmit\":false"));
    wrong.clear();
    config::Settings empty;
    config::load("{}", base, empty, wrong);
    CHECK(!empty.can.transmit && empty.can.listen_only);
    wrong.clear();
    config::Settings stored_without_key;
    config::load("{\"can\":{\"enabled\":true,\"listen_only\":false}}", base, stored_without_key, wrong);
    CHECK(!stored_without_key.can.transmit);
  }
  if (failures == 0) std::printf("CAN_TRANSMIT_TEST=PASS\n");
  return failures == 0 ? 0 : 1;
}
