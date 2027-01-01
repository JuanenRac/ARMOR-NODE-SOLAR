// ARMOR-NODE-SOLAR - see service_mode.hpp. The rules are in core/service_session.hpp and the messages in core/service_node.hpp, both tested on a computer.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include "service_mode.hpp"

#include <atomic>
#include <deque>
#include <mutex>
#include <new>
#include <utility>
#include <vector>
extern "C" {
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
}
#include "battery_maintenance.hpp"
#include "core/command_sig.hpp"
#include "core/service_node.hpp"
#include "github_update.hpp"
#include "mqtt_link.hpp"
#include "node_store.hpp"

namespace armor::service_mode {
namespace {
constexpr char kTag[] = "armor-service";
constexpr char kStoreKey[] = "service";
constexpr std::size_t kWaiting = 4;   // orders waiting to be taken; more than that and the newest is dropped (the server asks again)
namespace service = solar::service;

std::mutex g_lock;              // of g_node, g_orders
service::Node* g_node = nullptr;
std::deque<std::string> g_orders;
std::string g_id, g_key;
bool g_require_sig = false, g_enabled = false;
command_sig::NonceCache g_nonces;   // only the broker's task reads it

std::int64_t now_ms() { return esp_timer_get_time() / 1000; }
std::int64_t wall_ms() { return mqtt_link::clock_is_set() ? static_cast<std::int64_t>(mqtt_link::wall_clock_ms()) : 0; }

// Once a second: the orders that arrived, the time of the sessions, what there is to say about them and, when something changed, what is kept in flash (this task has its stack in the internal memory).
void run(void*) {
  for (;;) {
    std::vector<std::string> results, states;
    std::string keep;
    {
      std::lock_guard<std::mutex> guard(g_lock);
      const std::int64_t now = now_ms(), wall = wall_ms();
      bool changed = false;
      while (!g_orders.empty()) {
        service::Context ctx{g_id, g_enabled, maintenance::busy() || github_update::writing()};
        std::string said = g_node->handle(g_orders.front(), ctx, now, wall);
        g_orders.pop_front();
        if (!said.empty()) { results.push_back(std::move(said)); changed = true; }
      }
      g_node->machine.tick(now);
      states = g_node->states(g_id, now, wall, mqtt_link::connected());
      if (g_node->take_unsaved()) changed = true;
      if (changed || !states.empty()) keep = g_node->save(now);
    }
    if (!keep.empty() && !store::blob_write(kStoreKey, keep)) ESP_LOGW(kTag, "the service sessions could not be kept in flash");
    for (const std::string& r : results) mqtt_link::publish("armor/solar/" + g_id + "/service/result", r);
    for (const std::string& s : states) mqtt_link::publish("armor/solar/" + g_id + "/service/session", s);
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

void on_message(const std::string& topic, const std::string& payload) {
  (void)topic;
  if (payload.size() > 2048) return;
  std::string plain;
  // Signed like the other orders to the node (security.control_require_sig). FAIL CLOSED.
  if (!command_sig::control_authorized(g_require_sig, g_key, payload, g_nonces, wall_ms(), plain)) { ESP_LOGW(kTag, "an order was dropped: it does not carry a good signature"); return; }
  std::lock_guard<std::mutex> guard(g_lock);
  if (g_orders.size() < kWaiting) g_orders.push_back(std::move(plain));
}
}  // namespace

void start(const config::Settings& settings) {
  if (settings.node_id.empty() || g_node != nullptr) return;
  service::Node* node = new (std::nothrow) service::Node();
  if (node == nullptr) return;
  g_id = settings.node_id;
  g_key = settings.battery.command_key;
  g_require_sig = config::control_signature_required(settings);
  g_enabled = settings.remote_service;
  node->settings.max_voltage_delta_mv = settings.service.max_voltage_delta_mv;
  node->settings.cable_check_after_s = settings.service.cable_check_after_s;
  node->settings.default_minutes = settings.service.default_minutes;
  node->settings.max_minutes = settings.service.max_minutes;
  // With the switch off no session is taken up again: a group would stay quiet with no order able to end it.
  std::string kept;
  if (g_enabled && store::blob_read(kStoreKey, kept) && !node->load(kept, now_ms())) ESP_LOGW(kTag, "the kept service sessions could not be read and were left out");
  g_node = node;
  mqtt_link::subscribe("armor/solar/" + g_id + "/service/command", on_message);
  if (xTaskCreate(run, "service", 8192, nullptr, 3, nullptr) != pdPASS) ESP_LOGE(kTag, "no memory for the service task");
}

void observe(const std::string& device, const solar::service::GroupView& view) {
  std::lock_guard<std::mutex> guard(g_lock);
  if (g_node != nullptr) g_node->observe(g_id, device, view, now_ms());
}

bool blocked(const std::string& device) {
  std::lock_guard<std::mutex> guard(g_lock);
  return g_node != nullptr && g_node->blocked(g_id, device);
}

}  // namespace armor::service_mode
