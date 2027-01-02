// ARMOR-NODE-SOLAR - takes the server's change of the settings of a battery port (core/port_settings.hpp). Nothing here has run on a board.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include "port_settings.hpp"

#include <atomic>
#include <memory>
#include <new>
extern "C" {
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
}
#include "api_shared.hpp"
#include "battery_maintenance.hpp"
#include "core/command_sig.hpp"
#include "core/port_settings.hpp"
#include "github_update.hpp"
#include "mqtt_link.hpp"
#include "node_store.hpp"
#include "service_mode.hpp"

namespace armor::port_settings {
namespace {
constexpr char kTag[] = "armor-portset";
std::string g_node, g_key;
bool g_require_sig = false;
command_sig::NonceCache g_nonces;   // only the broker's task reads it
std::atomic<bool> g_working{false};
std::string g_order;   // owned by the one short task

// The reading and the writing to flash are done by a short task of its own, one at a time.
void work(void*) {
  {
    std::lock_guard<std::mutex> once(api::settings_lock());
    const std::unique_ptr<config::Settings> s(new (std::nothrow) config::Settings(store::settings()));
    if (s) {
      portsettings::Order order;
      const char* refusal = portsettings::apply(g_order, *s, maintenance::busy() || github_update::writing(), order);
      if (refusal != nullptr) {
        // the port of a group in a service session is left as it is
        if (std::string_view(refusal) == "none" && service_mode::blocked(order.device)) refusal = "busy";
        if (std::string_view(refusal) == "none" && !store::save_settings(*s)) refusal = "storage";
        const unsigned long long stamp = mqtt_link::clock_is_set() ? mqtt_link::wall_clock_ms() : static_cast<unsigned long long>(esp_timer_get_time()) / 1000ULL;
        mqtt_link::publish("armor/solar/" + g_node + "/settings/result", portsettings::result_json(g_node, stamp, order, refusal));
        ESP_LOGW(kTag, "a change of the settings of %s from the server: %s", order.device.c_str(), refusal);
      }
    }
  }
  g_order.clear();
  g_working = false;
  vTaskDelete(nullptr);
}

void on_message(const std::string& topic, const std::string& payload) {
  (void)topic;
  if (payload.size() > 1024) return;
  std::string plain;
  const std::int64_t wall = mqtt_link::clock_is_set() ? static_cast<std::int64_t>(mqtt_link::wall_clock_ms()) : 0;
  // Signed like the other orders to the node (security.control_require_sig). FAIL CLOSED.
  if (!command_sig::control_authorized(g_require_sig, g_key, payload, g_nonces, wall, plain)) { ESP_LOGW(kTag, "an order was dropped: it does not carry a good signature"); return; }
  if (g_working.exchange(true)) return;
  g_order = plain;
  if (xTaskCreate(work, "port-settings", 8192, nullptr, 3, nullptr) != pdPASS) g_working = false;
}
}  // namespace

void start(const config::Settings& settings) {
  if (settings.node_id.empty()) return;
  g_node = settings.node_id;
  g_key = settings.battery.command_key;
  g_require_sig = config::control_signature_required(settings);
  mqtt_link::subscribe("armor/solar/" + g_node + "/settings/command", on_message);
}

}  // namespace armor::port_settings
