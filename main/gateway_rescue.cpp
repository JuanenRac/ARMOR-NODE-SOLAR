// ARMOR-NODE-SOLAR - opens the rescue Wi-Fi network of a node whose fixed address leaves it with no gateway. The rules are core/gateway_rescue.hpp's, tested on a computer.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
//
// network.cpp owns the network the settings ask for; this file only adds an access point beside it for as long as the gateway is silent, and takes it away again. A node on the Wi-Fi keeps its
// station (the access point follows its channel, and while the router is off the station's searches can make the rescue network pause for a moment). Nothing here has run on a board.
#include "gateway_rescue.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>

extern "C" {
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_net_stack.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/etharp.h"
#include "lwip/netif.h"
#include "ping/ping_sock.h"
}

#include "core/gateway_rescue.hpp"
#include "core/link_watch.hpp"
#include "mqtt_link.hpp"
#include "network.hpp"
#include "web_recovery.hpp"

namespace armor::gatewayrescue {
namespace {
constexpr char kTag[] = "armor-gw";

netplan::AccessPointPlan g_ap;   // written before the task starts, read only afterwards
bool g_wired = false;
int g_after_s = kDefaultAfterS;
std::atomic<bool> g_open{false};
std::atomic<std::uint32_t> g_node_address{0};   // host order
std::atomic<std::uint32_t> g_node_netmask{0xFFFFFF00u};
bool g_started_driver = false;                  // Wi-Fi was started by this file (a node on the cable has none of its own)
wifi_mode_t g_mode_before = WIFI_MODE_NULL;

std::uint64_t now_ms() { return static_cast<std::uint64_t>(esp_timer_get_time()) / 1000ULL; }

struct PingRound {
  SemaphoreHandle_t done;
  uint32_t replies;
};

void on_ping_end(esp_ping_handle_t handle, void* argument) {
  auto* round = static_cast<PingRound*>(argument);
  esp_ping_get_profile(handle, ESP_PING_PROF_REPLY, &round->replies, sizeof(round->replies));
  xSemaphoreGive(round->done);
}

// True when at least one of three pings to the gateway got an answer (and when the ping could not be made at all: nothing is done on a guess).
bool ping_answers(const esp_ip4_addr_t& gateway) {
  PingRound round{xSemaphoreCreateBinary(), 0};
  if (round.done == nullptr) return true;   // no memory to try: do not act on a guess
  esp_ping_config_t config = ESP_PING_DEFAULT_CONFIG();
  config.target_addr.type = IPADDR_TYPE_V4;
  config.target_addr.u_addr.ip4.addr = gateway.addr;
  config.count = 3;
  config.interval_ms = 400;
  config.timeout_ms = 1200;
  const esp_ping_callbacks_t callbacks = {.cb_args = &round, .on_ping_success = nullptr, .on_ping_timeout = nullptr, .on_ping_end = &on_ping_end};
  esp_ping_handle_t session = nullptr;
  bool answered = true;
  if (esp_ping_new_session(&config, &callbacks, &session) == ESP_OK) {
    esp_ping_start(session);
    if (xSemaphoreTake(round.done, pdMS_TO_TICKS(8000)) == pdTRUE) answered = linkwatch::round_answered(round.replies, config.count);
    esp_ping_delete_session(session);
  }
  vSemaphoreDelete(round.done);
  return answered;
}

struct ArpAsk {
  esp_netif_t* netif;
  ip4_addr_t address;
  bool known;
};

// Runs in the task of the network stack: is the gateway in the address table, and ask for it again so that the table stays true.
esp_err_t arp_look(void* argument) {
  auto* ask = static_cast<ArpAsk*>(argument);
  auto* stack = static_cast<struct netif*>(esp_netif_get_netif_impl(ask->netif));
  if (stack == nullptr) return ESP_FAIL;
  struct eth_addr* hardware = nullptr;
  const ip4_addr_t* found = nullptr;
  ask->known = etharp_find_addr(stack, &ask->address, &hardware, &found) >= 0;
  etharp_request(stack, &ask->address);
  return ESP_OK;
}

// One round: does anything answer the node on its own network?
bool round_answered_now() {
  const network::Status link = network::status();
  esp_netif_t* netif = esp_netif_get_handle_from_ifkey(g_wired ? "ETH_DEF" : "WIFI_STA_DEF");
  esp_netif_ip_info_t info{};
  if (netif == nullptr || esp_netif_get_ip_info(netif, &info) != ESP_OK) return false;
  g_node_address = esp_netif_htonl(info.ip.addr);   // the swap is its own inverse: this gives host order
  g_node_netmask = esp_netif_htonl(info.netmask.addr);
  if (!link.has_ip || info.gw.addr == 0) return false;   // no cable, or not joined to the Wi-Fi
  if (mqtt_link::connected()) return true;
  const bool ping = ping_tells(g_open, esp_netif_htonl(info.gw.addr)) && ping_answers(info.gw);
  ArpAsk ask{netif, {}, false};
  ask.address.addr = info.gw.addr;
  const bool arp = esp_netif_tcpip_exec(arp_look, &ask) == ESP_OK && ask.known;
  return answered(ping, arp, false);
}

bool configure_access_point() {
  wifi_config_t config{};
  const std::size_t name_length = std::min(g_ap.ssid.size(), sizeof config.ap.ssid);
  std::memcpy(config.ap.ssid, g_ap.ssid.data(), name_length);
  config.ap.ssid_len = static_cast<std::uint8_t>(name_length);
  std::strncpy(reinterpret_cast<char*>(config.ap.password), g_ap.password.c_str(), sizeof config.ap.password - 1);
  config.ap.channel = static_cast<std::uint8_t>(g_ap.channel);
  config.ap.authmode = WIFI_AUTH_WPA2_PSK;
  config.ap.max_connection = static_cast<std::uint8_t>(g_ap.max_clients);
  config.ap.beacon_interval = 100;
  return esp_wifi_set_config(WIFI_IF_AP, &config) == ESP_OK;
}

bool open_access_point() {
  if (g_ap.password.size() < kMinPassword) return false;   // never an open network
  if (esp_netif_get_handle_from_ifkey("WIFI_AP_DEF") == nullptr && esp_netif_create_default_wifi_ap() == nullptr) return false;
  wifi_mode_t mode = WIFI_MODE_NULL;
  if (esp_wifi_get_mode(&mode) == ESP_ERR_WIFI_NOT_INIT) {
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&init) != ESP_OK) return false;
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_country_code(g_ap.country.c_str(), true);
    g_started_driver = true;
    mode = WIFI_MODE_NULL;
  }
  g_mode_before = mode;
  const bool station = mode == WIFI_MODE_STA || mode == WIFI_MODE_APSTA;
  if (esp_wifi_set_mode(station ? WIFI_MODE_APSTA : WIFI_MODE_AP) != ESP_OK) return false;
  if (!configure_access_point()) {
    esp_wifi_set_mode(g_mode_before);
    return false;
  }
  if (g_started_driver) {
    if (esp_wifi_start() != ESP_OK) return false;
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_wifi_set_max_tx_power(static_cast<std::int8_t>(g_ap.tx_power_dbm * 4));
  }
  return true;
}

void close_access_point() {
  if (g_started_driver) esp_wifi_stop();
  else esp_wifi_set_mode(g_mode_before);
}

void rescue_task(void*) {
  Watch watch(g_after_s);
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(kProbeEveryMs));
    const bool answered = round_answered_now();
    const network::Status link = network::status();
    switch (watch.look(now_ms(), answered, link.ap_active, web::long_request_running())) {
      case Action::kNone: break;
      case Action::kOpen:
        if (open_access_point()) {
          g_open = true;
          ESP_LOGW(kTag, "fixed address and no answer from the gateway for %d s: opening \"%s\" (password: the one of the set-up network) to correct the address; nothing is erased", g_after_s, g_ap.ssid.c_str());
        } else {
          ESP_LOGE(kTag, "the rescue network could not be opened: trying again");
          watch.open_failed();
        }
        break;
      case Action::kClose:
        g_open = false;
        close_access_point();
        ESP_LOGW(kTag, "the gateway answers again: the rescue network is closed");
        break;
    }
  }
}

}  // namespace

void start(const config::Settings& settings, const netplan::Plan& running, const netplan::Plan& rescue, bool setup) {
  if (!applies(settings.gateway_rescue, setup, settings.ip.dhcp, running.ap.enabled, running.station, running.wired)) return;
  g_ap = rescue.ap;
  g_wired = running.wired;
  g_after_s = settings.gateway_rescue_after_s;
  // The Wi-Fi driver may read the flash: the stack stays in the internal memory.
  if (xTaskCreate(rescue_task, "gw-rescue", 6144, nullptr, 2, nullptr) != pdPASS) ESP_LOGE(kTag, "the watch of the gateway could not be started");
}

bool is_open() { return g_open; }

std::string ssid() { return g_open ? g_ap.ssid : std::string(); }

bool admits_source(std::uint32_t source) { return admits(g_open, source, g_node_address, g_node_netmask); }

}  // namespace armor::gatewayrescue
