// ARMOR-NODE-SOLAR - host tests of the question to the server's store of firmware packages (core/store_check.hpp): the address, the answer, the decision and the notice kept in RAM.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
// Nothing here touches hardware or a network.
#include <cstdio>
#include <string>

#if __has_include("../core/store_check.hpp")
#include "../core/store_check.hpp"
#else
#include "../main/core/store_check.hpp"   // RADAR keeps the shared core files under main/
#endif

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
using namespace armor::store_check;

static const std::string kSha(64, 'a');

static std::string answer_text(bool enabled, bool flag, const std::string& version, const std::string& id_version = "", const std::string& sha = kSha) {
  const std::string idv = id_version.empty() ? version : id_version;
  return std::string("{\"enabled\":") + (enabled ? "true" : "false") + ",\"update_available\":" + (flag ? "true" : "false") +
         ",\"current\":\"0.8.0.0\",\"latest\":{\"id\":\"solar:s3-eth:" + idv + "\",\"version\":\"" + version + "\",\"sha256\":\"" + sha +
         "\",\"size\":1500000,\"signed\":true,\"uploaded_at\":\"2026-01-01T00:00:00Z\"}}";
}

static void test_setting() {
  json::Value v;
  CHECK(json::parse("{}", v) && !enabled_in(v));
  CHECK(json::parse("{\"firmware_store_check\":true}", v) && enabled_in(v));
  CHECK(json::parse("{\"firmware_store_check\":false}", v) && !enabled_in(v));
  CHECK(json::parse("{\"firmware_store_check\":\"true\"}", v) && !enabled_in(v));
  CHECK(json::parse("{\"firmware_store_check\":1}", v) && !enabled_in(v));
  CHECK(json::parse("{\"firmware_store_check\":null}", v) && !enabled_in(v));
  CHECK(!kDefaultEnabled);
}

static void test_path() {
  CHECK(request_path("solar", "s3-eth", "0.8.0.8", "node-1") == "/api/v1/firmware/store/check?node_id=node-1&kind=solar&board=s3-eth&version=0.8.0.8");
  CHECK(request_path("hmi", "lcd7box", "0.1.0", "a_b-2") == "/api/v1/firmware/store/check?node_id=a_b-2&kind=hmi&board=lcd7box&version=0.1.0");
  // each part is checked: nothing that changes the shape of the address gets through
  CHECK(request_path("so lar", "s3-eth", "0.8.0", "n1").empty());
  CHECK(request_path("solar", "s3/eth", "0.8.0", "n1").empty());
  CHECK(request_path("solar", "s3-eth", "0.8.0&x=1", "n1").empty());
  CHECK(request_path("solar", "s3-eth", "0.8.0", "n1?x").empty());
  CHECK(request_path("solar", "s3-eth", "0.8.0", "N1").empty());          // node ids are lower case
  CHECK(request_path("solar", "s3-eth", "0.8.0", "").empty());
  CHECK(request_path("", "s3-eth", "0.8.0", "n1").empty());
  CHECK(request_path("solar", "", "0.8.0", "n1").empty());
  CHECK(request_path("solar", "s3-eth", "", "n1").empty());
  CHECK(request_path("solar", "s3-eth", "%2e%2e", "n1").empty());
  CHECK(request_path("Solar", "s3-eth", "0.8.0", "n1").empty());
  CHECK(request_path("solar", "s3-eth", std::string(33, '1'), "n1").empty());
  CHECK(!request_path("solar", "s3-eth", std::string(32, '1'), "n1").empty());
  CHECK(request_path("solar", std::string(65, 'a'), "0.8.0", "n1").empty());
  CHECK(request_path("solar", "s3-eth", "0.8.0\r\nX: y", "n1").empty());
}

static void test_bearer() {
  CHECK(bearer_header("abcdefghijklmnopqrstuvwxyz012345") == "Bearer abcdefghijklmnopqrstuvwxyz012345");
  CHECK(bearer_header("").empty());
  CHECK(bearer_header("a b").empty());
  CHECK(bearer_header("tok\r\nX: y").empty());
  CHECK(bearer_header(std::string(257, 'a')).empty());
}

static void test_answer() {
  Answer a;
  CHECK(parse_answer(answer_text(true, true, "0.9.0.0"), "solar", "s3-eth", a) && a.enabled && a.update_available && a.has_latest && a.latest.version == "0.9.0.0" && a.latest.size == 1500000 && a.latest.sha256 == kSha);
  CHECK(parse_answer("{\"enabled\":true,\"update_available\":false}", "solar", "s3-eth", a) && a.enabled && !a.has_latest);
  CHECK(parse_answer("{\"enabled\":false,\"update_available\":false}", "solar", "s3-eth", a) && !a.enabled);
  CHECK(parse_answer("{\"enabled\":true,\"update_available\":false,\"latest\":null}", "solar", "s3-eth", a) && !a.has_latest);
  // what is not the answer is not believed
  CHECK(!parse_answer("", "solar", "s3-eth", a) && !a.enabled && !a.has_latest);
  CHECK(!parse_answer("not json", "solar", "s3-eth", a));
  CHECK(!parse_answer("[]", "solar", "s3-eth", a));
  CHECK(!parse_answer("{\"update_available\":true}", "solar", "s3-eth", a));
  CHECK(!parse_answer("{\"enabled\":\"yes\"}", "solar", "s3-eth", a));
  CHECK(!parse_answer(std::string(kMaxAnswer + 1, ' '), "solar", "s3-eth", a));
  CHECK(!parse_answer("{\"enabled\":true,\"latest\":5}", "solar", "s3-eth", a));
  CHECK(!parse_answer(answer_text(true, true, "0.9.0.0", "", std::string(63, 'a')), "solar", "s3-eth", a));    // short hash
  CHECK(!parse_answer(answer_text(true, true, "0.9.0.0", "", std::string(64, 'A')), "solar", "s3-eth", a));    // upper case
  CHECK(!parse_answer(answer_text(true, true, "0.9.0.0", "0.9.0.1"), "solar", "s3-eth", a));                   // id of another version
  CHECK(!parse_answer(answer_text(true, true, "0.9.0.0"), "solar", "s3-wifi", a));                             // id of another board
  CHECK(!parse_answer(answer_text(true, true, "0.9.0.0"), "radar", "s3-eth", a));                              // id of another type
  CHECK(!parse_answer(answer_text(true, true, "0.9/0.0"), "solar", "s3-eth", a));
  CHECK(!parse_answer("{\"enabled\":true,\"latest\":{\"id\":\"solar:s3-eth:0.9.0.0\",\"version\":\"0.9.0.0\",\"sha256\":\"" + kSha + "\",\"size\":0}}", "solar", "s3-eth", a));
  CHECK(!a.has_latest);   // a refused answer leaves nothing behind
}

static void test_decide() {
  Answer a;
  CHECK(parse_answer(answer_text(true, true, "0.9.0.0"), "solar", "s3-eth", a));
  CHECK(decide("0.8.0.8", a) == State::kNewer);
  CHECK(decide("0.9.0.0", a) == State::kUpToDate);      // the flag says yes, the versions say it is the same
  CHECK(decide("0.9.0.1", a) == State::kUpToDate);      // older kept than the running one
  CHECK(decide("garbage", a) == State::kUpToDate);      // a running version that does not compare is never told to update
  CHECK(parse_answer(answer_text(true, false, "0.9.0.0"), "solar", "s3-eth", a));
  CHECK(decide("0.8.0.8", a) == State::kNewer);         // the flag says no, the versions say yes: the versions win
  CHECK(parse_answer(answer_text(true, true, "0.9.0.0-rc1"), "solar", "s3-eth", a));
  CHECK(decide("0.8.0.8", a) == State::kUpToDate);      // a pre-release is never offered
  CHECK(parse_answer(answer_text(false, true, "0.9.0.0"), "solar", "s3-eth", a));
  CHECK(decide("0.8.0.8", a) == State::kStoreOff);
  CHECK(parse_answer("{\"enabled\":true,\"update_available\":false}", "solar", "s3-eth", a));
  CHECK(decide("0.8.0.8", a) == State::kUpToDate);
  CHECK(decide("0.8.0.9", a) == State::kUpToDate);
}

static void test_failure_and_names() {
  CHECK(std::string(failure_for_status(0)) == "unreachable");
  CHECK(std::string(failure_for_status(401)) == "unauthorized");
  CHECK(std::string(failure_for_status(403)) == "store_off_or_forbidden");
  CHECK(std::string(failure_for_status(404)) == "not_offered");
  CHECK(std::string(failure_for_status(429)) == "too_many_requests");
  CHECK(std::string(failure_for_status(503)) == "server_error");
  CHECK(std::string(failure_for_status(302)) == "unexpected_status");
  CHECK(std::string(state_name(State::kNewer)) == "newer" && std::string(state_name(State::kIdle)) == "idle" && std::string(state_name(State::kFailed)) == "failed");
}

static void test_notice() {
  Notice n;
  CHECK(n.state() == State::kIdle && !n.newer() && n.to_json() == "{\"state\":\"idle\"}");
  Answer a;
  CHECK(parse_answer(answer_text(true, true, "0.9.0.0"), "solar", "s3-eth", a));
  n.answered("0.8.0.8", a);
  CHECK(n.newer() && n.version() == "0.9.0.0" && n.sha256() == kSha);
  CHECK(n.to_json() == "{\"state\":\"newer\",\"version\":\"0.9.0.0\",\"sha256\":\"" + kSha + "\"}");
  n.answered("0.9.0.0", a);   // asked again, now up to date: the old notice is gone
  CHECK(!n.newer() && n.version().empty() && n.state() == State::kUpToDate);
  n.answered("0.8.0.8", a);
  n.failed("unreachable");    // a failed question does not keep a stale "available"
  CHECK(!n.newer() && n.version().empty() && n.reason() == "unreachable" && n.to_json() == "{\"state\":\"failed\",\"reason\":\"unreachable\"}");
  n.failed(nullptr);
  CHECK(n.reason() == "unexpected_status");
  n.off();
  CHECK(n.state() == State::kOff && n.to_json() == "{\"state\":\"off\"}");
  n.answered("0.8.0.8", a);
  n.clear();   // a restart
  CHECK(n.state() == State::kIdle && n.version().empty());
}

int main() {
  test_setting();
  test_path();
  test_bearer();
  test_answer();
  test_decide();
  test_failure_and_names();
  test_notice();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
