// A.R.M.O.R. host test - the edges of the small rules shared by the nodes: the record of a slot (core/slot_trust.hpp), the match of an MQTT topic (core/mqtt_topic.hpp), the stored
// certificate authority (core/mqtt_tls.hpp), the lock of the sensitive requests (core/sensitive_lock.hpp), the link and signal watches (core/link_watch.hpp) and the reading of the networks that may use the panel (core/admin_sources.hpp). No hardware.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "../core/admin_sources.hpp"
#include "../core/json.hpp"
#include "../core/link_watch.hpp"
#include "../core/mqtt_tls.hpp"
#include "../core/mqtt_topic.hpp"
#include "../core/sensitive_lock.hpp"
#include "../core/slot_trust.hpp"

namespace {
int g_failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++g_failures; } } while (0)

// ---- slot_trust ----
void slot_records() {
  using namespace armor::slots;
  Record r;
  r.sha256 = "ab";
  r.signature = "sig";
  r.ran = true;
  const Record back = read_record(record_json(r));
  CHECK(back.sha256 == "ab" && back.signature == "sig" && back.ran);
  CHECK(read_record("").sha256.empty() && !read_record("not json").ran && !read_record("[1]").ran && !read_record("\"x\"").ran);
  CHECK(read_record("{}").sha256.empty() && read_record("{}").signature.empty() && !read_record("{}").ran);

  const auto accept = [](const std::string&, const std::string&, const std::string&, const std::string&, const std::string&) { return true; };
  const auto reject = [](const std::string&, const std::string&, const std::string&, const std::string&, const std::string&) { return false; };
  Image image;
  Record record;
  CHECK(refusal(image, record, "b", "p", accept) == "slot_empty");
  image.present = true;
  image.project = "other";
  CHECK(refusal(image, record, "b", "p", accept) == "other_program");
  image.project = "p";
  CHECK(refusal(image, record, "b", "p", accept) == "image_invalid");
  image.hash = "h1";
  CHECK(refusal(image, record, "b", "p", accept) == "not_verified");          // no signature came with it
  record.signature = "sig";
  CHECK(refusal(image, record, "b", "p", accept).empty());                    // a good signature
  CHECK(refusal(image, record, "b", "p", reject) == "not_verified");          // a bad one
  record.ran = true;
  record.sha256 = "h2";
  CHECK(refusal(image, record, "b", "p", reject) == "not_verified");          // ran, but other bytes
  record.sha256 = "h1";
  CHECK(refusal(image, record, "b", "p", reject).empty());                    // these bytes ran and were confirmed
  CHECK(refusal(image, record, "b", "p") .empty());                           // the default check is not asked for what ran

  Record before;
  before.sha256 = "h1";
  before.signature = "sig";
  const Record same = confirmed(before, "h1");
  CHECK(same.sha256 == "h1" && same.signature == "sig" && same.ran);          // the same image keeps its signature
  const Record other = confirmed(before, "h2");
  CHECK(other.sha256 == "h2" && other.signature.empty() && other.ran);        // another image does not
}

// ---- mqtt_topic ----
void topics() {
  using namespace armor::mqtt;
  CHECK(!topic_matches("", "a") && !topic_matches("a", ""));
  CHECK(topic_matches("a/b", "a/b") && !topic_matches("a/b", "a/c") && !topic_matches("a/b", "a"));
  CHECK(topic_matches("a/+", "a/b") && !topic_matches("a/+", "a/b/c") && !topic_matches("a/+/c", "a/b"));
  CHECK(topic_matches("a/+/c", "a/b/c") && !topic_matches("a/+/c", "a/b/d"));
  CHECK(topic_matches("#", "a/b/c") && topic_matches("a/#", "a/b/c") && topic_matches("a/#", "a"));   // a/# also matches the parent
  CHECK(!topic_matches("a/#/c", "a/b/c"));                                                           // # only as the last level
  CHECK(!topic_matches("$SYS/x", "a") && topic_matches("$SYS/x", "$SYS/x"));
  CHECK(!topic_matches("#", "$SYS/x") && !topic_matches("+/x", "$SYS/x") && topic_matches("$SYS/#", "$SYS/x"));
  CHECK(!topic_matches("a/b/c", "a/b") && !topic_matches("a/b", "a/b/c"));
  CHECK(!topic_matches("a/b/+", "a/b"));                                                             // a + still needs its level
  CHECK(will_id_is_safe("node-1_a") && !will_id_is_safe("") && !will_id_is_safe(std::string(65, 'a')) && will_id_is_safe(std::string(64, 'a')));
  CHECK(!will_id_is_safe("Node") && !will_id_is_safe("a b") && !will_id_is_safe("a\"b") && !will_id_is_safe("a/b"));
  CHECK(will_topic("n1") == "armor/health/n1" && will_topic("N1").empty());
  CHECK(will_payload("n1") == "{\"node_id\":\"n1\",\"online\":false}" && will_payload("N1").empty());
  CHECK(birth_payload("n1") == "{\"node_id\":\"n1\",\"online\":true}" && birth_payload("").empty());
}

// ---- mqtt_tls ----
std::string pem_with(std::size_t characters, const std::string& tail = "") {
  std::string body;
  while (body.size() < characters) body += "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"[body.size() % 64];
  std::string wrapped;
  for (std::size_t i = 0; i < body.size(); i += 64) wrapped += body.substr(i, 64) + "\n";
  return std::string(armor::mqtt_tls::kBegin) + "\n" + wrapped + tail + std::string(armor::mqtt_tls::kEnd) + "\n";
}

struct Backup { bool enabled = false; std::string uri; };
struct Mqtt { bool enabled = false, tls = false; std::string uri, ca_pem; std::vector<Backup> backup; };
struct Problem { std::string path, code; };
bool has(const std::vector<Problem>& problems, const std::string& path, const std::string& code) {
  for (const Problem& p : problems) if (p.path == path && p.code == code) return true;
  return false;
}

void certificates() {
  using namespace armor::mqtt_tls;
  CHECK(normalize("").empty() && normalize("  \r\n\t ").empty());
  CHECK(normalize("  a\r\nb \n\n") == "a\nb\n");
  CHECK(ca_pem_is_valid(pem_with(256)));
  CHECK(ca_pem_is_valid("\n  " + pem_with(256) + "  \r\n"));                         // spaces and CRLF are normalised
  CHECK(ca_pem_is_valid(pem_with(252)));                                            // a multiple of four
  CHECK(!ca_pem_is_valid(""));
  CHECK(!ca_pem_is_valid(pem_with(kMaxCaPem)));                                     // too big once the lines are counted
  CHECK(!ca_pem_is_valid(std::string("-----BEGIN ") + "PRIVATE" + " KEY-----\n" + pem_with(256).substr(kBegin.size() + 1)));   // not a certificate
  CHECK(!ca_pem_is_valid(std::string(kBegin) + "\n" + std::string(kEnd) + "\n"));                       // nothing between
  CHECK(!ca_pem_is_valid(std::string(kBegin) + std::string(kEnd)));                                     // too short
  CHECK(!ca_pem_is_valid(pem_with(256) + "trailing text\n"));                                           // text after END
  CHECK(!ca_pem_is_valid(pem_with(256, "AB=C\n")));                                                     // data after padding
  CHECK(!ca_pem_is_valid(pem_with(256, "AB*D\n")));                                                     // not Base64
  CHECK(!ca_pem_is_valid(pem_with(255)));                                                               // not a multiple of four
  CHECK(!ca_pem_is_valid(pem_with(100)));                                                               // too few characters
  CHECK(ca_pem_is_valid(pem_with(252, "AB==\n")));                                                      // padding at the end, 256 characters
  CHECK(!ca_pem_is_valid(pem_with(252, "A===\n")));                                                     // three paddings
  std::string glued = pem_with(256);
  glued.erase(kBegin.size(), 1);                                                                        // the BEGIN line must end its line
  CHECK(!ca_pem_is_valid(glued));
  CHECK(uri_is_tls("mqtts://host") && !uri_is_tls("mqtt://host") && !uri_is_tls("") && !uri_is_tls("mqtts:/"));

  std::vector<Problem> problems;
  Mqtt m;
  validate(m, problems);
  CHECK(problems.empty());                                                                              // off: nothing to say
  m.ca_pem = "junk";
  validate(m, problems);
  CHECK(has(problems, "mqtt.ca_pem", "bad_pem"));
  problems.clear();
  m.ca_pem = pem_with(256);
  m.tls = true;
  validate(m, problems);
  CHECK(problems.empty());                                                                              // tls on but the broker is off
  m.enabled = true;
  m.uri = "mqtt://host";
  m.backup = {{true, "mqtt://other"}, {false, "mqtt://off"}, {true, ""}, {true, "mqtts://good"}};
  validate(m, problems);
  CHECK(has(problems, "mqtt.uri", "need_mqtts") && has(problems, "mqtt.backup.0.uri", "need_mqtts"));
  CHECK(problems.size() == 2);                                                                          // a disabled or empty or secure backup says nothing
  problems.clear();
  m.ca_pem.clear();
  m.uri.clear();
  m.backup.clear();
  validate(m, problems);
  CHECK(problems.size() == 1 && has(problems, "mqtt.ca_pem", "required"));
}

// ---- sensitive_lock ----
bool loose(const char* text, const armor::sensitive::Protections& now) {
  armor::json::Value document;
  CHECK(armor::json::parse(text, document));
  return armor::sensitive::loosens(document, now);
}

void locks() {
  using namespace armor::sensitive;
  std::string out;
  CHECK(decode_password("abc", out) && out == "abc");
  CHECK(decode_password("a%20b", out) && out == "a b");
  CHECK(decode_password("%7e%7E", out) && out == "~~");
  CHECK(decode_password("%AF%af" , out) == true && out.size() == 2);                  // bytes outside ASCII may be written escaped
  CHECK(!decode_password("", out) && out.empty());
  CHECK(!decode_password("a%", out) && out.empty());                                   // a cut escape
  CHECK(!decode_password("a%2", out) && !decode_password("%zz", out) && !decode_password("%2z", out) && !decode_password("%z2", out));
  CHECK(!decode_password("%00", out) && out.empty());                                  // never a NUL
  CHECK(!decode_password("a\tb", out) && !decode_password("a\x7F", out) && !decode_password("\xC3\xA9", out));
  CHECK(decode_password(std::string(kLongestPassword, 'p'), out) && out.size() == kLongestPassword);
  CHECK(!decode_password(std::string(kLongestPassword + 1, 'p'), out) && out.empty());
  CHECK(hex_digit('0') == 0 && hex_digit('9') == 9 && hex_digit('a') == 10 && hex_digit('F') == 15 && hex_digit('g') == -1 && hex_digit('G') == -1 && hex_digit('/') == -1);

  CHECK(decide(false, false, "", out) == Verdict::kOpen);
  CHECK(decide(true, false, "x", out) == Verdict::kNeedsHttps);
  CHECK(decide(true, true, "", out) == Verdict::kNeedsPassword);
  CHECK(decide(true, true, "pw", out) == Verdict::kCheckPassword && out == "pw");

  Protections all;
  all.sensitive_lock = all.ota_require_sig = all.control_require_sig = all.battery_require_sig = true;
  const Protections none;
  CHECK(!loose("[]", all));
  CHECK(!loose("{}", all));
  CHECK(loose("{\"security\":{\"sensitive_lock\":false}}", all) && !loose("{\"security\":{\"sensitive_lock\":false}}", none));
  CHECK(loose("{\"security\":{\"ota_require_sig\":false}}", all) && loose("{\"security\":{\"control_require_sig\":false}}", all));
  CHECK(loose("{\"server\":{\"control_require_sig\":false}}", all) && loose("{\"battery\":{\"require_sig\":false}}", all));
  CHECK(!loose("{\"security\":{\"sensitive_lock\":true}}", all));                      // on stays on
  CHECK(!loose("{\"security\":{\"sensitive_lock\":0}}", all) && !loose("{\"security\":\"off\"}", all));
  CHECK(loose("{\"command_key\":\"k\"}", all) && loose("{\"security\":{\"command_key\":\"k\"}}", all));
  CHECK(loose("{\"battery\":{\"command_key\":\"k\"}}", all) && loose("{\"server\":{\"command_key\":\"k\"}}", all));
  Protections lock_only;
  lock_only.sensitive_lock = true;
  CHECK(loose("{\"command_key\":\"k\"}", lock_only));
  Protections no_lock = all;
  no_lock.sensitive_lock = false;
  CHECK(!loose("{\"command_key\":\"k\"}", no_lock));                                    // with the lock off the key may be replaced
  CHECK(!loose("{\"security\":{\"other\":1},\"battery\":5,\"server\":null}", all));
}

// ---- link_watch ----
void watches() {
  using namespace armor::linkwatch;
  CHECK(round_answered(0, 0) && round_answered(1, 3) && !round_answered(0, 3));
  Watch w(0);
  CHECK(w.limit() == 1);
  w.set_limit(100);
  CHECK(w.limit() == kMaxBadRounds);
  w.set_limit(5);
  CHECK(w.limit() == 5);

  Watch never(2);                                                                       // a gateway that never answers a ping
  CHECK(never.round(false) == Verdict::kSuspect && never.bad_rounds() == 1);
  CHECK(never.round(false) == Verdict::kReconnect && !never.stood_down());              // one fresh association is tried
  CHECK(never.round(false) == Verdict::kSuspect && never.round(false) == Verdict::kSuspect && never.stood_down());   // then it stands down
  CHECK(never.round(true) == Verdict::kHealthy && !never.stood_down() && never.gateway_answers_pings());
  Watch real(2);                                                                        // one that answered before: silence is an outage
  CHECK(real.round(true) == Verdict::kHealthy);
  CHECK(real.round(false) == Verdict::kSuspect && real.round(false) == Verdict::kReconnect);
  CHECK(real.round(false) == Verdict::kSuspect && real.round(false) == Verdict::kReconnect);   // each time, a reconnect
  CHECK(real.idle() == Verdict::kHealthy && real.bad_rounds() == 0 && !real.gateway_answers_pings() && !real.stood_down());

  BackupReturn back(100);
  const auto up = [] { return true; };
  const auto down = [] { return false; };
  CHECK(back.connected_round(0, 20, up) == BackStep::kStay && back.rounds() == 0);       // on the first broker
  CHECK(back.connected_round(1, 20, up) == BackStep::kStay && back.rounds() == 1);
  CHECK(back.connected_round(1, 20, up) == BackStep::kStay && back.connected_round(1, 20, up) == BackStep::kStay && back.connected_round(1, 20, up) == BackStep::kStay);
  CHECK(back.connected_round(1, 20, down) == BackStep::kFirstStillDown && back.rounds() == 0);      // the fifth round has come
  for (int i = 0; i < 4; ++i) back.connected_round(2, 20, up);
  CHECK(back.connected_round(2, 20, up) == BackStep::kGoBack);
  back.connected_round(1, 20, up);
  back.reset();
  CHECK(back.rounds() == 0);
  BackupReturn fast(0);                                                                  // a period of zero is one second
  CHECK(fast.connected_round(1, 0, up) == BackStep::kGoBack);

  SignalSettings on;
  on.enabled = true;
  SignalWatch off;
  CHECK(off.observe(0, true, -90, false) == SignalAction::kNone);                        // disabled
  SignalWatch s(on);
  CHECK(s.observe(0, false, -90, false) == SignalAction::kNone);                         // not associated
  CHECK(s.observe(1, true, 0, false) == SignalAction::kNone);                            // no reading
  CHECK(s.observe(2, true, -60, false) == SignalAction::kNone);                          // a good signal starts the good time
  CHECK(s.observe(2 + kGoodSignalResetSeconds, true, -60, false) == SignalAction::kNone);
  const std::uint64_t t0 = 10000;
  CHECK(s.observe(t0, true, -90, true) == SignalAction::kNone);                          // held: nothing counted
  CHECK(s.observe(t0 + 1, true, -90, false) == SignalAction::kNone);                     // the weak time starts
  CHECK(s.observe(t0 + 60, true, -90, false) == SignalAction::kNone);                    // not long enough
  CHECK(s.observe(t0 + 1 + 5 * 60, true, -90, false) == SignalAction::kReassociate);    // the gentle step first
  CHECK(s.next_pause_seconds() == 2 * kFirstRoamPauseSeconds);
  CHECK(s.observe(t0 + 2 + 5 * 60, true, -90, false) == SignalAction::kNone);            // paused
  const std::uint64_t t1 = t0 + 1 + 5 * 60 + kFirstRoamPauseSeconds;
  CHECK(s.observe(t1, true, -90, false) == SignalAction::kRestartRadio);                 // still weak after the pause, without a break: the radio
  std::uint64_t t = t1;
  for (int i = 0; i < 12; ++i) {                                                         // the pause doubles up to its top
    t += kMaxRoamPauseSeconds;
    s.observe(t, true, -90, false);
    t += 5 * 60;
    s.observe(t, true, -90, false);
  }
  CHECK(s.next_pause_seconds() == kMaxRoamPauseSeconds);
  CHECK(s.observe(t + 10, true, -50, false) == SignalAction::kNone);                     // the signal came back
  CHECK(s.observe(t + 20 + kGoodSignalResetSeconds, true, -50, false) == SignalAction::kNone);
  CHECK(s.next_pause_seconds() == kFirstRoamPauseSeconds);                               // a long good time resets the pause
}

// ---- admin_sources: the edges of the reading of an entry and of a list, which the panel's network test reaches only through allowed() ----
std::uint32_t admin_ip(const char* text) {
  std::uint32_t value = 0;
  const bool ok = armor::adminsrc::parse_address(text, value);
  CHECK(ok);
  return value;
}

void admin_edges() {
  using namespace armor::adminsrc;
  std::uint32_t value = 7;
  for (const char* bad : {"", ".", "1.2.3", "1.2.3.4.5", "1.2.3.", ".1.2.3", "1..2.3", "256.1.1.1", "1000.1.1.1", "1.2.3.4 ", " 1.2.3.4", "1.2.3.4/24", "1.2.3.-4", "1,2,3,4"}) {
    CHECK(!parse_address(bad, value));
    CHECK(value == 7);   // a refused address leaves the answer as it was
  }
  CHECK(parse_address("0.0.0.0", value) && value == 0);
  CHECK(parse_address("255.255.255.255", value) && value == 0xFFFFFFFFu);
  Network net;
  CHECK(parse_entry("  192.168.0.7/24  ", net) && net.base == admin_ip("192.168.0.0") && net.mask == 0xFFFFFF00u);
  CHECK(parse_entry("1.2.3.4/0", net) && net.base == 0 && net.mask == 0);
  CHECK(parse_entry("1.2.3.4/32", net) && net.base == admin_ip("1.2.3.4") && net.mask == 0xFFFFFFFFu);
  CHECK(parse_entry("1.2.3.5/31", net) && net.base == admin_ip("1.2.3.4") && net.mask == 0xFFFFFFFEu);
  for (const char* bad : {"", "   ", "/24", "1.2.3.4/", "1.2.3.4/33", "1.2.3.4/100", "1.2.3.4/-1", "1.2.3.4/2a", "1.2.3.4/ 8", "1.2.3.4 /8", "1.2.3.4//8", "1.2.3/24", "x/8"}) CHECK(!parse_entry(bad, net));
  std::vector<Network> list;
  CHECK(parse_list("     ", list) && list.empty());
  CHECK(parse_list(" 10.0.0.0/8 , 192.168.0.1 ,172.16.0.0/12", list) && list.size() == 3 && list[1].mask == 0xFFFFFFFFu);
  CHECK(parse_list("1.1.1.1,1.1.1.2,1.1.1.3,1.1.1.4,1.1.1.5,1.1.1.6,1.1.1.7,1.1.1.8", list) && list.size() == kMaxEntries);   // exactly the most
  CHECK(!parse_list("1.1.1.1,1.1.1.2,1.1.1.3,1.1.1.4,1.1.1.5,1.1.1.6,1.1.1.7,1.1.1.8,1.1.1.9", list));
  CHECK(!parse_list(",", list) && !parse_list("10.0.0.0/8,\t192.168.0.1", list));   // only spaces are blanks
  CHECK(valid_list("10.0.0.0/8" + std::string(kMaxText - 10, ' ')));                // exactly the longest text is read
  CHECK(!valid_list("10.0.0.0/8" + std::string(kMaxText - 9, ' ')));               // the first character over is refused
  CHECK(valid_list(std::string(kMaxText, ' ')) && !valid_list(std::string(kMaxText + 1, ' ')));
  // the edges of every private range of the default, and an address the node could not read
  for (const char* house : {"10.0.0.0", "10.255.255.255", "172.16.0.0", "172.31.255.255", "192.168.0.0", "192.168.255.255", "169.254.0.0", "169.254.255.255", "127.0.0.0", "127.255.255.255", "100.64.0.0", "100.127.255.255"}) CHECK(is_private(admin_ip(house)) && allowed(admin_ip(house), ""));
  for (const char* away : {"9.255.255.255", "11.0.0.0", "172.15.255.255", "172.32.0.0", "192.167.255.255", "192.169.0.0", "169.253.255.255", "169.255.0.0", "126.255.255.255", "128.0.0.0", "100.63.255.255", "100.128.0.0", "255.255.255.255"}) CHECK(!is_private(admin_ip(away)) && !allowed(admin_ip(away), ""));
  CHECK(!is_private(0) && !allowed(0, "0.0.0.0/0") && !allowed(0, "10.0.0.0/8"));   // not even a list that names everybody lets in an address that was not read
  CHECK(allowed(admin_ip("1.2.3.4"), "1.2.3.4/31") && allowed(admin_ip("1.2.3.5"), "1.2.3.4/31") && !allowed(admin_ip("1.2.3.6"), "1.2.3.4/31") && !allowed(admin_ip("1.2.3.3"), "1.2.3.4/31"));
  CHECK(allowed(admin_ip("8.8.8.8"), "10.0.0.0/8, 8.8.8.8"));   // the last of the list counts too
  // a list that cannot be read falls back to the house, never to everybody
  for (const char* bad : {"garbage", "192.168.0", "10.0.0.0/8,,10.1.0.0/16", ",", "10.0.0.0/8,"}) CHECK(allowed(admin_ip("192.168.0.50"), bad) && !allowed(admin_ip("8.8.8.8"), bad));
}

}  // namespace

int main() {
  slot_records();
  topics();
  certificates();
  locks();
  watches();
  admin_edges();
  std::printf(g_failures == 0 ? "small edges: all checks passed\n" : "small edges: %d checks failed\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
