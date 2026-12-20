// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// ARMOR-NODE-SOLAR - host tests of the battery modules that stop answering: the pure rule (core/module_absence.hpp) and a Pylontech stack read by the poller with a module that answers,
// goes silent, comes back, is forgotten by hand, or whose time is 0 (never by itself). The equipment is a stand-in written from the public descriptions of the console; no real battery
// has been read and nothing here has run on a board.
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "pylontech_us2000_real.hpp"
#include "../core/armor_wire.hpp"
#include "../core/json.hpp"
#include "../core/module_absence.hpp"
#include "../core/poller.hpp"
#include "../core/solar_config.hpp"
#include "../core/solar_json.hpp"
#include "../core/pylontech.hpp"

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

static constexpr std::uint64_t kMin = 60000ULL;

// ---- the rule ---------------------------------------------------------------------------------------------------------------------------------

static void test_a_module_that_answers_is_never_absent() {
  ModuleAbsence a;
  CHECK(a.after_minutes() == 30);
  a.listed(1, true, 0);
  for (std::uint64_t t = 0; t < 120 * kMin; t += kMin) { a.answered(1, t); a.missed(1); a.answered(1, t); CHECK(a.update(t) == 0); }
  CHECK(!a.absent(1) && a.told() == 0);
}

static void test_a_module_that_is_not_asked_is_never_absent() {
  // no question went to it (its cells come in rotation): there is nothing to hold against it, however long it has been
  ModuleAbsence a;
  a.listed(2, true, 0);
  CHECK(a.update(10 * 60 * kMin) == 0 && !a.absent(2));
}

static void test_a_silent_module_is_absent_after_the_time() {
  ModuleAbsence a;
  a.set_after_minutes(30);
  a.listed(3, true, 1000);
  a.missed(3);
  CHECK(a.update(1000 + 29 * kMin) == 0 && !a.absent(3));
  CHECK(a.update(1000 + 30 * kMin) == (1u << 3) && a.absent(3) && !a.dismissed(3) && a.told() == 1);
  CHECK(a.update(1000 + 31 * kMin) == 0);   // told once
  CHECK(a.take_gone() == (1u << 3) && a.take_gone() == 0);
}

static void test_it_comes_back_when_it_answers() {
  ModuleAbsence a;
  a.listed(4, true, 0);
  a.missed(4);
  CHECK(a.update(31 * kMin) == (1u << 4));
  a.answered(4, 32 * kMin);
  CHECK(!a.absent(4) && a.told() == 0 && a.take_back() == (1u << 4));
  CHECK(a.update(33 * kMin) == 0);   // its silence starts again from the answer
  a.missed(4);
  CHECK(a.update(32 * kMin + 29 * kMin) == 0 && a.update(32 * kMin + 30 * kMin) == (1u << 4));
}

static void test_zero_minutes_is_never() {
  ModuleAbsence a;
  a.set_after_minutes(0);
  a.listed(5, true, 0);
  a.missed(5);
  CHECK(a.update(1000 * kMin) == 0 && !a.absent(5));
  // a module that was absent comes back in when the setting is turned off
  a.set_after_minutes(10);
  CHECK(a.update(1000 * kMin) == (1u << 5));
  a.set_after_minutes(0);
  CHECK(!a.absent(5) && a.told() == 0);
}

static void test_the_setting_is_held_to_its_limits() {
  ModuleAbsence a;
  a.set_after_minutes(-5);
  CHECK(a.after_minutes() == 0);
  a.set_after_minutes(100000);
  CHECK(a.after_minutes() == ModuleAbsence::kMaxMinutes);
  a.set_after_minutes(45);
  a.reset();
  CHECK(a.after_minutes() == 45);   // a reset forgets the modules, not the setting
}

static void test_forgetting_by_hand() {
  ModuleAbsence a;
  a.listed(1, true, 0);
  a.listed(2, true, 0);
  a.listed(3, true, 0);
  a.missed(2);                      // module 2 missed its last question, module 3 is absent already, module 1 is fine
  a.missed(3);
  CHECK(a.update(31 * kMin) == ((1u << 2) | (1u << 3)));
  a.answered(2, 32 * kMin);
  a.missed(2);
  CHECK(!a.absent(2));
  CHECK(a.forget(33 * kMin) == ((1u << 2) | (1u << 3)));   // 2 had missed again, 3 was absent: both go; 1 stays
  CHECK(a.absent(2) && a.dismissed(2) && a.dismissed(3) && !a.absent(1) && a.told() == 0);
  a.answered(3, 40 * kMin);
  CHECK(!a.absent(3) && !a.dismissed(3));   // forgotten, and back by itself when it answers
}

static void test_an_absent_module_is_asked_again_now_and_then() {
  ModuleAbsence a;
  a.listed(6, true, 0);
  a.missed(6);
  CHECK(a.update(30 * kMin) == (1u << 6));
  CHECK(!a.probe_due(6, 30 * kMin + 1000));
  CHECK(a.probe_due(6, 30 * kMin + ModuleAbsence::kProbeMs));
  CHECK(!a.probe_due(6, 30 * kMin + ModuleAbsence::kProbeMs + 10));   // once per period
  CHECK(!a.probe_due(1, 0));                                           // not absent: never
}

static void test_the_console_saying_it_is_not_there_wins() {
  ModuleAbsence a;
  a.listed(7, true, 0);
  a.missed(7);
  CHECK(a.update(30 * kMin) == (1u << 7));
  a.listed(7, false, 31 * kMin);
  CHECK(!a.absent(7) && a.told() == 0);
  // and the numbers out of range are ignored
  a.listed(0, true, 0); a.listed(17, true, 0); a.missed(0); a.answered(99, 0);
  CHECK(!a.absent(0) && !a.absent(17) && !a.dismissed(-1));
}

static void test_a_clock_that_went_back_does_not_make_it_absent() {
  ModuleAbsence a;
  a.listed(8, true, 100 * kMin);
  a.missed(8);
  CHECK(a.update(50 * kMin) == 0 && !a.absent(8));
}

// ---- a stack read by the poller ---------------------------------------------------------------------------------------------------------------

static std::string pwr_table(int modules) {
  std::string t = "@\r\nPower Volt   Curr   Tempr  Tlow   Thigh  Vlow   Vhigh  Base.St  Volt.St  Curr.St  Temp.St  Coulomb  Time                 B.V.St   B.T.St\r\n";
  for (int i = 1; i <= modules; ++i)
    t += std::to_string(i) + "     49872  -1280  22000  20000  25000  3330   3348   Dischg   Normal   Normal   Normal   88%      2018-11-14 15:12:04  Normal   Normal\r\n";
  return t + "Command completed successfully\r\n$$\r\npylon>";
}
static std::string bat_table(int seed, bool dark) {
  std::string t = "@\r\nBattery  Volt     Curr     Tempr    Base State   Volt. State  Curr. State  Temp. State  Coulomb\r\n";
  for (int i = 0; i < 15; ++i) t += std::to_string(i) + " " + std::to_string(dark ? 0 : 3324 + (i * 7 + seed) % 25) + " -1281 22000 Dischg Normal Normal Normal 88%\r\n";
  return t + "Command completed successfully\r\n$$\r\npylon>";
}
static const char* kInfo = "@\r\nDevice address      : 1\r\nDevice name         : US3000C\r\nRemain Capacity     : 65100 mAH\r\nTotal Capacity      : 74000 mAH\r\nCycle Times         : 312\r\nCommand completed successfully\r\n$$\r\npylon>";
static const char* kStat = "@\r\nDevice address      : 1\r\nCHARGE Cnt.         : 400\r\nCYCLE Times         : 312\r\nPwr Coulomb         : 133200000\r\nCommand completed successfully\r\n$$\r\npylon>";
static std::vector<std::uint8_t> bytes_of(const std::string& text) { return std::vector<std::uint8_t>(text.begin(), text.end()); }
static std::string command_of(const std::vector<std::uint8_t>& out) {
  std::string command(out.begin(), out.end());
  if (!command.empty() && command.front() == '\r') command.erase(0, 1);   // the bare Enter that wakes a console goes before its first `pwr`
  if (!command.empty() && command.back() == '\r') command.pop_back();
  return command;
}

// A console with `modules` batteries. A module in `silent` answers nothing to its own questions (the master still lists it in `pwr`); one in `dark` answers `bat` with a table of cells at 0 V.
struct Bench {
  Poller poller;
  int modules;
  std::uint64_t now = 0;
  std::set<int> silent, dark;
  std::vector<std::string> payloads;
  Bench(int modules_, int absent_after_min) : poller(config::Kind::kPylontech, "solar-1", "us3000-1", 10, 0, "auto", 0), modules(modules_) { poller.set_absent_after(absent_after_min); }
  void run(std::uint64_t duration_ms) {
    const std::uint64_t until = now + duration_ms;
    std::vector<std::pair<std::uint64_t, std::vector<std::uint8_t>>> in_flight;
    for (; now < until; now += 10) {
      for (auto it = in_flight.begin(); it != in_flight.end();) {
        if (it->first <= now) { poller.on_rx(it->second.data(), it->second.size(), now); it = in_flight.erase(it); } else ++it;
      }
      const std::vector<std::uint8_t> out = poller.next_tx(now);
      if (!out.empty()) {
        const std::string command = command_of(out);
        const int n = command.find(' ') == std::string::npos ? 0 : std::atoi(command.c_str() + command.find(' ') + 1);
        std::string text;
        if (command == "pwr") text = pwr_table(modules);
        else if (n > 0 && (silent.count(n) != 0 || (dark.count(n) != 0 && command.rfind("bat ", 0) != 0))) text.clear();
        else if (command.rfind("bat ", 0) == 0) text = bat_table(n * 3, dark.count(n) != 0);
        else if (command.rfind("info ", 0) == 0) text = kInfo;
        else if (command.rfind("stat ", 0) == 0) text = kStat;
        else if (command.rfind("soh ", 0) == 0) text = kUs2000Soh;
        if (!text.empty()) in_flight.push_back({now + 40, bytes_of(text)});
      }
      std::string topic, payload;
      if (poller.take_message(1700000000000ULL + now, topic, payload)) payloads.push_back(payload);
    }
  }
  const std::string& last() const { return payloads.back(); }
};

struct Seen {
  bool parsed = false;
  int modules = -1, modules_absent = 0;
  bool alarm = false;
  std::vector<int> present, absent, rows;
};
static Seen look(const std::string& payload) {
  Seen s;
  json::Value doc;
  if (!json::parse(payload, doc)) return s;
  s.parsed = true;
  const json::Value* modules = doc.get("modules");
  if (modules != nullptr) s.modules = static_cast<int>(modules->number);
  const json::Value* gone = doc.get("modules_absent");
  if (gone != nullptr) s.modules_absent = static_cast<int>(gone->number);
  const json::Value* alarm = doc.get("alarm");
  s.alarm = alarm != nullptr && alarm->boolean;
  const json::Value* stack = doc.get("stack");
  if (stack != nullptr) {
    for (const json::Value& m : stack->items) {
      const json::Value* n = m.get("n");
      const json::Value* present = m.get("present");
      const json::Value* absent = m.get("absent");
      const int number = n != nullptr ? static_cast<int>(n->number) : 0;
      s.rows.push_back(number);
      if (present != nullptr && present->boolean) s.present.push_back(number);
      if (absent != nullptr && absent->boolean) s.absent.push_back(number);
    }
  }
  return s;
}
static bool valid_message(const std::string& payload) {
  json::Value doc;
  return json::parse(payload, doc) && wire::validate_solar_battery(doc);
}

static void test_a_stack_that_answers_keeps_all_its_modules() {
  Bench s(3, 30);
  s.run(45 * kMin);
  CHECK(s.payloads.size() > 100);
  const Seen seen = look(s.last());
  CHECK(seen.parsed && seen.modules == 3 && seen.modules_absent == 0 && seen.absent.empty() && seen.present.size() == 3);
  CHECK(valid_message(s.last()));
  CHECK(s.poller.absent_told() == 0 && s.poller.take_absent_gone() == 0);
}

static void test_a_ghost_is_kept_until_the_time_and_then_counted_out() {
  Bench s(3, 30);
  s.run(5 * kMin);
  CHECK(look(s.last()).modules == 3);
  s.silent.insert(3);   // the battery is taken away: the master still lists it, it answers nothing
  s.run(20 * kMin);
  Seen early = look(s.last());
  CHECK(early.modules == 3 && early.modules_absent == 0 && early.absent.empty());   // not yet: 20 minutes of silence is less than the setting
  s.run(20 * kMin);
  const Seen gone = look(s.last());
  CHECK(gone.parsed && gone.modules == 2 && gone.modules_absent == 1);
  CHECK(gone.present == std::vector<int>({1, 2}) && gone.absent == std::vector<int>({3}) && gone.rows == std::vector<int>({1, 2, 3}));
  CHECK(valid_message(s.last()));
  CHECK(s.last().find("\"n\":3,\"present\":false,\"absent\":true") != std::string::npos);
  CHECK(s.poller.absent_told() == 1 && s.poller.take_absent_gone() == (1u << 3) && s.poller.take_absent_gone() == 0);
}

static void test_the_totals_and_the_alarm_do_not_count_it() {
  // a module whose cells read 0 V raises the alarm of the stack while it counts; counted out, it raises nothing and is in no total
  std::vector<pylontech::Module> v(3);
  for (int i = 0; i < 3; ++i) { v[static_cast<std::size_t>(i)].number = i + 1; v[static_cast<std::size_t>(i)].present = true; v[static_cast<std::size_t>(i)].voltage_v = 50; v[static_cast<std::size_t>(i)].capacity_ah = 60; v[static_cast<std::size_t>(i)].full_capacity_ah = 74; }
  v[2].cells_v = {0, 0, 0};
  v[2].cells_unread = {0, 1, 2};
  CHECK(pylontech::summarise(v).modules == 3 && pylontech::summarise(v).alarm);
  v[2].present = false;
  v[2].absent = true;
  const pylontech::Stack stack = pylontech::summarise(v);
  CHECK(stack.modules == 2 && !stack.alarm && stack.capacity_ah == 120 && stack.full_capacity_ah == 148);
  // and the message tells the module, and how many
  const std::string text = battery_json("solar-1", "us3000-1", 1000, v, 3);
  const Seen seen = look(text);
  CHECK(seen.modules == 2 && seen.modules_absent == 1 && seen.absent == std::vector<int>({3}) && valid_message(text));
  v[2].forgotten = true;
  const Seen forgotten = look(battery_json("solar-1", "us3000-1", 1000, v, 3));
  CHECK(forgotten.modules == 2 && forgotten.modules_absent == 0 && forgotten.rows == std::vector<int>({1, 2}));
}

static void test_a_dark_module_counts_as_silent() {
  Bench s(3, 30);
  s.run(2 * kMin);
  s.dark.insert(2);   // the master gives a table of cells at 0 V for a module it cannot reach
  s.run(45 * kMin);
  const Seen seen = look(s.last());
  CHECK(seen.modules == 2 && seen.absent == std::vector<int>({2}) && seen.modules_absent == 1);
}

static void test_it_comes_back_by_itself() {
  Bench s(3, 30);
  s.silent.insert(3);
  s.run(45 * kMin);
  CHECK(look(s.last()).absent == std::vector<int>({3}));
  s.silent.clear();
  s.run(8 * kMin);   // an absent module is asked again every five minutes
  const Seen back = look(s.last());
  CHECK(back.modules == 3 && back.modules_absent == 0 && back.absent.empty() && back.present.size() == 3);
  CHECK(valid_message(s.last()));
  CHECK(s.poller.take_absent_back() == (1u << 3));
}

static void test_forgetting_by_hand_takes_the_row_away() {
  Bench s(3, 30);
  s.run(2 * kMin);
  s.silent.insert(3);
  s.run(3 * kMin);   // far less than the time: it is still counted
  CHECK(look(s.last()).modules == 3);
  CHECK(s.poller.forget_absent(s.now) == (1u << 3));
  s.run(2 * kMin);
  const Seen seen = look(s.last());
  CHECK(seen.modules == 2 && seen.modules_absent == 0 && seen.absent.empty() && seen.rows == std::vector<int>({1, 2}));
  CHECK(valid_message(s.last()));
  // and a module that answers again is back in the list
  s.silent.clear();
  s.run(8 * kMin);
  CHECK(look(s.last()).modules == 3);
}

static void test_forgetting_what_is_already_absent() {
  Bench s(3, 30);
  s.silent.insert(3);
  s.run(45 * kMin);
  CHECK(look(s.last()).absent == std::vector<int>({3}));
  CHECK(s.poller.forget_absent(s.now) == (1u << 3));
  s.run(2 * kMin);
  const Seen seen = look(s.last());
  CHECK(seen.modules == 2 && seen.rows == std::vector<int>({1, 2}) && seen.modules_absent == 0);
}

static void test_nothing_to_forget_changes_nothing() {
  Bench s(2, 30);
  s.run(3 * kMin);
  CHECK(s.poller.forget_absent(s.now) == 0);
  s.run(2 * kMin);
  CHECK(look(s.last()).modules == 2);
}

static void test_zero_minutes_never_forgets_by_itself() {
  Bench s(3, 0);
  s.silent.insert(3);
  s.run(100 * kMin);
  const Seen seen = look(s.last());
  CHECK(seen.modules == 3 && seen.modules_absent == 0 && seen.absent.empty());
  // but the owner can still do it by hand
  CHECK(s.poller.forget_absent(s.now) == (1u << 3));
  s.run(2 * kMin);
  CHECK(look(s.last()).modules == 2);
}

// ---- the setting ------------------------------------------------------------------------------------------------------------------------------

static bool has(const config::Problems& problems, const std::string& path, const std::string& code) {
  for (const config::Problem& p : problems) if (p.path == path && p.code == code) return true;
  return false;
}

static void test_the_setting() {
  config::Settings s = config::default_settings("a1b2c3");
  s.sta.enabled = true;
  s.sta.ssid = "casa";
  s.sta.password = "una-clave-larga";
  CHECK(s.ports[0].absent_after_min == 30);
  s.ports[0].enabled = true;   // validation looks only at the ports that are switched on
  CHECK(!has(config::validate(s), "ports.0.absent_after_min", "range"));
  s.ports[0].absent_after_min = 1441;
  CHECK(has(config::validate(s), "ports.0.absent_after_min", "range"));
  s.ports[0].absent_after_min = -1;
  CHECK(has(config::validate(s), "ports.0.absent_after_min", "range"));
  s.ports[0].absent_after_min = 0;
  CHECK(!has(config::validate(s), "ports.0.absent_after_min", "range"));
  s.ports[0].absent_after_min = 45;
  const std::string stored = config::to_json(s, true);
  CHECK(stored.find("\"absent_after_min\":45") != std::string::npos);
  config::Settings back;
  config::Problems problems;
  CHECK(config::load(stored, config::default_settings("a1b2c3"), back, problems) && back.ports[0].absent_after_min == 45 && config::to_json(back, true) == stored);
  // a partial document from the panel changes only what it names; a file written before the setting existed keeps the default
  config::Settings edited;
  problems.clear();
  CHECK(config::load("{\"ports\":[{\"cells_per_cycle\":2}]}", s, edited, problems) && edited.ports[0].absent_after_min == 45 && edited.ports[0].cells_per_cycle == 2);
  problems.clear();
  CHECK(config::load("{\"ports\":[{\"absent_after_min\":0}]}", s, edited, problems) && edited.ports[0].absent_after_min == 0);
  problems.clear();
  CHECK(!config::load("{\"ports\":[{\"absent_after_min\":5000}]}", s, edited, problems) && has(problems, "ports.0.absent_after_min", "range"));
  problems.clear();
  CHECK(!config::load("{\"ports\":[{\"absent_after_min\":\"soon\"}]}", s, edited, problems) && has(problems, "ports.0.absent_after_min", "invalid"));
}

// The console port of each module (the port a battery command for it goes to) is a field the contract accepts, from 1 to 10.
static void test_console_port_is_in_the_contract() {
  std::vector<pylontech::Module> modules(2);
  for (int i = 0; i < 2; ++i) { modules[i].number = i + 1; modules[i].present = true; }
  const std::string with = battery_json("solar-1", "us3000-1", 1700000000000ULL, modules, 0, nullptr, 10);
  CHECK(with.find("\"console_port\":10") != std::string::npos && valid_message(with));
  CHECK(valid_message(battery_json("solar-1", "us3000-1", 1700000000000ULL, modules, 0, nullptr, 1)));
  CHECK(battery_json("solar-1", "us3000-1", 1700000000000ULL, modules, 0, nullptr, 0).find("console_port") == std::string::npos);
}

int main() {
  test_console_port_is_in_the_contract();
  test_a_module_that_answers_is_never_absent();
  test_a_module_that_is_not_asked_is_never_absent();
  test_a_silent_module_is_absent_after_the_time();
  test_it_comes_back_when_it_answers();
  test_zero_minutes_is_never();
  test_the_setting_is_held_to_its_limits();
  test_forgetting_by_hand();
  test_an_absent_module_is_asked_again_now_and_then();
  test_the_console_saying_it_is_not_there_wins();
  test_a_clock_that_went_back_does_not_make_it_absent();
  test_a_stack_that_answers_keeps_all_its_modules();
  test_a_ghost_is_kept_until_the_time_and_then_counted_out();
  test_the_totals_and_the_alarm_do_not_count_it();
  test_a_dark_module_counts_as_silent();
  test_it_comes_back_by_itself();
  test_forgetting_by_hand_takes_the_row_away();
  test_forgetting_what_is_already_absent();
  test_nothing_to_forget_changes_nothing();
  test_zero_minutes_never_forgets_by_itself();
  test_the_setting();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
