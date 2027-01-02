// ARMOR-NODE-SOLAR - the node's web panel and its JSON API.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// One dispatcher serves /api/v1/*: it checks the session, reads a bounded body, calls the handler for the method and path and answers
// JSON. Errors are short codes ({"error":"invalid"}), never sentences: the panel translates them into the eight languages.
// The panel itself (index.html, app.js, style.css) is embedded compressed in the firmware, so an update of the firmware updates it too.
#include "web_server.hpp"
#include "core/restart_hold.hpp"
#include "web_recovery.hpp"
#include "node_diag.hpp"
#include "node_guard.hpp"

#include <memory>
#include <vector>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
extern "C" {
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_https_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "mbedtls/sha256.h"
#include "sdkconfig.h"
}
#include "core/admin_sources.hpp"
#include "core/auth.hpp"
#include "core/body_guard.hpp"
#include "core/board_s3.hpp"
#include "core/http_status.hpp"
#include "core/netplan.hpp"
#include "core/fw_trust.hpp"
#include "core/image_board.hpp"
#include "core/json.hpp"
#include "core/sensitive_lock.hpp"
#include "core/battery_panel.hpp"
#include "core/web_policy.hpp"
#include "entropy.hpp"
#include "gateway_rescue.hpp"
#include "github_update.hpp"
#include "store_client.hpp"
#include "log_buffer.hpp"
#include "mqtt_link.hpp"
#include "api_shared.hpp"
#include "battery_maintenance.hpp"
#include "core/battery_ops.hpp"
#include "can_link.hpp"
#include "core/equipment_backup.hpp"
#include "clock_sync.hpp"
#include "network.hpp"
#include "solar_manager.hpp"
#include "node_control.hpp"
#include "node_store.hpp"
#include "req_watch.hpp"
#include "core/slow_req.hpp"
#include "psram_mem.hpp"
#include "psram_new.hpp"
#include "tls_cert.hpp"

extern const std::uint8_t index_html_gz_start[] asm("_binary_index_html_gz_start");
extern const std::uint8_t index_html_gz_end[] asm("_binary_index_html_gz_end");
extern const std::uint8_t app_js_gz_start[] asm("_binary_app_js_gz_start");
extern const std::uint8_t app_js_gz_end[] asm("_binary_app_js_gz_end");
extern const std::uint8_t style_css_gz_start[] asm("_binary_style_css_gz_start");
extern const std::uint8_t readings_css_gz_start[] asm("_binary_readings_css_gz_start");
extern const std::uint8_t style_css_gz_end[] asm("_binary_style_css_gz_end");
extern const std::uint8_t readings_css_gz_end[] asm("_binary_readings_css_gz_end");
extern const std::uint8_t maintenance_js_gz_start[] asm("_binary_maintenance_js_gz_start");
extern const std::uint8_t maintenance_js_gz_end[] asm("_binary_maintenance_js_gz_end");

namespace armor::web {
namespace {
// A whole Settings is more than a kilobyte: the task of the panel keeps its copies on the heap, never on its stack (it overflowed once).
std::unique_ptr<config::Settings> settings_copy() { return std::unique_ptr<config::Settings>(new config::Settings(store::settings())); }
using api::status_json;
using api::version_text;
constexpr char kTag[] = "armor-web";
constexpr char kCookie[] = "armor_session";
// The page over HTTPS gets its own cookie name: a browser will not let a plain-HTTP page overwrite a "Secure" cookie of the same name,
// so with one shared name a login over HTTP after one over HTTPS looked as if it did nothing.
constexpr char kCookieTls[] = "armor_session_tls";
constexpr std::size_t kMaxBody = 12 * 1024;
constexpr std::size_t kFirmwareSafetyCap = 0x800000;   // a sanity cap only: the real limit is the size of the slot, read from the partition (image_too_big_for_slot)

std::mutex g_lock;
std::mutex g_setup_lock;
auth::SessionTable g_sessions;
auth::LoginThrottle g_throttle;
auth::LoginThrottle g_user_throttle;   // the wrong passwords of one person, from any address
config::Settings g_started_with;
httpd_handle_t g_server = nullptr;       // plain HTTP, port 80
httpd_handle_t g_tls_server = nullptr;   // HTTPS, port 443, when the settings ask for it
tlscert::Material g_material;

// Whether a request came over TLS: it arrived on the HTTPS server.
bool is_tls(httpd_req_t* r) { return g_tls_server != nullptr && r->handle == g_tls_server; }
std::string cookie_name(httpd_req_t* r) { return is_tls(r) ? kCookieTls : kCookie; }

std::uint64_t now_ms() { return static_cast<std::uint64_t>(esp_timer_get_time()) / 1000ULL; }

// ---- answering -----------------------------------------------------------------------------------------------------------------

using armor::http::status_line;

void security_headers(httpd_req_t* r) {
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  httpd_resp_set_hdr(r, "X-Content-Type-Options", "nosniff");
  httpd_resp_set_hdr(r, "X-Frame-Options", "DENY");
  httpd_resp_set_hdr(r, "Referrer-Policy", "no-referrer");
  httpd_resp_set_hdr(r, "Content-Security-Policy", "default-src 'self'; img-src 'self' data:; style-src 'self'; script-src 'self'; frame-ancestors 'none'");
}

esp_err_t send_json(httpd_req_t* r, int code, const std::string& body) {
  security_headers(r);
  httpd_resp_set_status(r, status_line(code));
  httpd_resp_set_type(r, "application/json");
  return httpd_resp_send(r, body.c_str(), static_cast<ssize_t>(body.size()));
}

esp_err_t send_error(httpd_req_t* r, int code, const char* error) {
  json::Writer w;
  w.begin_object().field("error", error).end_object();
  return send_json(r, code, w.str());
}

esp_err_t send_ok(httpd_req_t* r, bool restart_required = false) {
  json::Writer w;
  w.begin_object().field("ok", true).field("restart_required", restart_required).end_object();
  return send_json(r, 200, w.str());
}

esp_err_t send_asset(httpd_req_t* r, const std::uint8_t* begin, const std::uint8_t* end, const char* type) {
  security_headers(r);
  httpd_resp_set_hdr(r, "Cache-Control", "no-cache");
  httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
  httpd_resp_set_type(r, type);
  return httpd_resp_send(r, reinterpret_cast<const char*>(begin), static_cast<ssize_t>(end - begin));
}

// ---- reading the request ------------------------------------------------------------------------------------------------------

std::string header(httpd_req_t* r, const char* name) {
  const std::size_t length = httpd_req_get_hdr_value_len(r, name);
  if (length == 0 || length > 1024) return "";
  std::string value(length + 1, '\0');
  if (httpd_req_get_hdr_value_str(r, name, value.data(), value.size()) != ESP_OK) return "";
  value.resize(std::strlen(value.c_str()));
  return value;
}

// The session token of a request: the cookie, or "Authorization: Bearer".
std::string token_of(httpd_req_t* r) {
  const std::string cookies = header(r, "Cookie");
  const std::string key = cookie_name(r) + "=";
  std::size_t at = 0;
  while (at < cookies.size()) {
    while (at < cookies.size() && (cookies[at] == ' ' || cookies[at] == ';')) ++at;
    if (cookies.compare(at, key.size(), key) == 0) {
      const std::size_t start = at + key.size(), end = cookies.find(';', start);
      return cookies.substr(start, end == std::string::npos ? std::string::npos : end - start);
    }
    at = cookies.find(';', at);
    if (at == std::string::npos) break;
  }
  const std::string bearer = header(r, "Authorization");
  if (bearer.compare(0, 7, "Bearer ") == 0) return bearer.substr(7);
  return "";
}

std::uint32_t source_of(httpd_req_t* r) {
  sockaddr_in6 address{};
  socklen_t length = sizeof address;
  if (getpeername(httpd_req_to_sockfd(r), reinterpret_cast<sockaddr*>(&address), &length) != 0) return 0;
  if (address.sin6_family == AF_INET) return ntohl(reinterpret_cast<sockaddr_in*>(&address)->sin_addr.s_addr);
  // an IPv4 address that lwIP reports in its IPv6 form (::ffff:a.b.c.d)
  return ntohl(*reinterpret_cast<const std::uint32_t*>(&address.sin6_addr.s6_addr[12]));
}

bool read_body(httpd_req_t* r, std::string& body, std::size_t limit = kMaxBody) {
  body.clear();
  if (r->content_len > limit) return false;
  body.resize(r->content_len);
  std::size_t got = 0;
  // Two limits (core/body_guard.hpp): fifteen seconds without a byte, because a client that announces a body and sends nothing used to keep the only thread of the server here for ever; and a total
  // one (20 s plus 1 s per KB), so that one byte now and then does not keep that thread either.
  bodyguard::BodyClock pace(esp_timer_get_time(), bodyguard::json_total_us(r->content_len));
  while (got < r->content_len) {
    if (pace.over(esp_timer_get_time())) return false;
    const int n = httpd_req_recv(r, body.data() + got, r->content_len - got);
    if (n == HTTPD_SOCK_ERR_TIMEOUT) { if (pace.stalled(esp_timer_get_time())) return false; continue; }
    if (n <= 0) return false;
    pace.got_data(esp_timer_get_time());
    got += static_cast<std::size_t>(n);
  }
  return true;
}

// What a handler left unread of the body (it refused the request before reading it, or gave up on it) is read away here, with a time limit and before the answer's connection is reused. The
// server's own clean-up would read it with none: a client that sends a byte every few seconds kept the thread of the server for as long as it liked, however early the request was refused (no
// session, a wrong login, a body that is too large). When the limit passes, the connection is closed (an error from the handler does that).
esp_err_t finish_body(httpd_req_t* r, esp_err_t result) {
  if (r->content_len == 0) return result;
  const bool done = bodyguard::drain([r](char* buffer, std::size_t size) { return httpd_req_recv(r, buffer, size); }, [] { return static_cast<std::int64_t>(esp_timer_get_time()); }, HTTPD_SOCK_ERR_TIMEOUT);
  if (done) return result;
  ESP_LOGW(kTag, "a request body was not read to its end in time: the connection is closed");
  return ESP_FAIL;
}

// The body as a JSON object, or an error already sent.
bool read_json(httpd_req_t* r, json::Value& document, std::size_t limit = kMaxBody) {
  std::string body;
  if (!read_body(r, body, limit)) { send_error(r, 413, "too_large"); return false; }
  if (!json::parse(body, document) || !document.is_object()) { send_error(r, 400, "not_json"); return false; }
  return true;
}

// ---- sessions -------------------------------------------------------------------------------------------------------------------

struct Who {
  bool ok = false;
  std::string user;
  auth::Role role = auth::Role::kViewer;
  std::string token;
};

Who authenticate(httpd_req_t* r) {
  Who who;
  who.token = token_of(r);
  if (who.token.empty()) return who;
  std::lock_guard<std::mutex> guard(g_lock);
  const auth::Session* session = g_sessions.touch(who.token, now_ms());
  if (session == nullptr) return who;
  who.ok = true;
  who.user = session->user;
  who.role = session->role;
  return who;
}

// Answers the request with an error and returns false unless the caller is signed in (and an administrator when `admin`).
bool require(httpd_req_t* r, Who& who, bool admin, bool writes) {
  if (store::users_empty()) { send_error(r, 403, "setup_required"); return false; }
  who = authenticate(r);
  if (!who.ok) { send_error(r, 401, "unauthorized"); return false; }
  // A request that changes anything must carry a header a web page from another site cannot add without permission.
  if (writes && header(r, "X-Requested-With") != "armor") { send_error(r, 403, "forbidden"); return false; }
  if (admin && who.role != auth::Role::kAdmin) { send_error(r, 403, "forbidden"); return false; }
  return true;
}

// httpd_resp_set_hdr keeps only a pointer to the header's text, not a copy of it, so that text must stay alive until the response is actually
// sent - which happens back in the caller, after this function has returned. The cookie is therefore written into a string the CALLER owns
// (cookie_out), not one of this function's own locals (one was tried first: the cookie came out as a few bytes of whatever used that stack
// slot next - the login looked to succeed but no browser ever kept a session, found for real on a radar node's own panel).
void start_session(httpd_req_t* r, const std::string& user, auth::Role role, std::string& cookie_out, bool remember = false) {
  std::uint8_t bytes[24];
  random_bytes(bytes, sizeof bytes);
  const std::string token = auth::to_hex(bytes, sizeof bytes);
  {
    std::lock_guard<std::mutex> guard(g_lock);
    g_sessions.create(token, user, role, now_ms(), remember);
  }
  const int max_age = remember ? 30 * 24 * 3600 : 1800;
  cookie_out = cookie_name(r) + "=" + token + "; " + webpolicy::cookie_attributes(is_tls(r), max_age);
  httpd_resp_set_hdr(r, "Set-Cookie", cookie_out.c_str());
}

// ---- handlers -----------------------------------------------------------------------------------------------------------------------

esp_err_t get_session(httpd_req_t* r) {
  const Who who = authenticate(r);
  const std::unique_ptr<config::Settings> s_held = settings_copy();
  const config::Settings& s = *s_held;
  const network::Status n = network::status();
  json::Writer w;
  w.begin_object().field("setup", store::users_empty()).field("authenticated", who.ok).field("user", who.ok ? who.user : "").field("role", who.ok ? auth::to_text(who.role) : "")
      .field("node_id", s.node_id).field("language", s.language).field("version", version_text()).field("setup_ssid", n.ap_setup ? n.ap_ssid : "").field("mac", n.mac)
      .field("kind", "solar").field("board", board::kId).field("cert_sha256", tls_status().fingerprint).field("ethernet", board::kHasEthernet).end_object();
  return send_json(r, 200, w.str());
}

// The node's own limit on wrong passwords per minute (system.login_limit_per_minute: 30 by default, 0 for none), read from the settings each time somebody tries to sign in.
unsigned login_limit() { return static_cast<unsigned>(settings_copy()->login_limit_per_minute); }

// The answer when the node as a whole has seen too many wrong passwords this minute.
esp_err_t send_minute_wait(httpd_req_t* r, unsigned wait_s) {
  json::Writer w;
  w.begin_object().field("error", "too_many_attempts").field("wait_s", static_cast<int>(wait_s)).end_object();
  return send_json(r, 429, w.str());
}

esp_err_t post_setup(httpd_req_t* r) {
  // A login or a set-up, like every request that changes something, must carry the header a page from another site cannot add: another site could otherwise sign a person in to an account it chose.
  if (header(r, "X-Requested-With") != "armor") return send_error(r, 403, "forbidden");
  if (!store::users_empty()) return send_error(r, 403, "forbidden");
  json::Value in;
  if (!read_json(r, in)) return ESP_OK;
  const std::uint32_t source = source_of(r);
  bool address_blocked = false;
  unsigned minute_wait = 0;
  {
    // only the counting is done under the lock: the answer is sent after it, or a slow browser would hold up everybody who has a session
    std::lock_guard<std::mutex> guard(g_lock);
    address_blocked = !g_throttle.allowed(source, now_ms());
    g_throttle.set_minute_limit(login_limit());
    if (!g_throttle.minute_allowed(now_ms())) minute_wait = g_throttle.minute_wait_s(now_ms());
  }
  if (address_blocked) return send_error(r, 429, "too_many_attempts");
  if (minute_wait != 0) return send_minute_wait(r, minute_wait);
  const std::string code = in.string_or("code", "");
  if (!auth::same_text(code, store::setup_code())) {
    {
      std::lock_guard<std::mutex> guard(g_lock);
      g_throttle.failure(source, now_ms());
      g_throttle.minute_failure(now_ms());
    }
    return send_error(r, 403, "wrong_code");
  }
  const std::string user = in.string_or("user", ""), password = in.string_or("password", "");
  // What the node needs to be reachable after the setup: the Wi-Fi network it is to join (optional), and its own network, named after the board and keyed
  // with the setup code the administrator has just used (it can be changed in the panel).
  const std::unique_ptr<config::Settings> s_held = settings_copy();
  config::Settings& s = *s_held;
  const std::string language = in.string_or("language", "");
  if (config::language_is_known(language)) s.language = language;
  // The address, for whichever connection the node will use: automatic unless the first screen gave a fixed one. It is checked with the rest of the settings below.
  const json::Value* ip = in.get("ip");
  const bool fixed_address = ip != nullptr && ip->is_object() && !ip->bool_or("dhcp", true);
  if (fixed_address) {
    s.ip.dhcp = false;
    s.ip.address = ip->string_or("address", "");
    s.ip.netmask = ip->string_or("netmask", s.ip.netmask);
    s.ip.gateway = ip->string_or("gateway", "");
    s.ip.dns1 = ip->string_or("dns1", "");
    s.ip.dns2 = ip->string_or("dns2", "");
  }
  const std::string wifi_ssid = in.string_or("wifi_ssid", ""), wifi_password = in.string_or("wifi_password", "");
  // A Wi-Fi network given here is how a node with no cable is set up on a bench: it is then the way in, whatever the board has.
  if (!wifi_ssid.empty()) { s.uplink = config::Uplink::kWifi; s.sta.enabled = true; s.sta.ssid = wifi_ssid; s.sta.password = wifi_password; }
  if (!s.ap.enabled) {
    s.ap.enabled = true;
    s.ap.ssid = "ARMOR-NODE-SOLAR-" + netplan::upper(store::mac_tail());
    s.ap.security = config::WifiSecurity::kWpa2;
    s.ap.password = code;
  }
  const config::Problems problems = config::validate(s);
  if (!problems.empty()) {
    json::Writer w;
    w.begin_object().field("error", "invalid").key("problems").raw(api::problems_json(problems)).end_object();
    return send_json(r, 422, w.str());
  }
  auth::Result result;
  {
    // The plain port and the HTTPS one can both be answering a set-up at the same moment: "there is still no administrator" and "create the first one" are one step, so two cannot be made.
    std::lock_guard<std::mutex> once(g_setup_lock);
    // the settings (the Wi-Fi network among them) are saved first: an administrator on a node whose network was not saved would close the setup with no way in
    if (!store::users_empty()) result = auth::Result::kExists;
    else if (!auth::valid_password(password)) result = auth::Result::kWeakPassword;
    else result = store::save_settings(s) ? store::user_add(user, password, auth::Role::kAdmin) : auth::Result::kStorage;
  }
  if (result == auth::Result::kExists) return send_error(r, 403, "forbidden");
  if (result == auth::Result::kInvalidName) return send_error(r, 422, "invalid_name");
  if (result == auth::Result::kWeakPassword) return send_error(r, 422, "weak_password");
  if (result != auth::Result::kOk) return send_error(r, 500, "storage");
  {
    std::lock_guard<std::mutex> guard(g_lock);
    g_throttle.success(source);
  }
  ESP_LOGI(kTag, "setup complete: the administrator \"%s\" exists; the node restarts to close the setup network", user.c_str());
  std::string cookie;
  start_session(r, user, auth::Role::kAdmin, cookie);
  restart_after(4000);
  return send_ok(r, true);
}

esp_err_t post_login(httpd_req_t* r) {
  // A login or a set-up, like every request that changes something, must carry the header a page from another site cannot add: another site could otherwise sign a person in to an account it chose.
  if (header(r, "X-Requested-With") != "armor") return send_error(r, 403, "forbidden");
  if (store::users_empty()) return send_error(r, 403, "setup_required");
  json::Value in;
  if (!read_json(r, in, bodyguard::kLoginBodyMax)) return ESP_OK;   // nobody has signed in yet: a kilobyte is plenty
  const std::uint32_t source = source_of(r);
  const std::string user = in.string_or("user", ""), password = in.string_or("password", "");
  // Wrong passwords are counted for the person as well as for the address: a guess against one account is slowed down wherever it comes from, and behind the server's proxy (where every
  // request has the same address) one mistyped name does not stop everybody.
  const std::uint32_t person = auth::user_key(user);
  bool blocked = false;
  unsigned blocked_wait = 0, minute_wait = 0;
  {
    std::lock_guard<std::mutex> guard(g_lock);
    const bool address_ok = g_throttle.allowed(source, now_ms()), person_ok = g_user_throttle.allowed(person, now_ms());
    if (!address_ok || !person_ok) {
      const unsigned by_address = address_ok ? 0u : g_throttle.wait_s(source, now_ms()), by_person = person_ok ? 0u : g_user_throttle.wait_s(person, now_ms());
      blocked = true;
      blocked_wait = by_address > by_person ? by_address : by_person;
    } else {
      // However many addresses and names are tried, the node as a whole lets through only so many wrong passwords per minute.
      g_throttle.set_minute_limit(login_limit());
      if (!g_throttle.minute_allowed(now_ms())) minute_wait = g_throttle.minute_wait_s(now_ms());
    }
  }
  if (blocked) {
    json::Writer w;
    w.begin_object().field("error", "too_many_attempts").field("wait_s", static_cast<int>(blocked_wait)).end_object();
    return send_json(r, 429, w.str());
  }
  if (minute_wait != 0) return send_minute_wait(r, minute_wait);
  auth::Role role = auth::Role::kViewer;
  if (!store::user_verify(user, password, role)) {
    {
      std::lock_guard<std::mutex> guard(g_lock);
      g_throttle.failure(source, now_ms());
      g_throttle.minute_failure(now_ms());
      g_user_throttle.failure(person, now_ms());
    }
    return send_error(r, 401, "wrong_credentials");
  }
  {
    std::lock_guard<std::mutex> guard(g_lock);
    g_throttle.success(source);
    g_user_throttle.success(person);
  }
  std::string cookie;
  start_session(r, user, role, cookie, in.bool_or("remember", false));
  return send_ok(r);
}

esp_err_t post_logout(httpd_req_t* r) {
  // Like every request that changes something, it must carry the header a page from another site cannot add: another site could otherwise sign the person out.
  if (header(r, "X-Requested-With") != "armor") return send_error(r, 403, "forbidden");
  const std::string token = token_of(r);
  if (!token.empty()) {
    std::lock_guard<std::mutex> guard(g_lock);
    g_sessions.end(token);
  }
  const std::string expired = cookie_name(r) + "=; " + webpolicy::cookie_attributes(is_tls(r), 0);
  httpd_resp_set_hdr(r, "Set-Cookie", expired.c_str());
  return send_ok(r);
}

esp_err_t get_config(httpd_req_t* r) {
  Who who;
  if (!require(r, who, false, false)) return ESP_OK;
  return send_json(r, 200, api::config_get_json());
}

// The password of the signed-in administrator, asked again; wrong ones are counted like those of a login. False when an error was sent.
bool same_password(httpd_req_t* r, const Who& who, const std::string& password) {
  const std::uint32_t source = source_of(r), person = auth::user_key(who.user);
  bool blocked = false;
  {
    std::lock_guard<std::mutex> guard(g_lock);
    blocked = !g_throttle.allowed(source, now_ms()) || !g_user_throttle.allowed(person, now_ms());
  }
  if (blocked) { send_error(r, 429, "too_many_attempts"); return false; }
  auth::Role role = auth::Role::kViewer;
  const bool good = store::user_verify(who.user, password, role) && role == auth::Role::kAdmin;
  {
    std::lock_guard<std::mutex> guard(g_lock);
    if (good) { g_throttle.success(source); g_user_throttle.success(person); }
    else { g_throttle.failure(source, now_ms()); g_user_throttle.failure(person, now_ms()); }
  }
  if (!good) send_error(r, 403, "wrong_password");   // not 401: the session is still good
  return good;
}

// What a session alone may not do (core/sensitive_lock.hpp): over HTTPS and with the password again, unless security.sensitive_lock is off. False when an error was sent.
bool sensitive_gate(httpd_req_t* r, const Who& who) {
  std::string password;
  switch (sensitive::decide(settings_copy()->sensitive_lock, is_tls(r), header(r, sensitive::kPasswordHeader), password)) {
    case sensitive::Verdict::kOpen: return true;
    case sensitive::Verdict::kNeedsHttps: send_error(r, 403, "https_required"); return false;
    case sensitive::Verdict::kNeedsPassword: send_error(r, 403, "password_required"); return false;
    case sensitive::Verdict::kCheckPassword: break;
  }
  return same_password(r, who, password);
}

// An admin's "download the whole configuration" - the same document the flash keeps, to clone it onto an identical board when setting up more than one. The battery's service password and
// the key that signs the orders are in it only when asked for (?battery_secrets=1).
esp_err_t get_config_export(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  if (!sensitive_gate(r, who)) return ESP_OK;
  bool battery_secrets = false;
  char query[48];
  if (httpd_req_get_url_query_str(r, query, sizeof query) == ESP_OK) {
    char value[4];
    battery_secrets = httpd_query_key_value(query, "battery_secrets", value, sizeof value) == ESP_OK && std::strcmp(value, "1") == 0;
  }
  return send_json(r, 200, api::config_export_json(battery_secrets));
}

esp_err_t put_config(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  std::string body;
  if (!read_body(r, body)) return send_error(r, 413, "too_large");
  // A list of networks that would shut out the person who is saving it is refused: they would need a factory reset to come back.
  {
    json::Value document;
    if (json::parse(body, document) && document.is_object()) {
      // Switching a protection off (or replacing the key of the orders) needs the same lock as what it protects.
      sensitive::Protections on;
      {
        const std::unique_ptr<config::Settings> held = settings_copy();
        on = {held->sensitive_lock, held->ota_require_sig, held->control_require_sig, held->battery.require_sig};
        on.ota_check_board = held->ota_check_board;
        on.ota_require_board_mark = held->ota_require_board_mark;
        on.web_mode = config::to_text(held->web);
        on.admin_sources = held->admin_sources;
        on.brokers = sensitive::broker_list(held->mqtt);
      }
      if (sensitive::loosens(document, on) && !sensitive_gate(r, who)) return ESP_OK;
      const json::Value* web = document.get("web");
      if (web != nullptr && web->is_object() && web->get("admin_sources") != nullptr) {
        const std::string wanted = web->string_or("admin_sources", "");
        if (adminsrc::valid_list(wanted) && !adminsrc::allowed(source_of(r), wanted) && !gatewayrescue::admits_source(source_of(r))) return send_error(r, 422, "would_lock_out");
      }
    }
  }
  config::Problems problems;
  bool restart_required = false;
  switch (api::put_config(body, problems, restart_required)) {
    case api::PutResult::kSaved:
      ESP_LOGI(kTag, "settings saved by \"%s\"", who.user.c_str());
      return send_ok(r, restart_required);
    case api::PutResult::kInvalid: {
      json::Writer w;
      w.begin_object().field("error", "invalid").key("problems").raw(api::problems_json(problems)).end_object();
      return send_json(r, 422, w.str());
    }
    case api::PutResult::kStorage: break;
  }
  return send_error(r, 500, "storage");
}

esp_err_t get_wifi_scan(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  std::string data, error;
  if (!api::wifi_scan_json(data, error)) return send_error(r, 503, error.empty() ? "scan_failed" : error.c_str());
  return send_json(r, 200, data);
}

esp_err_t get_status(httpd_req_t* r) {
  Who who;
  if (!require(r, who, false, false)) return ESP_OK;
  return send_json(r, 200, status_json());
}

esp_err_t get_ports(httpd_req_t* r) {
  Who who;
  if (!require(r, who, false, false)) return ESP_OK;
  return send_json(r, 200, api::ports_json());
}

// The port number of a request's query (?port=3), 0 when there is none.
long query_port(httpd_req_t* r) {
  long number = 0;
  char query[48];
  if (httpd_req_get_url_query_str(r, query, sizeof query) == ESP_OK) {
    char value[8];
    if (httpd_query_key_value(query, "port", value, sizeof value) == ESP_OK) number = std::strtol(value, nullptr, 10);
  }
  return number;
}

// The readings go out as they are kept, one port at a time and never joined in one text: ?port=N gives that port's alone ({} while it has none), no query the array of all of them.
esp_err_t get_readings(httpd_req_t* r) {
  Who who;
  if (!require(r, who, false, false)) return ESP_OK;
  const long number = query_port(r);
  if (number != 0) {
    if (number < 1 || number > static_cast<long>(config::kSlotCount)) return send_error(r, 422, "invalid_port");
    const std::shared_ptr<const std::string> one = manager::reading(static_cast<std::size_t>(number - 1));
    return send_json(r, 200, one ? *one : std::string("{}"));
  }
  security_headers(r);
  httpd_resp_set_status(r, status_line(200));
  httpd_resp_set_type(r, "application/json");
  esp_err_t sent = httpd_resp_send_chunk(r, "[", 1);
  bool first = true;
  for (std::size_t i = 0; i < config::kSlotCount && sent == ESP_OK; ++i) {
    const std::shared_ptr<const std::string> one = manager::reading(i);
    if (!one) continue;
    if (!first) sent = httpd_resp_send_chunk(r, ",", 1);
    first = false;
    if (sent == ESP_OK) sent = httpd_resp_send_chunk(r, one->data(), static_cast<ssize_t>(one->size()));
  }
  if (sent == ESP_OK) sent = httpd_resp_send_chunk(r, "]", 1);
  if (sent == ESP_OK) sent = httpd_resp_send_chunk(r, nullptr, 0);
  return sent;
}

// The copy of what the equipment said: for every port that is on, its last reading and its answers about itself. No setting of the node but the port's name, kind, variant and speed
// goes in it (core/equipment_backup.hpp). Only an administrator: the answers may hold serial numbers.
esp_err_t get_equipment_copy(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  const auto settings = settings_copy();
  security_headers(r);
  httpd_resp_set_type(r, "application/json");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  httpd_resp_set_hdr(r, "Content-Disposition", "attachment; filename=\"armor-equipment-copy.json\"");
  const std::string head = solar::backup::head(settings->node_id, esp_app_get_description()->version, mqtt_link::clock_is_set() ? static_cast<long long>(mqtt_link::wall_clock_ms()) : 0);
  esp_err_t sent = httpd_resp_send_chunk(r, head.data(), static_cast<ssize_t>(head.size()));
  bool first = true;
  for (std::size_t i = 0; i < config::kSlotCount && sent == ESP_OK; ++i) {
    const manager::PortStatus status = manager::status(i);
    if (!status.enabled) continue;
    const auto reading = manager::reading(i);
    solar::backup::Port port;
    port.number = status.number;
    port.name = status.name;
    port.kind = status.kind;
    port.dialect = settings->ports[i].dialect;
    port.baud = status.baud;
    port.state = status.state;
    const std::string one = (first ? "" : ",") + solar::backup::port(port, reading ? std::string_view(*reading) : std::string_view(), manager::equipment_replies(i));
    first = false;
    sent = httpd_resp_send_chunk(r, one.data(), static_cast<ssize_t>(one.size()));
  }
  const std::string tail = solar::backup::tail(settings->can.enabled ? canbus::status_json() : std::string());
  if (sent == ESP_OK) sent = httpd_resp_send_chunk(r, tail.data(), static_cast<ssize_t>(tail.size()));
  if (sent == ESP_OK) sent = httpd_resp_send_chunk(r, nullptr, 0);
  return sent;
}

// The CAN link to a battery: how it goes, every identifier heard with its last bytes, and the battery decoded from them. Read only.
esp_err_t get_can(httpd_req_t* r) {
  Who who;
  if (!require(r, who, false, false)) return ESP_OK;
  return send_json(r, 200, canbus::status_json());
}

// Reading the settings of an ANT-BMS: POST starts it (READ ONLY: the node sends read requests and nothing else), GET says how it goes and, when it is over, gives what the BMS answered.
esp_err_t post_bms_settings(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  const long number = query_port(r);
  if (number < 1 || number > static_cast<long>(config::kSlotCount)) return send_error(r, 422, "invalid_port");
  const std::string why = manager::start_bms_settings(static_cast<std::size_t>(number - 1));
  if (!why.empty()) return send_error(r, why == "busy" ? 409 : 422, why.c_str());
  return send_json(r, 202, "{\"ok\":true}");
}

esp_err_t get_bms_settings(httpd_req_t* r) {
  Who who;
  if (!require(r, who, false, false)) return ESP_OK;
  const long number = query_port(r);
  if (number < 1 || number > static_cast<long>(config::kSlotCount)) return send_error(r, 422, "invalid_port");
  const manager::BmsSettingsStatus s = manager::bms_settings(static_cast<std::size_t>(number - 1));
  json::Writer w;
  w.begin_object().field("port", static_cast<int>(number)).field("state", s.state).field("error", s.error).field("step", static_cast<int>(s.step)).field("total", static_cast<int>(s.total));
  if (s.state == "done" && !s.result.empty()) w.key("result").raw(s.result);
  w.end_object();
  return send_json(r, 200, w.str());
}

// Asking a Pylontech battery's console a question that only reads (an allow-list, core/console_probe.hpp): POST starts it, GET says how it goes and gives the answer.
esp_err_t post_console(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  const long number = query_port(r);
  if (number < 1 || number > static_cast<long>(config::kSlotCount)) return send_error(r, 422, "invalid_port");
  json::Value in;
  if (!read_json(r, in)) return ESP_OK;
  const std::string why = manager::start_console(static_cast<std::size_t>(number - 1), in.string_or("command", ""));
  if (!why.empty()) return send_error(r, why == "busy" ? 409 : 422, why.c_str());
  return send_json(r, 202, "{\"ok\":true}");
}

// The owner forgets the battery modules that do not answer: POST, administrators only. The reply is at once; the port's task does it on its next turn.
esp_err_t post_forget_absent(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  const long number = query_port(r);
  if (number < 1 || number > static_cast<long>(config::kSlotCount)) return send_error(r, 422, "invalid_port");
  const std::string why = manager::forget_absent_modules(static_cast<std::size_t>(number - 1));
  if (!why.empty()) return send_error(r, 422, why.c_str());
  return send_json(r, 202, "{\"ok\":true}");
}

esp_err_t get_console(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  const long number = query_port(r);
  if (number < 1 || number > static_cast<long>(config::kSlotCount)) return send_error(r, 422, "invalid_port");
  const manager::ConsoleStatus s = manager::console_status(static_cast<std::size_t>(number - 1));
  json::Writer w;
  w.begin_object().field("port", static_cast<int>(number)).field("state", s.state).field("command", s.command).field("error", s.error).field("text", s.text).field("truncated", s.truncated).end_object();
  return send_json(r, 200, w.str());
}

// The probe of a port (core/port_probe.hpp): a diagnosis that only sends READING questions, launched by hand. Only an administrator: what comes back can hold serial numbers.
// GET says how it goes, POST starts or stops it, GET .../log gives the record as plain text from a position (?from=0: all of it).
esp_err_t get_probe(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  const memory::ExternalScope in_psram;
  const manager::ProbeStatus s = manager::probe_status();
  const solar::probe::Progress& p = s.progress;
  json::Writer w;
  w.begin_object().field("port", s.port).field("state", s.port == 0 ? "idle" : solar::probe::state_name(p.state)).field("previous", s.previous);
  if (s.port != 0) {
    w.field("step", static_cast<int>(p.step)).field("total", static_cast<int>(p.total)).field("combinations", static_cast<int>(p.combinations)).field("sent", static_cast<int>(p.sent))
        .field("rx_bytes", static_cast<long long>(p.rx_bytes)).field("framing_errors", static_cast<long long>(p.framing_errors)).field("answers", static_cast<int>(p.answers))
        .field("unknown", static_cast<int>(p.unknown)).field("echoes", static_cast<int>(p.echoes)).field("verdict", p.verdict()).field("baud", p.baud)
        .field("format", solar::probe::format_name(p.format)).field("inverted", p.inverted).field("query", p.query).field("fast", s.fast).field("extended", s.extended).field("line_test", s.line_test)
        .field("elapsed_s", static_cast<long long>(s.elapsed_ms / 1000)).field("log_size", static_cast<long long>(s.log_size)).field("truncated", s.truncated);
    w.key("found").begin_array();
    for (const solar::probe::Found& f : p.found)
      w.begin_object().field("query", f.query).field("protocol", f.protocol).field("baud", f.baud).field("format", solar::probe::format_name(f.format)).field("inverted", f.inverted).end_object();
    w.end_array();
  }
  w.end_object();
  return send_json(r, 200, w.str());
}

esp_err_t post_probe(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  json::Value in;
  if (!read_json(r, in)) return ESP_OK;
  const std::string action = in.string_or("action", "");
  if (action == "stop") {
    if (!manager::stop_probe()) return send_error(r, 409, "not_running");
    return send_json(r, 202, "{\"ok\":true}");
  }
  if (action != "start") return send_error(r, 422, "invalid");
  const long number = query_port(r);
  if (number < 1 || number > static_cast<long>(config::kSlotCount)) return send_error(r, 422, "invalid_port");
  // nothing else of the request reaches the line: which port, whether the faster speeds too, and whether the extended level (the fixed table of more makers' reading questions)
  // (the level "line" is the line test for a multimeter, off unless asked: it sends no question and the node refuses it for a port that is not emulated)
  const std::string level = in.string_or("level", "");
  const std::string why = manager::start_probe(static_cast<std::size_t>(number - 1), in.string_or("speeds", "") == "all", level == "extended", level == "line");
  if (!why.empty()) return send_error(r, why == "busy" ? 409 : 422, why.c_str());
  ESP_LOGW(kTag, "probe of port %ld started by \"%s\"", number, who.user.c_str());
  return send_json(r, 202, "{\"ok\":true}");
}

esp_err_t get_probe_log(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  std::size_t from = 0;
  char query[48];
  if (httpd_req_get_url_query_str(r, query, sizeof query) == ESP_OK) {
    char value[12];
    if (httpd_query_key_value(query, "from", value, sizeof value) == ESP_OK) from = static_cast<std::size_t>(std::strtoul(value, nullptr, 10));
  }
  const memory::ExternalScope in_psram;
  std::vector<char> piece(2048);
  security_headers(r);
  httpd_resp_set_status(r, status_line(200));
  httpd_resp_set_type(r, "text/plain; charset=utf-8");
  esp_err_t sent = ESP_OK;
  // a running probe keeps writing: one answer never goes past what was there plus a little
  for (std::size_t total = 0; sent == ESP_OK && total < 512u * 1024u;) {
    const std::size_t n = manager::probe_log_read(from + total, piece.data(), piece.size());
    if (n == 0) break;
    total += n;
    sent = httpd_resp_send_chunk(r, piece.data(), static_cast<ssize_t>(n));
  }
  if (sent == ESP_OK) sent = httpd_resp_send_chunk(r, nullptr, 0);
  return sent;
}

// What a port has heard, as hexadecimal lines: to look at a protocol that is not decoded yet, or to see what an inverter really answers.
esp_err_t get_port_raw(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;   // administrators only: the dump can hold what a battery or an inverter said, serial numbers included
  const long number = query_port(r);
  if (number < 1 || number > static_cast<long>(config::kSlotCount)) return send_error(r, 422, "invalid_port");
  json::Writer w;
  w.begin_object().field("port", static_cast<int>(number)).field("text", manager::raw_dump(static_cast<std::size_t>(number - 1))).end_object();
  return send_json(r, 200, w.str());
}

// The capture of the exchanges of the polling (off by default, see the setting capture.enabled): what is kept, and the entries as text to download. Only an administrator.
esp_err_t get_capture(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  return send_json(r, 200, manager::capture_json());
}

esp_err_t get_capture_frames(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  const std::string text = manager::capture_text();
  security_headers(r);
  httpd_resp_set_status(r, status_line(200));
  httpd_resp_set_type(r, "text/plain; charset=utf-8");
  httpd_resp_set_hdr(r, "Content-Disposition", "attachment; filename=\"solar_frames.log\"");
  return httpd_resp_send(r, text.c_str(), static_cast<ssize_t>(text.size()));
}

esp_err_t post_capture_clear(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  manager::capture_clear();
  return send_ok(r);
}

const char* result_code(auth::Result result) {
  switch (result) {
    case auth::Result::kOk: return "ok";
    case auth::Result::kInvalidName: return "invalid_name";
    case auth::Result::kWeakPassword: return "weak_password";
    case auth::Result::kExists: return "exists";
    case auth::Result::kNotFound: return "not_found";
    case auth::Result::kTooMany: return "too_many_users";
    case auth::Result::kLastAdmin: return "last_admin";
    case auth::Result::kWrongPassword: return "wrong_password";
    case auth::Result::kStorage: return "storage";
  }
  return "error";
}

esp_err_t answer_user_result(httpd_req_t* r, auth::Result result) {
  if (result == auth::Result::kOk) return send_ok(r);
  return send_error(r, result == auth::Result::kStorage ? 500 : result == auth::Result::kNotFound ? 404 : (result == auth::Result::kExists || result == auth::Result::kLastAdmin) ? 409 : 422, result_code(result));
}

esp_err_t get_users(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  return send_json(r, 200, store::users_json());
}

esp_err_t get_ble_pin(httpd_req_t* r) {
  // The PIN a phone is asked for when it pairs over Bluetooth (see ble_provision.cpp): shown to an administrator only, on demand.
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  if (store::setup_code().empty()) return send_json(r, 200, "{\"pin\":null}");
  bool random_pin = false;
  std::string fixed_pin;   // the PIN the operator chose (ble.passkey_mode "fixed"), empty otherwise
  store::with_settings([&](const config::Settings& s) { random_pin = s.ble_passkey == config::BlePasskeyMode::kRandomDisplay; if (s.ble_passkey == config::BlePasskeyMode::kFixed) fixed_pin = s.ble_passkey_pin; });
  if (random_pin) return send_json(r, 200, "{\"pin\":null,\"random\":true}");   // the PIN is made for each pairing and shown only on the node's console
  char pin[12];
  std::snprintf(pin, sizeof pin, "%06u", static_cast<unsigned>(auth::ble_effective_passkey(fixed_pin, store::setup_code())));
  return send_json(r, 200, std::string("{\"pin\":\"") + pin + "\"}");
}

esp_err_t post_user(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  json::Value in;
  if (!read_json(r, in)) return ESP_OK;
  const std::string role = in.string_or("role", "viewer");
  if (role != "admin" && role != "viewer") return send_error(r, 422, "invalid_role");
  return answer_user_result(r, store::user_add(in.string_or("name", ""), in.string_or("password", ""), role == "admin" ? auth::Role::kAdmin : auth::Role::kViewer));
}

esp_err_t put_user(httpd_req_t* r, const std::string& name) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  json::Value in;
  if (!read_json(r, in)) return ESP_OK;
  const std::string role = in.string_or("role", ""), password = in.string_or("password", "");
  // Everything is checked before anything is applied: a role is not changed and then the password refused.
  if (!role.empty() && role != "admin" && role != "viewer") return send_error(r, 422, "invalid_role");
  if (!password.empty() && !auth::valid_password(password)) return send_error(r, 422, "weak_password");
  if (!role.empty()) {
    const auth::Result result = store::user_set_role(name, role == "admin" ? auth::Role::kAdmin : auth::Role::kViewer);
    if (result != auth::Result::kOk) return answer_user_result(r, result);
    std::lock_guard<std::mutex> guard(g_lock);
    g_sessions.end_user(name);   // at once: a password that cannot be saved below must not leave a session with the old role
  }
  if (!password.empty()) {
    const auth::Result result = store::user_set_password(name, password);
    if (result != auth::Result::kOk) return answer_user_result(r, result);
  }
  {
    std::lock_guard<std::mutex> guard(g_lock);
    g_sessions.end_user(name);   // a changed password or role ends that user's sessions
  }
  return send_ok(r);
}

esp_err_t delete_user(httpd_req_t* r, const std::string& name) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  const auth::Result result = store::user_remove(name);
  if (result == auth::Result::kOk) { std::lock_guard<std::mutex> guard(g_lock); g_sessions.end_user(name); }
  return answer_user_result(r, result);
}

// Anyone signed in may change their own password, with the current one.
esp_err_t put_account(httpd_req_t* r) {
  Who who;
  if (!require(r, who, false, true)) return ESP_OK;
  json::Value in;
  if (!read_json(r, in)) return ESP_OK;
  // The current password is a guess that a stolen session could repeat: wrong ones are counted for the person like those of a login.
  const std::uint32_t person = auth::user_key(who.user);
  bool blocked = false;
  {
    std::lock_guard<std::mutex> guard(g_lock);
    blocked = !g_user_throttle.allowed(person, now_ms());
  }
  if (blocked) return send_error(r, 429, "too_many_attempts");
  auth::Role role;
  if (!store::user_verify(who.user, in.string_or("current", ""), role)) {
    {
      std::lock_guard<std::mutex> guard(g_lock);
      g_user_throttle.failure(person, now_ms());
    }
    return send_error(r, 403, "wrong_password");
  }
  {
    std::lock_guard<std::mutex> guard(g_lock);
    g_user_throttle.success(person);
  }
  const auth::Result result = store::user_set_password(who.user, in.string_or("password", ""));
  if (result != auth::Result::kOk) return answer_user_result(r, result);
  {
    std::lock_guard<std::mutex> guard(g_lock);
    g_sessions.end_user(who.user);
  }
  return send_ok(r);
}

esp_err_t post_reboot(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  if (maintenance::busy()) return send_error(r, 409, "battery_busy");   // a battery operation is not cut
  ESP_LOGI(kTag, "restart requested by \"%s\"", who.user.c_str());
  restart_after(1500);
  return send_ok(r);
}

// Reads a slot back and looks for the board marks of the image in it (image_board.hpp). A slot written before the marks existed has none.
image_board::Verdict slot_board_verdict(const esp_partition_t* slot) {
  image_board::Scanner scanner;
  std::vector<std::uint8_t> piece_buffer(2048);   // of its own: the two servers (80 and 443) run in different tasks
  std::uint8_t* const piece = piece_buffer.data();
  for (std::size_t at = 0; at < slot->size; at += piece_buffer.size()) {
    const std::size_t n = slot->size - at < piece_buffer.size() ? slot->size - at : piece_buffer.size();
    if (esp_partition_read(slot, at, piece, n) != ESP_OK) break;
    scanner.feed(piece, n);
  }
  return scanner.verdict(board::kId);
}

// Boots the other firmware slot (ota_0 <-> ota_1): the way back to the version that ran before an update, or forward to the one just installed.
// The other slot must hold a firmware of this same node type, and setting it as the boot slot checks the whole image first.
esp_err_t post_ota_switch(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  if (!sensitive_gate(r, who)) return ESP_OK;
  if (maintenance::busy()) return send_error(r, 409, "battery_busy");   // a battery operation is not cut
  if (!github_update::begin_manual_write()) return send_error(r, 409, "ota_busy");   // the slot is being written by an upload, an installation or a copy
  struct Release { ~Release() { github_update::end_manual_write(); } } release;
  if (github_update::on_probation()) return send_error(r, 409, "on_probation");   // the other slot is the way back
  const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
  esp_app_desc_t description{};
  if (other == nullptr || esp_ota_get_partition_description(other, &description) != ESP_OK) return send_error(r, 409, "slot_empty");
  if (std::strcmp(description.project_name, esp_app_get_description()->project_name) != 0) return send_error(r, 422, "wrong_firmware");
  {   // the other slot may hold the version that ran before (made before the marks existed), so only an image that names another board is refused here
    image_board::Policy slot_policy;
    slot_policy.check_board = settings_copy()->ota_check_board;
    slot_policy.require_mark = false;
    if (image_board::decide(slot_board_verdict(other), slot_policy) != image_board::Decision::kAccept) return send_error(r, 422, "wrong_board");
  }
  const std::string unproved = github_update::switch_refusal(board::kId);   // never an image that is not proved (core/slot_trust.hpp)
  if (!unproved.empty()) return send_error(r, 422, unproved.c_str());
  if (esp_ota_set_boot_partition(other) != ESP_OK) return send_error(r, 500, "ota_boot");
  ESP_LOGW(kTag, "boot slot changed to %s (firmware %s) by \"%s\"; restarting", other->label, description.version, who.user.c_str());
  json::Writer w;
  w.begin_object().field("ok", true).field("restart_required", true).field("slot", other->label).field("version", description.version).end_object();
  restart_after(1500);
  return send_json(r, 200, w.str());
}

esp_err_t get_ota_copy(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  const github_update::CopyProgress p = github_update::copy_progress();
  json::Writer w;
  w.begin_object().field("state", p.state).field("done", static_cast<long long>(p.done)).field("total", static_cast<long long>(p.total)).field("error", p.error).field("version", p.version).end_object();
  return send_json(r, 200, w.str());
}

// Copies the firmware that runs into the other slot, so both hold the same version. Nothing is switched and the node does not restart.
esp_err_t post_ota_copy(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  if (!sensitive_gate(r, who)) return ESP_OK;
  if (maintenance::busy()) return send_error(r, 409, "battery_busy");   // a battery operation is not cut
  if (github_update::on_probation()) return send_error(r, 409, "on_probation");
  if (!github_update::start_copy()) return send_error(r, 409, "ota_busy");
  ESP_LOGW(kTag, "copy of the running firmware to the other slot, started by \"%s\"", who.user.c_str());
  json::Writer w;
  w.begin_object().field("ok", true).field("started", true).end_object();
  return send_json(r, 200, w.str());
}

esp_err_t post_factory_reset(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  if (maintenance::busy()) return send_error(r, 409, "battery_busy");   // a battery operation is not cut
  json::Value in;
  if (!read_json(r, in)) return ESP_OK;
  if (in.string_or("confirm", "") != "RESET") return send_error(r, 422, "confirm_required");
  ESP_LOGW(kTag, "factory reset requested by \"%s\"", who.user.c_str());
  if (!store::factory_reset()) return send_error(r, 500, "storage");
  restart_after(1500);
  return send_ok(r, true);
}

// The core dump of the last crash. ONLY an administrator who is logged in to this panel may read it, see it described or erase it: it holds the memory the node had when it crashed, which can
// include a secret. Nothing here is reachable without the session, and the dump is never written to the log.
esp_err_t get_coredump_info(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  return send_json(r, 200, node_diag::core_info_json());
}

esp_err_t get_coredump(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  ESP_LOGW(kTag, "the core dump is being downloaded by \"%s\"", who.user.c_str());
  return node_diag::send_core_dump(r);
}

esp_err_t post_coredump_erase(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  if (!node_diag::erase_core_dump()) return send_error(r, 404, "no_coredump");
  return send_ok(r);
}

esp_err_t get_log(httpd_req_t* r) {
  Who who;
  if (!require(r, who, false, false)) return ESP_OK;
  std::uint32_t from = 0;
  char query[48];
  if (httpd_req_get_url_query_str(r, query, sizeof query) == ESP_OK) {
    char value[16];
    if (httpd_query_key_value(query, "from", value, sizeof value) == ESP_OK) from = static_cast<std::uint32_t>(std::strtoul(value, nullptr, 10));
  }
  std::uint32_t next = 0;
  const std::string text = logbuf::read_from(from, next);
  json::Writer w;
  w.begin_object().field("next", static_cast<long long>(next)).field("text", text).end_object();
  return send_json(r, 200, w.str());
}

// The firmware update: the raw image as the body. The image is checked by the OTA machinery (its own hash) and by its project name
// before the boot partition changes; the new firmware must then come up and mark itself valid, or the boot loader goes back.
// Setting the time by hand (the browser sends its own clock), for a node with no time server. Admins only.
esp_err_t post_time(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  json::Value in;
  if (!read_json(r, in)) return ESP_OK;
  const long long seconds = in.integer_or("epoch", -1, 0, 4102444800LL);
  if (seconds < 0 || !clocksync::set_unix(seconds)) return send_error(r, 422, "invalid_time");
  ESP_LOGI(kTag, "clock set by \"%s\"", who.user.c_str());
  return send_ok(r);
}

esp_err_t post_ota(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  if (!sensitive_gate(r, who)) return ESP_OK;
  if (maintenance::busy()) return send_error(r, 409, "battery_busy");   // a battery operation is not cut
  const node_control::UploadGuard upload_guard;   // the node does not restart, pause or go to standby in the middle of an upload
  const std::size_t total = r->content_len;
  if (total < 100 * 1024 || total > kFirmwareSafetyCap) return send_error(r, 413, "bad_size");
  store::snapshot_settings(esp_app_get_description()->version);   // a copy of the settings, for the start to use if the new firmware cannot read them
  // One writer of the slot at a time: an installation from GitHub, a copy of the slot or another upload would write the same flash.
  if (!github_update::begin_manual_write()) return send_error(r, 409, "ota_busy");
  struct Release { ~Release() { github_update::end_manual_write(); } } release;
  const esp_partition_t* target = esp_ota_get_next_update_partition(nullptr);
  if (target == nullptr) return send_error(r, 500, "no_partition");
  if (total > target->size) return send_error(r, 413, "image_too_big_for_slot");   // the slot is the partition table's to size
  esp_ota_handle_t handle = 0;
  if (esp_ota_begin(target, total, &handle) != ESP_OK) return send_error(r, 500, "ota_begin");
  github_update::SlotWrite written(target);   // an upload that is cut or refused does not stay able to start
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts(&sha, 0);
  image_board::Scanner board_scanner;   // the mark of the board the image was built for, found while it arrives
  std::vector<std::uint8_t> chunk_buffer(2048);   // of its own: the two servers (80 and 443) run in different tasks
  std::uint8_t* const chunk = chunk_buffer.data();
  std::size_t got = 0;
  bool first = true;
  bodyguard::BodyClock pace(esp_timer_get_time(), bodyguard::upload_total_us(total));   // a byte every few seconds does not hold the thread: 60 s and at least 2 KB/s on average
  while (got < total) {
    if (pace.over(esp_timer_get_time())) { esp_ota_abort(handle); mbedtls_sha256_free(&sha); return send_error(r, 408, "upload_stalled"); }
    const int n = httpd_req_recv(r, reinterpret_cast<char*>(chunk), chunk_buffer.size() < total - got ? chunk_buffer.size() : total - got);
    if (n == HTTPD_SOCK_ERR_TIMEOUT) { if (pace.stalled(esp_timer_get_time())) { esp_ota_abort(handle); mbedtls_sha256_free(&sha); return send_error(r, 408, "upload_stalled"); } continue; }
    pace.got_data(esp_timer_get_time());
    if (n <= 0) { esp_ota_abort(handle); mbedtls_sha256_free(&sha); return send_error(r, 400, "upload_interrupted"); }
    if (first) {
      first = false;
      if (chunk[0] != 0xE9) { esp_ota_abort(handle); mbedtls_sha256_free(&sha); return send_error(r, 422, "not_firmware"); }   // the magic byte of an ESP32 image
    }
    if (esp_ota_write(handle, chunk, static_cast<std::size_t>(n)) != ESP_OK) { esp_ota_abort(handle); mbedtls_sha256_free(&sha); return send_error(r, 500, "ota_write"); }
    mbedtls_sha256_update(&sha, chunk, static_cast<std::size_t>(n));
    board_scanner.feed(chunk, static_cast<std::size_t>(n));
    got += static_cast<std::size_t>(n);
  }
  std::uint8_t digest[32];
  mbedtls_sha256_finish(&sha, digest);
  mbedtls_sha256_free(&sha);
  if (esp_ota_end(handle) != ESP_OK) return send_error(r, 422, "image_invalid");
  esp_app_desc_t description{};
  if (esp_ota_get_partition_description(target, &description) != ESP_OK || std::strcmp(description.project_name, esp_app_get_description()->project_name) != 0) return send_error(r, 422, "wrong_firmware");
  {   // both boards run this project: the image must also be the one built for THIS board (security.ota_check_board and security.ota_require_board_mark)
    const std::unique_ptr<config::Settings> board_settings_held = settings_copy();
    const config::Settings& board_settings = *board_settings_held;
    image_board::Policy board_policy;
    board_policy.check_board = board_settings.ota_check_board;
    board_policy.require_mark = board_settings.ota_require_board_mark;
    const image_board::Decision board_decision = image_board::decide(board_scanner.verdict(board::kId), board_policy);
    if (board_decision != image_board::Decision::kAccept) {
      ESP_LOGW(kTag, "firmware upload refused (%s) for the board %s", image_board::decision_code(board_decision), board::kId);
      if (board_decision == image_board::Decision::kWrongBoard) return send_error(r, 422, "wrong_board");
      return send_error(r, 422, "no_board_mark");
    }
    if (board_settings.ota_require_sig) {   // security.ota_require_sig: the manifest of this image, signed with the key of the releases, in the header X-Armor-Signature
      if (!fw_trust::manifest_signature_ok(description.project_name, board::kId, description.version, auth::to_hex(digest, sizeof digest), header(r, "X-Armor-Signature"))) {
        ESP_LOGW(kTag, "firmware upload refused: no valid signature of its manifest in X-Armor-Signature (security.ota_require_sig)");
        return send_error(r, 422, "bad_signature");
      }
    }
  }
  if (esp_ota_set_boot_partition(target) != ESP_OK) return send_error(r, 500, "ota_boot");
  written.accept(auth::to_hex(digest, sizeof digest), header(r, "X-Armor-Signature"));
  ESP_LOGW(kTag, "firmware %s (%u bytes) installed in %s by \"%s\"; restarting", description.version, static_cast<unsigned>(total), target->label, who.user.c_str());
  json::Writer w;
  w.begin_object().field("ok", true).field("restart_required", true).field("version", description.version).field("bytes", static_cast<long long>(total)).field("sha256", auth::to_hex(digest, sizeof digest)).end_object();
  restart_after(2000);
  return send_json(r, 200, w.str());
}

// The GitHub counterpart of post_ota(): checking for a release, and installing it, next to (never instead of) the manual upload above.
std::atomic<bool> g_ota_restart_scheduled{false};   // read by the timer that watches the installation and written by the handlers

// The restart after an installation from GitHub used to be scheduled only when the panel asked how far it was: with the browser closed the new image was set to boot and the node went
// on with the old one until the next restart of any kind (a power cut) switched it, unannounced. Now a timer of its own watches the installation and restarts the node when it is done.
void watch_install(void*) {
  const github_update::Progress p = github_update::progress();
  if (p.state == "done" && !g_ota_restart_scheduled) { g_ota_restart_scheduled = true; restart_after(2500); }
}
void start_install_watch() {
  static std::mutex watch_lock;
  std::lock_guard<std::mutex> guard(watch_lock);
  static esp_timer_handle_t timer = nullptr;
  if (timer == nullptr) {
    esp_timer_create_args_t args{};
    args.callback = &watch_install;
    args.name = "ota-watch";
    if (esp_timer_create(&args, &timer) != ESP_OK) return;
  }
  esp_timer_stop(timer);
  esp_timer_start_periodic(timer, 1000000ULL);   // it keeps looking: a new installation starts it again, and a restart ends it
}

// The look for a newer release runs in a task of its own (a TLS request to GitHub takes seconds and the web server has one thread): POST starts it, GET says how it stands.
esp_err_t post_ota_check(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  if (!github_update::start_check(board::kId)) return send_error(r, 409, "ota_busy");
  json::Writer w;
  w.begin_object().field("ok", true).field("started", true).end_object();
  return send_json(r, 200, w.str());
}

esp_err_t get_ota_check(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  const github_update::CheckProgress progress = github_update::check_progress();
  json::Writer w;
  w.begin_object().field("state", progress.state).field("ok", progress.state == "done");
  if (progress.state == "done") w.field("current_version", esp_app_get_description()->version).field("latest_version", progress.result.latest_version).field("update_available", progress.result.update_available);
  else if (progress.state == "failed") w.field("error", progress.result.error);
  w.end_object();
  return send_json(r, 200, w.str());
}

// The question to the server's store of firmware packages ("is there a version newer than mine?"): POST starts it, in a task of its own, only when somebody presses the button of the panel (never on
// a timer, and nothing is installed from the answer); GET says how it stands. The token the question carries is never given back: the answer holds only the notice.
esp_err_t post_store_check(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  const std::unique_ptr<config::Settings> s_held = settings_copy();
  const config::Settings& s = *s_held;
  const store_client::Started started = store_client::ask(s.firmware_store, s.mqtt.ca_pem, std::string(), board::kId, s.node_id);
  if (started == store_client::Started::kBusy) return send_error(r, 409, "store_busy");
  ESP_LOGI(kTag, "the store of firmware packages was asked about, started by \"%s\" (%s)", who.user.c_str(), started == store_client::Started::kStarted ? "asking" : "not asked: the settings do not allow it");
  json::Writer w;
  w.begin_object().field("ok", true).field("started", started == store_client::Started::kStarted).end_object();
  return send_json(r, 200, w.str());
}

esp_err_t get_store_check(httpd_req_t* r) {
  Who who;
  if (!require(r, who, false, false)) return ESP_OK;
  return send_json(r, 200, store_client::notice_json());
}

// The install runs in a task of its own (the download takes a while): this only starts it and the panel asks how far it is.
esp_err_t post_ota_install(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, true)) return ESP_OK;
  if (maintenance::busy()) return send_error(r, 409, "battery_busy");   // a battery operation is not cut
  // The task looks for the newest release and installs it: the request is answered at once.
  if (!github_update::start_latest(board::kId)) return send_error(r, 409, "ota_busy");
  ESP_LOGW(kTag, "installing the newest firmware from GitHub, started by \"%s\"", who.user.c_str());
  g_ota_restart_scheduled = false;
  start_install_watch();
  json::Writer w;
  w.begin_object().field("ok", true).field("started", true).end_object();
  return send_json(r, 200, w.str());
}

esp_err_t get_ota_progress(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  const github_update::Progress p = github_update::progress();
  // Once the new image is set to boot the node restarts, a moment after the panel has been told.
  if (p.state == "done" && !g_ota_restart_scheduled) { g_ota_restart_scheduled = true; restart_after(2500); }
  json::Writer w;
  w.begin_object().field("state", p.state).field("got", static_cast<long long>(p.got)).field("total", static_cast<long long>(p.total));
  if (!p.error.empty()) w.field("error", p.error);
  if (!p.version.empty()) w.field("version", p.version);
  w.end_object();
  return send_json(r, 200, w.str());
}

// ---- writing to a battery from the panel (core/battery_panel.hpp, main/battery_maintenance.cpp) ------------------------------------------------

namespace bp = armor::solar::battery::panel;

// The locks of every such request: an administrator, over HTTPS, with the writes on and the service password set, the node not paused. False when an error was sent.
bool battery_gate(httpd_req_t* r, Who& who) {
  if (!require(r, who, true, true)) return false;
  bp::Gate gate;
  gate.admin = true;
  gate.https = is_tls(r);
  maintenance::panel_flags(gate.enabled, gate.password);
  gate.working = node_control::working();
  const std::string why = bp::gate_refusal(gate);
  if (why.empty()) return true;
  if (why == "https_required") send_error(r, 403, "https_required");
  else if (why == "battery_write_disabled") send_error(r, 403, "battery_write_disabled");
  else if (why == "no_password") send_error(r, 409, "no_password");
  else send_error(r, 409, "node_paused");
  return false;
}

// The password of the person, asked again before anything is armed or written; wrong ones are counted like those of a login. False when an error was sent.
bool password_again(httpd_req_t* r, const Who& who, const std::string& password, int port) {
  if (same_password(r, who, password)) return true;
  maintenance::panel_note(who.user, port, "refused", "wrong_password");
  return false;
}

// The answer to an order: taken (its progress is asked for), or the refusal.
esp_err_t battery_answer(httpd_req_t* r, const std::string& why, int module = 0) {
  json::Writer w;
  w.begin_object();
  if (why.empty()) w.field("ok", true);
  else w.field("error", why);
  if (!why.empty() && module > 0) w.field("module", module);
  w.end_object();
  return send_json(r, why.empty() ? 202 : why == "too_many_orders" ? 429 : 409, w.str());
}

// The session as the battery's state knows it (a part of the token, never shown).
std::string session_mark(const Who& who) { return who.token.substr(0, 16); }

// What the page shows. Over plain HTTP it only says so: no reading of a battery goes out that way here.
esp_err_t get_battery(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  if (!is_tls(r)) {
    bool enabled = false, password = false;
    maintenance::panel_flags(enabled, password);
    json::Writer w;
    w.begin_object().field("https", false).field("enabled", enabled).field("password", password).end_object();
    return send_json(r, 200, w.str());
  }
  const long port = query_port(r);
  if (port < 1 || port > armor::solar::battery::Guard::kPorts) return send_error(r, 422, "invalid_port");
  const memory::ExternalScope in_psram;
  return send_json(r, 200, maintenance::panel_state(static_cast<int>(port), session_mark(who)));
}

esp_err_t get_battery_audit(httpd_req_t* r) {
  Who who;
  if (!require(r, who, true, false)) return ESP_OK;
  if (!is_tls(r)) return send_error(r, 403, "https_required");
  return send_json(r, 200, maintenance::panel_audit());
}

// arm, execute, cancel and the steps of a campaign.
esp_err_t post_battery(httpd_req_t* r, const std::string& action) {
  Who who;
  if (!battery_gate(r, who)) return ESP_OK;
  json::Value in;
  if (!read_json(r, in)) return ESP_OK;
  const int port = static_cast<int>(in.integer_or("port", 0, 1, 10));
  const std::string serial = in.string_or("serial", "");
  const std::string step = action == "campaign" ? in.string_or("action", "") : action;
  // giving up needs no password: it only ever stops something
  if (step != "cancel" && !password_again(r, who, in.string_or("password", ""), port)) return ESP_OK;
  if (action == "arm") {
    json::Value none;
    none.type = json::Type::kObject;
    const json::Value* params = in.get("params");
    return battery_answer(r, maintenance::panel_arm(who.user, session_mark(who), port, in.string_or("op", ""), params != nullptr && params->is_object() ? *params : none, serial));
  }
  if (action == "execute") return battery_answer(r, maintenance::panel_execute(who.user, session_mark(who), port, serial));
  if (action == "cancel") return battery_answer(r, maintenance::panel_cancel(who.user, port));
  int module = 0;
  const std::string why = maintenance::panel_campaign(who.user, session_mark(who), step, port, serial, module);
  return battery_answer(r, why, module);
}

// A firmware image for a battery: the raw .bin as the body, kept in the external memory only (never in flash, lost with a restart). A cut upload keeps nothing.
esp_err_t post_battery_image(httpd_req_t* r) {
  Who who;
  if (!battery_gate(r, who)) return ESP_OK;
  const node_control::UploadGuard upload_guard;
  std::string why;
  const std::shared_ptr<std::vector<std::uint8_t>> image = maintenance::panel_image_buffer(r->content_len, why);
  if (!image) return why == "bad_size" ? send_error(r, 413, "bad_size") : battery_answer(r, why);
  std::size_t got = 0;
  bodyguard::BodyClock pace(esp_timer_get_time(), bodyguard::upload_total_us(image->size()));
  while (got < image->size()) {
    if (pace.over(esp_timer_get_time())) return send_error(r, 408, "upload_stalled");
    const std::size_t want = image->size() - got < 2048 ? image->size() - got : 2048;
    const int n = httpd_req_recv(r, reinterpret_cast<char*>(image->data()) + got, want);
    if (n == HTTPD_SOCK_ERR_TIMEOUT) { if (pace.stalled(esp_timer_get_time())) return send_error(r, 408, "upload_stalled"); continue; }
    if (n <= 0) return send_error(r, 400, "upload_interrupted");
    pace.got_data(esp_timer_get_time());
    got += static_cast<std::size_t>(n);
  }
  why = maintenance::panel_image_keep(who.user, image);
  if (why.empty()) return send_ok(r);
  return why == "image_header" ? send_error(r, 422, "image_header") : battery_answer(r, why);
}

// ---- dispatch -----------------------------------------------------------------------------------------------------------------------

esp_err_t api_handler(httpd_req_t* r) {
  const std::string uri = r->uri;
  const std::string path = uri.substr(0, uri.find('?'));
  const std::string prefix = "/api/v1/";
  if (path.compare(0, prefix.size(), prefix) != 0) return send_error(r, 404, "not_found");
  const std::string route = path.substr(prefix.size());
  const int method = r->method;
  // The panel is for the house (or a VPN into it): a request from another network is refused, except the public look at the node's identity. A port opened by mistake on the router
  // therefore does not let the Internet try passwords here.
  if (!(method == HTTP_GET && route == "session") && !adminsrc::allowed(source_of(r), settings_copy()->admin_sources) && !gatewayrescue::admits_source(source_of(r))) return send_error(r, 403, "outside_network");
  if (method == HTTP_GET) {
    if (route == "session") return get_session(r);
    if (route == "status") return get_status(r);
    if (route == "wifi/scan") return get_wifi_scan(r);
    if (route == "config") return get_config(r);
    if (route == "config/export") return get_config_export(r);
    if (route == "ports") return get_ports(r);
    if (route == "readings") return get_readings(r);
    if (route == "can") return get_can(r);
    if (route == "equipment/copy") return get_equipment_copy(r);
    if (route == "ports/raw") return get_port_raw(r);
    if (route == "ports/ant-settings") return get_bms_settings(r);
    if (route == "ports/console") return get_console(r);
    if (route == "ports/probe") return get_probe(r);
    if (route == "ports/probe/log") return get_probe_log(r);
    if (route == "users") return get_users(r);
    if (route == "ble-pin") return get_ble_pin(r);
    if (route == "log") return get_log(r);
    if (route == "capture") return get_capture(r);
    if (route == "capture/frames") return get_capture_frames(r);
    if (route == "coredump") return get_coredump(r);
    if (route == "coredump/info") return get_coredump_info(r);
    if (route == "ota/check") return get_ota_check(r);
    if (route == "store/check") return get_store_check(r);
    if (route == "ota/progress") return get_ota_progress(r);
    if (route == "ota/copy") return get_ota_copy(r);
    if (route == "battery/maintenance") return get_battery(r);
    if (route == "battery/audit") return get_battery_audit(r);
  } else if (method == HTTP_POST) {
    if (route == "setup") return post_setup(r);
    if (route == "login") return post_login(r);
    if (route == "logout") return post_logout(r);
    if (route == "users") return post_user(r);
    if (route == "ports/ant-settings") return post_bms_settings(r);
    if (route == "ports/console") return post_console(r);
    if (route == "ports/forget_absent") return post_forget_absent(r);
    if (route == "ports/probe") return post_probe(r);
    if (route == "capture/clear") return post_capture_clear(r);
    if (route == "reboot") return post_reboot(r);
    if (route == "factory-reset") return post_factory_reset(r);
    if (route == "ota") return post_ota(r);
    if (route == "coredump/erase") return post_coredump_erase(r);
    if (route == "ota/switch") return post_ota_switch(r);
    if (route == "ota/copy") return post_ota_copy(r);
    if (route == "ota/install") return post_ota_install(r);
    if (route == "ota/check") return post_ota_check(r);
    if (route == "store/check") return post_store_check(r);
    if (route == "time") return post_time(r);
    if (route == "battery/arm") return post_battery(r, "arm");
    if (route == "battery/execute") return post_battery(r, "execute");
    if (route == "battery/cancel") return post_battery(r, "cancel");
    if (route == "battery/campaign") return post_battery(r, "campaign");
    if (route == "battery/image") return post_battery_image(r);
  } else if (method == HTTP_PUT) {
    if (route == "config") return put_config(r);
    if (route == "account") return put_account(r);
    if (route.compare(0, 6, "users/") == 0) return put_user(r, route.substr(6));
  } else if (method == HTTP_DELETE) {
    if (route.compare(0, 6, "users/") == 0) return delete_user(r, route.substr(6));
  }
  return send_error(r, 404, "not_found");
}

std::atomic<int> g_long_requests{0};
std::atomic<std::uint32_t> g_tls_pings_sent{0}, g_tls_pings_done{0};

// A request that does not end is said (req_watch.hpp).
esp_err_t watched_api_handler(httpd_req_t* r) {
  const std::string what = slowreq::label(r->method == HTTP_GET ? "GET" : "POST", r->uri);
  const bool long_one = slowreq::may_be_long(what) || what == "POST battery/image";
  if (long_one) ++g_long_requests;
  const esp_err_t result = reqwatch::run(r, is_tls(r), api_handler);
  if (long_one) --g_long_requests;
  return finish_body(r, result);
}

esp_err_t page_answer(httpd_req_t* r) {
  const std::string uri = r->uri;
  if (uri == "/app.js") return send_asset(r, app_js_gz_start, app_js_gz_end, "text/javascript");
  if (uri == "/style.css") return send_asset(r, style_css_gz_start, style_css_gz_end, "text/css");
  if (uri == "/readings.css") return send_asset(r, readings_css_gz_start, readings_css_gz_end, "text/css");
  if (uri == "/maintenance.js") return send_asset(r, maintenance_js_gz_start, maintenance_js_gz_end, "text/javascript");
  return send_asset(r, index_html_gz_start, index_html_gz_end, "text/html");
}

// In https mode the plain-HTTP port only sends the browser to the same address over HTTPS.
esp_err_t redirect_answer(httpd_req_t* r) {
  const std::string location = webpolicy::redirect_location(header(r, "Host"), r->uri);
  if (location.empty()) return send_error(r, 400, "bad_host");
  httpd_resp_set_status(r, "308 Permanent Redirect");
  httpd_resp_set_hdr(r, "Location", location.c_str());
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_send(r, nullptr, 0);
}

esp_err_t page_handler(httpd_req_t* r) { return finish_body(r, page_answer(r)); }
esp_err_t redirect_handler(httpd_req_t* r) { return finish_body(r, redirect_answer(r)); }

// A client that vanishes without closing (a phone out of range, a computer asleep) used to keep its place and its memory until another client pushed it out: TCP keep-alive finds it gone.
void keep_connections_checked(httpd_config_t& config) {
  config.keep_alive_enable = true;
  config.keep_alive_idle = 60;
  config.keep_alive_interval = 10;
  config.keep_alive_count = 3;
}

void register_handlers(httpd_handle_t server, bool redirect_only) {
  const httpd_method_t methods[] = {HTTP_GET, HTTP_POST, HTTP_PUT, HTTP_DELETE};
  if (redirect_only) {
    for (httpd_method_t method : methods) {
      httpd_uri_t any{};
      any.uri = "/*";
      any.method = method;
      any.handler = redirect_handler;
      httpd_register_uri_handler(server, &any);
    }
    return;
  }
  for (httpd_method_t method : methods) {
    httpd_uri_t api{};
    api.uri = "/api/*";
    api.method = method;
    api.handler = watched_api_handler;
    httpd_register_uri_handler(server, &api);
  }
  for (const char* path : {"/", "/app.js", "/style.css", "/readings.css", "/maintenance.js"}) {
    httpd_uri_t page{};
    page.uri = path;
    page.method = HTTP_GET;
    page.handler = page_handler;
    httpd_register_uri_handler(server, &page);
  }
}

restarthold::Hold g_restart_hold;              // only the restart timer's callback touches it
std::atomic<std::uint64_t> g_restart_due_ms{0};  // when the scheduled restart is due (0: none)

// The one door of every scheduled restart (the panel, the server's order, the update, the guard): while an operation on a battery is under way it is asked again later.
void restart_now(void*) {
  if (!g_restart_hold.may_restart(maintenance::busy(), static_cast<std::uint64_t>(esp_timer_get_time()) / 1000ULL)) {
    ESP_LOGW(kTag, "the restart waits: an operation on a battery is under way");
    restart_after(restarthold::kRetryMs);
    return;
  }
  network::disconnect_before_restart();
  esp_restart();
}
}  // namespace

void restart_after(unsigned delay_ms) {
  static std::mutex timer_lock;   // two handlers may ask at once: the timer is made once and started by one of them at a time
  std::lock_guard<std::mutex> guard(timer_lock);
  static esp_timer_handle_t timer = nullptr;
  if (timer == nullptr) {
    esp_timer_create_args_t args{};
    args.callback = &restart_now;
    args.name = "restart";
    if (esp_timer_create(&args, &timer) != ESP_OK) { esp_restart(); return; }
  }
  esp_timer_stop(timer);
  g_restart_due_ms = static_cast<std::uint64_t>(esp_timer_get_time()) / 1000ULL + delay_ms;
  esp_timer_start_once(timer, static_cast<std::uint64_t>(delay_ms) * 1000ULL);
}

bool restart_imminent() { return restarthold::imminent(g_restart_due_ms.load(), static_cast<std::uint64_t>(esp_timer_get_time()) / 1000ULL); }

bool long_request_running() { return g_long_requests.load() > 0; }

bool tls_task_answers() {
  if (g_tls_server == nullptr) return true;
  if (g_tls_pings_done.load() != g_tls_pings_sent.load()) return false;
  ++g_tls_pings_sent;
  if (httpd_queue_work(g_tls_server, [](void*) { ++g_tls_pings_done; }, nullptr) != ESP_OK) { --g_tls_pings_sent; return false; }
  return true;
}

TlsStatus tls_status() {
  TlsStatus s;
  s.mode = to_text(g_started_with.web);
  s.running = g_tls_server != nullptr;
  s.fingerprint = g_material.sha256;
  return s;
}

// The HTTPS server calls its `open_fn` after the handshake and ignores what it returns, so the memory gate closes the new session instead.
esp_err_t https_open_gate(httpd_handle_t server, int socket_fd) {
  if (!nodeguard::accept_gate_open()) httpd_sess_trigger_close(server, socket_fd);
  return ESP_OK;
}

bool start(const config::Settings& settings) {
  g_started_with = settings;
  reqwatch::start();
  const bool tls_wanted = webpolicy::serves_https(settings.web);
  const bool redirect = webpolicy::http_redirects(settings.web);
  bool tls_ok = false;
  if (tls_wanted) {
    // The certificate is made the first time (a second or two) and kept; without one the node falls back to plain HTTP rather than lose its panel.
    if (tlscert::load_or_create(settings.node_id, g_material)) {
      httpd_ssl_config_t ssl = HTTPD_SSL_CONFIG_DEFAULT();
      ssl.httpd.stack_size = 18432;   // the TLS handshake of a login needs most of it: 332 bytes were left of 10240, and 12288 overflowed on a board once the settings grew
      ssl.httpd.max_uri_handlers = 12;
      ssl.httpd.max_open_sockets = 4;
      ssl.httpd.lru_purge_enable = true;
      keep_connections_checked(ssl.httpd);
      ssl.httpd.open_fn = https_open_gate;   // no new connection while the internal memory is short (the guard)
      ssl.httpd.recv_wait_timeout = 10;
      ssl.httpd.send_wait_timeout = 10;
      ssl.httpd.ctrl_port = 32769;   // the plain server keeps the default control port
      ssl.httpd.uri_match_fn = httpd_uri_match_wildcard;
      ssl.servercert = reinterpret_cast<const uint8_t*>(g_material.certificate_pem.data());
      ssl.servercert_len = g_material.certificate_pem.size();
      ssl.prvtkey_pem = reinterpret_cast<const uint8_t*>(g_material.key_pem.data());
      ssl.prvtkey_len = g_material.key_pem.size();
      if (httpd_ssl_start(&g_tls_server, &ssl) == ESP_OK) {
        register_handlers(g_tls_server, false);
        tls_ok = true;
        ESP_LOGI(kTag, "the panel is also on port 443 (HTTPS), certificate SHA-256 %s", g_material.sha256.c_str());
      } else {
        g_tls_server = nullptr;
        ESP_LOGE(kTag, "the HTTPS server could not be started: the panel stays on plain HTTP");
      }
    }
  }
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.stack_size = 16384;   // 10240 overflowed on a board once the settings grew
  config.max_uri_handlers = 12;
  config.max_open_sockets = 4;
  config.lru_purge_enable = true;
  keep_connections_checked(config);
  config.open_fn = nodeguard::http_open_gate;   // no new connection while the internal memory is short (the guard)
  config.recv_wait_timeout = 10;
  config.send_wait_timeout = 10;
  config.uri_match_fn = httpd_uri_match_wildcard;
  if (httpd_start(&g_server, &config) != ESP_OK) { ESP_LOGE(kTag, "the web server could not be started"); return tls_ok; }
  register_handlers(g_server, redirect && tls_ok);   // never a redirect to a server that is not there
  ESP_LOGI(kTag, "the panel is on port 80%s", redirect && tls_ok ? " (it sends the browser to HTTPS)" : "");
  return true;
}

}  // namespace armor::web
