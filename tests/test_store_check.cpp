// ARMOR-NODE-SOLAR - host tests of the question to the server's store of firmware packages (core/store_check.hpp): the address, the answer, the decision and the notice kept in RAM.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
// Nothing here touches hardware or a network.
#include <cstdio>
#include <string>
#include <vector>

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

static const std::string kToken = "abcdefghij0123456789ABCDEF";

static void test_url() {
  CHECK(url_is_valid("https://armor.example.org"));
  CHECK(url_is_valid("https://192.168.1.2:8443"));
  CHECK(url_is_valid("https://armor-server.local:443/"));
  CHECK(!url_is_valid("http://armor.example.org"));              // never plain HTTP
  CHECK(!url_is_valid("https://"));
  CHECK(!url_is_valid("https://host/path"));                     // the request path is the node's own
  CHECK(!url_is_valid("https://host?x=1"));
  CHECK(!url_is_valid("https://user:pass@host"));                // no credentials in an address
  CHECK(!url_is_valid("https://host:0"));
  CHECK(!url_is_valid("https://host:65536"));
  CHECK(!url_is_valid("https://host:"));
  CHECK(!url_is_valid("https://host:80a"));
  CHECK(!url_is_valid("https://.host"));
  CHECK(!url_is_valid("https://host-"));
  CHECK(!url_is_valid("https://ho st"));
  CHECK(!url_is_valid("https://host#frag"));
  CHECK(!url_is_valid(std::string("https://") + std::string(kMaxUrl, 'a')));
  CHECK(base_url("https://armor.example.org:8443/") == "https://armor.example.org:8443");
  CHECK(base_url("https://armor.example.org") == "https://armor.example.org");
  CHECK(base_url("ftp://x").empty());
}

static void test_a_new_address_drops_the_token() {
  Setup out;
  out.url = "https://one.example"; out.token = kToken;
  auto read = [&out](const char* document) { armor::json::Value value; CHECK(armor::json::parse(document, value)); read_setup(value, out, [](const std::string&, const char*) {}); };
  read("{\"firmware_store\":{\"url\":\"https://one.example\"}}");
  CHECK(out.token == kToken);
  read("{\"firmware_store\":{\"url\":\"https://two.example\"}}");
  CHECK(out.token.empty());
}

static void test_token() {
  CHECK(token_is_valid(kToken));
  CHECK(!token_is_valid("short"));
  CHECK(!token_is_valid(std::string(kMaxToken + 1, 'a')));
  CHECK(!token_is_valid("abcdefghij0123456789 ABCDEF"));         // a space cannot travel in a header
  CHECK(!token_is_valid("abcdefghij0123456789\"ABCDEF"));
  Setup own; own.token = kToken;
  CHECK(token_to_use(own, "ffffffffffffffffffffffff") == kToken);
  Setup none;
  CHECK(token_to_use(none, "ffffffffffffffffffffffff") == "ffffffffffffffffffffffff");
  CHECK(token_to_use(none, "").empty());
}

static std::string written(const Setup& s, bool secrets) {
  json::Writer w;
  w.begin_object();
  write_setup(w, s, secrets);
  w.end_object();
  return w.str();
}

struct Wrong { std::string path, code; };
static std::vector<Wrong> read_from(const std::string& text, Setup& s) {
  std::vector<Wrong> wrong;
  json::Value doc;
  CHECK(json::parse(text, doc));
  read_setup(doc, s, [&](const std::string& path, const char* code) { wrong.push_back({path, code}); });
  return wrong;
}

static void test_setup() {
  Setup s;
  CHECK(!s.check && s.url.empty() && s.token.empty());                 // off by default, nothing set
  CHECK(read_from("{}", s).empty() && !s.check);                       // an absent section changes nothing
  CHECK(read_from("{\"firmware_store\":{\"check\":true,\"url\":\"https://srv.example.org:8443\",\"token\":\"" + kToken + "\"}}", s).empty());
  CHECK(s.check && s.url == "https://srv.example.org:8443" && s.token == kToken);
  CHECK(read_from("{\"firmware_store\":{\"check\":false}}", s).empty() && !s.check && s.url == "https://srv.example.org:8443");   // the rest stays
  CHECK(read_from("{\"firmware_store\":{\"token\":\"\"}}", s).empty() && s.token == kToken);   // an empty token keeps the stored one
  CHECK(read_from("{\"firmware_store\":{\"token_clear\":true}}", s).empty() && s.token.empty());
  auto w1 = read_from("{\"firmware_store\":5}", s);
  CHECK(w1.size() == 1 && w1[0].path == "firmware_store" && w1[0].code == "invalid");
  auto w2 = read_from("{\"firmware_store\":{\"check\":1,\"url\":3,\"token\":true}}", s);
  CHECK(w2.size() == 3 && w2[0].path == "firmware_store.check" && w2[1].path == "firmware_store.url" && w2[2].path == "firmware_store.token");
  auto w3 = read_from("{\"firmware_store\":{\"url\":\"" + std::string(kMaxUrl + 1, 'a') + "\",\"token\":\"" + std::string(kMaxToken + 1, 'b') + "\"}}", s);
  CHECK(w3.size() == 2 && w3[0].code == "too_long" && w3[1].code == "too_long");

  // the whole is checked after it is read
  std::vector<Wrong> problems;
  auto bad = [&](const std::string& path, const char* code) { problems.push_back({path, code}); };
  Setup ok; ok.check = true; ok.url = "https://srv.example.org"; ok.token = kToken;
  check_setup(ok, bad);
  CHECK(problems.empty());
  Setup noaddress; noaddress.check = true;
  check_setup(noaddress, bad);
  CHECK(problems.size() == 1 && problems[0].path == "firmware_store.url" && problems[0].code == "required");
  problems.clear();
  Setup wrong; wrong.url = "http://srv"; wrong.token = "short";
  check_setup(wrong, bad);
  CHECK(problems.size() == 2 && problems[0].code == "invalid" && problems[1].code == "invalid");
  problems.clear();
  Setup off_and_empty;
  check_setup(off_and_empty, bad);                                      // nothing set and off: nothing wrong
  CHECK(problems.empty());
}

static void test_write() {
  Setup s; s.check = true; s.url = "https://srv.example.org"; s.token = kToken;
  const std::string panel = written(s, false);
  CHECK(panel == "{\"firmware_store\":{\"check\":true,\"url\":\"https://srv.example.org\",\"token_set\":true}}");
  CHECK(panel.find(kToken) == std::string::npos);                       // the token never goes to the panel
  const std::string flash = written(s, true);
  CHECK(flash.find("\"token\":\"" + kToken + "\"") != std::string::npos && flash.find("token_set") == std::string::npos);
  Setup back;                                                            // what is written is what is read
  CHECK(read_from(flash, back).empty() && back.check && back.url == s.url && back.token == s.token);
  Setup unset;
  CHECK(written(unset, false) == "{\"firmware_store\":{\"check\":false,\"url\":\"\",\"token_set\":false}}");
}

static void test_ready() {
  Setup s; s.url = "https://srv.example.org"; s.token = kToken;
  const std::string ca = "-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n";
  CHECK(readiness(s, ca, "") == Ready::kOff);                           // the switch is off: nothing is asked
  s.check = true;
  CHECK(readiness(s, ca, "") == Ready::kReady);
  CHECK(readiness(s, "", "") == Ready::kNoCa);                          // no authority to trust: nothing is asked (never an unchecked connection)
  Setup no_url = s; no_url.url.clear();
  CHECK(readiness(no_url, ca, "") == Ready::kNoUrl);
  Setup no_token = s; no_token.token.clear();
  CHECK(readiness(no_token, ca, "") == Ready::kNoToken);
  CHECK(readiness(no_token, ca, "short") == Ready::kNoToken);
  CHECK(readiness(no_token, ca, kToken) == Ready::kReady);             // the token of the direct API stands in
  CHECK(std::string(not_ready_reason(Ready::kNoUrl)) == "no_url" && std::string(not_ready_reason(Ready::kNoCa)) == "no_ca" && std::string(not_ready_reason(Ready::kNoToken)) == "no_token");
  Notice n;
  n.not_ready(Ready::kOff);
  CHECK(n.state() == State::kOff);
  n.not_ready(Ready::kNoCa);
  CHECK(n.state() == State::kFailed && n.reason() == "no_ca");
  CHECK(kind_of_prefix("armor_radar") == "radar" && kind_of_prefix("armor_hmi") == "hmi" && kind_of_prefix("radar").empty() && kind_of_prefix("armor_").empty() && kind_of_prefix("armor_Radar").empty());
}

int main() {
  test_setting();
  test_path();
  test_bearer();
  test_answer();
  test_decide();
  test_failure_and_names();
  test_notice();
  test_url();
  test_token();
  test_a_new_address_drops_the_token();
  test_setup();
  test_write();
  test_ready();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
