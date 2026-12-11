// ARMOR-NODE-SOLAR - asking the server's store of firmware packages whether a newer version exists for this node's type and board. Pure: tested on a computer.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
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
