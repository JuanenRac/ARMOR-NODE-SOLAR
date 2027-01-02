// ARMOR-NODE-SOLAR - the CAN link to a battery (see can_link.hpp). The only frame the node can send is the keepalive, and only through the gate of core/can_transmit.hpp (closed list, pace, audit) when the owner turned on both the switch and the keepalive. NOT VERIFIED ON A BOARD.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include "can_link.hpp"

#include <mutex>
#include <utility>

#include "driver/gpio.h"
#include "driver/twai.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "core/can_battery.hpp"
#include "core/can_transmit.hpp"
#include "core/solar_json.hpp"
#include "mqtt_link.hpp"

namespace armor::canbus {
namespace {

constexpr const char* kTag = "can-battery";

std::mutex g_lock;                       // the battery and what is said of it
solar::can::Battery g_battery;
solar::can::TxGate g_gate;               // every frame the node sends passes it (core/can_transmit.hpp)
std::string g_reading;                   // the last battery message ("" while there is none)
const char* g_state = "off";
config::CanBus g_settings;
std::string g_node;
manager::Publish g_publish;

std::uint64_t uptime_ms() { return static_cast<std::uint64_t>(esp_timer_get_time() / 1000); }

twai_timing_config_t timing_of(int bitrate) {
  if (bitrate == 125000) return TWAI_TIMING_CONFIG_125KBITS();
  if (bitrate == 250000) return TWAI_TIMING_CONFIG_250KBITS();
  if (bitrate == 1000000) return TWAI_TIMING_CONFIG_1MBITS();
  return TWAI_TIMING_CONFIG_500KBITS();
}

bool open_bus() {
  // the transceiver's S pin: high keeps its transmitter off, which is what listening only needs
  if (g_settings.silent >= 0) {
    const gpio_num_t pin = static_cast<gpio_num_t>(g_settings.silent);
    gpio_reset_pin(pin);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, g_settings.listen_only ? 1 : 0);
  }
  twai_general_config_t general = TWAI_GENERAL_CONFIG_DEFAULT(static_cast<gpio_num_t>(g_settings.tx), static_cast<gpio_num_t>(g_settings.rx), g_settings.listen_only ? TWAI_MODE_LISTEN_ONLY : TWAI_MODE_NORMAL);
  general.rx_queue_len = 32;
  const twai_timing_config_t timing = timing_of(g_settings.bitrate);
  const twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
  if (twai_driver_install(&general, &timing, &filter) != ESP_OK) return false;
  return twai_start() == ESP_OK;
}

// The only way a frame leaves the node: through the gate, which lets through the closed list only, at the allowed pace, and writes down what it decided.
void send_through_gate(const solar::can::Frame& frame, std::uint64_t now_ms) {
  std::lock_guard<std::mutex> guard(g_lock);
  g_gate.send(frame, now_ms, [](const solar::can::Frame& f) {
    twai_message_t message{};
    message.identifier = f.id;
    message.extd = f.extended ? 1 : 0;
    message.data_length_code = f.length;
    for (int i = 0; i < f.length && i < 8; ++i) message.data[i] = f.data[i];
    return twai_transmit(&message, 0) == ESP_OK;   // a bus with nobody to acknowledge it is not waited for
  });
}

void publish_reading(std::uint64_t now_ms) {
  solar::pylontech::Module module;
  solar::pylontech::SystemSheet system;
  bool has_system = false;
  std::string topic, payload;
  bool heard = false, spoke_before = false;
  {
    std::lock_guard<std::mutex> guard(g_lock);
    heard = g_battery.module(now_ms, module);
    has_system = g_battery.system(now_ms, system);
    spoke_before = g_battery.frames() > 0;
    if (!heard) g_reading.clear();
  }
  manager::note_can(g_settings.name, heard ? &module : nullptr, spoke_before);
  if (!heard) return;
  {
    std::lock_guard<std::mutex> guard(g_lock);
    const std::uint64_t wall = mqtt_link::clock_is_set() ? mqtt_link::wall_clock_ms() : now_ms;
    payload = solar::battery_json(g_node, g_settings.name, wall, {module}, 1, has_system ? &system : nullptr);   // with what the battery allows and asks (0x351, 0x359, 0x35C)
    g_reading = payload;
  }
  topic = solar::topic(g_node, g_settings.name);
  if (!topic.empty() && g_publish) g_publish(topic, payload);
}

void task(void*) {
  std::uint64_t keepalive_at = 0, publish_at = 0;
  while (true) {
    twai_message_t message{};
    const bool received = twai_receive(&message, pdMS_TO_TICKS(100)) == ESP_OK;
    const std::uint64_t now = uptime_ms();
    twai_status_info_t info{};
    const bool known = twai_get_status_info(&info) == ESP_OK;
    if (received && !message.rtr) {
      solar::can::Frame frame;
      frame.id = message.identifier;
      frame.extended = message.extd;
      frame.length = message.data_length_code > 8 ? 8 : message.data_length_code;
      for (int i = 0; i < frame.length; ++i) frame.data[i] = message.data[i];
      std::lock_guard<std::mutex> guard(g_lock);
      g_battery.on_frame(frame, now);
    }
    if (known && info.state == TWAI_STATE_BUS_OFF) twai_initiate_recovery();
    else if (known && info.state == TWAI_STATE_STOPPED) twai_start();
    if (g_settings.keepalive && !g_settings.listen_only && known && info.state == TWAI_STATE_RUNNING && now >= keepalive_at) {
      keepalive_at = now + solar::can::kKeepaliveEveryMs;
      send_through_gate(solar::can::keepalive(), now);
    }
    {
      std::lock_guard<std::mutex> guard(g_lock);
      g_state = known && info.state == TWAI_STATE_BUS_OFF ? "bus_off" : g_battery.heard_lately(now) ? "receiving" : "silent";
    }
    if (now >= publish_at) {
      publish_at = now + static_cast<std::uint64_t>(g_settings.poll_s) * 1000ULL;
      publish_reading(now);
    }
  }
}

}  // namespace

void start(const config::CanBus& settings, const std::string& node_id, manager::Publish publish) {
  if (!settings.enabled) return;
  g_settings = settings;
  g_battery.set_label(settings.maker, settings.model);
  g_gate.configure(settings.transmit, settings.listen_only, static_cast<std::uint64_t>(settings.transmit_min_ms));
  g_node = node_id;
  g_publish = std::move(publish);
  if (!open_bus()) {
    ESP_LOGE(kTag, "the CAN controller could not be started");
    g_state = "error";
    return;
  }
  g_state = "silent";
  if (xTaskCreate(task, "can-battery", 6144, nullptr, 4, nullptr) != pdPASS) ESP_LOGE(kTag, "the task of the CAN link could not be made");
}

std::string status_json() {
  std::lock_guard<std::mutex> guard(g_lock);
  const std::string raw = g_battery.raw_json(uptime_ms());
  return std::string("{\"state\":\"") + g_state + "\",\"tx\":" + g_gate.status_json() + ",\"reading\":" + (g_reading.empty() ? std::string("null") : g_reading) + "," + raw.substr(1);
}

}  // namespace armor::canbus
