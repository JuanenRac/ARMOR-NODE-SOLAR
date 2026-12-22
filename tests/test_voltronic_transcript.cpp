// ARMOR-NODE-SOLAR - the answers of a 3 kW Voltronic-family inverter (PI30), as one such unit gave them to the reading questions, through the decoders and the poller.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// The vectors are the text of a set of reading questions asked once to a 3 kW unit of this family (model name, firmware, serial number, status, ratings, flags, defaults,
// current lists, warnings, mode). The node here is simulated: the poller is fed these answers by a fake unit and nothing is ever written to any equipment. Evidence: simulator.
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "../core/poller.hpp"
#include "../core/solar_system.hpp"

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::printf("FAIL line %d: %s\n", __LINE__, #condition); ++failures; } } while (0)

using namespace armor;
using namespace armor::solar;
using Bytes = std::vector<std::uint8_t>;

static bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

static const char* const kQpigs = "000.0 00.0 229.3 50.0 0366 0312 012 372 27.05 030 100 0020 0043 110.5 27.28 00000 00010110 00 00 01150 010";
static const char* const kQpiri = "230.0 13.0 230.0 50.0 13.0 3000 3000 24.0 23.0 21.0 28.6 28.4 2 30 050 0 1 2 1 01 0 0 27.0 0 1";
static const char* const kQdi = "230.0 50.0 0030 21.0 27.0 28.2 23.0 60 0 0 2 0 0 0 0 0 1 1 1 0 1 0 27.0 0 1";
static const char* const kQpiws = "00000100000000000000000000000000";

static void test_decoders_on_the_unit_answers() {
  using namespace voltronic;
  std::string text;
  CHECK(parse_qmn("VM-3000", text) && text == "VM-3000");
  CHECK(!parse_qmn("NAK", text) && text == "VM-3000");
  CHECK(parse_qvfw("VERFW:00020.13", text) && text == "00020.13");
  CHECK(parse_qvfw("VERFW2:00002.05", text) && text == "00002.05");
  CHECK(parse_qid("**********0024", text) && text == "**********0024");
  CHECK(!parse_qid("**********", text) && !parse_qid("*******", text) && !parse_qid("********;", text));

  Status s;
  CHECK(parse_qpigs(kQpigs, s));
  CHECK(s.grid_v == 0 && s.out_v == 229.3 && s.out_hz == 50.0 && s.out_va == 366 && s.out_w == 312 && s.load_percent == 12 && s.bus_v == 372);
  CHECK(s.battery_v == 27.05 && s.battery_charge_a == 30 && s.battery_percent == 100 && s.heatsink_c == 20 && s.pv_v == 110.5 && s.battery_discharge_a == 0);
  CHECK(s.has_pv_w && s.pv_w == 1150 && s.load_on && s.charging && s.scc_charging && !s.ac_charging && !s.sbu_priority && !s.battery_steady);

  Ratings r;
  CHECK(parse_qpiri(kQpiri, r));
  CHECK(r.grid_rating_v == 230.0 && r.out_rating_va == 3000 && r.out_rating_w == 3000 && r.battery_rating_v == 24.0 && r.battery_recharge_v == 23.0);
  CHECK(r.battery_under_v == 21.0 && r.battery_bulk_v == 28.6 && r.battery_float_v == 28.4 && r.battery_type == 2 && r.max_ac_charge_a == 30 && r.max_charge_a == 50);
  CHECK(r.input_range == 0 && r.output_priority == 1 && r.charger_priority == 2);
  CHECK(std::string(battery_type_name(r.battery_type)) == "user" && std::string(output_priority_name(r.output_priority)) == "solar_first");

  Ratings d;
  CHECK(parse_qdi(kQdi, d));
  CHECK(d.out_rating_v == 230.0 && d.out_rating_hz == 50.0 && d.max_ac_charge_a == 30 && d.battery_under_v == 21.0 && d.battery_float_v == 27.0 && d.battery_bulk_v == 28.2);
  CHECK(d.battery_recharge_v == 23.0 && d.max_charge_a == 60 && d.input_range == 0 && d.output_priority == 0 && d.charger_priority == 2 && d.battery_type == 0);

  std::vector<const char*> on, off;
  CHECK(parse_qflag("EakxyzDbjuv", on, off));
  CHECK(on.size() == 5 && std::string(on[0]) == "buzzer" && std::string(on[1]) == "lcd_return_default" && std::string(on[4]) == "fault_record");
  CHECK(off.size() == 4 && std::string(off[0]) == "overload_bypass" && std::string(off[3]) == "temperature_restart");

  std::vector<int> options;
  CHECK(parse_current_list("010 020 030 040 050 060 070 080 090 100 110 120", options) && options.size() == 12 && options.front() == 10 && options.back() == 120);
  CHECK(parse_current_list("002 010 020 030 040 050 060", options) && options.size() == 7 && options.front() == 2 && options.back() == 60);

  std::vector<std::string> active;
  CHECK(parse_qpiws(kQpiws, active));
  CHECK(active.size() <= 1 && (active.empty() == std::string(warning_name(5)).empty()));
  char mode = 0;
  CHECK(parse_qmod("B", mode) && mode == 'B');
  Pv2 second;
  CHECK(!parse_qpigs2("NAK", second));
}

// The unit's own refusals: what it does not know it answers NAK, and that is never taken for a value.
static void test_the_refusals_of_the_unit() {
  using namespace voltronic;
  std::string text;
  Status s;
  Ratings r;
  std::vector<const char*> on, off;
  std::vector<int> options;
  CHECK(!parse_qmn("NAK", text) && !parse_qid("NAK", text) && !parse_qvfw("NAK", text));
  CHECK(!parse_qpigs("NAK", s) && !parse_qpiri("NAK", r) && !parse_qdi("NAK", r) && !parse_qflag("NAK", on, off) && !parse_current_list("NAK", options));
}

// The poller, with a fake unit that answers as that one did, asks nothing but reading questions and publishes the model name, the serial number and the firmware.
static void test_the_poller_with_the_unit_transcript() {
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
  bool reading = false, named = false;
  std::uint64_t now = 0;
  for (int i = 0; i < 6000; ++i) {
    now += 100;
    const Bytes tx = poller.next_tx(now);
    if (!tx.empty()) {
      const std::string command(tx.begin(), tx.end() - 3);
      asked.insert(command);
      CHECK(!command.empty() && command[0] == 'Q');   // a question, never a setting (P...), a flag change or a reset
      const std::string text = command == "QPIGS" ? kQpigs : command == "QPIRI" ? kQpiri : command == "QDI" ? kQdi : command == "QMOD" ? "B"
                               : command == "QPIWS" ? kQpiws : command == "QMN" ? "VM-3000" : command == "QID" ? "**********0024" : command == "QVFW" ? "VERFW:00020.13"
                               : command == "QFLAG" ? "EakxyzDbjuv" : command == "QMCHGCR" ? "010 020 030 040 050 060 070 080 090 100 110 120"
                               : command == "QMUCHGCR" ? "002 010 020 030 040 050 060" : "NAK";
      const Bytes back = answer(text);
      poller.on_rx(back.data(), back.size(), now + 10);
    }
    std::string topic, payload;
    if (poller.take_message(now, topic, payload)) {
      reading = true;
      if (has(payload, "\"model_name\":\"VM-3000\"")) named = true;
    }
  }
  CHECK(reading && named);
  CHECK(asked.count("QMN") == 1 && asked.count("QPIGS") == 1 && asked.count("QID") == 1 && asked.count("QVFW") == 1);
  for (const std::string& command : asked) CHECK(command[0] == 'Q');
  CHECK(has(poller.replies().json(), "VM-3000"));
}

int main() {
  test_decoders_on_the_unit_answers();
  test_the_refusals_of_the_unit();
  test_the_poller_with_the_unit_transcript();
  if (failures == 0) std::printf("voltronic_transcript: all checks passed\n");
  return failures == 0 ? 0 : 1;
}
