// A.R.M.O.R. nodes - the second lock of the requests that can change what a node runs, or hand out its secrets: a firmware uploaded by hand, a change or a copy of the firmware slot, the
// download of the settings, a change of the address of the MQTT broker and any change that loosens one of these protections. The session of an administrator is not enough for them: the request must come over HTTPS and carry that
// person's password again. On by default (security.sensitive_lock). No sockets, no flash: the same code runs on the host in the tests.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "json.hpp"

namespace armor::sensitive {

// The header that carries the password again, percent-encoded (a header is ASCII; a password need not be).
inline constexpr const char* kPasswordHeader = "X-Armor-Password";
inline constexpr std::size_t kLongestPassword = 128;

// What to do with a request: let it through, refuse it ("https_required", "password_required"), or check the password it carries.
enum class Verdict { kOpen, kNeedsHttps, kNeedsPassword, kCheckPassword };

inline int hex_digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// The password out of the header. False for a broken escape, an empty or an over-long one, or a value with a byte a header should not carry.
inline bool decode_password(std::string_view encoded, std::string& out) {
  out.clear();
  for (std::size_t i = 0; i < encoded.size(); ++i) {
    const unsigned char u = static_cast<unsigned char>(encoded[i]);
    if (u < 0x20 || u > 0x7E) { out.clear(); return false; }
    if (encoded[i] != '%') { out += encoded[i]; }
    else {
      const int high = i + 2 < encoded.size() ? hex_digit(encoded[i + 1]) : -1;
      const int low = i + 2 < encoded.size() ? hex_digit(encoded[i + 2]) : -1;
      if (high < 0 || low < 0 || (high == 0 && low == 0)) { out.clear(); return false; }
      out += static_cast<char>(high * 16 + low);
      i += 2;
    }
    if (out.size() > kLongestPassword) { out.clear(); return false; }
  }
  return !out.empty();
}

inline Verdict decide(bool lock_on, bool https, std::string_view password_header, std::string& password) {
  password.clear();
  if (!lock_on) return Verdict::kOpen;
  if (!https) return Verdict::kNeedsHttps;
  if (!decode_password(password_header, password)) return Verdict::kNeedsPassword;
  return Verdict::kCheckPassword;
}

// The protections that are on now.
struct Protections {
  bool sensitive_lock = false;
  bool ota_require_sig = false;
  bool control_require_sig = false;
  bool battery_require_sig = false;
  bool ota_check_board = false;
  bool ota_require_board_mark = false;
  // The mode of the panel ("http", "both" or "https") and the networks that may use it, as they are now; empty when the caller does not say.
  std::string web_mode = {};
  std::string admin_sources = {};
  // The addresses (host and port) of the brokers saved now, the main one first, then the backups; empty when the caller does not say.
  std::vector<std::string> brokers = {};
};

// The addresses of the brokers of the settings (their `mqtt` member), the main one first: what Protections::brokers holds.
template <class Mqtt>
std::vector<std::string> broker_list(const Mqtt& mqtt) {
  std::vector<std::string> out{mqtt.uri};
  for (const auto& broker : mqtt.backup) out.push_back(broker.uri);
  return out;
}

// Whether the document points the node at another broker than the ones saved: whoever answers there is who the node obeys and reports to. Setting the first one is not a change.
inline bool moves_the_broker(const json::Value& document, const std::vector<std::string>& brokers) {
  if (brokers.empty() || brokers.front().empty()) return false;
  const json::Value* mqtt = document.get("mqtt");
  if (mqtt == nullptr || !mqtt->is_object()) return false;
  const json::Value* uri = mqtt->get("uri");
  if (uri != nullptr && uri->is_string() && uri->text != brokers.front()) return true;
  const json::Value* backup = mqtt->get("backup");
  if (backup == nullptr || !backup->is_array()) return false;
  for (const json::Value& entry : backup->items) {
    const json::Value* other = entry.is_object() ? entry.get("uri") : nullptr;
    if (other == nullptr || !other->is_string() || other->text.empty()) continue;
    bool known = false;
    for (const std::string& saved : brokers) known = known || saved == other->text;
    if (!known) return true;
  }
  return false;
}

// Whether the settings document of a save would switch off a protection that is on, or replace the key that signs the orders: such a save needs the same lock, or the lock could be
// switched off with the very session it is there to stop.
inline bool loosens(const json::Value& document, const Protections& now) {
  if (!document.is_object()) return false;
  const auto turns_off = [](const json::Value* section, const char* name, bool on) {
    if (!on || section == nullptr || !section->is_object()) return false;
    const json::Value* value = section->get(name);
    return value != nullptr && value->is_bool() && !value->boolean;
  };
  // The nodes keep the key of the orders and the switch of their signature in different sections: "security", "battery", "server" or the top of the document.
  const json::Value* security = document.get("security");
  const json::Value* battery = document.get("battery");
  const json::Value* server = document.get("server");
  if (turns_off(security, "sensitive_lock", now.sensitive_lock) || turns_off(security, "ota_require_sig", now.ota_require_sig) ||
      turns_off(security, "control_require_sig", now.control_require_sig) || turns_off(server, "control_require_sig", now.control_require_sig) ||
      turns_off(battery, "require_sig", now.battery_require_sig) || turns_off(security, "ota_check_board", now.ota_check_board) ||
      turns_off(security, "ota_require_board_mark", now.ota_require_board_mark))
    return true;
  if (!now.sensitive_lock) return false;
  if (moves_the_broker(document, now.brokers)) return true;
  // The key is replaced by writing it and erased by its "_clear" flag.
  for (const json::Value* section : {&document, security, battery, server}) {
    if (section == nullptr || !section->is_object()) continue;
    if (section->get("command_key") != nullptr) return true;
    const json::Value* clear = section->get("command_key_clear");
    if (clear != nullptr && clear->is_bool() && clear->boolean) return true;
  }
  // The panel: less HTTPS than now, or another list of the networks that may use it.
  const json::Value* web = document.get("web");
  if (web != nullptr && web->is_object()) {
    const json::Value* mode = web->get("mode");
    if (mode != nullptr && mode->is_string() && !now.web_mode.empty() && mode->text != now.web_mode && (mode->text == "http" || now.web_mode == "https")) return true;
    const json::Value* sources = web->get("admin_sources");
    if (sources != nullptr && sources->is_string() && sources->text != now.admin_sources) return true;
  }
  return false;
}

}  // namespace armor::sensitive
