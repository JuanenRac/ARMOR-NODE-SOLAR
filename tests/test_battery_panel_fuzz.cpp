// ARMOR-NODE-SOLAR - host test of the writing to a battery from the panel (core/battery_panel.hpp) from a fixed pseudo-random sequence: who may ask (every combination), the limit of orders in
// a minute, the version and board an image states, the record of who did what (written, read back, damaged) and the campaign on a stack driven by any order of events. Whatever is done to
// a campaign it stays in a state of its table and can be written and read back. No battery was used.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "../core/battery_panel.hpp"

namespace {
int g_failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++g_failures; } } while (0)

namespace bp = armor::solar::battery::panel;
namespace bt = armor::solar::battery;

struct Rng {
  std::uint64_t state = 0xA24BAED4963EE407ULL;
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

const char* const kModels[] = {"US2000C", "US3000C", "UP5000", "US5000", "US2KBPL", "", "Other"};
const char* const kChips[] = {"older", "newer", "unknown", ""};
const char* const kSerials[] = {"ABCDEFGH12345", "ABCDEFGH12346", "ABCDEFGH12347", "", "bad serial!", "SN-1"};
const char* const kVersions[] = {"1.5", "2.3", "x", "", "12"};
const char* const kBoards[] = {"US2000C", "US2000C_NF4", "E32000C_NF4", "US5000", "Other", ""};

bp::Module random_module(Rng& rng, int number) {
  bp::Module m;
  m.number = number;
  m.serial = pick(rng, kSerials);
  m.model = pick(rng, kModels);
  m.board = pick(rng, kBoards);
  m.chip = pick(rng, kChips);
  return m;
}

// A list of modules that a campaign accepts: every one of a model with a rule, its chip known, its serial its own.
std::vector<bp::Module> good_list(Rng& rng, std::string& board_out, std::string& version_out) {
  std::vector<bp::Module> list;
  const std::uint32_t n = 1 + rng.below(4);
  const bool newer = rng.coin();
  for (std::uint32_t i = 0; i < n; ++i) {
    bp::Module m;
    m.number = static_cast<int>(i + 1);
    m.serial = "SERIAL-ABC" + std::to_string(i);
    m.model = "US3000C";
    m.chip = newer ? "newer" : "older";
    m.board = "";
    list.push_back(m);
  }
  version_out = "1.1";
  board_out = newer ? "US2000C_NF4" : "US2000C";
  return list;
}

const char* const kRefusals[] = {"bootloader", "nothing_to_resume", "chip_unknown", "busy", "serial_mismatch", "image_mismatch", "disabled", "unknown_model", "serial_unreadable"};
const char* const kStates[] = {"active", "stopped", "return_cable", "done", "cancelled", ""};

void gates() {
  for (int mask = 0; mask < 32; ++mask) {
    bp::Gate g;
    g.admin = (mask & 1) != 0;
    g.https = (mask & 2) != 0;
    g.enabled = (mask & 4) != 0;
    g.password = (mask & 8) != 0;
    g.working = (mask & 16) != 0;
    const std::string why = bp::gate_refusal(g);
    CHECK(why.empty() == (mask == 31));
  }
  CHECK(bp::gate_refusal(bp::Gate{false, true, true, true, true}) == "forbidden");
  CHECK(bp::gate_refusal(bp::Gate{true, false, true, true, true}) == "https_required");
  CHECK(bp::gate_refusal(bp::Gate{true, true, false, true, true}) == "battery_write_disabled");
  CHECK(bp::gate_refusal(bp::Gate{true, true, true, false, true}) == "no_password");
  CHECK(bp::gate_refusal(bp::Gate{true, true, true, true, false}) == "node_paused");

  bp::OrderLimit limit;
  unsigned allowed = 0;
  for (unsigned i = 0; i < 30; ++i) if (limit.allow(1000 + i)) ++allowed;
  CHECK(allowed == bp::OrderLimit::kPerMinute);
  CHECK(!limit.allow(1000 + 59'999));
  CHECK(limit.allow(1000 + bp::OrderLimit::kWindowMs));                    // a new minute
}

void images(Rng& rng) {
  CHECK(bp::image_version(std::vector<std::uint8_t>()).empty() && bp::image_board(std::vector<std::uint8_t>()).empty());
  for (int round = 0; round < 100; ++round) {
    std::vector<std::uint8_t> image(rng.below(3) == 0 ? rng.below(64) : bt::kImageMinBytes + rng.below(64));
    for (std::uint8_t& b : image) b = rng.below(3) == 0 ? 0 : static_cast<std::uint8_t>(rng.below(2) == 0 ? 0x21 + rng.below(90) : rng.next());
    const std::string version = bp::image_version(image), board = bp::image_board(image);
    CHECK(image.size() >= bt::kImageMinBytes || (version.empty() && board.empty()));
    CHECK(board.find('\x01') == std::string::npos);
  }
  std::vector<std::uint8_t> image(bt::kImageMinBytes + 8, 0);
  image[bt::kImageVersionOffset] = 7;
  image[bt::kImageVersionOffset + 1] = 3;
  for (std::size_t i = 0; i < 5; ++i) image[bt::kImageBoardOffset + i] = static_cast<std::uint8_t>('A' + i);
  CHECK(bp::image_version(image) == "3.7" && bp::image_board(image) == "ABCDE");
  image[bt::kImageBoardOffset + 2] = 0x01;
  CHECK(bp::image_board(image).empty());                                  // a byte that is no character: no board
}

void audit(Rng& rng) {
  bp::Audit log;
  for (int i = 0; i < 100; ++i) {
    bp::AuditEntry e;
    e.at_s = rng.below(2) == 0 ? 0 : 1700000000ULL + rng.below(100000);
    e.user = std::string(rng.below(60), 'u');
    e.port = static_cast<int>(rng.below(11));
    e.event = std::string(rng.below(20), 'e');
    e.op = std::string(rng.below(40), 'o');
    e.detail = std::string(rng.below(100), 'd');
    e.serial = std::string(rng.below(40), 's');
    log.add(e);
    CHECK(log.entries().size() <= bp::Audit::kCapacity && log.to_json().size() <= bp::Audit::kMaxBytes + 400);
  }
  bp::Audit back;
  back.from_json(log.to_json());
  CHECK(back.entries().size() == log.entries().size());
  for (const char* junk : {"", "null", "{}", "[1,2,{\"at\":5,\"user\":\"x\"}]", "[{\"at\":-1,\"port\":99}]", "not json", "[{}]"}) {
    bp::Audit damaged;
    damaged.from_json(junk);
    CHECK(damaged.entries().size() <= 1);
  }
  std::string many = "[";
  for (int i = 0; i < 40; ++i) many += std::string(i ? "," : "") + "{\"at\":1,\"user\":\"u\"}";
  bp::Audit capped;
  capped.from_json(many + "]");
  CHECK(capped.entries().size() == bp::Audit::kCapacity);
}

void boards_and_modules(Rng& rng) {
  for (const char* model : kModels)
    for (const char* chip : kChips)
      for (const char* version : kVersions) (void)bp::expected_board(model, chip, version);
  CHECK(bp::expected_board("US5000", "older", "1.0") == "US5000" && bp::expected_board("US5000", "newer", "1.9") == "E32000C_NF4" && bp::expected_board("US5000", "newer", "2.0") == "US2000C_NF4");
  CHECK(bp::expected_board("US3000C", "newer", "") == "US2000C_NF4" && bp::expected_board("US3000C", "older", "") == "US2000C" && bp::expected_board("US3000C", "unknown", "").empty());
  CHECK(bp::expected_board("US2KBPL", "older", "").empty());
  bp::Image image;
  image.board = "US2000C";
  for (int i = 0; i < 300; ++i) {
    bp::Module m = random_module(rng, i);
    image.version = pick(rng, kVersions);
    image.board = pick(rng, kBoards);
    const std::string problem = bp::module_problem(m, image);
    CHECK(problem.empty() || problem == "serial_unreadable" || problem == "unsupported_model" || problem == "chip_unknown" || problem == "image_mismatch");
  }
  CHECK(bp::modules_from_reading("").empty() && bp::modules_from_reading("[]").empty() && bp::modules_from_reading("{\"kind\":\"inverter\"}").empty());
  CHECK(bp::modules_from_reading("{\"kind\":\"battery\"}").empty() && bp::modules_from_reading("{\"kind\":\"battery\",\"stack\":5}").empty());
  const auto found = bp::modules_from_reading("{\"kind\":\"battery\",\"model\":\"US3000C\",\"stack\":[{\"n\":1,\"present\":true,\"serial\":\"A1\"},{\"n\":2,\"present\":false},3,{\"n\":3,\"present\":true,\"model\":\"UP5000\",\"chip\":\"newer\",\"board\":\"B\"}]}");
  CHECK(found.size() == 2 && found[0].model == "US3000C" && found[0].chip == "unknown" && found[1].model == "UP5000" && found[1].chip == "newer" && found[1].board == "B");
  std::string many = "{\"kind\":\"battery\",\"stack\":[";
  for (int i = 0; i < 20; ++i) many += std::string(i ? "," : "") + "{\"n\":" + std::to_string(i) + ",\"present\":true}";
  CHECK(bp::modules_from_reading(many + "]}").size() == 16);
}

void campaigns(Rng& rng) {
  // the refusals of a start
  {
    bp::Campaign c;
    std::string board, version;
    bp::Image image;
    int problem = -1;
    std::vector<bp::Module> list = good_list(rng, board, version);
    image.board = board;
    image.version = version;
    image.size = bt::kImageMinBytes + 10;
    CHECK(c.create(0, "u", list, image, problem) == "invalid_request" && c.create(11, "u", list, image, problem) == "invalid_request");
    bp::Image no_board = image;
    no_board.board.clear();
    CHECK(c.create(1, "u", list, no_board, problem) == "image_missing");
    bp::Image small = image;
    small.size = 1;
    CHECK(c.create(1, "u", list, small, problem) == "image_missing");
    CHECK(c.create(1, "u", {}, image, problem) == "no_battery");
    bp::Image other = image;
    other.board = "Other";
    CHECK(c.create(1, "u", list, other, problem) == "image_mismatch" && problem == 1);
    std::vector<bp::Module> repeated = list;
    repeated.push_back(list[0]);
    repeated.back().number = 9;
    CHECK(c.create(1, "u", repeated, image, problem) == "serial_repeated" && problem == 9);
    repeated.back().serial = "bad serial!";
    CHECK(c.create(1, "u", repeated, image, problem) == "serial_unreadable");
    repeated.back().serial = "OTHER-SER1";
    repeated.back().model = "US2KBPL";
    CHECK(c.create(1, "u", repeated, image, problem) == "unsupported_model");
    repeated.back().model = "US3000C";
    repeated.back().chip = "unknown";
    CHECK(c.create(1, "u", repeated, image, problem) == "chip_unknown");
    CHECK(c.create(2, "u", list, image, problem).empty() && c.open() && c.state == "active");
    CHECK(c.create(2, "u", list, image, problem) == "campaign_open");
    CHECK(c.same_image(image.size, image.crc32) && !c.same_image(image.size + 1, image.crc32));
  }

  // events in any order
  for (int round = 0; round < 300; ++round) {
    bp::Campaign c;
    std::string board, version;
    bp::Image image;
    int problem = 0;
    std::vector<bp::Module> list = good_list(rng, board, version);
    image.board = board;
    image.version = version;
    image.size = bt::kImageMinBytes + 100;
    image.crc32 = static_cast<std::uint32_t>(rng.next());
    CHECK(c.create(1 + static_cast<int>(rng.below(10)), "user", list, image, problem).empty());
    for (int step = 0; step < 60; ++step) {
      switch (rng.below(13)) {
        case 0: (void)c.can_check(); break;
        case 1: c.checking(); break;
        case 2: {
          bt::Identity seen;
          seen.serial = rng.below(4) == 0 ? "other" : (c.module() != nullptr ? c.module()->serial : std::string());
          seen.model = rng.below(4) == 0 ? "UP5000" : (rng.coin() ? "US3000C" : "");
          seen.board = rng.below(4) == 0 ? "Zed" : "";
          c.armed(seen);
          break;
        }
        case 3: c.refused(pick(rng, kRefusals)); break;
        case 4: c.lapsed(rng.coin() ? "timeout" : "withdrawn"); break;
        case 5: (void)c.can_execute(rng.coin() && c.module() != nullptr ? c.module()->serial : std::string("typed")); break;
        case 6: c.updating(); break;
        case 7: c.ended(rng.coin() ? "ok" : "failed", rng.coin() ? "" : (rng.coin() ? "firmware:crc" : "bootloader")); break;
        case 8: (void)c.retry(); break;
        case 9: if (rng.below(6) == 0) (void)c.cancel(); break;
        case 10: if (rng.below(3) == 0) (void)c.finish(); break;
        case 11: c.restarted(); break;
        default: {
          const std::string text = c.to_json();
          bp::Campaign again;
          CHECK(again.from_json(text) && again.to_json() == text);
          break;
        }
      }
      bool known = false;
      for (const char* s : kStates) if (c.state == s) known = true;
      CHECK(known && c.current <= c.modules.size());
    }
  }

  // a document that is not a campaign
  for (const char* junk : {"", "null", "[]", "{}", "{\"image\":{},\"modules\":[]}", "{\"image\":{},\"modules\":[{}],\"state\":\"active\",\"port\":0}", "{\"image\":{},\"modules\":[{}],\"state\":\"weird\",\"port\":1}",
                           "{\"image\":5,\"modules\":[{}],\"state\":\"active\",\"port\":1}"}) {
    bp::Campaign c;
    CHECK(!c.from_json(junk) && c.state.empty() && c.to_json() == "null");
  }
  bp::Campaign ok;
  CHECK(ok.from_json("{\"image\":{\"board\":\"B\",\"size\":9},\"modules\":[{\"n\":1,\"serial\":\"S\"}],\"state\":\"done\",\"port\":2}") && ok.state == "done" && ok.modules.size() == 1);
}
}  // namespace

int main() {
  Rng rng;
  gates();
  images(rng);
  audit(rng);
  boards_and_modules(rng);
  campaigns(rng);
  std::printf(g_failures == 0 ? "battery panel fuzz: all checks passed\n" : "battery panel fuzz: %d checks failed\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
