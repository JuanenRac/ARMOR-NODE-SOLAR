// ARMOR-NODE-SOLAR host tests - the locks that are on by default: the second lock of a firmware upload and of the settings with their secrets (core/sensitive_lock.hpp), the signatures,
// the copy of the settings without the battery's secrets.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdio>
#include <string>
#include <vector>

#include "../core/sensitive_lock.hpp"
#include "../core/solar_config.hpp"

using namespace armor;

static int g_failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_failures; } } while (0)

static const char* kKey = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";

static void test_the_lock() {
  std::string password;
  CHECK(sensitive::decide(false, false, "", password) == sensitive::Verdict::kOpen);                        // switched off by the owner
  CHECK(sensitive::decide(true, false, "secret", password) == sensitive::Verdict::kNeedsHttps);             // never over plain HTTP, with a password or not
  CHECK(password.empty());
  CHECK(sensitive::decide(true, true, "", password) == sensitive::Verdict::kNeedsPassword);                 // a session alone is not enough
  CHECK(sensitive::decide(true, true, "correct%20horse%3A%C3%B1", password) == sensitive::Verdict::kCheckPassword);
  CHECK(password == "correct horse:\xC3\xB1");
}

static void test_the_header() {
  std::string out;
  for (const char* bad : {"", "%", "%4", "%zz", "abc%", "a%00b", "a\nb", "\x80"}) CHECK(!sensitive::decode_password(bad, out) && out.empty());
  CHECK(sensitive::decode_password("%41%62c", out) && out == "Abc");
  CHECK(sensitive::decode_password(std::string(sensitive::kLongestPassword, 'a'), out));
  CHECK(!sensitive::decode_password(std::string(sensitive::kLongestPassword + 1, 'a'), out));
}

static bool loosens(const char* text, const sensitive::Protections& now) {
  json::Value document;
  CHECK(json::parse(text, document));
  return sensitive::loosens(document, now);
}

static void test_switching_a_protection_off_needs_the_lock() {
  const sensitive::Protections all{true, true, true, true};
  CHECK(loosens(R"({"security":{"sensitive_lock":false}})", all));
  CHECK(loosens(R"({"security":{"ota_require_sig":false}})", all));
  CHECK(loosens(R"({"security":{"control_require_sig":false}})", all));
  CHECK(loosens(R"({"battery":{"require_sig":false}})", all));
  CHECK(loosens(R"({"battery":{"command_key":"00"}})", all));                      // a new key would sign anything
  CHECK(loosens(R"({"security":{"command_key":"00"}})", all));
  CHECK(loosens(R"({"server":{"command_key":"00"}})", all));
  CHECK(loosens(R"({"command_key":"00"})", all));
  CHECK(loosens(R"({"server":{"control_require_sig":false}})", all));
  CHECK(!loosens(R"({"security":{"sensitive_lock":true,"ota_require_sig":true}})", all));
  CHECK(!loosens(R"({"node":{"name":"roof"},"web":{"mode":"both"}})", all));
  CHECK(!loosens(R"({"security":{"ota_require_sig":false}})", sensitive::Protections{}));   // it is already off
  CHECK(!loosens("[]", all));
}

// A node with its network, as the settings of a real one: the default alone has no way in yet.
static config::Settings with_a_network() {
  config::Settings s = config::default_settings("a1b2c3");
  s.sta.enabled = true;
  s.sta.ssid = "casa";
  s.sta.password = "a-long-password";
  return s;
}

static void test_the_defaults_are_the_careful_ones() {
  const config::Settings s = with_a_network();
  CHECK(s.sensitive_lock && s.ota_require_sig && s.control_require_sig && s.seal_secrets && s.battery.require_sig);
  CHECK(!s.battery.enabled && s.battery.expert_mode == "strict");
  CHECK(config::validate(s).empty());                                              // a new node is a valid one, with no key yet
}

static void test_a_stored_choice_is_kept() {
  const config::Settings base = with_a_network();
  config::Settings out;
  config::Problems problems;
  CHECK(config::load(R"({"security":{"ota_require_sig":false,"control_require_sig":false,"seal_secrets":false},"battery":{"require_sig":false,"expert_mode":"blocklist"}})", base, out, problems));
  CHECK(!out.ota_require_sig && !out.control_require_sig && !out.seal_secrets && !out.battery.require_sig);
  CHECK(out.sensitive_lock);                                                       // a new protection comes on with the update
  CHECK(out.battery.expert_mode == "strict");                                      // the former block list reads as the list of what is allowed
}

static void test_when_a_signature_is_asked_for() {
  config::Settings s = config::default_settings("a1b2c3");
  CHECK(!config::control_signature_required(s) && !config::battery_signature_required(s));   // no key, nothing to write: nothing to check
  s.battery.enabled = true;
  CHECK(config::battery_signature_required(s));                                    // writing with no key: no order from the broker is taken
  s.battery.enabled = false;
  s.battery.command_key = kKey;
  CHECK(config::control_signature_required(s) && config::battery_signature_required(s));
  s.control_require_sig = false;
  s.battery.require_sig = false;
  CHECK(!config::control_signature_required(s) && !config::battery_signature_required(s));
}

static void test_the_copy_leaves_the_battery_secrets_out() {
  config::Settings s = with_a_network();
  s.battery.service_password = "SvcPass123";
  s.battery.command_key = kKey;
  s.sta.password = "wifi-password-1";
  const std::string without = config::to_json(s, true, false);
  CHECK(without.find("SvcPass123") == std::string::npos && without.find(kKey) == std::string::npos);
  CHECK(without.find("\"service_password\"") == std::string::npos && without.find("\"command_key\"") == std::string::npos);
  CHECK(without.find("wifi-password-1") != std::string::npos);                     // what clones a board is still there
  config::Settings back;
  config::Problems problems;
  CHECK(config::load(without, s, back, problems) && back.battery.service_password == "SvcPass123" && back.battery.command_key == kKey);   // loading it erases nothing
  const std::string with = config::to_json(s, true, true);
  CHECK(with.find("SvcPass123") != std::string::npos && with.find(kKey) != std::string::npos);
}

static void test_every_other_way_of_loosening_needs_the_lock() {
  sensitive::Protections on{true, true, true, true};
  on.ota_check_board = true;
  on.ota_require_board_mark = true;
  on.web_mode = "https";
  CHECK(loosens(R"({"security":{"command_key_clear":true}})", on));                  // no key, no signature asked for
  CHECK(loosens(R"({"battery":{"command_key_clear":true}})", on));
  CHECK(loosens(R"({"server":{"command_key_clear":true}})", on));
  CHECK(!loosens(R"({"security":{"command_key_clear":false}})", on));
  CHECK(loosens(R"({"security":{"ota_check_board":false}})", on));
  CHECK(loosens(R"({"security":{"ota_require_board_mark":false}})", on));
  CHECK(loosens(R"({"web":{"mode":"both"}})", on));
  CHECK(!loosens(R"({"web":{"mode":"https","admin_sources":""}})", on));             // a save that repeats what there is
  CHECK(loosens(R"({"web":{"admin_sources":"0.0.0.0/0"}})", on));
  on.web_mode = "both";
  CHECK(loosens(R"({"web":{"mode":"http"}})", on));
  CHECK(!loosens(R"({"web":{"mode":"https"}})", on));
}

static void test_moving_the_broker_needs_the_lock() {
  struct Broker { std::string uri; };
  struct Mqtt { std::string uri; std::vector<Broker> backup; };
  sensitive::Protections on;
  on.sensitive_lock = true;
  on.brokers = sensitive::broker_list(Mqtt{"mqtt://10.0.0.2:1883", {{"mqtt://10.0.0.3:1883"}}});
  CHECK(loosens(R"({"mqtt":{"uri":"mqtt://10.0.0.9:1883"}})", on));                  // another host
  CHECK(loosens(R"({"mqtt":{"uri":"mqtt://10.0.0.2:8883"}})", on));                  // another port
  CHECK(loosens(R"({"mqtt":{"uri":""}})", on));
  CHECK(loosens(R"({"mqtt":{"backup":[{"uri":"mqtt://10.0.0.9:1883"}]}})", on));     // a new backup broker is obeyed too
  CHECK(!loosens(R"({"mqtt":{"uri":"mqtt://10.0.0.2:1883","backup":[{"uri":"mqtt://10.0.0.3:1883"}],"username":"a"}})", on));   // what is saved already
  CHECK(!loosens(R"({"mqtt":{"backup":[]}})", on));
  CHECK(!loosens(R"({"node":{"name":"roof"}})", on));
  on.sensitive_lock = false;
  CHECK(!loosens(R"({"mqtt":{"uri":"mqtt://10.0.0.9:1883"}})", on));                 // the lock was switched off by the owner
  on.sensitive_lock = true;
  on.brokers = {""};
  CHECK(!loosens(R"({"mqtt":{"uri":"mqtt://10.0.0.9:1883"}})", on));                 // the first broker of a new node
}

int main() {
  test_the_lock();
  test_the_header();
  test_switching_a_protection_off_needs_the_lock();
  test_every_other_way_of_loosening_needs_the_lock();
  test_moving_the_broker_needs_the_lock();
  test_the_defaults_are_the_careful_ones();
  test_a_stored_choice_is_kept();
  test_when_a_signature_is_asked_for();
  test_the_copy_leaves_the_battery_secrets_out();
  if (g_failures != 0) { std::printf("%d failure(s)\n", g_failures); return 1; }
  std::printf("sensitive lock: all passed\n");
  return 0;
}
