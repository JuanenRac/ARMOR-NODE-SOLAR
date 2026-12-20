// ARMOR-NODE-SOLAR - the task that hands the readings of the ports to the broker link one at a time (see core/publish_pacer.hpp for the rules, tested on a computer).
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// Why: a battery port with many modules makes a message of 10 to 25 KB. Handed to the link all together, on a network with a lot of jitter, one of them can keep the client busy for
// seconds and the others pile up behind it in memory. Here only the newest reading of each device waits, and the next one goes when the link has dealt with the last.
#include "solar_pacer.hpp"

#include <atomic>
#include <cstdint>
#include <mutex>
extern "C" {
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
}
#include "mqtt_link.hpp"
#include "psram_mem.hpp"
#include "psram_new.hpp"

namespace armor::solar_out {
namespace {
constexpr char kTag[] = "armor-pace";
constexpr int kTickMs = 50;
constexpr std::int64_t kReportEveryMs = 60000;

std::mutex g_lock;
pacer::Pacer* g_pacer = nullptr;   // made once in start(), never freed
std::atomic<bool> g_on{false};

std::uint64_t now_ms() { return static_cast<std::uint64_t>(esp_timer_get_time() / 1000); }

void pacer_task(void*) {
  memory::keep_data_in_psram();   // the readings that wait are big and only the CPU touches them
  std::uint32_t told_replaced = 0, told_dropped = 0, told_given_up = 0;
  std::int64_t last_report_ms = 0;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(kTickMs));
    std::string topic, payload;
    bool got = false;
    {
      std::lock_guard<std::mutex> guard(g_lock);
      const mqtt_link::Status link = mqtt_link::status();
      got = g_pacer->take(now_ms(), link.connected, static_cast<std::uint64_t>(link.published) + link.dropped, topic, payload);
    }
    if (got) mqtt_link::publish(topic, payload);
    const std::int64_t now = esp_timer_get_time() / 1000;
    if (now - last_report_ms < kReportEveryMs) continue;
    last_report_ms = now;
    std::uint32_t replaced = 0, dropped = 0, given_up = 0;
    std::uint64_t longest = 0;
    {
      std::lock_guard<std::mutex> guard(g_lock);
      replaced = g_pacer->replaced();
      dropped = g_pacer->dropped();
      given_up = g_pacer->given_up();
      longest = g_pacer->longest_ms();
    }
    if (replaced != told_replaced || dropped != told_dropped || given_up != told_given_up) {
      ESP_LOGW(kTag, "the link to the broker is slow: %u readings were replaced by newer ones, %u dropped, %u not waited for (the slowest message took %u ms)", static_cast<unsigned>(replaced - told_replaced),
               static_cast<unsigned>(dropped - told_dropped), static_cast<unsigned>(given_up - told_given_up), static_cast<unsigned>(longest));
      told_replaced = replaced;
      told_dropped = dropped;
      told_given_up = given_up;
    }
  }
}
}  // namespace

void start(const pacer::Settings& settings) {
  if (!settings.enabled || g_pacer != nullptr) return;
  g_pacer = new pacer::Pacer(settings);
  if (!memory::start_task(pacer_task, "mqtt-pace", 4096, nullptr, 3)) {   // no flash, so its stack may be in the external RAM
    ESP_LOGE(kTag, "the task that paces the readings could not be made: they go to the broker link as they come");
    return;
  }
  g_on = true;
}

void publish(const std::string& topic, const std::string& payload) {
  if (!g_on || !pacer::is_reading(topic) || !mqtt_link::status().enabled) {   // no broker set up: the link drops it at once, there is nothing to hold
    mqtt_link::publish(topic, payload);
    return;
  }
  std::lock_guard<std::mutex> guard(g_lock);
  g_pacer->offer(topic, payload);
}

}  // namespace armor::solar_out
