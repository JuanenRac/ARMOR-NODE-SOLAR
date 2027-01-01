// ARMOR-NODE-SOLAR - asking the server's store of firmware packages whether a newer version exists for this node's type and board. Pure: tested on a computer.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// Off by default (setting `firmware_store_check`). The node asks ONLY when somebody presses "look for an update" on its panel (or Studio asks for it): never on a timer, never on its own.
// It only TELLS ("version X available"): it downloads and installs nothing from this answer, and the notice lives in RAM only (it is gone after a restart). The installation stays on the
// update path that exists today (Ed25519 signature of the manifest and SHA-256, both checked on the node).
//
// The request is  GET /api/v1/firmware/store/check?node_id=..&kind=..&board=..&version=..  with  Authorization: Bearer <the node's own token>  over HTTPS, trusting the certificate
// the node already pins for the server. The answer is  { enabled, update_available, current?, latest?: { id, version, sha256, size, signed, uploaded_at } }.
// This file builds the request path, reads and checks the answer and decides; the connection itself is the node's HTTPS client (main/), which is not here.
#pragma once
#include <cstddef>
#include <string>
#include <string_view>

#include "json.hpp"
#include "node_id.hpp"
#include "semver.hpp"

namespace armor::store_check {

constexpr const char* kSettingName = "firmware_store_check";
constexpr bool kDefaultEnabled = false;
constexpr const char* kPath = "/api/v1/firmware/store/check";
constexpr std::size_t kMaxPart = 64;          // kind, board and node id
constexpr std::size_t kMaxVersion = 32;       // "0.8.1.10" and a pre-release suffix fit with room to spare
constexpr std::size_t kMaxAnswer = 2048;      // the answer is a few hundred bytes: a longer one is not the store's

// The setting: true only when the document says `"firmware_store_check": true`; anything else (absent, null, 1, "true") is off.
inline bool enabled_in(const json::Value& settings) { return settings.bool_or(kSettingName, kDefaultEnabled); }

// A part of the address: lower-case letters, digits, '.', '_' and '-', nothing else (no '%', '/', '?', '&', space: nothing that could change the shape of the address).
inline bool part_is_valid(std::string_view part, std::size_t max = kMaxPart) {
  if (part.empty() || part.size() > max) return false;
  for (const char c : part) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    if (!ok) return false;
  }
  return true;
}

// The path with its query, or "" when any part is not valid (the node then does not ask at all). `version` is the one that runs now.
inline std::string request_path(std::string_view kind, std::string_view board, std::string_view version, std::string_view node_id) {
  if (!part_is_valid(kind) || !part_is_valid(board) || !part_is_valid(version, kMaxVersion) || !node_id_is_valid(node_id)) return "";
  std::string path = kPath;
  path += "?node_id="; path += node_id;
  path += "&kind="; path += kind;
  path += "&board="; path += board;
  path += "&version="; path += version;
  return path;
}

// The "Authorization" header value; "" when there is no token (a node without its token does not ask).
inline std::string bearer_header(std::string_view token) {
  if (token.empty() || token.size() > 256) return "";
  for (const char c : token) if (c <= ' ' || c == 0x7f) return "";
  return "Bearer " + std::string(token);
}

// ---- the node's settings for the question ----------------------------------------------------------------------------------------------------------------------------------------
// One section of the node's settings document:  "firmware_store": { "check": false, "url": "https://server:port", "token": "<secret>" }.
//   check  the switch (off by default): while it is off the node never asks, whatever else is set.
//   url    where the server is: https, a host and optionally a port, nothing else (no path, no query, no user name). The request path is added by request_path().
//   token  the node's own token at the server (a secret: sealed in flash like the other secrets, never given back to the panel, never written to the log or the diagnostic package; the panel
//          only learns that one is set). A node that already holds a token for the direct API (`remote.token`) may leave this empty and use that one (token_to_use).
// The certificate of the server is checked against the authority the node already keeps for its broker (mqtt.ca_pem), and against nothing else.
constexpr const char* kSection = "firmware_store";
constexpr std::size_t kMaxUrl = 200;
constexpr std::size_t kMinToken = 20;
constexpr std::size_t kMaxToken = 64;

struct Setup {
  bool check = kDefaultEnabled;
  std::string url;
  std::string token;
};

// "https://host", "https://host:8443" or the same with one closing '/': a host of letters, digits, '.' and '-' (or an IPv4 address) and a port from 1 to 65535. Anything else is not a server address.
inline bool url_is_valid(std::string_view url) {
  constexpr std::string_view scheme = "https://";
  if (url.size() <= scheme.size() || url.size() > kMaxUrl || url.substr(0, scheme.size()) != scheme) return false;
  std::string_view rest = url.substr(scheme.size());
  if (!rest.empty() && rest.back() == '/') rest.remove_suffix(1);
  const std::size_t colon = rest.find(':');
  const std::string_view host = rest.substr(0, colon);
  if (host.empty() || host.size() > 100 || host.front() == '.' || host.front() == '-' || host.back() == '.' || host.back() == '-') return false;
  for (const char c : host) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
    if (!ok) return false;
  }
  if (colon == std::string_view::npos) return true;
  const std::string_view port = rest.substr(colon + 1);
  if (port.empty() || port.size() > 5) return false;
  long number = 0;
  for (const char c : port) { if (c < '0' || c > '9') return false; number = number * 10 + (c - '0'); }
  return number >= 1 && number <= 65535;
}

// The address without its closing '/', ready for request_path() to be added to; "" when it is not a valid address.
inline std::string base_url(std::string_view url) {
  if (!url_is_valid(url)) return "";
  std::string out(url);
  if (out.back() == '/') out.pop_back();
  return out;
}

// A token that can travel in a header without being quoted and cannot be guessed: 20 to 64 characters of letters, digits and - _ . ~ + / =.
inline bool token_is_valid(std::string_view token) {
  if (token.size() < kMinToken || token.size() > kMaxToken) return false;
  for (const char c : token) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~' || c == '+' || c == '/' || c == '=';
    if (!ok) return false;
  }
  return true;
}

// The token the question carries: the one of this section, or `fallback` (the node's `remote.token`, where it has one) when this one is empty.
inline std::string_view token_to_use(const Setup& setup, std::string_view fallback) { return setup.token.empty() ? fallback : std::string_view(setup.token); }

// Reads the section of a settings document into `out`; `bad(path, code)` is called for each thing wrong ("invalid", "too_long"). An absent section changes nothing; an absent or empty token keeps
// the stored one ("token_clear": true erases it), as every secret of the settings does.
template <typename Bad>
inline void read_setup(const json::Value& document, Setup& out, Bad&& bad) {
  const json::Value* section = document.get(kSection);
  if (section == nullptr) return;
  if (!section->is_object()) { bad(std::string(kSection), "invalid"); return; }
  if (const json::Value* check = section->get("check")) {
    if (!check->is_bool()) bad(std::string(kSection) + ".check", "invalid"); else out.check = check->boolean;
  }
  if (const json::Value* url = section->get("url")) {
    if (!url->is_string()) bad(std::string(kSection) + ".url", "invalid");
    else if (url->text.size() > kMaxUrl) bad(std::string(kSection) + ".url", "too_long");
    else {
      if (url->text != out.url) out.token.clear();   // a token belongs to the store it was given for: it is not sent to another address
      out.url = url->text;
    }
  }
  if (section->bool_or("token_clear", false)) {
    out.token.clear();
  } else if (const json::Value* token = section->get("token")) {
    if (!token->is_string()) bad(std::string(kSection) + ".token", "invalid");
    else if (token->text.size() > kMaxToken) bad(std::string(kSection) + ".token", "too_long");
    else if (!token->text.empty()) out.token = token->text;
  }
}

// What is wrong with the settings as a whole ("invalid" for an address or a token of the wrong shape, "required" for the switch on with no address).
template <typename Bad>
inline void check_setup(const Setup& setup, Bad&& bad) {
  if (!setup.url.empty() && !url_is_valid(setup.url)) bad(std::string(kSection) + ".url", "invalid");
  if (!setup.token.empty() && !token_is_valid(setup.token)) bad(std::string(kSection) + ".token", "invalid");
  if (setup.check && setup.url.empty()) bad(std::string(kSection) + ".url", "required");
}

// The section as the document keeps it. `secrets`: true writes the token (for the flash); false only says whether one is set (for the panel, the export and the diagnostic package).
inline void write_setup(json::Writer& w, const Setup& setup, bool secrets) {
  w.key(kSection).begin_object().field("check", setup.check).field("url", setup.url);
  if (secrets) w.field("token", setup.token); else w.field("token_set", !setup.token.empty());
  w.end_object();
}

// Whether the node can ask, and if not, what is missing (in the order a person would fix it).
enum class Ready { kReady, kOff, kNoUrl, kNoCa, kNoToken };
inline Ready readiness(const Setup& setup, std::string_view ca_pem, std::string_view fallback_token) {
  if (!setup.check) return Ready::kOff;
  if (base_url(setup.url).empty()) return Ready::kNoUrl;
  if (ca_pem.empty()) return Ready::kNoCa;
  if (!token_is_valid(token_to_use(setup, fallback_token))) return Ready::kNoToken;
  return Ready::kReady;
}
// The reason the notice gives when the node cannot ask (the panel has a text for each).
inline const char* not_ready_reason(Ready r) {
  switch (r) {
    case Ready::kNoUrl: return "no_url";
    case Ready::kNoCa: return "no_ca";
    case Ready::kNoToken: return "no_token";
    default: return "off";
  }
}

// The kind of the type the server keeps ("radar", "solar", "electrical", "alarm", "hmi") from the prefix of this project's release files ("armor_radar"); "" when it is not that shape.
inline std::string kind_of_prefix(std::string_view prefix) {
  constexpr std::string_view head = "armor_";
  if (prefix.size() <= head.size() || prefix.substr(0, head.size()) != head) return "";
  const std::string kind(prefix.substr(head.size()));
  return part_is_valid(kind) ? kind : "";
}

struct Latest {
  std::string id, version, sha256;
  long long size = 0;
};

struct Answer {
  bool enabled = false;           // the store is on at the server
  bool update_available = false;  // what the server says; the node decides by comparing the versions itself
  bool has_latest = false;
  Latest latest;
};

inline bool is_sha256_hex(std::string_view text) {
  if (text.size() != 64) return false;
  for (const char c : text) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}

// Reads the server's answer. False for a text that is not the answer (too long, not JSON, `enabled` missing, or a `latest` that is not whole and well formed): nothing is then believed.
// A `latest` that is present must carry a valid version, a SHA-256 in lower-case hexadecimal and a size, and its id must be "<kind>:<board>:<version>" for what was asked.
inline bool parse_answer(std::string_view text, std::string_view kind, std::string_view board, Answer& out) {
  out = Answer{};
  if (text.empty() || text.size() > kMaxAnswer) return false;
  json::Value root;
  if (!json::parse(text, root) || !root.is_object()) return false;
  const json::Value* enabled = root.get("enabled");
  if (enabled == nullptr || !enabled->is_bool()) return false;
  out.enabled = enabled->boolean;
  out.update_available = root.bool_or("update_available", false);
  const json::Value* latest = root.get("latest");
  if (latest == nullptr || latest->type == json::Type::kNull) return true;
  if (!latest->is_object()) { out = Answer{}; return false; }
  Latest l;
  l.id = latest->string_or("id", "");
  l.version = latest->string_or("version", "");
  l.sha256 = latest->string_or("sha256", "");
  l.size = latest->integer_or("size", -1, 0, 64LL * 1024 * 1024);
  const std::string expected_id = std::string(kind) + ":" + std::string(board) + ":" + l.version;
  if (!part_is_valid(l.version, kMaxVersion) || !is_sha256_hex(l.sha256) || l.size <= 0 || l.id != expected_id) { out = Answer{}; return false; }
  out.latest = l;
  out.has_latest = true;
  return true;
}

enum class State {
  kIdle,          // never asked since the start
  kOff,           // the setting is off on this node: nothing was asked
  kStoreOff,      // the server's store is off
  kUpToDate,      // nothing newer is kept
  kNewer,         // a newer version is kept: "version X available"
  kFailed,        // the question did not get a usable answer
};

// Newer only when the store is on, it names a version and that version is STRICTLY newer than the running one by the comparison of versions here (the server's own flag is a hint, never
// the proof: a version that is not a plain release, or older, or the same, is never offered, whatever the flag says).
inline State decide(std::string_view running_version, const Answer& answer) {
  if (!answer.enabled) return State::kStoreOff;
  if (!answer.has_latest) return State::kUpToDate;
  return semver::is_newer(answer.latest.version, running_version) ? State::kNewer : State::kUpToDate;
}

// Why the question failed, from the HTTP status the server gave (0: the connection or the answer failed).
inline const char* failure_for_status(int status) {
  if (status == 0) return "unreachable";
  if (status == 401) return "unauthorized";
  if (status == 403) return "store_off_or_forbidden";
  if (status == 404) return "not_offered";
  if (status == 429) return "too_many_requests";
  if (status >= 500) return "server_error";
  return "unexpected_status";
}

inline const char* state_name(State s) {
  switch (s) {
    case State::kIdle: return "idle";
    case State::kOff: return "off";
    case State::kStoreOff: return "store_off";
    case State::kUpToDate: return "up_to_date";
    case State::kNewer: return "newer";
    case State::kFailed: return "failed";
  }
  return "idle";
}

// What the node remembers, in RAM only: the last result of the last question. The panel shows "version X available" from it (the words are the panel's, in its eight languages).
class Notice {
 public:
  // The setting is off: the node does not ask, and says so.
  void off() { reset(State::kOff); }
  void failed(const char* reason) { reset(State::kFailed); reason_ = reason != nullptr ? reason : "unexpected_status"; }
  // The settings do not let the node ask: off says so, anything else is the first thing missing.
  void not_ready(Ready r) { if (r == Ready::kOff) off(); else failed(not_ready_reason(r)); }
  void answered(std::string_view running_version, const Answer& answer) {
    reset(decide(running_version, answer));
    if (state_ == State::kNewer) { version_ = answer.latest.version; sha256_ = answer.latest.sha256; }
  }
  // Forgets everything, as a restart does.
  void clear() { reset(State::kIdle); }

  State state() const { return state_; }
  bool newer() const { return state_ == State::kNewer; }
  const std::string& version() const { return version_; }
  const std::string& sha256() const { return sha256_; }
  const std::string& reason() const { return reason_; }

  // For the panel: {"state":"newer","version":"0.8.1.0"}; the SHA-256 is added only for a newer version (the installation checks it again on its own).
  std::string to_json() const {
    std::string out = "{\"state\":" + json::quote(state_name(state_));
    if (state_ == State::kNewer) out += ",\"version\":" + json::quote(version_) + ",\"sha256\":" + json::quote(sha256_);
    if (state_ == State::kFailed) out += ",\"reason\":" + json::quote(reason_);
    return out + "}";
  }

 private:
  void reset(State s) { state_ = s; version_.clear(); sha256_.clear(); reason_.clear(); }
  State state_ = State::kIdle;
  std::string version_, sha256_, reason_;
};

}  // namespace armor::store_check
