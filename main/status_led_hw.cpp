// ARMOR-NODE-SOLAR - the status LED of the board: the task that sends the colour of core/status_led.hpp to a WS2812 through the RMT peripheral.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
// Nothing here has run on a board.
#include "status_led_hw.hpp"
#include "github_update.hpp"

#include <array>
#include <mutex>
extern "C" {
#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
}
#include "core/status_led.hpp"

namespace armor::statusled_hw {
namespace {
constexpr char kTag[] = "armor-status-led";
constexpr std::uint32_t kResolutionHz = 10 * 1000 * 1000;   // 0.1 us per tick
constexpr std::size_t kPorts = config::kSlotCount;

std::mutex g_lock;
statusled::Inputs g_in;
std::array<bool, kPorts> g_enabled{};
std::array<signed char, kPorts> g_last{};   // -1 no turn yet, 0 failed, 1 read well
bool g_running = false;
int g_brightness = statusled::kDefaultBrightness;
statusled::Purpose g_purpose = statusled::Purpose::kStatus;
rmt_channel_handle_t g_channel = nullptr;
rmt_encoder_handle_t g_encoder = nullptr;
std::uint64_t g_start_ms = 0;

std::uint64_t now_ms() { return static_cast<std::uint64_t>(esp_timer_get_time()) / 1000ULL; }

void refresh_counts() {   // g_lock held
  int ok = 0, failed = 0, enabled = 0;
  for (std::size_t i = 0; i < kPorts; ++i) {
    if (!g_enabled[i]) continue;
    ++enabled;
    if (g_last[i] == 1) ++ok; else if (g_last[i] == 0) ++failed;
  }
  g_in.ports_enabled = enabled;
  g_in.ports_ok = ok;
  g_in.ports_failed = failed;
}

void show(const statusled::Rgb& colour) {
  const auto bytes = statusled::ws2812_bytes(colour);
  rmt_transmit_config_t config{};
  config.loop_count = 0;
  if (rmt_transmit(g_channel, g_encoder, bytes.data(), bytes.size(), &config) == ESP_OK) rmt_tx_wait_all_done(g_channel, 20);
}

void led_task(void*) {
  statusled::Rgb shown{1, 1, 1};   // nothing shown yet: the first colour always goes out (even black)
  for (;;) {
    statusled::Inputs in;
    { std::lock_guard<std::mutex> guard(g_lock); in = g_in; }
    in.updating = github_update::writing();   // asked each time, so an install that fails or is given up cannot leave the LED violet
    in.started = now_ms() - g_start_ms > 20000;   // twenty seconds are enough for the first turns to have come in
    const statusled::Rgb colour = statusled::colour_at(statusled::state_for(in, g_purpose), now_ms(), g_brightness);
    if (!(colour == shown)) { show(colour); shown = colour; }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}
}  // namespace

bool start(const config::StatusLed& setting) {
  if (!setting.enabled || setting.pin < 0 || g_running) return false;
  rmt_tx_channel_config_t channel{};
  channel.gpio_num = static_cast<gpio_num_t>(setting.pin);
  channel.clk_src = RMT_CLK_SRC_DEFAULT;
  channel.resolution_hz = kResolutionHz;
  channel.mem_block_symbols = 64;
  channel.trans_queue_depth = 2;
  if (rmt_new_tx_channel(&channel, &g_channel) != ESP_OK) { ESP_LOGE(kTag, "the RMT channel for GPIO %d could not be set up", setting.pin); return false; }
  // WS2812 timing at 0.1 us per tick: a 0 is 0.3 us high and 0.9 us low, a 1 is 0.9 us high and 0.3 us low; the line is held low for the reset
  rmt_bytes_encoder_config_t encoder{};
  encoder.bit0.level0 = 1; encoder.bit0.duration0 = 3; encoder.bit0.level1 = 0; encoder.bit0.duration1 = 9;
  encoder.bit1.level0 = 1; encoder.bit1.duration0 = 9; encoder.bit1.level1 = 0; encoder.bit1.duration1 = 3;
  encoder.flags.msb_first = 1;
  if (rmt_new_bytes_encoder(&encoder, &g_encoder) != ESP_OK || rmt_enable(g_channel) != ESP_OK) { ESP_LOGE(kTag, "the status LED encoder could not be set up"); return false; }
  g_brightness = setting.brightness;
  g_purpose = statusled::purpose_of(setting.purpose);
  g_last.fill(-1);
  g_start_ms = now_ms();
  g_running = true;
  xTaskCreate(led_task, "status-led", 3072, nullptr, 2, nullptr);
  ESP_LOGI(kTag, "status LED on GPIO %d, brightness %d %%", setting.pin, setting.brightness);
  return true;
}

void network(bool has_ip) { if (!g_running) return; std::lock_guard<std::mutex> guard(g_lock); g_in.has_ip = has_ip; }
void port_result(std::size_t port, bool ok) {
  if (!g_running || port >= kPorts) return;
  std::lock_guard<std::mutex> guard(g_lock);
  g_last[port] = ok ? 1 : 0;
  refresh_counts();
}
void ports_enabled(const config::Settings& settings) {
  if (!g_running) return;
  std::lock_guard<std::mutex> guard(g_lock);
  for (std::size_t i = 0; i < kPorts; ++i) g_enabled[i] = settings.ports[i].enabled;
  refresh_counts();
}
void alert(bool on) { if (!g_running) return; std::lock_guard<std::mutex> guard(g_lock); g_in.alert = on; }

}  // namespace armor::statusled_hw
