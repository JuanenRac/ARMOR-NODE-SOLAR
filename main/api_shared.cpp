// ARMOR-NODE-SOLAR - what the panel does over HTTP: the status, the ports, the readings, the settings and the search for Wi-Fi networks.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include "api_shared.hpp"

#include <memory>
#include <mutex>
#include <new>
#include <cmath>
#include <cstring>
extern "C" {
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_flash_encrypt.h"
#include "esp_secure_boot.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_image_format.h"
#include "esp_partition.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
}
#include "chip_temp.hpp"
#include "battery_history.hpp"
#include "battery_maintenance.hpp"
#include "clock_sync.hpp"
#include "github_update.hpp"
#include "store_client.hpp"
#include "core/board_s3.hpp"
#include "core/json.hpp"
#include "mqtt_link.hpp"
#include "gateway_rescue.hpp"
#include "network.hpp"
#include "psram_mem.hpp"
#include "psram_new.hpp"
#include "task_health.hpp"
#include "node_store.hpp"
#include "solar_manager.hpp"
#include "web_recovery.hpp"
#include "web_server.hpp"

namespace armor::api {
namespace {
// A whole Settings is more than a kilobyte: the task of the panel keeps its copies on the heap, never on its stack (it overflowed once).
std::unique_ptr<config::Settings> settings_copy() { return std::unique_ptr<config::Settings>(new config::Settings(store::settings())); }
}  // namespace

std::string version_text() { return esp_app_get_description()->version; }

// What is hard to change once a board is in a wall: the chip itself, how much flash and PSRAM it has, and the bootloader's own IDF
// version (not the running app's, which "version" already says) - a mismatch here usually means the wrong board file was built.
void write_hardware(json::Writer& w) {
  esp_chip_info_t chip{};
  esp_chip_info(&chip);
  const char* model = chip.model == CHIP_ESP32S3 ? "esp32-s3" : chip.model == CHIP_ESP32 ? "esp32" : chip.model == CHIP_ESP32C3 ? "esp32-c3" : "?";
  std::uint32_t flash_bytes = 0;
  esp_flash_get_size(nullptr, &flash_bytes);
  esp_bootloader_desc_t bootloader{};
  const bool bootloader_known = esp_ota_get_bootloader_description(nullptr, &bootloader) == ESP_OK && bootloader.magic_byte == ESP_BOOTLOADER_DESC_MAGIC_BYTE;
  w.key("hardware").begin_object().field("chip", model).field("chip_revision", chip.revision).field("cores", static_cast<int>(chip.cores))
      .field("flash_mb", static_cast<int>(flash_bytes / (1024 * 1024))).field("psram_mb", static_cast<int>(heap_caps_get_total_size(MALLOC_CAP_SPIRAM) / (1024 * 1024)))
      .field("cpu_mhz", CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ).field("wifi", (chip.features & CHIP_FEATURE_WIFI_BGN) != 0).field("ble", (chip.features & CHIP_FEATURE_BLE) != 0)
      .field("secure_boot", esp_secure_boot_enabled()).field("flash_encryption", esp_flash_encryption_enabled())
      .field("app_idf", esp_app_get_description()->idf_ver);
  if (bootloader_known) w.field("bootloader_idf", bootloader.idf_ver); else w.field("bootloader_idf", "?");
#if CONFIG_ESP_BROWNOUT_DET
  w.field("brownout_level", CONFIG_ESP_BROWNOUT_DET_LVL);
#endif
  w.end_object();
}

const char* reset_reason_text() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power_on";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_DEEPSLEEP: return "deep_sleep";
    default: return "other";
  }
}

void write_network(json::Writer& w) {
  const network::Status n = network::status();
  w.key("network").begin_object().field("board", n.board).field("ethernet_available", n.ethernet_available).field("ethernet_ok", n.ethernet_ok)
      .field("layout", n.layout).field("link_up", n.link_up).field("has_ip", n.has_ip).field("ip", n.ip).field("netmask", n.netmask).field("gateway", n.gateway)
      .field("dns", n.dns).field("mac", n.mac).field("ap_active", n.ap_active).field("ap_setup", n.ap_setup).field("ap_ssid", n.ap_ssid).field("ap_channel", n.ap_channel)
      .field("ap_clients", n.ap_clients).field("sta_connected", n.sta_connected).field("sta_ssid", n.sta_ssid).field("sta_error", n.sta_error).field("sta_rssi", n.sta_rssi)
      .field("sta_bssid", n.sta_bssid).field("sta_channel", n.sta_channel).field("sta_roams", static_cast<long long>(n.sta_roams)).field("sta_last_reason", n.sta_last_reason)
      .field("sta_rssi_joined", n.sta_rssi_joined).field("sta_connected_s", static_cast<long long>(n.sta_connected_s)).field("sta_bandwidth_mhz", n.sta_bandwidth_mhz).field("radio_mode", n.radio_mode).field("radio_tx_dbm", n.radio_tx_dbm)
      .field("sta_radio_restarts", static_cast<long long>(n.sta_radio_restarts)).field("sta_weak_action", n.sta_weak_action).field("sta_weak_before_dbm", n.sta_weak_before_dbm).field("sta_weak_after_dbm", n.sta_weak_after_dbm)
      .field("gateway_rescue", gatewayrescue::is_open()).field("gateway_rescue_ssid", gatewayrescue::ssid()).end_object();
}

void write_port(json::Writer& w, std::size_t index) {
  const manager::PortStatus s = manager::status(index);
  w.begin_object().field("port", s.number).field("enabled", s.enabled).field("soft", s.soft).field("kind", s.kind).field("name", s.name).field("baud", s.baud).field("rx", s.rx).field("tx", s.tx)
      .field("de", s.de).field("poll_s", s.poll_s).field("state", s.state).field("error", s.error).field("bytes_rx", static_cast<long long>(s.bytes_rx)).field("bytes_tx", static_cast<long long>(s.bytes_tx))
      .field("replies_ok", static_cast<long long>(s.replies_ok)).field("replies_bad", static_cast<long long>(s.replies_bad)).field("timeouts", static_cast<long long>(s.timeouts))
      .field("readings", static_cast<long long>(s.readings)).field("overruns", static_cast<long long>(s.overruns)).field("framing_errors", static_cast<long long>(s.framing_errors))
      .field("invert", s.invert);
  if (s.usb) w.field("usb", true);
  if (s.group >= 0) w.field("group", std::string(1, static_cast<char>('A' + s.group))).field("channel", s.channel + 1);
  if (!s.detail.empty()) w.field("detail", s.detail);
  if (!s.cause.empty()) w.field("cause", s.cause).field("sample", s.sample);
  if (s.slave_module > 0) w.field("slave_module", s.slave_module);
  w.end_object();
}

// The date and time the node holds, in its own zone, and whether a time server has set it.
void write_clock(json::Writer& w, const config::Settings& settings) {
  const clocksync::Info c = clocksync::info();
  w.key("time").begin_object().field("set", c.set).field("synced", c.synced).field("ntp", settings.time.ntp_enabled).field("epoch", static_cast<long long>(c.epoch))
      .field("local", c.local).field("utc_offset_min", c.utc_offset_min).field("zone", c.zone).end_object();
}

// How much of the flash each partition takes, and what the two firmware slots hold. The length of an image needs reading and hashing it
// (about a tenth of a second), so each slot is measured once: a slot only changes with an update, and an update restarts the node.
struct SlotLength { bool known = false; std::uint32_t used = 0; };
std::uint32_t slot_used_bytes(const esp_partition_t* partition, SlotLength& cache) {
  if (!cache.known) {
    const esp_partition_pos_t position{partition->address, partition->size};
    esp_image_metadata_t metadata{};
    cache.used = esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &position, &metadata) == ESP_OK ? metadata.image_len : 0;
    cache.known = true;
  }
  return cache.used;
}

void write_flash(json::Writer& w) {
  static std::mutex cache_lock;   // the lengths are kept between calls and two requests (the panel's pages and the Bluetooth set-up) may come at once
  std::lock_guard<std::mutex> guard(cache_lock);
  // what each slot holds is measured once, and again whenever a slot was written (an update, or a copy of the other slot)
  static SlotLength lengths[2];
  static unsigned seen_generation = 0;
  if (seen_generation != github_update::slot_generation()) { lengths[0] = SlotLength{}; lengths[1] = SlotLength{}; seen_generation = github_update::slot_generation(); }
  std::uint32_t total = 0;
  esp_flash_get_size(nullptr, &total);
  const esp_partition_t* running = esp_ota_get_running_partition();
  const esp_partition_t* next_boot = esp_ota_get_boot_partition();
  std::uint64_t allocated = 0x9000;   // the bootloader and the partition table come before the first partition
  w.key("flash").begin_object().field("total", static_cast<long long>(total)).key("partitions").begin_array();
  for (esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr); it != nullptr; it = esp_partition_next(it)) {
    const esp_partition_t* partition = esp_partition_get(it);
    allocated += partition->size;
    w.begin_object().field("label", partition->label).field("size", static_cast<long long>(partition->size));
    if (partition->type == ESP_PARTITION_TYPE_APP) {
      const int slot = partition->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1 ? 1 : 0;
      esp_app_desc_t description{};
      const bool holds_firmware = esp_ota_get_partition_description(partition, &description) == ESP_OK;
      w.field("app", true).field("used", static_cast<long long>(holds_firmware ? slot_used_bytes(partition, lengths[slot]) : 0))
          .field("version", holds_firmware ? description.version : "").field("running", partition == running).field("next_boot", partition == next_boot);
    }
    w.end_object();
  }
  w.end_array().field("allocated", static_cast<long long>(allocated)).end_object();
}

std::string status_json() {
  const memory::ExternalScope in_psram;
  const std::unique_ptr<config::Settings> s_held = settings_copy();
  const config::Settings& s = *s_held;
  const mqtt_link::Status m = mqtt_link::status();
  const esp_partition_t* running = esp_ota_get_running_partition();
  const membudget::Snapshot mem = memory::snapshot();   // heap_free below counts the external RAM too; these three are the internal memory on its own
  json::Writer w;
  w.begin_object().field("node_id", s.node_id).field("name", s.node_name).field("version", version_text()).field("uptime_s", static_cast<long long>(esp_timer_get_time() / 1000000LL))
      .field("reset_reason", reset_reason_text()).field("heap_free", static_cast<long long>(esp_get_free_heap_size())).field("heap_min", static_cast<long long>(esp_get_minimum_free_heap_size()))
      .field("psram_free", static_cast<long long>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)))
      .field("heap_internal_free", static_cast<long long>(mem.internal_free)).field("heap_internal_min", static_cast<long long>(mem.internal_min)).field("heap_internal_largest", static_cast<long long>(mem.internal_largest)).field("partition", running != nullptr ? running->label : "?");
  write_hardware(w);
  write_clock(w, s);
  write_flash(w);
  w.key("firmware_store").raw(store_client::notice_json());   // what the last question to the server's store of firmware packages found ("version X available"); RAM only, no token
  write_network(w);
  w.key("mqtt").begin_object().field("enabled", m.enabled).field("connected", m.connected).field("clock_set", m.clock_set).field("published", static_cast<long long>(m.published))
      .field("dropped", static_cast<long long>(m.dropped)).end_object();
  const float chip_celsius = chip::temperature_c();
  w.key("chip_temperature_c");
  if (std::isfinite(chip_celsius)) w.number(chip_celsius, 1); else w.null();
  const web::TlsStatus tls = web::tls_status();
  w.key("web").begin_object().field("mode", tls.mode).field("https", tls.running).field("cert_sha256", tls.fingerprint).end_object();
  const webrecovery::Last recovered = webrecovery::last();
  if (recovered.after_restart) w.key("web_recovery").begin_object().field("silent_for_s", static_cast<long long>(recovered.silent_for_s)).field("restarts_in_hour", static_cast<long long>(recovered.restarts_in_hour)).end_object();
  w.key("tasks").raw(taskhealth::json());
  taskhealth::warn_if_low();
  w.key("ports").begin_array();
  for (std::size_t i = 0; i < config::kSlotCount; ++i) write_port(w, i);
  w.end_array().end_object();
  return w.str();
}

std::string ports_json() {
  const memory::ExternalScope in_psram;
  json::Writer w;
  w.begin_object().key("ports").begin_array();
  for (std::size_t i = 0; i < config::kSlotCount; ++i) write_port(w, i);
  w.end_array().key("catalog").begin_array();
  for (int gpio = board::kFirstGpio; gpio <= board::kLastGpio; ++gpio) {
    const board::PinInfo info = board::pin_info(gpio);
    if (info.reason == board::Reserved::kNoSuchPin) continue;
    const char* use = info.use == board::PinUse::kFree ? "free" : info.use == board::PinUse::kCaution ? "caution" : "reserved";
    const char* reason = info.reason == board::Reserved::kFlash ? "flash" : info.reason == board::Reserved::kPsram ? "psram" : info.reason == board::Reserved::kUsb ? "usb" : info.reason == board::Reserved::kEthernet ? "ethernet" : info.reason == board::Reserved::kCamera ? "camera" : "";
    w.begin_object().field("gpio", gpio).field("use", use).field("reason", reason).field("note", info.note).field("on_header", info.on_header).end_object();
  }
  w.end_array().end_object();
  return w.str();
}


std::string config_get_json() {
  const std::unique_ptr<config::Settings> s_held = settings_copy();
  const config::Settings& s = *s_held;
  json::Writer w;
  w.begin_object().key("config").raw(config::to_json(s, false)).field("channel_auto", config::effective_channel(s.ap, store::mac_sum())).field("firmware", version_text()).end_object();
  return w.str();
}

std::string config_export_json(bool battery_secrets) {
  const std::unique_ptr<config::Settings> s_held = settings_copy();
  const config::Settings& s = *s_held;
  json::Writer w;
  w.begin_object().key("config").raw(config::to_json(s, true, battery_secrets)).field("firmware", version_text()).end_object();
  return w.str();
}

std::string problems_json(const config::Problems& problems) {
  json::Writer w;
  w.begin_array();
  for (const config::Problem& problem : problems) w.begin_object().field("path", problem.path).field("code", problem.code).end_object();
  w.end_array();
  return w.str();
}

namespace {
// What changed in a way that needs a restart: everything but the time zone (applied at once), the node's display name and the panel language.
bool needs_restart(const config::Settings& before, const config::Settings& after) {
  // The two copies are on the heap: this runs in the task of whoever saves (the web server, the Bluetooth worker, the serial set-up) and a Settings is about a kilobyte.
  const std::unique_ptr<config::Settings> a(new (std::nothrow) config::Settings(before)), b(new (std::nothrow) config::Settings(after));
  if (!a || !b) return true;
  a->node_name = b->node_name = "";
  a->language = b->language = "en";
  a->time.zone = b->time.zone = "";   // the zone is applied as soon as it is saved (clocksync::set_zone below)
  a->capture_enabled = b->capture_enabled = false;   // the capture of the exchanges is applied as soon as it is saved too
  a->capture_frames = b->capture_frames = framecap::kDefaultFrames;
  return config::to_json(*a, true) != config::to_json(*b, true);
}
}  // namespace

std::mutex& settings_lock() {
  static std::mutex lock;
  return lock;
}

PutResult put_config(std::string_view document, config::Problems& problems, bool& restart_required) {
  std::lock_guard<std::mutex> once(settings_lock());
  // On the heap: the web, Bluetooth and serial paths all end here, and a whole Settings is about a kilobyte of the (small) stack of whichever task is saving.
  const std::unique_ptr<config::Settings> before(new (std::nothrow) config::Settings(store::settings()));
  const std::unique_ptr<config::Settings> after(new (std::nothrow) config::Settings());
  if (!before || !after) return PutResult::kStorage;
  problems.clear();
  if (!config::load(document, *before, *after, problems)) return PutResult::kInvalid;
  if (!store::save_settings(*after)) return PutResult::kStorage;
  restart_required = needs_restart(*before, *after);
  if (before->time.zone != after->time.zone) clocksync::set_zone(after->time.zone);
  manager::set_capture(after->capture_enabled, after->capture_frames);
  maintenance::apply(*after);
  batteryhistory::apply(*after);
  return PutResult::kSaved;
}

bool wifi_scan_json(std::string& data, std::string& error) {
  std::vector<network::ScanEntry> found;
  if (!network::scan(found, error)) return false;
  json::Writer w;
  w.begin_object().key("networks").begin_array();
  for (const network::ScanEntry& entry : found) w.begin_object().field("ssid", entry.ssid).field("rssi", entry.rssi).field("channel", entry.channel).field("security", entry.security).end_object();
  w.end_array().end_object();
  data = w.str();
  return true;
}

}  // namespace armor::api
