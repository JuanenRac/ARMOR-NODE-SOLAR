/*
 * ARMOR-NODE-SOLAR - ESP32-S3 solar gateway node (ESP32-S3-WROOM-1 N16R8 on Wi-Fi, or the Waveshare ESP32-S3-ETH on its cable): reads solar inverters and batteries through up to ten serial ports and
 * publishes their readings to the A.R.M.O.R. server.
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
 *
 * The hardware-independent core under core/ (the protocols, the settings, the poller, the emulated UART's arithmetic) is built and tested on a computer
 * (tests/); the files beside this one are built with ESP-IDF 5.5.5 (tools/build_node.sh does it in a container). On a bench board it has read Pylontech batteries and a 5 kW PI30
 * inverter; no other equipment has been connected: docs/NODE_FIRMWARE.md has the bench checklist.
 *
 * What a node is, in one paragraph: everything that differs from node to node (its identity, its Wi-Fi, its broker and what is on each of its ten serial
 * ports) is one settings document in flash, edited from the node's own web panel, so the same firmware image serves every node and no password is compiled
 * in. A node with no user yet is in setup: it opens the network "ARMOR-SETUP-xxxxxx" and shows a setup code on its USB console. A node may read only
 * inverters, only batteries or a mix: every port is independent. The firmware can be replaced from the panel; a new image that does not come up is rolled
 * back by the boot loader.
 */
#include <cstdio>
#include <cstring>
extern "C" {
#include "driver/gpio.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
}
#include "core/command_sig.hpp"
#include "port_settings.hpp"
#include "service_mode.hpp"
#include "core/image_board.hpp"
#include "core/netplan.hpp"
#include "core/probation.hpp"
#include "log_buffer.hpp"
#include "psram_mem.hpp"
#include "improv_serial.hpp"
#include "ble_provision.hpp"
#include "github_update.hpp"
#include "battery_history.hpp"
#include "battery_maintenance.hpp"
#include "can_link.hpp"
#include "clock_sync.hpp"
#include "gateway_rescue.hpp"
#include "mqtt_link.hpp"
#include "node_health.hpp"
#include "node_control.hpp"
#include "network.hpp"
#include "node_store.hpp"
#include "solar_manager.hpp"
#include "solar_pacer.hpp"
#include "web_recovery.hpp"
#include "web_server.hpp"

namespace {
constexpr char kTag[] = "armor-node";

// While the node has no user, says every 15 seconds how to set it up. The code appears only here, on the USB console.
void setup_reminder_task(void*) {
  for (;;) {
    if (!armor::store::users_empty()) vTaskDelete(nullptr);
    const armor::network::Status n = armor::network::status();
    bool random_pin = false;
    std::string fixed_pin;   // the PIN the operator chose (ble.passkey_mode "fixed"), empty otherwise
    armor::store::with_settings([&](const armor::config::Settings& s) { random_pin = s.ble_passkey == armor::config::BlePasskeyMode::kRandomDisplay; if (s.ble_passkey == armor::config::BlePasskeyMode::kFixed) fixed_pin = s.ble_passkey_pin; });
    if (random_pin) {
      // To the cable's console only: the log the panel shows is read by anyone signed in, and the set-up code and the PIN made from it stay valid.
      std::printf("SETUP: this node has no user yet. Join the Wi-Fi \"%s\", open http://192.168.4.1/ and enter the setup code %s (to pair over Bluetooth the PIN is random and appears here when a phone starts pairing)\n",
               n.ap_ssid.empty() ? "ARMOR-SETUP-..." : n.ap_ssid.c_str(), armor::store::setup_code().c_str());
    } else {
    std::printf("SETUP: this node has no user yet. Join the Wi-Fi \"%s\", open http://192.168.4.1/ and enter the setup code %s (to pair over Bluetooth the phone asks for the PIN %06u)\n",
             n.ap_ssid.empty() ? "ARMOR-SETUP-..." : n.ap_ssid.c_str(), armor::store::setup_code().c_str(), static_cast<unsigned>(armor::auth::ble_effective_passkey(fixed_pin, armor::store::setup_code())));
    }
    vTaskDelay(pdMS_TO_TICKS(15000));
  }
}

// Holding the BOOT button for 8 seconds in the first 30 after power-up erases the settings and the users: the node is back in setup.
// (Skipped when the operator gave GPIO 0 to a serial port.)
void boot_button_task(void*) {
  constexpr gpio_num_t kButton = GPIO_NUM_0;
  gpio_config_t io{};
  io.pin_bit_mask = 1ULL << kButton;
  io.mode = GPIO_MODE_INPUT;
  io.pull_up_en = GPIO_PULLUP_ENABLE;
  gpio_config(&io);
  int held_ms = 0;
  for (int elapsed_ms = 0; elapsed_ms < 30000; elapsed_ms += 100) {
    held_ms = gpio_get_level(kButton) == 0 ? held_ms + 100 : 0;
    if (held_ms >= 8000) {
      ESP_LOGW(kTag, "BOOT held for 8 s: erasing the settings and the users");
      armor::store::factory_reset();
      armor::network::disconnect_before_restart();
      esp_restart();
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  vTaskDelete(nullptr);
}

// A freshly installed firmware is on probation: once the panel is up and has stayed up for a while, it is confirmed; if the panel could not start, the
// boot loader is told to go back to the previous image now.
void confirm_firmware_task(void* argument) {
  const bool panel_ok = argument != nullptr;
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY) {
    if (!panel_ok) {
      ESP_LOGE(kTag, "the new firmware could not start its panel: going back to the previous one");
      esp_ota_mark_app_invalid_rollback_and_reboot();
    }
    // A panel that is up is not enough: a node that cannot be reached would stay that way and need a cable to be rescued. The image is confirmed after a minute up and reachable (the rescue access
    // point does not count), and goes back to the previous one when five minutes pass without.
    for (std::uint32_t waited = 0;; waited += 5) {
      const armor::network::Status link = armor::network::status();
      const auto decision = armor::probation::decide(waited, armor::probation::reachable(link.has_ip, link.ap_active, link.ap_setup, !armor::store::users_empty()));
      if (decision == armor::probation::Decision::kConfirm) break;
      if (decision == armor::probation::Decision::kRollBack) {
        ESP_LOGE(kTag, "the new firmware could not be reached on any network: going back to the previous one");
        esp_ota_mark_app_invalid_rollback_and_reboot();
      }
      vTaskDelay(pdMS_TO_TICKS(5000));
    }
    esp_ota_mark_app_valid_cancel_rollback();
    ESP_LOGI(kTag, "the new firmware is confirmed");
  }
  // The image that runs is a good one once its panel has stayed up (nothing is written while it is still on probation): it may be gone back to by hand.
  if (panel_ok) {
    vTaskDelay(pdMS_TO_TICKS(30000));
    armor::github_update::remember_running();
  }
  vTaskDelete(nullptr);
}
}  // namespace

extern "C" void app_main() {
  armor::logbuf::start();
  armor::memory::install_tls_allocator();   // TLS memory: the external RAM, and the internal one where a board has none
  armor::memory::start_monitor();           // the log says the state of the memory every minute
  armor::store::init();
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  const armor::config::Settings settings = armor::store::settings();
  const bool setup = armor::store::users_empty();
  armor::image_board::keep();   // the mark of the board this image was built for (what an upload of a firmware is checked against) stays in the image
  ESP_LOGI(kTag, "A.R.M.O.R. solar node %s, firmware %s, MAC tail %s%s", settings.node_id.c_str(), esp_app_get_description()->version, armor::store::mac_tail().c_str(), setup ? ", NOT SET UP YET" : "");
  if (armor::store::settings_are_stored()) {
    const armor::config::Problems problems = armor::config::validate(settings);
    for (const armor::config::Problem& problem : problems) ESP_LOGE(kTag, "settings problem: %s (%s)", problem.path.c_str(), problem.code.c_str());
  }

  // What the server can order (armor/control/<node>/...: restart, pause, standby, identify, diagnostics, maintenance; two steps with a one-time token the node gives, never a factory reset).
  // A node that was put in standby boots straight into it, so this comes BEFORE the work starts. It listens from the broker's first connection, so it is set up before the link starts.
  if (!setup && settings.mqtt.enabled) {
    armor::node_control::Options control;
    control.node_id = settings.node_id;
    control.publish = [](const std::string& topic, const std::string& payload) { armor::mqtt_link::publish(topic, payload); };
    control.publish_retained = [](const std::string& topic, const std::string& payload) { armor::mqtt_link::publish_retained(topic, payload); };
    control.busy = []() { return armor::maintenance::busy() ? armor::control::Busy::kBattery : armor::control::Busy::kNone; };   // a battery operation is not cut in the middle
    // The orders to the node itself need the signature of the server once the node has a key (security.control_require_sig, on by default); the nonces of the last ones are kept for the replay check.
    control.authorize = [require = armor::config::control_signature_required(settings), key = settings.battery.command_key](const std::string& payload, std::string& plain) {
      static armor::command_sig::NonceCache nonces;
      const std::int64_t wall = armor::mqtt_link::clock_is_set() ? static_cast<std::int64_t>(armor::mqtt_link::wall_clock_ms()) : 0;
      return armor::command_sig::control_authorized(require, key, payload, nonces, wall, plain);
    };
    armor::node_control::start(control);
  }
  // The ports run first: on the bench their statistics are the first thing to look at, with or without a network. A node in setup reads nothing yet.
  // The readings of the ports go to the broker link one at a time, the newest of each device (settings "publish"); every other message goes straight to it.
  if (!setup) armor::solar_out::start(settings.publish);
  if (!setup) armor::manager::start(settings, [](const std::string& topic, const std::string& payload) { armor::solar_out::publish(topic, payload); });
  // A battery that talks only CAN (off unless the settings turn it on).
  if (!setup) armor::canbus::start(settings.can, settings.node_id, [](const std::string& topic, const std::string& payload) { armor::solar_out::publish(topic, payload); });

  const armor::netplan::Plan plan = armor::netplan::plan_network(settings, setup, armor::store::setup_code(), armor::store::mac_tail(), armor::store::mac_sum());
  // The weak-signal watch (wifi_watch, off by default) never cuts an operation on a battery, a firmware being written or a long upload to the panel.
  armor::network::set_roam_hold([] { return armor::maintenance::busy() || armor::github_update::writing() || armor::web::long_request_running(); });
  const bool network_ok = armor::network::start(settings, plan);
  if (network_ok && !plan.ap.enabled) {
    // Without an address after 90 s (no cable, no Wi-Fi it can join) the node would be unreachable: it opens the set-up access point again.
    armor::network::arm_rescue(armor::netplan::plan_network(settings, true, armor::store::setup_code(), armor::store::mac_tail(), armor::store::mac_sum()), 90);
  }
  if (!network_ok) ESP_LOGE(kTag, "the network could not be started: the node stays local");
  // A fixed address that is wrong: after a while with no answer from the gateway the set-up network opens beside it, and closes when the gateway is back (system.gateway_rescue).
  if (network_ok) {
    const armor::netplan::Plan rescue_plan = armor::netplan::plan_network(settings, true, armor::store::setup_code(), armor::store::mac_tail(), armor::store::mac_sum());
    armor::gatewayrescue::Config rescue;
    rescue.enabled = settings.gateway_rescue;
    rescue.setup = setup;
    rescue.dhcp = settings.ip.dhcp;
    rescue.own_access_point = plan.ap.enabled;
    rescue.station = plan.station;
    rescue.wired = plan.wired;
    rescue.after_s = settings.gateway_rescue_after_s;
    rescue.ap.ssid = rescue_plan.ap.ssid;
    rescue.ap.password = rescue_plan.ap.password;
    rescue.ap.country = rescue_plan.ap.country;
    rescue.ap.channel = rescue_plan.ap.channel;
    rescue.ap.max_clients = rescue_plan.ap.max_clients;
    rescue.ap.tx_power_dbm = rescue_plan.ap.tx_power_dbm;
    rescue.has_ip = [] { return armor::network::status().has_ip; };
    rescue.other_access_point = [] { return armor::network::status().ap_active; };
    rescue.broker_connected = [] { return armor::mqtt_link::connected(); };
    rescue.upload_running = [] { return armor::web::long_request_running(); };
    armor::gatewayrescue::start(rescue);
  }
  armor::clocksync::start(settings);
  // With the native USB as a host (usb_host, off by default) that socket is no console, so Improv is not listened for.
  if (setup || !settings.usb.enabled || armor::board::kHasEthernet) armor::improv_serial::start();   // Improv Wi-Fi over the USB cable (ESP Web Tools)
  const bool panel_ok = network_ok && armor::web::start(settings);
  // system.web_recovery (off by default): restart when the panel stays silent; it also says here why a restart of its kind was made.
  armor::webrecovery::start(panel_ok && !setup && settings.web_recovery, settings.web_recovery_after_s);
  if (!setup) armor::maintenance::start(settings);   // subscribes before the broker link starts
  if (!setup) armor::batteryhistory::start(settings);   // the history a battery keeps itself, only when the server asks (subscribes before the broker link starts)
  if (!setup) armor::service_mode::start(settings);    // the battery service mode (off by default); before the ports and the broker link start
  if (!setup) armor::port_settings::start(settings);   // the settings of a battery port the server may change (off by default); subscribes before the broker link starts
  armor::mqtt_link::start(settings);
  // The health report every node says about itself (uptime, why it restarted, memory, link, broker reconnects, the last error): armor/health/<node>, see ARMOR-COMMON node_health.schema.json.
  if (!setup && settings.mqtt.enabled) {
    armor::node_health::Options health;
    health.node_id = settings.node_id;
    health.family = "solar";
    health.publish = [](const std::string& topic, const std::string& payload) { armor::mqtt_link::publish(topic, payload); };
    health.connected = []() { return armor::mqtt_link::connected(); };
    armor::node_health::start(health);
  }

  // A periodic, unconditional restart the panel can turn on (0: never) - a board left running for weeks without anyone touching it.
  if (settings.auto_restart_hours > 0) armor::web::restart_after(static_cast<unsigned>(settings.auto_restart_hours) * 3600u * 1000u);

  if (setup) xTaskCreate(setup_reminder_task, "setup-hint", 3072, nullptr, 2, nullptr);
  bool button_is_a_pin = false;
  for (const armor::config::PortConfig& port : settings.ports) if (port.enabled && (port.rx == 0 || port.tx == 0 || port.de == 0)) button_is_a_pin = true;
#if CONFIG_ARMOR_BOOT_FACTORY_RESET
  if (!button_is_a_pin) xTaskCreate(boot_button_task, "boot-button", 3072, nullptr, 2, nullptr);
#endif
  xTaskCreate(confirm_firmware_task, "confirm", 4096, panel_ok ? reinterpret_cast<void*>(1) : nullptr, 2, nullptr);
  // Bluetooth goes last: its controller takes a large share of the internal memory, and every task above (the broker link, the health report, the confirmation of a new image) must already exist.
  armor::ble_provision::start(settings, setup);   // only when the settings say so: Bluetooth stays unused otherwise
}
