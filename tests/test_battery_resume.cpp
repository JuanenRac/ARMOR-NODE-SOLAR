// ARMOR-NODE-SOLAR host tests of the record of a firmware update that did not end well: when it is made, how it ends and the text kept in flash.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

#include "../core/battery_resume.hpp"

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

using namespace armor::solar::battery;

constexpr std::size_t kPortCount = Guard::kPorts;

static Identity identity(const std::string& serial) {
  Identity id;
  id.valid = true;
  id.model = "US3000C"; id.board = "NF4.E2"; id.board_version = "V10R04"; id.soft_version = "V3.0"; id.main_soft_version = "B68.8.0.0";
  id.serial = serial; id.specification = "48V/74AH"; id.capacity_ah = 74; id.cells = 15;
  return id;
}

static Plan plan_of(const std::string& serial, std::size_t size, std::uint32_t crc) {
  Plan plan;
  plan.op = Op::kFirmwareUpdate;
  plan.uses_image = true;
  plan.expected = identity(serial);
  plan.image_size = size;
  plan.image_crc32 = crc;
  return plan;
}

static RunResult result_of(const char* outcome, bool wrote) {
  RunResult r;
  r.outcome = outcome;
  r.wrote = wrote;
  return r;
}

static bool same(const FailedUpdate& a, const FailedUpdate& b) {
  return a.valid == b.valid && a.identity.serial == b.identity.serial && a.identity.model == b.identity.model && a.identity.board == b.identity.board &&
         a.identity.board_version == b.identity.board_version && a.identity.soft_version == b.identity.soft_version && a.identity.main_soft_version == b.identity.main_soft_version &&
         a.identity.specification == b.identity.specification && a.identity.capacity_ah == b.identity.capacity_ah && a.identity.cells == b.identity.cells &&
         a.image_size == b.image_size && a.image_crc32 == b.image_crc32 && a.resumes == b.resumes;
}

static void test_begun() {
  const Plan plan = plan_of("PPTBH00000000001", 200000, 0xDEADBEEF);
  const FailedUpdate first = failed_update_begun(FailedUpdate{}, plan);
  CHECK(first.valid && first.resumes == 0 && first.image_size == 200000 && first.image_crc32 == 0xDEADBEEFu);
  CHECK(first.identity.serial == "PPTBH00000000001" && first.identity.model == "US3000C");
  // the same battery and the same image again: one more try
  const FailedUpdate second = failed_update_begun(first, plan);
  CHECK(second.resumes == 1);
  CHECK(failed_update_begun(second, plan).resumes == 2);
  // another image or another battery starts the count again
  CHECK(failed_update_begun(first, plan_of("PPTBH00000000001", 200000, 0xDEADBEEE)).resumes == 0);
  CHECK(failed_update_begun(first, plan_of("PPTBH00000000002", 200000, 0xDEADBEEF)).resumes == 0);
  CHECK(failed_update_begun(first, plan_of("PPTBH00000000002", 200000, 0xDEADBEEF)).identity.serial == "PPTBH00000000002");
}

static void test_ended() {
  const Plan plan = plan_of("PPTBH00000000001", 200000, 0xDEADBEEF);
  const FailedUpdate none{};
  const FailedUpdate old = failed_update_begun(none, plan_of("PPTBH00000000009", 150000, 7));
  // good: nothing is kept, whatever was
  CHECK(!failed_update_ended(none, plan, result_of("ok", true)).valid);
  CHECK(!failed_update_ended(old, plan, result_of("ok", true)).valid);
  // not good and something was written: the record of this try
  for (const char* outcome : {"failed", "partial", "rejected", "retry"}) {
    const FailedUpdate kept = failed_update_ended(none, plan, result_of(outcome, true));
    CHECK(kept.valid && kept.identity.serial == "PPTBH00000000001" && kept.resumes == 0);
    CHECK(same(kept, failed_update_begun(none, plan)));   // what was kept BEFORE the first byte is what the end would keep: a restart in between changes nothing
  }
  // not good and nothing written: what there was
  CHECK(!failed_update_ended(none, plan, result_of("failed", false)).valid);
  CHECK(same(failed_update_ended(old, plan, result_of("failed", false)), old));
  // the third try on the same battery counts
  const FailedUpdate one = failed_update_ended(none, plan, result_of("failed", true));
  const FailedUpdate two = failed_update_ended(one, plan, result_of("failed", true));
  CHECK(two.resumes == 1 && failed_update_ended(two, plan, result_of("failed", true)).resumes == 2);
}

static void fill(FailedUpdate* records) {
  records[1] = failed_update_begun(FailedUpdate{}, plan_of("PPTBH00000000002", 262144, 0x12345678));
  records[1].resumes = 3;
  records[9] = failed_update_begun(FailedUpdate{}, plan_of("A\"B\\C", 65536, 4294967295u));
}

static void test_round_trip() {
  FailedUpdate records[kPortCount];
  fill(records);
  const std::string text = failed_updates_to_json(records, kPortCount);
  FailedUpdate back[kPortCount];
  CHECK(failed_updates_from_json(text, back, kPortCount));
  for (std::size_t i = 0; i < kPortCount; ++i) CHECK(same(records[i], back[i]));
  CHECK(back[1].resumes == 3 && back[9].identity.serial == "A\"B\\C" && back[9].image_crc32 == 4294967295u && !back[0].valid);
  // the text is the same when it is written again
  CHECK(failed_updates_to_json(back, kPortCount) == text);
  CHECK(text.size() < 1000);   // small enough to live in the NVS of the node with room to spare
  // nothing to keep
  FailedUpdate empty[kPortCount];
  const std::string nothing = failed_updates_to_json(empty, kPortCount);
  CHECK(nothing == "{\"v\":1,\"ports\":[]}");
  FailedUpdate loaded[kPortCount];
  fill(loaded);
  CHECK(failed_updates_from_json(nothing, loaded, kPortCount));
  for (std::size_t i = 0; i < kPortCount; ++i) CHECK(!loaded[i].valid);   // what was there is gone
}

// The text of what is about to be kept: one record in place of the one in the list.
static void test_instead() {
  FailedUpdate records[kPortCount];
  fill(records);
  const FailedUpdate other = failed_update_begun(FailedUpdate{}, plan_of("PPTBH00000000005", 100000, 99));
  const std::string text = failed_updates_to_json(records, kPortCount, 3, &other);
  FailedUpdate back[kPortCount];
  CHECK(failed_updates_from_json(text, back, kPortCount));
  CHECK(back[2].valid && back[2].identity.serial == "PPTBH00000000005" && back[1].valid && back[9].valid);   // port 3 added, the others as they were
  CHECK(!records[2].valid);                                                                                    // the list itself is not touched
  const FailedUpdate gone{};
  FailedUpdate again[kPortCount];
  CHECK(failed_updates_from_json(failed_updates_to_json(records, kPortCount, 2, &gone), again, kPortCount));
  CHECK(!again[1].valid && again[9].valid);                                                                    // port 2 emptied
  CHECK(failed_updates_to_json(records, kPortCount, 0, &other) == failed_updates_to_json(records, kPortCount));  // port 0 is nobody's
  CHECK(failed_updates_to_json(records, kPortCount, 11, &other) == failed_updates_to_json(records, kPortCount));
}

static bool refused(const std::string& text) {
  FailedUpdate records[kPortCount];
  fill(records);
  const bool ok = failed_updates_from_json(text, records, kPortCount);
  for (std::size_t i = 0; i < kPortCount; ++i) if (records[i].valid) return false;   // a refused text leaves nothing, not half
  return !ok;
}

static std::string entry(const std::string& port, const std::string& size = "100000", const std::string& crc = "5", const std::string& resumes = "0") {
  return "{\"port\":" + port + ",\"serial\":\"S\",\"image_size\":" + size + ",\"image_crc32\":" + crc + ",\"resumes\":" + resumes + "}";
}

static std::string document(const std::string& ports, const std::string& version = "1") { return "{\"v\":" + version + ",\"ports\":" + ports + "}"; }

static void test_refused() {
  CHECK(refused(""));
  CHECK(refused("not json"));
  CHECK(refused("[]"));
  CHECK(refused("{}"));
  CHECK(refused(document("[]", "2")));
  CHECK(refused(document("[]", "0")));
  CHECK(refused("{\"v\":1}"));
  CHECK(refused(document("{}")));
  CHECK(refused(document("[1]")));
  CHECK(refused(document("[" + entry("0") + "]")));
  CHECK(refused(document("[" + entry("11") + "]")));
  CHECK(refused(document("[" + entry("1.5") + "]")));
  CHECK(refused(document("[" + entry("\"1\"") + "]")));
  CHECK(refused(document("[" + entry("1") + "," + entry("1") + "]")));                      // a port twice
  CHECK(refused(document("[" + entry("1") + "," + entry("2", "10") + "]")));                // the good one first, a bad one after: none is kept
  CHECK(refused(document("[" + entry("1", "0") + "]")));
  CHECK(refused(document("[" + entry("1", "65535") + "]")));                                // smaller than an image can be
  CHECK(refused(document("[" + entry("1", "524289") + "]")));                               // bigger than an image can be
  CHECK(refused(document("[" + entry("1", "100000", "-1") + "]")));
  CHECK(refused(document("[" + entry("1", "100000", "4294967296") + "]")));
  CHECK(refused(document("[" + entry("1", "100000", "5", "-1") + "]")));
  CHECK(refused(document("[" + entry("1", "100000", "5", std::to_string(kMaxResumes + 1)) + "]")));
  CHECK(refused(document("[" + entry("1") + ",{},{},{},{},{},{},{},{},{},{}]")));          // more entries than ports
  CHECK(refused("{\"v\":1,\"ports\":[],\"v\":1}"));                                         // a repeated name is not parsed at all
  // the limits themselves are fine
  FailedUpdate records[kPortCount];
  CHECK(failed_updates_from_json(document("[" + entry("10", "65536", "0", "10") + "," + entry("1", "524288", "4294967295", std::to_string(kMaxResumes)) + "]"), records, kPortCount));
  CHECK(records[0].valid && records[9].valid && records[9].resumes == kMaxResumes && records[0].image_size == 524288 && records[0].image_crc32 == 4294967295u);
  // a record without texts is still a record (a battery that prints no board)
  CHECK(failed_updates_from_json(document("[" + entry("3") + "]"), records, kPortCount) && records[2].valid && records[2].identity.model.empty() && records[2].identity.capacity_ah == -1);
}

static void test_long_text() {
  const std::string long_text(500, 'x');
  const std::string text = document("[{\"port\":2,\"serial\":\"" + long_text + "\",\"model\":\"" + long_text + "\",\"image_size\":100000,\"image_crc32\":5,\"resumes\":0}]");
  FailedUpdate records[kPortCount];
  CHECK(failed_updates_from_json(text, records, kPortCount));
  CHECK(records[1].identity.serial.size() == kResumeTextMax && records[1].identity.model.size() == kResumeTextMax);
}

// A record read from flash is only an offer: the rules of a resume still apply to it.
static void test_still_an_offer() {
  FailedUpdate records[kPortCount];
  fill(records);
  FailedUpdate back[kPortCount];
  CHECK(failed_updates_from_json(failed_updates_to_json(records, kPortCount), back, kPortCount));
  const Plan same_image = plan_of("PPTBH00000000002", 262144, 0x12345678);
  CHECK(resume_check(back[1], same_image, "PPTBH00000000002") == refusal::kNone);
  CHECK(resume_check(back[1], same_image, "PPTBH00000000003") == refusal::kSerialMismatch);
  CHECK(resume_check(back[1], plan_of("PPTBH00000000002", 262144, 0x12345679), "PPTBH00000000002") == refusal::kImageMismatch);
  CHECK(resume_check(back[0], same_image, "PPTBH00000000002") == refusal::kNothingToResume);
  FailedUpdate tired = back[1];
  tired.resumes = kMaxResumes;
  CHECK(resume_check(tired, same_image, "PPTBH00000000002") == refusal::kLocked);
}

int main() {
  test_begun();
  test_ended();
  test_round_trip();
  test_instead();
  test_refused();
  test_long_text();
  test_still_an_offer();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
