// ARMOR-NODE-SOLAR host tests - the battery service mode of the screen (core/service_session.hpp): the phases against the table of ARMOR-COMMON when it is next to this
// repository, every case of the owner (a short stop, a long retirement, a swap, an addition, a move in two linked sessions), the master and the chain cut, the questions and who may
// answer them, the QR a new battery needs, two batteries with one serial, the time and the hourly reminder, what survives a restart and the orders kept for a server.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "battery_code.hpp"
#include "service_check.hpp"
#include "json.hpp"
#include "service_session.hpp"

using namespace armor::solar;
using namespace armor::solar::service;
namespace json = armor::json;

namespace {

constexpr std::int64_t kSecond = 1000, kMinute = 60000;

std::string read_file(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

// A group of `count` modules at the addresses 1 to count with the serials A1.., each at 51 V; `replace` puts another serial (and voltage) in one address.
GroupView group(int count, int replace = 0, const std::string& serial = "", int mv = 51000) {
  GroupView view;
  view.known = true;
  for (int n = 1; n <= count; ++n) {
    Seen m;
    m.n = n;
    m.serial = n == replace ? serial : "A" + std::to_string(n);
    m.voltage_mv = n == replace ? mv : 51000;
    view.seen.push_back(m);
  }
  return view;
}

GroupView without(int gone) {
  GroupView view = group(4);
  view.seen.erase(view.seen.begin() + (gone - 1));
  return view;
}

Settings local() {
  Settings s;
  s.local = true;
  return s;
}

StartRequest request(Case kase, int position, bool admin = false) {
  StartRequest r;
  r.node = "solar-1";
  r.device = "battery-1";
  r.kase = kase;
  r.position = position;
  r.admin = admin;
  r.entropy = 0x1122334455667788ULL;
  return r;
}

const Session* get(const Machine& m, const std::string& node = "solar-1", const std::string& device = "battery-1") {
  for (const Session& s : m.sessions())
    if (s.node == node && s.device == device) return &s;
  return nullptr;
}

// the steps a person takes until the group is on again
void to_group_on(Machine& m, std::int64_t& now, bool rewire = false) {
  const Settings s = local();
  CHECK(m.step("solar-1", "battery-1", Phase::kGroupOff, s, now).empty());
  now += 5 * kSecond;
  CHECK(m.step("solar-1", "battery-1", Phase::kRemoved, s, now).empty());
  now += 5 * kMinute;
  if (rewire) CHECK(m.step("solar-1", "battery-1", Phase::kRewired, s, now).empty());
  CHECK(m.step("solar-1", "battery-1", Phase::kGroupOn, s, now).empty());
}

std::string qr(const std::string& serial) { return battery_code::encode("pylontech", serial); }

}  // namespace

int main() {
  const Settings s = local();

  // ---- the phases and the answers are the table of the contract ----
  for (Phase from : {Phase::kPreparing, Phase::kGroupOff, Phase::kRemoved, Phase::kRewired, Phase::kGroupOn, Phase::kVerifying, Phase::kAwaitingAnswer, Phase::kClosed, Phase::kCancelled}) {
    CHECK(!allowed(from, from));   // nothing stays where it is
    CHECK(!allowed(Phase::kClosed, from) && !allowed(Phase::kCancelled, from));
  }
  const std::string shared = std::string(SOURCE_ROOT) + "/../ARMOR-COMMON/src/armor_common/service_phases.json";
  json::Value table;
  const bool found_table = json::parse(read_file(shared), table);   // skipped when ARMOR-COMMON is not next to this repository, unless it is required
  const char* require = std::getenv("ARMOR_REQUIRE_SIBLINGS");
  if (require != nullptr && require[0] != '\0' && require[0] != '0') CHECK(found_table);
  if (found_table) {
    const json::Value* transitions = table.get("transitions");
    CHECK(transitions != nullptr);
    if (transitions != nullptr) {
      int rows = 0;
      for (std::size_t i = 0; i < transitions->names.size(); ++i) {
        Phase from = Phase::kPreparing;
        bool found = false;
        for (int p = 0; p < 9; ++p)
          if (transitions->names[i] == name(static_cast<Phase>(p))) {
            from = static_cast<Phase>(p);
            found = true;
          }
        CHECK(found);
        for (int p = 0; p < 9; ++p) {
          bool listed = false;
          for (const json::Value& to : transitions->items[i].items) listed = listed || to.text == name(static_cast<Phase>(p));
          CHECK(allowed(from, static_cast<Phase>(p)) == listed);
        }
        ++rows;
      }
      CHECK(rows == 9);
    }
    const json::Value* questions = table.get("questions");
    CHECK(questions != nullptr);
    if (questions != nullptr)
      for (std::size_t i = 0; i < questions->names.size(); ++i)
        for (int a = 0; a < 6; ++a) {
          bool listed = false;
          const json::Value* answers = questions->items[i].get("answers");
          if (answers != nullptr)
            for (const json::Value& v : answers->items) listed = listed || v.text == name(static_cast<Answer>(a));
          for (int q = 1; q < 8; ++q)
            if (questions->names[i] == name(static_cast<Question>(q))) CHECK(answer_fits(static_cast<Question>(q), static_cast<Answer>(a)) == listed);
        }
    const json::Value* cases = table.get("cases");
    CHECK(cases != nullptr && cases->names.size() == 6);
    if (cases != nullptr)
      for (int c = 0; c < 6; ++c) CHECK(cases->get(name(static_cast<Case>(c))) != nullptr);
  }

  // ---- who may open what ----
  {
    Machine m;
    Settings off;
    CHECK(m.start(request(Case::kShort, 4), group(4), off, 0) == "local_off");   // service.local is off by default
    CHECK(m.start(request(Case::kLong, 2), group(4), s, 0) == "administrator_needed");
    CHECK(m.start(request(Case::kSwap, 2), group(4), s, 0) == "administrator_needed");
    CHECK(m.start(request(Case::kMoveOut, 2), group(4), s, 0) == "administrator_needed");
    CHECK(m.start(request(Case::kShort, 0), group(4), s, 0) == "bad_position");
    CHECK(m.start(request(Case::kShort, 17), group(4), s, 0) == "bad_position");
    GroupView unknown;
    CHECK(m.start(request(Case::kShort, 2), unknown, s, 0) == "no_group");
    StartRequest bad = request(Case::kShort, 2);
    bad.node = "Solar 1";
    CHECK(m.start(bad, group(4), s, 0) == "bad_name");
    bad = request(Case::kShort, 2);
    bad.battery = "A3";   // the QR of another battery than the one in the slot
    CHECK(m.start(bad, group(4), s, 0) == "battery_not_in_slot");
    CHECK(m.start(request(Case::kShort, 2), group(4), s, 0).empty());   // an operator opens a short stop
    CHECK(m.start(request(Case::kShort, 2), group(4), s, 0) == "busy");   // one session for a group
    CHECK(m.battery_blocked("solar-1", "battery-1") && !m.battery_blocked("solar-1", "battery-2"));   // no order to a battery of that group meanwhile
    StartRequest other = request(Case::kAdd, 0);
    other.device = "battery-2";
    CHECK(m.start(other, group(4), s, 0).empty());   // another group at the same time
    CHECK(m.open_count() == 2);
  }

  // ---- A: a short stop of the last battery, which comes back ----
  {
    Machine m;
    std::int64_t now = 1000;
    CHECK(m.start(request(Case::kShort, 4), group(4), s, now).empty());
    const Session* a = get(m);
    CHECK(a != nullptr && a->phase == Phase::kPreparing && a->battery == "A4" && a->expected.size() == 4 && a->id == "1122334455667788");
    CHECK(std::find(a->warnings.begin(), a->warnings.end(), Warning::kMasterRemoval) == a->warnings.end());   // not the first one
    CHECK(std::find(a->warnings.begin(), a->warnings.end(), Warning::kChainCut) == a->warnings.end());       // the last one cuts nothing behind it
    CHECK(std::find(a->warnings.begin(), a->warnings.end(), Warning::kPowerCycleRequired) != a->warnings.end());
    CHECK(m.step("solar-1", "battery-1", Phase::kRemoved, s, now) == "bad_step");   // the group is switched off first
    CHECK(m.step("solar-1", "battery-1", Phase::kClosed, s, now) == "bad_step");    // the screen closes it, nobody else
    to_group_on(m, now);
    CHECK(a->phase == Phase::kGroupOn);
    m.observe("solar-1", "battery-1", without(4), s, now);   // the group answers with three
    CHECK(a->phase == Phase::kVerifying && a->group_data == GroupData::kPartial && a->blind_from == 4);
    CHECK(a->question == Question::kNone);   // it is given time to answer again
    now += 130 * kSecond;
    m.observe("solar-1", "battery-1", without(4), s, now);
    CHECK(a->phase == Phase::kAwaitingAnswer && a->question == Question::kSerialMissing);
    CHECK(m.answer("solar-1", "battery-1", Answer::kNewBattery, qr("A4"), false, s, now) == "bad_answer");   // a short stop takes no new battery
    CHECK(m.answer("solar-1", "battery-1", Answer::kCheckCable, "", false, s, now).empty());
    CHECK(a->phase == Phase::kGroupOff && a->group_data == GroupData::kNone);   // the chain is changed again: off, then on
    CHECK(m.step("solar-1", "battery-1", Phase::kRemoved, s, now).empty());   // the chain is looked at again: off, out, on
    CHECK(m.step("solar-1", "battery-1", Phase::kGroupOn, s, now).empty());
    m.observe("solar-1", "battery-1", group(4), s, now);
    CHECK(a->phase == Phase::kClosed && a->outcome == Outcome::kReinstated && a->question == Question::kNone);
    CHECK(m.open_count() == 0 && !m.battery_blocked("solar-1", "battery-1"));
    CHECK(m.pending() > 0 && !a->reconciled);   // no server took the orders
    m.dismiss(a->id);
    CHECK(m.sessions().empty());
  }

  // ---- the master and a battery in the middle ----
  {
    Machine m;
    CHECK(m.start(request(Case::kShort, 1), group(4), s, 0).empty());
    const Session* a = get(m);
    CHECK(std::find(a->warnings.begin(), a->warnings.end(), Warning::kMasterRemoval) != a->warnings.end());
    CHECK(std::find(a->warnings.begin(), a->warnings.end(), Warning::kChainCut) != a->warnings.end());
    Machine n;
    CHECK(n.start(request(Case::kLong, 2, true), group(4), s, 0).empty());
    const Session* b = get(n);
    CHECK(std::find(b->warnings.begin(), b->warnings.end(), Warning::kChainCut) != b->warnings.end());
    CHECK(std::find(b->warnings.begin(), b->warnings.end(), Warning::kBridgePossible) != b->warnings.end());   // a bridge can join the chain again
    CHECK(std::find(b->warnings.begin(), b->warnings.end(), Warning::kMasterRemoval) == b->warnings.end());
    GroupView busy = group(4);
    busy.current_a = 12.5;
    Machine c;
    CHECK(c.start(request(Case::kShort, 3), busy, s, 0).empty());
    CHECK(std::find(get(c)->warnings.begin(), get(c)->warnings.end(), Warning::kCurrentFlowing) != get(c)->warnings.end());
  }

  // ---- while the group is switched off nothing is a fault ----
  {
    Machine m;
    std::int64_t now = 0;
    CHECK(m.start(request(Case::kShort, 2), group(4), s, now).empty());
    m.observe("solar-1", "battery-1", group(4), s, now);
    CHECK(get(m)->group_data == GroupData::kReading);
    CHECK(m.step("solar-1", "battery-1", Phase::kGroupOff, s, now).empty());
    m.observe("solar-1", "battery-1", group(4), s, now);   // the last readings are still on the screen
    CHECK(get(m)->group_data == GroupData::kNone && get(m)->phase == Phase::kGroupOff);
    CHECK(m.step("solar-1", "battery-1", Phase::kRemoved, s, now).empty());
    GroupView stale = group(4);
    stale.stale = true;
    m.observe("solar-1", "battery-1", stale, s, now);
    CHECK(get(m)->group_data == GroupData::kNone && get(m)->question == Question::kNone);
    // switched on and silent: the cable is asked about, after the time to answer
    CHECK(m.step("solar-1", "battery-1", Phase::kGroupOn, s, now).empty());
    GroupView silent;
    silent.known = true;
    now += 60 * kSecond;
    m.observe("solar-1", "battery-1", silent, s, now);
    CHECK(get(m)->phase == Phase::kGroupOn && get(m)->question == Question::kNone);
    now += 70 * kSecond;
    m.observe("solar-1", "battery-1", silent, s, now);
    CHECK(get(m)->phase == Phase::kAwaitingAnswer && get(m)->question == Question::kCableCheck);
  }

  // ---- the voltage of a battery that comes back: it warns, never refuses ----
  {
    Machine m;
    std::int64_t now = 0;
    CHECK(m.start(request(Case::kShort, 4), group(4), s, now).empty());
    to_group_on(m, now);
    m.observe("solar-1", "battery-1", group(4, 4, "A4", 52000), s, now);
    CHECK(get(m)->phase == Phase::kAwaitingAnswer && get(m)->question == Question::kVoltageMismatch && get(m)->voltage_delta_mv == 1000);
    CHECK(m.answer("solar-1", "battery-1", Answer::kAcceptVoltage, "", false, s, now).empty());   // the operator may accept it
    m.observe("solar-1", "battery-1", group(4, 4, "A4", 52000), s, now);
    CHECK(get(m)->phase == Phase::kClosed && get(m)->outcome == Outcome::kReinstated);
    Machine near;
    now = 0;
    CHECK(near.start(request(Case::kShort, 4), group(4), s, now).empty());
    to_group_on(near, now);
    near.observe("solar-1", "battery-1", group(4, 4, "A4", 51400), s, now);   // 400 mV: inside the 500 mV limit
    CHECK(get(near)->phase == Phase::kClosed);
  }

  // ---- C: a swap needs the QR of the new battery ----
  {
    Machine m;
    std::int64_t now = 0;
    CHECK(m.start(request(Case::kSwap, 2, true), group(4), s, now).empty());
    to_group_on(m, now);
    m.observe("solar-1", "battery-1", group(4, 2, "NEW9"), s, now);
    const Session* a = get(m);
    CHECK(a->phase == Phase::kAwaitingAnswer && a->question == Question::kSerialNew && a->new_serial == "NEW9");
    CHECK(m.answer("solar-1", "battery-1", Answer::kNewBattery, "NEW9", true, s, now) == "qr_required");   // a serial typed by hand is not taken
    CHECK(m.answer("solar-1", "battery-1", Answer::kNewBattery, "ARMOR-SLOT:solar-1:battery-1:2", true, s, now) == "qr_required");   // the sticker of the slot is not the battery's
    CHECK(m.answer("solar-1", "battery-1", Answer::kNewBattery, qr("OTHER7"), true, s, now) == "serial_mismatch");   // another battery's QR
    CHECK(a->question == Question::kSerialNew);   // nothing was registered
    CHECK(m.answer("solar-1", "battery-1", Answer::kNewBattery, qr("NEW9"), true, s, now).empty());
    CHECK(a->registered && a->new_serial == "NEW9");
    m.observe("solar-1", "battery-1", group(4, 2, "NEW9"), s, now);
    CHECK(a->phase == Phase::kClosed && a->outcome == Outcome::kReplaced);
    bool qr_order = false;
    for (const std::string& o : m.outbox()) qr_order = qr_order || (o.find("\"answer\":\"new_battery\"") != std::string::npos && o.find("\"serial_source\":\"qr\"") != std::string::npos && o.find("\"serial\":\"NEW9\"") != std::string::npos);
    CHECK(qr_order);   // the order for the server says the serial came from a QR
  }
  {
    // the old battery put back instead of a new one
    Machine m;
    std::int64_t now = 0;
    CHECK(m.start(request(Case::kSwap, 2, true), group(4), s, now).empty());
    to_group_on(m, now);
    m.observe("solar-1", "battery-1", group(4), s, now);
    CHECK(get(m)->phase == Phase::kClosed && get(m)->outcome == Outcome::kReinstated);
  }

  // ---- adding a battery without taking one out ----
  {
    Machine m;
    std::int64_t now = 0;
    CHECK(m.start(request(Case::kAdd, 0), group(4), s, now).empty());   // an operator may add
    to_group_on(m, now);
    GroupView five = group(4);
    five.seen.push_back(Seen{5, "NEW5", 51000});
    m.observe("solar-1", "battery-1", five, s, now);
    CHECK(get(m)->question == Question::kSerialNew && get(m)->new_serial == "NEW5" && get(m)->phase == Phase::kAwaitingAnswer);
    CHECK(m.answer("solar-1", "battery-1", Answer::kMissingBattery, "", false, s, now).empty());   // "there is none": nothing is added
    m.observe("solar-1", "battery-1", five, s, now);
    CHECK(get(m)->phase == Phase::kCancelled);
  }
  {
    Machine m;
    std::int64_t now = 0;
    CHECK(m.start(request(Case::kAdd, 0), group(4), s, now).empty());
    to_group_on(m, now);
    GroupView five = group(4);
    five.seen.push_back(Seen{5, "NEW5", 51000});
    m.observe("solar-1", "battery-1", five, s, now);
    CHECK(m.answer("solar-1", "battery-1", Answer::kNewBattery, qr("NEW5"), false, s, now).empty());
    m.observe("solar-1", "battery-1", five, s, now);
    CHECK(get(m)->phase == Phase::kClosed && get(m)->outcome == Outcome::kAdded);
    CHECK(m.open_count() == 0);
  }

  // ---- K: two batteries with the same serial register none ----
  {
    Machine m;
    std::int64_t now = 0;
    CHECK(m.start(request(Case::kAdd, 0), group(4), s, now).empty());
    to_group_on(m, now);
    GroupView twin = group(4);
    twin.seen.push_back(Seen{5, "A2", 51000});   // the same serial as the second
    m.observe("solar-1", "battery-1", twin, s, now);
    CHECK(get(m)->question == Question::kSerialConflict && get(m)->phase == Phase::kAwaitingAnswer);
    CHECK(m.answer("solar-1", "battery-1", Answer::kNewBattery, qr("A2"), true, s, now) == "bad_answer");
    CHECK(m.answer("solar-1", "battery-1", Answer::kAcceptVoltage, "", true, s, now) == "bad_answer");
    CHECK(get(m)->new_serial.empty() && !get(m)->registered);
    CHECK(m.answer("solar-1", "battery-1", Answer::kCheckCable, "", true, s, now).empty());
  }

  // ---- B: a long retirement, with the chain bridged ----
  {
    Machine m;
    std::int64_t now = 0;
    StartRequest r = request(Case::kLong, 2, true);
    r.bridge = true;
    CHECK(m.start(r, group(4), s, now).empty());
    to_group_on(m, now, true);
    CHECK(get(m)->phase == Phase::kGroupOn);
    m.observe("solar-1", "battery-1", without(2), s, now);   // A1 A3 A4 answer: the group goes on with one fewer
    CHECK(get(m)->phase == Phase::kClosed && get(m)->outcome == Outcome::kRetired && get(m)->battery == "A2");
  }

  // ---- a battery moved to another group is two linked sessions ----
  {
    Machine m;
    std::int64_t now = 0;
    StartRequest out = request(Case::kMoveOut, 3, true);
    CHECK(m.start(out, group(4), s, now).empty());
    const std::string link = get(m)->link_session_id;
    CHECK(link.size() == 16);
    to_group_on(m, now, true);
    m.observe("solar-1", "battery-1", without(3), s, now);
    CHECK(get(m)->phase == Phase::kClosed && get(m)->outcome == Outcome::kMovedOut);
    CHECK(m.transit().size() == 1 && m.transit()[0].serial == "A3" && m.transit()[0].link_session_id == link);   // on its way: nobody has it
    // the other group, another node
    StartRequest in;
    in.node = "solar-2";
    in.device = "battery-1";
    in.kase = Case::kMoveIn;
    in.admin = true;
    in.entropy = 0x99aabbccddeeff00ULL;
    Machine other = m;   // the screen keeps both in one book
    GroupView two;
    two.known = true;
    two.seen = {Seen{1, "B1", 51000}, Seen{2, "B2", 51000}};
    StartRequest blind = in;
    blind.admin = false;
    CHECK(other.start(blind, two, s, now) == "administrator_needed");
    CHECK(other.start(in, two, s, now).empty());
    const Session* b = other.find("solar-2", "battery-1");
    CHECK(b != nullptr && b->link_session_id == link && b->battery == "A3");
    CHECK(other.step("solar-2", "battery-1", Phase::kGroupOff, s, now).empty());
    CHECK(other.step("solar-2", "battery-1", Phase::kRemoved, s, now).empty());
    CHECK(other.step("solar-2", "battery-1", Phase::kGroupOn, s, now).empty());
    GroupView three = two;
    three.seen.push_back(Seen{3, "A3", 51000});
    other.observe("solar-2", "battery-1", three, s, now);
    const Session* closed = other.find_id("99aabbccddeeff00");
    CHECK(closed != nullptr && closed->phase == Phase::kClosed && closed->outcome == Outcome::kMovedIn);
    CHECK(other.transit().empty());
    // nothing on its way: no move in
    Machine empty;
    CHECK(empty.start(in, two, s, now) == "no_transit");
  }

  // ---- the stickers: the slot's and the battery's ----
  {
    Machine m;
    CHECK(m.start(request(Case::kShort, 3), group(4), s, 0).empty());
    CHECK(m.read_sticker("solar-1", "battery-1", "ARMOR-SLOT:solar-1:battery-1:3") == Sticker::kSlotOk);
    CHECK(m.read_sticker("solar-1", "battery-1", "ARMOR-SLOT:solar-1:battery-1:2") == Sticker::kSlotWrong);
    CHECK(m.read_sticker("solar-1", "battery-1", "ARMOR-SLOT:solar-1:battery-2:3") == Sticker::kSlotWrong);
    CHECK(m.read_sticker("solar-1", "battery-1", qr("A3")) == Sticker::kBatteryOk);
    CHECK(m.read_sticker("solar-1", "battery-1", qr("A1")) == Sticker::kBatteryWrong);
    CHECK(m.read_sticker("solar-1", "battery-1", "hello") == Sticker::kNotOurs);
    CHECK(get(m)->slot_checked && get(m)->battery_checked);
    CHECK(m.read_sticker("solar-9", "battery-1", qr("A3")) == Sticker::kNotOurs);   // no session there
  }

  // ---- the time: a question, the hourly reminder, and who may leave a battery retired ----
  {
    Machine m;
    std::int64_t now = 0;
    CHECK(m.start(request(Case::kShort, 4), group(4), s, now).empty());
    m.step("solar-1", "battery-1", Phase::kGroupOff, s, now);
    m.step("solar-1", "battery-1", Phase::kRemoved, s, now);
    m.tick(now + 59 * kMinute);
    CHECK(!get(m)->overdue && !m.take_reminder("solar-1", "battery-1", s, now + 59 * kMinute));
    now += 61 * kMinute;
    m.tick(now);
    CHECK(get(m)->overdue && get(m)->question == Question::kOverdue);
    CHECK(m.take_reminder("solar-1", "battery-1", s, now));      // once now...
    CHECK(!m.take_reminder("solar-1", "battery-1", s, now + 30 * kMinute));   // ...and not again for an hour
    CHECK(m.take_reminder("solar-1", "battery-1", s, now + 61 * kMinute));
    CHECK(m.answer("solar-1", "battery-1", Answer::kLeaveRetired, "", false, s, now) == "administrator_needed");
    CHECK(m.answer("solar-1", "battery-1", Answer::kKeepWaiting, "", false, s, now).empty());   // an operator may wait longer
    CHECK(!get(m)->overdue || get(m)->elapsed(now) <= get(m)->expected_ms);
    m.tick(now);
    CHECK(!get(m)->overdue && get(m)->question == Question::kNone);
    // an administrator leaves it retired: the case becomes a long one
    m.tick(now + 70 * kMinute);
    CHECK(get(m)->question == Question::kOverdue);
    CHECK(m.answer("solar-1", "battery-1", Answer::kLeaveRetired, "", true, s, now + 70 * kMinute).empty());
    CHECK(get(m)->kase == Case::kLong && !get(m)->overdue);
    CHECK(m.extend("solar-1", "battery-1", 0, now, 0) == "bad_step" && m.extend("solar-9", "battery-1", 10, now) == "no_session");
    CHECK(m.cancel("solar-1", "battery-1", "changed my mind", now).empty() && get(m)->phase == Phase::kCancelled);
    CHECK(!m.battery_blocked("solar-1", "battery-1"));
  }

  // ---- what survives a restart, and the orders kept for a server ----
  {
    Machine m;
    std::int64_t now = 5000;
    CHECK(m.start(request(Case::kSwap, 2, true), group(4), s, now).empty());
    to_group_on(m, now);
    m.observe("solar-1", "battery-1", group(4, 2, "NEW9"), s, now);
    now += 3 * kMinute;
    m.checkpoint(now);
    const std::string saved = m.to_json();
    Machine back;
    CHECK(back.from_json(saved));
    CHECK(back.to_json() == saved);
    back.resume(2000);   // the board started again: its clock began again too
    const Session* a = get(back);
    CHECK(a != nullptr && a->phase == Phase::kAwaitingAnswer && a->question == Question::kSerialNew && a->new_serial == "NEW9" && a->expected.size() == 4);
    CHECK(a->elapsed(2000) == get(m)->acc_ms);   // the time already counted is kept
    CHECK(a->elapsed(2000 + kMinute) == get(m)->acc_ms + kMinute);
    CHECK(back.battery_blocked("solar-1", "battery-1"));
    CHECK(!back.from_json("not json") && !back.from_json("{\"sessions\":[{\"id\":\"zz\"}]}"));
    CHECK(back.sessions().size() == 1);   // a bad file changes nothing
    // every order the server would be given is a command of the contract
    CHECK(m.pending() >= 4);
    for (const std::string& line : m.outbox()) {
      json::Value c;
      CHECK(json::parse(line, c));
      CHECK(c.string_or("kind", "") == "solar_service_command" && c.string_or("node_id", "") == "solar-1" && c.string_or("device", "") == "battery-1" && c.string_or("origin", "") == "screen");
      CHECK(c.string_or("session_id", "") == "1122334455667788" && c.string_or("command_id", "").size() == 16 && !c.string_or("by", "").empty());
      const std::string op = c.string_or("op", "");
      CHECK(op == "start" || op == "step" || op == "answer" || op == "extend" || op == "close" || op == "cancel");
      if (op == "start") CHECK(c.string_or("case", "") == "swap" && c.integer_or("position", 0, 0, 99) == 2 && c.get("battery") != nullptr);
      if (op == "step") CHECK(!c.string_or("to", "").empty());
    }
    const std::size_t had = m.pending();
    m.outbox_sent(2);
    CHECK(m.pending() == had - 2 && !get(m)->reconciled);
    m.outbox_sent(100);
    CHECK(m.pending() == 0 && get(m)->reconciled);
  }
  // a full outbox says so instead of dropping the oldest
  {
    Machine m;
    CHECK(m.start(request(Case::kShort, 2), group(4), s, 0).empty());
    for (int i = 0; i < 80; ++i) m.extend("solar-1", "battery-1", 5, i, i);
    CHECK(m.outbox().size() == kMaxOutbox && m.outbox_full());
    CHECK(m.outbox()[0].find("\"op\":\"start\"") != std::string::npos);
  }

  // ---- a serial the contract does not take, and the synthetic key ----
  CHECK(serial_ok("PPTBH02200417068") && serial_ok("SYN-0001") && !serial_ok("") && !serial_ok("has space") && !serial_ok(std::string(25, 'A')) && !serial_ok("é"));
  CHECK(synthetic("SYN-12") && !synthetic("SY-12") && !synthetic("xSYN-12"));
  {
    Machine m;
    GroupView ant = group(2);
    ant.seen[1].serial = "SYN-ANT1";   // a battery with no serial of its own, given a key by the owner
    CHECK(m.start(request(Case::kShort, 2), ant, s, 0).empty());
    CHECK(get(m)->battery == "SYN-ANT1" && synthetic(get(m)->battery));
  }

  FINISH("test_service_session");
}
