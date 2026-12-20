// ARMOR-NODE-SOLAR - see store_client.hpp.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include "store_client.hpp"

#include <mutex>

extern "C" {
#include "esp_app_desc.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
}
#include "core/release_assets.hpp"
#include "psram_mem.hpp"

namespace armor::store_client {
namespace {
constexpr const char* kTag = "store_client";

std::mutex g_lock;
store_check::Notice g_notice;     // what the last question found: RAM only
bool g_asking = false;
store_check::Setup g_setup;       // what the running question uses; the token stays in here and is never logged
std::string g_ca_pem, g_kind, g_board, g_node_id, g_version, g_fallback_token;
TaskHandle_t g_worker = nullptr;
bool g_worker_tried = false;

// One GET of the check address. `status` is the HTTP status (0 when the connection failed); `body` is what came, up to one byte past the longest answer the store gives.
bool get_once(const std::string& url, const std::string& token_header, const std::string& ca_pem, int& status, std::string& body) {
  status = 0;
  body.clear();
  esp_http_client_config_t config{};
  config.url = url.c_str();
  config.cert_pem = ca_pem.c_str();            // the installation's own authority and nothing else: no bundle of public authorities
  config.timeout_ms = 10000;
  config.buffer_size = 1024;
  config.buffer_size_tx = 1024;
  config.disable_auto_redirect = true;          // the token is never sent anywhere the address did not name
  esp_http_client_handle_t client = esp_http_client_init(&config);
  if (client == nullptr) return false;
  esp_http_client_set_header(client, "Authorization", token_header.c_str());
  esp_http_client_set_header(client, "Accept", "application/json");
  esp_http_client_set_header(client, "User-Agent", "ARMOR-NODE-SOLAR");
  bool ok = false;
  if (esp_http_client_open(client, 0) == ESP_OK) {
    esp_http_client_fetch_headers(client);
    status = esp_http_client_get_status_code(client);
    ok = true;
    char chunk[256];
    for (;;) {
      const int n = esp_http_client_read(client, chunk, sizeof chunk);
      if (n < 0) { ok = false; break; }
      if (n == 0) break;
      body.append(chunk, static_cast<std::size_t>(n));
      if (body.size() > store_check::kMaxAnswer) break;   // longer than the store's answer: it is not read any further (and parse_answer refuses it)
    }
  }
  esp_http_client_close(client);
  esp_http_client_cleanup(client);
  return ok;
}

void finish(const store_check::Notice& found) {
  std::lock_guard<std::mutex> guard(g_lock);
  g_notice = found;
  g_asking = false;
  g_setup = store_check::Setup{};              // the token is not kept in RAM longer than the question
  g_fallback_token.clear();
}

void run_question() {
  store_check::Setup setup;
  std::string ca_pem, kind, board, node_id, version, fallback;
  {
    std::lock_guard<std::mutex> guard(g_lock);
    setup = g_setup; ca_pem = g_ca_pem; kind = g_kind; board = g_board; node_id = g_node_id; version = g_version; fallback = g_fallback_token;
  }
  store_check::Notice result;
  const std::string path = store_check::request_path(kind, board, version, node_id);
  const std::string base = store_check::base_url(setup.url);
  const std::string header = store_check::bearer_header(store_check::token_to_use(setup, fallback));
  if (path.empty() || base.empty() || header.empty()) { result.failed("no_token"); finish(result); return; }
  int status = 0;
  std::string body;
  bool reached = get_once(base + path, header, ca_pem, status, body);
  if (!reached) { vTaskDelay(pdMS_TO_TICKS(1500)); reached = get_once(base + path, header, ca_pem, status, body); }   // a handshake that found no memory for a moment is not a lost server
  if (!reached) { ESP_LOGW(kTag, "the store of firmware packages could not be reached"); result.failed(store_check::failure_for_status(0)); finish(result); return; }
  if (status != 200) { ESP_LOGW(kTag, "the store of firmware packages answered %d", status); result.failed(store_check::failure_for_status(status)); finish(result); return; }
  store_check::Answer answer;
  if (!store_check::parse_answer(body, kind, board, answer)) { ESP_LOGW(kTag, "the answer of the store of firmware packages is not the one expected"); result.failed("bad_answer"); finish(result); return; }
  result.answered(version, answer);
  ESP_LOGI(kTag, "the store of firmware packages says: %s", store_check::state_name(result.state()));
  finish(result);
}

void worker(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    run_question();
  }
}

void task_once(void*) {
  run_question();
  vTaskDelete(nullptr);
}
}  // namespace

Started ask(const store_check::Setup& setup, const std::string& ca_pem, const std::string& fallback_token, const char* board_id, const std::string& node_id) {
  const store_check::Ready ready = store_check::readiness(setup, ca_pem, fallback_token);
  const std::string kind = store_check::kind_of_prefix(release::kAssetPrefix);
  const std::string version = esp_app_get_description()->version;
  const std::string board = board_id != nullptr ? board_id : "";
  // A request that cannot be built (a part that is not of the shape the store reads) is never sent.
  const bool buildable = !store_check::request_path(kind, board, version, node_id).empty();
  {
    std::lock_guard<std::mutex> guard(g_lock);
    if (g_asking) return Started::kBusy;
    if (ready != store_check::Ready::kReady) { g_notice.not_ready(ready); return Started::kNotReady; }
    if (!buildable) { g_notice.failed("bad_request"); return Started::kNotReady; }
    g_asking = true;
    g_setup = setup; g_ca_pem = ca_pem; g_kind = kind; g_board = board; g_node_id = node_id; g_version = version; g_fallback_token = fallback_token;
  }
  if (!g_worker_tried) {   // only the one caller that got g_asking above gets here at a time
    g_worker_tried = true;
    memory::start_task(worker, "store-check", 12288, nullptr, 4, &g_worker, false);
  }
  if (g_worker != nullptr) {
    xTaskNotifyGive(g_worker);
  } else if (xTaskCreate(task_once, "store-check", 12288, nullptr, 4, nullptr) != pdPASS) {
    store_check::Notice failed;
    failed.failed("no_task");
    finish(failed);
  }
  return Started::kStarted;
}

std::string notice_json() {
  std::lock_guard<std::mutex> guard(g_lock);
  return std::string("{\"asking\":") + (g_asking ? "true" : "false") + "," + g_notice.to_json().substr(1);
}

}  // namespace armor::store_client
