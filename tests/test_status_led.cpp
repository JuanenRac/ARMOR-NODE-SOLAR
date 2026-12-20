// ARMOR-NODE-SOLAR - host tests of the status LED (core/status_led.hpp) and of its setting. No LED was used.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdio>
#include <string>

#include "../core/solar_config.hpp"
#include "../core/status_led.hpp"

using namespace armor;
using namespace armor::statusled;

static int g_failures = 0;
#define CHECK(condition) do { if (!(condition)) { ++g_failures; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition); } } while (false)

static void states() {
  Inputs in;
  CHECK(state_of(in) == State::kStarting);                       // just started, no address yet
  in.started = true;
  CHECK(state_of(in) == State::kNoNetwork);
  in.has_ip = true;
  CHECK(state_of(in) == State::kNoReading);                      // an address but nothing read
  in.ports_enabled = 3;
  CHECK(state_of(in) == State::kNoReading);
  in.ports_ok = 3;
  CHECK(state_of(in) == State::kOk);
  in.ports_ok = 2;
  in.ports_failed = 1;
  CHECK(state_of(in) == State::kPartial);
  in.ports_ok = 0;
  in.ports_failed = 3;
  CHECK(state_of(in) == State::kNoReading);                      // all failing is not "partial"
  in.alert = true;
  CHECK(state_of(in) == State::kAlert);                          // an alert beats the ports
  in.has_ip = false;
  CHECK(state_of(in) == State::kAlert);                          // and the lack of network
  in.updating = true;
  CHECK(state_of(in) == State::kUpdating);                       // an update beats everything
  Inputs fresh;
  fresh.has_ip = true;
  CHECK(state_of(fresh) == State::kStarting);                    // address before the first turn: still starting
}

static void colours() {
  // steady states do not blink
  CHECK(colour_at(State::kOk, 0, 100) == colour_at(State::kOk, 777, 100));
  CHECK(colour_at(State::kOk, 0, 100) == (Rgb{0, 255, 40}));
  // an alert blinks, half on and half off, and never faster than twice a second
  CHECK(!(colour_at(State::kAlert, 0, 100) == Rgb{}));
  CHECK(colour_at(State::kAlert, 499, 100) == colour_at(State::kAlert, 0, 100));
  CHECK(colour_at(State::kAlert, 500, 100) == Rgb{});
  CHECK(colour_at(State::kAlert, 999, 100) == Rgb{});
  CHECK(colour_at(State::kAlert, 1000, 100) == colour_at(State::kAlert, 0, 100));
  CHECK(period_ms(State::kAlert) >= 1000);
  CHECK(colour_at(State::kNoNetwork, 1500, 100) == Rgb{});
  CHECK(!(colour_at(State::kNoNetwork, 100, 100) == Rgb{}));
  // brightness: scaled, clamped, and a lit channel never rounds to dark
  CHECK(scale(255, 100) == 255);
  CHECK(scale(255, 50) == 128);
  CHECK(scale(255, 0) == 3);       // below 1 % is 1 %
  CHECK(scale(255, 500) == 255);   // above 100 % is 100 %
  CHECK(scale(10, 1) == 1);
  CHECK(scale(0, 50) == 0);
  CHECK(colour_at(State::kOk, 0, kDefaultBrightness).g == 26);
  CHECK(colour_at(State::kStarting, 0, 1).b >= 1);
  // the WS2812 order is green, red, blue
  const auto bytes = ws2812_bytes(Rgb{1, 2, 3});
  CHECK(bytes[0] == 2 && bytes[1] == 1 && bytes[2] == 3);
}

static void purposes() {
  CHECK(valid_purpose("status") && valid_purpose("alerts") && valid_purpose("network") && valid_purpose("ports"));
  CHECK(!valid_purpose("") && !valid_purpose("Status") && !valid_purpose("sound"));
  CHECK(purpose_of("alerts") == Purpose::kAlerts && purpose_of("network") == Purpose::kNetwork && purpose_of("ports") == Purpose::kPorts);
  CHECK(purpose_of("status") == Purpose::kStatus && purpose_of("nonsense") == Purpose::kStatus);   // what is not known is the whole picture
  Inputs in;
  in.started = true;
  in.has_ip = true;
  in.ports_enabled = 2;
  in.ports_ok = 2;
  CHECK(state_for(in, Purpose::kStatus) == state_of(in));
  // alerts only: dark until the node raises one
  CHECK(state_for(in, Purpose::kAlerts) == State::kOff);
  in.alert = true;
  CHECK(state_for(in, Purpose::kAlerts) == State::kAlert);
  CHECK(colour_at(State::kOff, 0, 100) == Rgb{});
  // the network only: an alert or a failing port does not change it
  in.ports_ok = 0;
  in.ports_failed = 2;
  CHECK(state_for(in, Purpose::kNetwork) == State::kOk);
  in.has_ip = false;
  CHECK(state_for(in, Purpose::kNetwork) == State::kNoNetwork);
  in.started = false;
  CHECK(state_for(in, Purpose::kNetwork) == State::kStarting);
  // the ports only: the network and the alerts do not change it
  in.started = true;
  in.alert = true;
  in.has_ip = false;
  CHECK(state_for(in, Purpose::kPorts) == State::kNoReading);
  in.ports_ok = 1;
  in.ports_failed = 1;
  CHECK(state_for(in, Purpose::kPorts) == State::kPartial);
  in.ports_failed = 0;
  CHECK(state_for(in, Purpose::kPorts) == State::kOk);
}

static void setting() {
  config::Settings base = config::default_settings("a1b2c3");
  base.sta.enabled = true;
  base.sta.ssid = "bench";
  CHECK(!base.status_led.enabled);                               // off until the owner turns it on
  CHECK(base.status_led.pin == 48 && base.status_led.brightness == kDefaultBrightness);
  config::Settings out;
  config::Problems problems;
  CHECK(config::load(R"({"status_led":{"enabled":true,"brightness":30}})", base, out, problems));
  CHECK(out.status_led.enabled && out.status_led.pin == 48 && out.status_led.brightness == 30);
  const std::string text = config::to_json(out, false);
  CHECK(text.find("\"status_led\":{\"enabled\":true,\"purpose\":\"status\",\"pin\":48,\"brightness\":30}") != std::string::npos);
  CHECK(out.status_led.purpose == "status");   // the whole picture until the owner picks another
  CHECK(config::load(R"({"status_led":{"enabled":true,"purpose":"alerts"}})", base, out, problems) && out.status_led.purpose == "alerts");
  CHECK(config::to_json(out, false).find("\"purpose\":\"alerts\"") != std::string::npos);
  const auto refused = [&base](const char* document, const char* path) {
    config::Settings s;
    config::Problems p;
    if (config::load(document, base, s, p)) return false;
    for (const auto& problem : p) if (problem.path == path) return true;
    return false;
  };
  CHECK(refused(R"({"status_led":{"brightness":0}})", "status_led.brightness"));
  CHECK(refused(R"({"status_led":{"brightness":101}})", "status_led.brightness"));
  CHECK(refused(R"({"status_led":{"purpose":"disco"}})", "status_led.purpose"));          // not one of the four
  CHECK(refused(R"({"status_led":{"purpose":"a-very-long-purpose"}})", "status_led.purpose"));
  CHECK(refused(R"({"status_led":{"enabled":true,"pin":-1}})", "status_led.pin"));      // on, with nowhere to send the colour
  CHECK(refused(R"({"status_led":{"enabled":true,"pin":22}})", "status_led.pin"));      // a pin the chip does not have
  CHECK(refused(R"({"status_led":{"enabled":true,"pin":33}})", "status_led.pin"));      // the PSRAM
  // the pin of a port is not the LED's
  CHECK(refused(R"({"ports":[{"enabled":true,"kind":"pylontech","name":"b","rx":4,"tx":48}],"status_led":{"enabled":true}})", "ports.0.tx"));   // the later claimant is the one refused
  // off, a pin that would conflict is not looked at
  CHECK(config::load(R"({"ports":[{"enabled":true,"kind":"pylontech","name":"b","rx":4,"tx":48}],"status_led":{"enabled":false}})", base, out, problems));
}

// The full-brightness colour of every state, and what a value that is no state shows: nothing.
static void every_colour() {
  CHECK(base_colour(State::kStarting).b == 255 && base_colour(State::kStarting).r == 0);
  CHECK(base_colour(State::kNoNetwork).r == 255 && base_colour(State::kNoNetwork).g == 140);
  CHECK(base_colour(State::kNoReading).r == 255 && base_colour(State::kNoReading).g == 220);
  CHECK(base_colour(State::kPartial).r == 255 && base_colour(State::kPartial).g == 90);
  CHECK(base_colour(State::kOk).g == 255 && base_colour(State::kOk).b == 40);
  CHECK(base_colour(State::kAlert).r == 255 && base_colour(State::kAlert).g == 0);
  CHECK(base_colour(State::kUpdating).r == 150 && base_colour(State::kUpdating).b == 255);
  CHECK(base_colour(State::kOff).r == 0 && base_colour(State::kOff).g == 0 && base_colour(State::kOff).b == 0);
  const Rgb unknown = base_colour(static_cast<State>(99));
  CHECK(unknown.r == 0 && unknown.g == 0 && unknown.b == 0);
  CHECK(period_ms(State::kOk) == 0 && period_ms(State::kUpdating) == 0);   // only the alert and the lack of network blink
  CHECK(period_ms(State::kAlert) == 1000 && period_ms(State::kNoNetwork) == 2000);
}

int main() {
  every_colour();
  states();
  colours();
  purposes();
  setting();
  if (g_failures == 0) std::printf("status_led: all passed\n");
  return g_failures == 0 ? 0 : 1;
}
