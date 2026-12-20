// ARMOR-NODE-SOLAR - the colour of the status LED (the RGB LED of the ESP32-S3 board, a WS2812 on GPIO 48): what state the node is in, what colour and blink that is,
// and the bits a WS2812 wants. Pure code: the driver that sends the bits is main/status_led_hw.cpp. Never run on a board.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <array>
#include <cstdint>
#include <string_view>

namespace armor::statusled {

enum class State : std::uint8_t {
  kStarting,    // the node has just started: steady blue
  kNoNetwork,   // no address on any network: slow amber blink
  kNoReading,   // on the network but no port has been read yet: steady yellow
  kPartial,     // some ports read, some do not answer: steady orange
  kOk,          // every port that is switched on reads well: steady green
  kAlert,       // the node raised an alert about a battery or an inverter: red blink (twice a second at most)
  kUpdating,    // a firmware is being written: steady violet
  kOff,         // nothing to say for what the LED is set to show: dark
};

// What the LED is for. "status" is the whole picture (the default); the others show one thing and are dark otherwise.
enum class Purpose : std::uint8_t {
  kStatus,    // the node as a whole: start-up, network, ports, alerts, update
  kAlerts,    // only the alerts the node raises: red blinking, dark otherwise
  kNetwork,   // only the network: green with an address, amber blinking without, blue while it starts
  kPorts,     // only how the ports read: green, orange when some do not answer, yellow when none has
};

constexpr bool valid_purpose(std::string_view text) { return text == "status" || text == "alerts" || text == "network" || text == "ports"; }
constexpr Purpose purpose_of(std::string_view text) {
  return text == "alerts" ? Purpose::kAlerts : text == "network" ? Purpose::kNetwork : text == "ports" ? Purpose::kPorts : Purpose::kStatus;
}

struct Rgb {
  std::uint8_t r = 0, g = 0, b = 0;
  bool operator==(const Rgb& o) const { return r == o.r && g == o.g && b == o.b; }
};

// What the node knows, as the driver is told it.
struct Inputs {
  bool updating = false;
  bool alert = false;
  bool has_ip = false;
  bool started = false;       // the first readings have had time to come in (a short while after the start)
  int ports_enabled = 0;
  int ports_ok = 0;           // enabled ports whose last turn read well
  int ports_failed = 0;       // enabled ports whose last turn did not
};

// The state, by what matters most first: an update in progress, an alert, no network, the start-up, then how the ports are doing.
constexpr State state_of(const Inputs& in) {
  if (in.updating) return State::kUpdating;
  if (in.alert) return State::kAlert;
  if (!in.has_ip) return in.started ? State::kNoNetwork : State::kStarting;
  if (in.ports_enabled <= 0 || in.ports_ok <= 0) return in.ports_failed > 0 || in.started ? State::kNoReading : State::kStarting;
  if (in.ports_failed > 0) return State::kPartial;
  return State::kOk;
}

// The state to show for what the LED is for.
constexpr State state_for(const Inputs& in, Purpose purpose) {
  switch (purpose) {
    case Purpose::kAlerts: return in.alert ? State::kAlert : State::kOff;
    case Purpose::kNetwork: return in.has_ip ? State::kOk : (in.started ? State::kNoNetwork : State::kStarting);
    case Purpose::kPorts: {
      if (in.ports_enabled <= 0 || in.ports_ok <= 0) return in.ports_failed > 0 || in.started ? State::kNoReading : State::kStarting;
      return in.ports_failed > 0 ? State::kPartial : State::kOk;
    }
    case Purpose::kStatus: break;
  }
  return state_of(in);
}

constexpr int kMinBrightness = 1;
constexpr int kMaxBrightness = 100;
constexpr int kDefaultBrightness = 10;   // percent: the LED is bright and sits next to the sockets, so the default is dim

// The full-brightness colour of a state.
constexpr Rgb base_colour(State state) {
  switch (state) {
    case State::kStarting: return {0, 0, 255};
    case State::kNoNetwork: return {255, 140, 0};
    case State::kNoReading: return {255, 220, 0};
    case State::kPartial: return {255, 90, 0};
    case State::kOk: return {0, 255, 40};
    case State::kAlert: return {255, 0, 0};
    case State::kUpdating: return {150, 0, 255};
    case State::kOff: return {0, 0, 0};
  }
  return {};
}

// Whether the state blinks, and its full period in milliseconds (0: steady). An alert never blinks faster than twice a second.
constexpr int period_ms(State state) {
  switch (state) {
    case State::kAlert: return 1000;      // on 500 ms, off 500 ms: two changes a second at most
    case State::kNoNetwork: return 2000;
    default: return 0;
  }
}

constexpr std::uint8_t scale(std::uint8_t value, int percent) {
  if (percent < kMinBrightness) percent = kMinBrightness;
  if (percent > kMaxBrightness) percent = kMaxBrightness;
  const int scaled = (value * percent + 50) / 100;
  // a lit channel never goes out by rounding: the dimmest step is 1
  return static_cast<std::uint8_t>(value > 0 && scaled == 0 ? 1 : scaled);
}

// The colour to show at `now_ms`: the state's colour at the brightness set, or black in the off half of a blink.
constexpr Rgb colour_at(State state, std::uint64_t now_ms, int brightness_percent) {
  const int period = period_ms(state);
  if (period > 0 && (now_ms % static_cast<std::uint64_t>(period)) >= static_cast<std::uint64_t>(period / 2)) return {};
  const Rgb c = base_colour(state);
  return {scale(c.r, brightness_percent), scale(c.g, brightness_percent), scale(c.b, brightness_percent)};
}

// The three bytes a WS2812 reads, in its order: green, red, blue.
constexpr std::array<std::uint8_t, 3> ws2812_bytes(const Rgb& c) { return {c.g, c.r, c.b}; }

}  // namespace armor::statusled
