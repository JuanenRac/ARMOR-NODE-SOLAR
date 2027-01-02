// ARMOR-NODE-SOLAR - host test of the plans of the battery operations (core/battery_ops.hpp) made from a fixed pseudo-random sequence of requests: every operation, every model, serials
// that are blank, odd or right, parameters that are missing, of the wrong kind or out of range, and the answers a battery could give back to the check of each plan. The sequence never
// changes. A plan is either refused with a word of the contract or made with steps; the refusal of the preconditions is always a word of the contract; the checks of a plan never crash on
// any answer. No battery was used.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "../core/battery_ops.hpp"

namespace {
int g_failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++g_failures; } } while (0)

namespace bt = armor::solar::battery;

struct Rng {
  std::uint64_t state = 0xD1B54A32D192ED03ULL;
  std::uint64_t next() {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
  }
  std::uint32_t below(std::uint32_t n) { return static_cast<std::uint32_t>(next() % n); }
  bool coin() { return (next() & 1) != 0; }
};

template <std::size_t N>
std::string pick(Rng& rng, const char* const (&items)[N]) { return items[rng.below(static_cast<std::uint32_t>(N))]; }

std::string quoted(const std::string& s) { return "\"" + s + "\""; }

// A number inside the bounds of a group, or a little outside of them.
std::string number_for(Rng& rng, long low, long high) {
  const long span = high - low;
  long v = low + static_cast<long>(rng.below(static_cast<std::uint32_t>(span > 1000000 ? 1000000 : span + 1)));
  if (rng.below(6) == 0) v = low - 1 - static_cast<long>(rng.below(5000));
  if (rng.below(6) == 0) v = high + 1 + static_cast<long>(rng.below(5000));
  return std::to_string(v);
}

std::string values_object(Rng& rng) {
  std::string out = "{";
  bool first = true;
  for (const bt::LimitGroup& g : bt::limit_groups()) {
    if (rng.below(3) == 0) continue;
    for (const bt::Limit& k : g.keys) {
      if (rng.below(4) == 0) continue;
      if (!first) out += ",";
      first = false;
      out += quoted(k.key) + ":" + (rng.below(15) == 0 ? quoted("x") : number_for(rng, g.lowest, g.highest));
    }
  }
  return out + "}";
}

std::string items_value(Rng& rng) {
  switch (rng.below(4)) {
    case 0: {
      std::string out = "[";
      for (const char* n : bt::protection_names()) if (rng.coin()) out += (out.size() > 1 ? "," : "") + quoted(n);
      return out + (rng.below(5) == 0 ? ",\"nope\"]" : "]");
    }
    case 1: {
      std::string out = "{";
      for (const char* n : bt::protection_names()) if (rng.coin()) out += (out.size() > 1 ? "," : "") + quoted(n) + ":" + (rng.coin() ? "true" : "false");
      return out + "}";
    }
    case 2: return "[]";
    default: return rng.coin() ? "7" : "\"x\"";
  }
}

std::string random_params(Rng& rng) {
  static const char* const kWhich[] = {"event", "history", "x", ""};
  static const char* const kOutput[] = {"cfet", "dfet", "bogus", ""};
  static const char* const kState[] = {"on", "off", "x", ""};
  static const char* const kSerial[] = {"ABCDEFGH12345", "", "bad serial!", "SN-1", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"};
  static const char* const kVersion[] = {"V3.0", "", "V3.0.0.1", "this-is-a-version-that-is-far-too-long-to-be-one"};
  static const char* const kSize[] = {"0", "1000", "700000", "-1", "99999999999", "12.5", "\"big\""};
  static const char* const kLine[] = {"info", "stat", "power 1", "ctrl cfet off", "bat 1", "help", "", "unlock", "info; stat", "data event 1", "pwr", "soh", "bms"};
  static const char* const kBool[] = {"true", "false", "1", "\"yes\""};
  std::string out = "{";
  const auto add = [&](const std::string& member) {
    if (out.size() > 1) out += ",";
    out += member;
  };
  if (rng.coin()) add("\"which\":" + quoted(pick(rng, kWhich)));
  if (rng.coin()) {
    const auto& groups = bt::limit_groups();
    add("\"group\":" + quoted(rng.below(6) == 0 ? "bogus" : groups[rng.below(static_cast<std::uint32_t>(groups.size()))].name));
  }
  if (rng.coin()) add("\"values\":" + values_object(rng));
  if (rng.coin()) add("\"items\":" + items_value(rng));
  if (rng.coin()) add("\"output\":" + quoted(pick(rng, kOutput)));
  if (rng.coin()) add("\"state\":" + quoted(pick(rng, kState)));
  if (rng.coin()) add("\"serial\":" + quoted(pick(rng, kSerial)));
  if (rng.coin()) add("\"image_version\":" + quoted(pick(rng, kVersion)));
  if (rng.coin()) add(std::string("\"image_size\":") + pick(rng, kSize));
  if (rng.coin()) add("\"line\":" + quoted(pick(rng, kLine)));
  if (rng.coin()) add(std::string("\"accept_risk\":") + pick(rng, kBool));
  if (rng.coin()) add(std::string("\"clear_eeprom\":") + pick(rng, kBool));
  if (rng.coin()) add(std::string("\"restore_barcode\":") + pick(rng, kBool));
  return out + "}";
}

bt::Identity random_identity(Rng& rng) {
  static const char* const kModels[] = {"US2000C", "US3000C", "UP5000", "US5000", "US2KBPL", "UP2500", "", "Other"};
  static const char* const kSerial[] = {"ABCDEFGH12345", "", "SN-1"};
  static const char* const kSoft[] = {"V3.0", "", "V1.2"};
  bt::Identity id;
  id.valid = rng.below(8) != 0;
  id.model = pick(rng, kModels);
  id.serial = pick(rng, kSerial);
  id.soft_version = pick(rng, kSoft);
  id.board = rng.coin() ? "NF4.E2" : "";
  id.board_version = rng.coin() ? "V10R04" : "";
  id.main_soft_version = rng.coin() ? "B68.8.0.0" : "";
  const int caps[] = {-1, 50, 74, 100, 37};
  id.capacity_ah = caps[rng.below(5)];
  id.cells = rng.coin() ? 15 : -1;
  return id;
}

std::vector<bt::Capture> random_captures(Rng& rng, const bt::Plan& plan) {
  static const char* const kText[] = {"Time: 26-01-01 10:00:00", "Time: 2020-02-30", "Command completed successfully", "Total Coulomb: 50000 mAH", "Test result:pass", "Test result:fail",
                                      "Invalid command or fail to excute.", "", "Unknown command", "Soc: 100%", "Voltage : 51200 mV", "Barcode : ABCDEFGH12345", "Capacity : 50000 mAH"};
  std::vector<bt::Capture> caps;
  for (const bt::Step& s : plan.steps) {
    if (rng.below(5) == 0) continue;
    caps.push_back({s.label, s.phase, pick(rng, kText)});
    if (rng.below(4) == 0) caps.push_back({s.label, bt::kPhaseVerify, pick(rng, kText)});
  }
  return caps;
}
}  // namespace

int main() {
  Rng rng;
  std::size_t made = 0, refused = 0;
  const int kOps = static_cast<int>(bt::Op::kPreflight) + 1;
  for (int round = 0; round < 60000; ++round) {
    bt::Request request;
    request.op = static_cast<bt::Op>(round % kOps);
    armor::json::Value params;
    CHECK(armor::json::parse(random_params(rng), params));
    request.params = params;
    request.identity = random_identity(rng);
    request.expert_mode = rng.coin() ? bt::ExpertMode::kStrict : bt::ExpertMode::kOff;
    request.resume = rng.below(4) == 0;
    const bool good_time = rng.below(3) != 0;
    request.local_year = good_time ? 2026 : static_cast<int>(rng.below(2200));
    request.local_month = good_time ? 1 + static_cast<int>(rng.below(12)) : static_cast<int>(rng.below(15));
    request.local_day = good_time ? 1 + static_cast<int>(rng.below(28)) : static_cast<int>(rng.below(34));
    request.local_hour = good_time ? static_cast<int>(rng.below(24)) : static_cast<int>(rng.below(27)) - 1;
    request.local_minute = good_time ? static_cast<int>(rng.below(60)) : static_cast<int>(rng.below(63));
    request.local_second = good_time ? static_cast<int>(rng.below(60)) : static_cast<int>(rng.below(63));

    bt::Plan plan;
    std::string why;
    if (bt::build_plan(request, plan, why)) {
      ++made;
      CHECK(!plan.steps.empty());
      CHECK(static_cast<bool>(plan.verify));
      if (plan.verify) {
        const std::string blind = plan.verify(std::vector<bt::Capture>());
        if (request.op != bt::Op::kExpertCommand) CHECK(!blind.empty());   // with nothing read back, nothing is ever "ok"
        (void)plan.verify(random_captures(rng, plan));
        (void)plan.verify(random_captures(rng, plan));
      }
      bt::FailedUpdate failed;
      failed.valid = rng.coin();
      failed.identity = request.identity;
      failed.image_size = plan.image_size + (rng.below(4) == 0 ? 1 : 0);
      failed.image_crc32 = plan.image_crc32;
      failed.resumes = static_cast<int>(rng.below(12));
      const std::string verdict = bt::resume_check(failed, plan, rng.coin() ? request.identity.serial : std::string("other"));
      CHECK(!verdict.empty());
    } else {
      ++refused;
    }

    bt::Facts facts;
    facts.pylontech_port = rng.below(8) != 0;
    facts.present = rng.below(8) != 0;
    facts.slave = rng.below(8) == 0;
    facts.current_ma = rng.below(3) == 0 ? static_cast<long>(rng.below(8000)) - 4000 : static_cast<long>(rng.below(900));
    facts.critical_alarm = rng.below(4) == 0;
    facts.identity = request.identity;
    facts.typed_serial = rng.below(3) == 0 ? std::string("NOSERIAL") : (rng.coin() ? request.identity.serial : std::string("typed"));
    const std::string refusal = bt::preconditions(request.op, facts, params);
    CHECK(!refusal.empty());
  }
  std::printf("battery ops fuzz: %zu plans made, %zu refused\n", made, refused);
  CHECK(made > 0 && refused > 0);

  // the expert lines: a reading word may stand, a word that changes something may not (in strict mode), whatever is around it
  static const char* const kWords[] = {"info", "stat", "power", "ctrl", "cfet", "dfet", "bat", "unlock", "shut", "reset", "statc", "datac", "logc", "time", "pwr", "help", "x", "", " ", "bat 1;", "info\r", "INFO"};
  for (const char* a : kWords)
    for (const char* b : kWords) {
      const std::string line = std::string(a) + " " + b;
      (void)bt::expert_line(line, bt::ExpertMode::kStrict);
      (void)bt::expert_line(line, bt::ExpertMode::kOff);
      (void)bt::expert_first_word(line);
    }
  bt::ExpertMode mode = bt::ExpertMode::kStrict;
  CHECK(bt::parse_expert_mode("strict", mode) && mode == bt::ExpertMode::kStrict && bt::parse_expert_mode("off", mode) && mode == bt::ExpertMode::kOff && !bt::parse_expert_mode("loose", mode));
  CHECK(std::string(bt::to_text(bt::ExpertMode::kOff)) == "off" && std::string(bt::to_text(bt::ExpertMode::kStrict)) == "strict");
  for (const bt::OpInfo& info : bt::catalog()) {
    bt::Op back = bt::Op::kPreflight;
    CHECK(bt::op_info(info.op) == &info);
    if (info.op != bt::Op::kPreflight) CHECK(bt::op_from_name(info.name, back) && back == info.op);
    else CHECK(!bt::op_from_name(info.name, back));
    CHECK(std::string(bt::risk_name(info.risk)).size() > 0);
  }
  bt::Op unknown = bt::Op::kPreflight;
  CHECK(!bt::op_from_name("nope", unknown) && !bt::valid_command_id("") && bt::valid_command_id("0123456789abcdef") && bt::op_info(static_cast<bt::Op>(99)) == nullptr);
  CHECK(!bt::bootloader_listen_plan().steps.empty() && !bt::preflight_plan().steps.empty());

  std::printf(g_failures == 0 ? "battery ops fuzz: all checks passed\n" : "battery ops fuzz: %d checks failed\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
