// ARMOR-NODE-SOLAR - host tests of core/usb_guard.hpp: which lines of the USB host count as a failed enumeration, when the node hides them and spaces its retries, and the settings of it.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
// The lines are written as ESP-IDF 5.5 writes them (components/usb/enum.c and hub.c); no device was plugged into anything.
#include <cstdio>
#include <string>

#include "../core/solar_config.hpp"
#include "../core/usb_guard.hpp"

static int failures = 0;
#define CHECK(condition)                                                              \
  do {                                                                                \
    if (!(condition)) {                                                               \
      ++failures;                                                                     \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #condition);                \
    }                                                                                 \
  } while (0)

using namespace armor;

static void which_lines() {
  CHECK(usbguard::is_stack_error("E (45123) ENUM: Bad transfer status 1: CHECK_SHORT_DEV_DESC\n"));
  CHECK(usbguard::is_stack_error("E (45123) ENUM: [0:0] CHECK_SHORT_DEV_DESC FAILED\n"));
  CHECK(usbguard::is_stack_error("E (45123) HUB: Root port reset failed\n"));
  CHECK(usbguard::is_stack_error("\x1b[0;31mE (1) HUB: Root port reset failed\x1b[0m\n"));   // with the colours of the log
  // warnings, other tags and other text pass
  CHECK(!usbguard::is_stack_error("W (45123) ENUM: Device has more than 1 configuration\n"));
  CHECK(!usbguard::is_stack_error("E (45123) armor-usb: HUB: not a tag\n"));
  CHECK(!usbguard::is_stack_error("E (45123) mqtt_client: Error\n"));
  CHECK(!usbguard::is_stack_error("I (45123) HUB: hello\n"));
  CHECK(!usbguard::is_stack_error("E (45123"));
  CHECK(!usbguard::is_stack_error("\x1b[0;31"));
  CHECK(!usbguard::is_stack_error(""));
}

static void nothing_plugged_is_not_unreadable() {
  usbguard::Guard guard;
  CHECK(!guard.unreadable(0) && !guard.unreadable(100000) && !guard.stormy(100000) && !guard.hiding(100000));
  CHECK(guard.take_pause(100000) == 0 && guard.errors() == 0 && guard.hidden() == 0);
}

// An attempt every two seconds, two lines each: unreadable from the first, quiet and spaced after 30 s.
static void a_storm() {
  usbguard::Guard guard;
  std::uint64_t now = 1000;
  CHECK(!guard.on_error(now));
  CHECK(guard.unreadable(now) && !guard.stormy(now) && guard.take_pause(now) == 0);
  for (; now < 31000; now += 2000) CHECK(!guard.on_error(now));   // still printed
  CHECK(guard.on_error(31000));   // 30 s of errors: hidden from here on
  CHECK(guard.stormy(31000) && guard.hiding(31000));
  CHECK(guard.take_pause(31000) == 1000);
  CHECK(guard.on_error(32000));
  CHECK(guard.take_pause(32000) == 0);   // the second line of the same attempt does not wait again
  CHECK(guard.take_pause(32050) == 0);
  CHECK(guard.take_pause(32100) == 1000);   // the next attempt waits again
  CHECK(guard.hidden() == 2 && guard.errors() == 18);
}

static void a_device_or_calm_ends_it() {
  usbguard::Guard guard;
  for (std::uint64_t now = 0; now <= 40000; now += 1000) guard.on_error(now);
  CHECK(guard.hiding(40000));
  guard.on_device();   // it enumerated
  CHECK(!guard.unreadable(40000) && !guard.hiding(40000) && guard.take_pause(40000) == 0);
  CHECK(!guard.on_error(41000));   // a new trouble starts from zero: printed again
  CHECK(guard.unreadable(41000) && !guard.stormy(41000));
  // no error for calm_s (15 s): over, and the next one is the start of a new trouble
  CHECK(guard.unreadable(56000));
  CHECK(!guard.unreadable(56001));
  CHECK(!guard.on_error(80000) && !guard.stormy(80000));
}

static void the_settings_of_it() {
  usbguard::Guard guard;
  usbguard::Limits limits;
  limits.quiet_log = false;
  limits.storm_after_s = 5;
  limits.calm_s = 5;
  limits.retry_pause_ms = 0;
  guard.configure(limits);
  for (std::uint64_t now = 0; now <= 10000; now += 1000) CHECK(!guard.on_error(now));   // never hidden
  CHECK(guard.stormy(10000) && !guard.hiding(10000) && guard.take_pause(10000) == 0);
  // a long pause never looks like calm: two pauses and an attempt are always allowed between errors
  limits.retry_pause_ms = 10000;
  guard.configure(limits);
  CHECK(guard.unreadable(10000 + 25000) && !guard.unreadable(10000 + 25001));

  config::Settings base = config::default_settings("a1b2c3");
  base.sta.enabled = true;
  base.sta.ssid = "bench";
  CHECK(base.usb.errors.quiet_log && base.usb.errors.storm_after_s == 30 && base.usb.errors.calm_s == 15 && base.usb.errors.retry_pause_ms == 1000);
  config::Settings out;
  config::Problems problems;
  CHECK(config::load(R"({"usb_host":{"quiet_log":false,"storm_after_s":60,"calm_s":20,"retry_pause_ms":0}})", base, out, problems));
  CHECK(!out.usb.errors.quiet_log && out.usb.errors.storm_after_s == 60 && out.usb.errors.calm_s == 20 && out.usb.errors.retry_pause_ms == 0);
  config::Settings again;
  CHECK(config::load(config::to_json(out, true), base, again, problems) && !again.usb.errors.quiet_log && again.usb.errors.storm_after_s == 60 && again.usb.errors.retry_pause_ms == 0);
  const auto refused = [&base](const char* document, const char* path) {
    config::Settings s;
    config::Problems p;
    if (config::load(document, base, s, p)) return false;
    for (const config::Problem& problem : p) if (problem.path == path) return true;
    return false;
  };
  CHECK(refused(R"({"usb_host":{"storm_after_s":4}})", "usb_host.storm_after_s"));
  CHECK(refused(R"({"usb_host":{"calm_s":601}})", "usb_host.calm_s"));
  CHECK(refused(R"({"usb_host":{"retry_pause_ms":-1}})", "usb_host.retry_pause_ms"));
  CHECK(refused(R"({"usb_host":{"retry_pause_ms":10001}})", "usb_host.retry_pause_ms"));
  CHECK(refused(R"({"usb_host":{"quiet_log":1}})", "usb_host.quiet_log"));
}

// The settings of the weak-signal watch of the Wi-Fi station: off unless asked, kept in their limits and written back.
static void test_wifi_watch_settings() {
  config::Settings base = config::default_settings("a1b2c3");
  base.sta.enabled = true;
  base.sta.ssid = "bench";
  CHECK(!base.wifi_watch.enabled && base.wifi_watch.weak_dbm == -75 && base.wifi_watch.weak_minutes == 5);
  config::Settings out, again;
  config::Problems problems;
  CHECK(config::load(R"({"wifi_watch":{"enabled":true,"weak_dbm":-80,"weak_minutes":10}})", base, out, problems));
  CHECK(out.wifi_watch.enabled && out.wifi_watch.weak_dbm == -80 && out.wifi_watch.weak_minutes == 10);
  CHECK(config::load(config::to_json(out, true), base, again, problems) && again.wifi_watch.enabled && again.wifi_watch.weak_dbm == -80 && again.wifi_watch.weak_minutes == 10);
  for (const char* document : {R"({"wifi_watch":{"weak_dbm":-91}})", R"({"wifi_watch":{"weak_dbm":-59}})", R"({"wifi_watch":{"weak_minutes":0}})", R"({"wifi_watch":{"weak_minutes":61}})"}) {
    config::Settings refused;
    config::Problems why;
    CHECK(!config::load(document, base, refused, why));
  }
}

// The settings of how the readings go to the broker: paced unless the file says otherwise, kept in their limits and written back.
static void test_publish_settings() {
  config::Settings base = config::default_settings("a1b2c3");
  base.sta.enabled = true;   // a node needs a network to be valid
  base.sta.ssid = "bench";
  CHECK(base.publish.enabled && base.publish.big_message_bytes == 4096 && base.publish.rest_ms == 500 && base.publish.wait_ms == 20000 && base.publish.hold_kb == 256);
  config::Settings out, again;
  config::Problems problems;
  CHECK(config::load(R"({"publish":{"pace":false,"big_message_bytes":8000,"rest_ms":900,"wait_ms":30000,"hold_kb":512}})", base, out, problems));
  CHECK(!out.publish.enabled && out.publish.big_message_bytes == 8000 && out.publish.rest_ms == 900 && out.publish.wait_ms == 30000 && out.publish.hold_kb == 512);
  CHECK(config::load(config::to_json(out, true), base, again, problems) && !again.publish.enabled && again.publish.big_message_bytes == 8000 && again.publish.rest_ms == 900 &&
        again.publish.wait_ms == 30000 && again.publish.hold_kb == 512);
  CHECK(config::load(R"({"publish":{"rest_ms":0}})", base, out, problems) && out.publish.rest_ms == 0 && out.publish.enabled);   // a member that is not written keeps what the node had
  for (const char* document : {R"({"publish":{"big_message_bytes":-1}})", R"({"publish":{"big_message_bytes":65537}})", R"({"publish":{"rest_ms":5001}})", R"({"publish":{"wait_ms":999}})",
                               R"({"publish":{"wait_ms":60001}})", R"({"publish":{"hold_kb":31}})", R"({"publish":{"hold_kb":2049}})", R"({"publish":{"pace":1}})"}) {
    config::Settings refused;
    config::Problems why;
    CHECK(!config::load(document, base, refused, why));
  }
}

int main() {
  test_publish_settings();
  test_wifi_watch_settings();
  which_lines();
  nothing_plugged_is_not_unreadable();
  a_storm();
  a_device_or_calm_ends_it();
  the_settings_of_it();
  std::printf(failures == 0 ? "usb_guard: all checks passed\n" : "usb_guard: %d checks failed\n", failures);
  return failures == 0 ? 0 : 1;
}
