// ARMOR-NODE-SOLAR - the request of the server for the history a Pylontech battery keeps itself (see battery_history.hpp and core/battery_history.hpp).
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// Only on demand: nothing here runs on a schedule. The broker's task checks the request (signature, contract, node) and hands it to the port's task, which reads the battery between two
// readings and publishes the pieces. A request that cannot be taken is answered at once with an error piece, so that the server does not wait for nothing. It only reads.
// Nothing here has run on a board.
#include "battery_history.hpp"

#include <cstdint>
#include <mutex>
#include <string>
extern "C" {
#include "esp_log.h"
#include "esp_timer.h"
}
#include "core/battery_history.hpp"
#include "core/command_sig.hpp"
#include "mqtt_link.hpp"
#include "solar_manager.hpp"

namespace armor::batteryhistory {
namespace {
constexpr char kTag[] = "armor-history";
std::mutex g_lock;
std::string g_node;
bool g_enabled = true;
solar::history::Limits g_limits;
std::string g_command_key;
bool g_require_sig = false;
command_sig::NonceCache g_nonces;   // only the broker's task reads it

long long stamp_ms() {
  return static_cast<long long>(mqtt_link::clock_is_set() ? mqtt_link::wall_clock_ms() : static_cast<std::uint64_t>(esp_timer_get_time()) / 1000ULL);
}

void refuse(const solar::history::Request& request, const std::string& why) {
  mqtt_link::publish(solar::history::result_topic(g_node), solar::history::piece_json(g_node, stamp_ms(), request.command_id, request.port, "error", why, 0, 0, -1, {}));
}

void on_message(const std::string& topic, const std::string& payload) {
  (void)topic;
  if (payload.size() > 2048) return;   // a request is some two hundred bytes
  std::string node, key;
  bool require = false, enabled = true;
  solar::history::Limits limits;
  {
    std::lock_guard<std::mutex> guard(g_lock);
    node = g_node; key = g_command_key; require = g_require_sig; enabled = g_enabled; limits = g_limits;
  }
  std::string plain;
  const std::int64_t wall = mqtt_link::clock_is_set() ? static_cast<std::int64_t>(mqtt_link::wall_clock_ms()) : 0;
  if (!command_sig::control_authorized(require, key, payload, g_nonces, wall, plain)) { ESP_LOGW(kTag, "a history request was dropped: it does not carry a good signature"); return; }
  solar::history::Request request;
  std::string why;
  if (!solar::history::parse_request(plain, node, request, why)) { ESP_LOGW(kTag, "a history request was dropped (%s)", why.c_str()); return; }
  if (!enabled) { refuse(request, "disabled"); return; }
  why = manager::start_history(static_cast<std::size_t>(request.port - 1), request, limits);
  if (!why.empty()) { ESP_LOGW(kTag, "port %d: the history was not read (%s)", request.port, why.c_str()); refuse(request, why); }
}

void take(const config::Settings& settings) {
  std::lock_guard<std::mutex> guard(g_lock);
  g_enabled = settings.battery_history.enabled;
  g_limits.max_points = settings.battery_history.max_points;
  g_limits.timeout_s = settings.battery_history.timeout_s;
  g_limits.quiet_s = settings.battery_history.quiet_s;
  g_command_key = settings.battery.command_key;
  g_require_sig = config::battery_signature_required(settings);
}
}  // namespace

void start(const config::Settings& settings) {
  {
    std::lock_guard<std::mutex> guard(g_lock);
    g_node = settings.node_id;
  }
  take(settings);
  if (settings.node_id.empty()) return;
  mqtt_link::subscribe(solar::history::command_topic(settings.node_id), on_message);
}

void apply(const config::Settings& settings) { take(settings); }

}  // namespace armor::batteryhistory
