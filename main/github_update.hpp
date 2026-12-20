// ARMOR-NODE-SOLAR - checking GitHub's own releases for a newer firmware and installing it, next to the existing manual upload (web_server.cpp's
// /api/v1/ota): both end up in the same OTA slot through the same esp_ota_* calls, this one just gets its bytes from the Internet instead
// of the panel's own upload. Nothing here replaces the manual path - a board with no Internet route, or a fleet an operator wants to hold
// back, still updates exactly as it always has.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

#include "esp_partition.h"

namespace armor::github_update {

// The repository releases are read from. Which file of a release is this board's image (and its SHA-256) is core/release_assets.hpp's: a node installs a release only when the
// image it downloaded has exactly the hash the release publishes - a truncated, altered or mixed-up download is refused.
constexpr const char* kRepo = "JuanenRac/ARMOR-NODE-SOLAR";

struct CheckResult {
  bool ok = false;             // false: `error` says why (network, no release, no matching asset...)
  std::string error;
  std::string latest_version;  // the release's own tag, without a leading "v"
  std::string asset_url;       // empty when the latest release has no armor_solar.bin attached
  std::string sha256;          // the hash the release publishes for it (64 lowercase hex digits); empty when it publishes none
  std::string signature_url;   // the `<image>.sig2` next to it: the signature of its manifest (empty when the release has none)
  std::string board;           // the board the offer is for: the manifest names it
  bool update_available = false;
};

// Asks GitHub's API for the newest release and compares it to the running firmware; `board_id` (board::kId) says which image is this node's. Blocks for the duration of the HTTPS request.
CheckResult check(const char* board_id);

struct InstallResult {
  bool ok = false;
  std::string error;
  std::string version;
  std::size_t bytes = 0;
};

// The install runs in a task of its own so the panel can show how far it is: start() returns at once, progress() says where it stands. `state` is
// "idle", "downloading", "verifying", "done" or "failed" (with `error`); a "done" install has already set the new image to boot and the caller restarts.
struct Progress {
  std::string state = "idle";
  std::size_t got = 0;
  std::size_t total = 0;
  std::string error;
  std::string version;
};
Progress progress();

// Up to `size` bytes of an image into `out`; the number read, 0 at the end, negative on an error.
using Reader = std::function<int(std::uint8_t* out, std::size_t size)>;

// Installs an image of `total` bytes that does not come from GitHub (the ARMOR server, the microSD card) into the other slot. It is set to boot only when it is of this program, newer than the one that
// runs (and of `expected_version` when one is given) and `signature` is the one of its manifest for this board, with the key of the releases. Does not restart.
InstallResult install_stream(const std::string& board, const std::string& signature, std::size_t total, const Reader& read, const std::string& expected_version);

// Runs such an install in a task of its own, shown by progress() like one from GitHub. False when an install or a copy is already running.
bool start_install(std::function<InstallResult()> run);

// Copies the firmware that runs into the other slot (ota_0 <-> ota_1), so both hold the same version: a copy to fall back to, or to keep when the other
// slot is about to be used for something else. It runs in a task of its own like an install; the running slot is only read, the other one is erased and
// written, the image is checked at the end and nothing is set to boot (switching slots is a separate step). `state` is "idle", "copying", "done" or "failed".
struct CopyProgress {
  std::string state = "idle";
  std::size_t done = 0;
  std::size_t total = 0;
  std::string error;
  std::string version;
};
// The look for a newer release (and the install of it) in a task of their own: the web server has one thread, and a request to GitHub over TLS takes seconds, during which the panel
// would not answer. `start_check` returns at once; `check_progress` says "idle", "checking", "done" or "failed" and, when it is done, what was found. `start_latest` checks and then
// installs what it found, all in the task (progress() tells how far the install is).
struct CheckProgress {
  std::string state = "idle";
  CheckResult result;
};
bool start_check(const char* board_id);
CheckProgress check_progress();
bool start_latest(const char* board_id);

bool start_copy();   // false when an install or a copy is already running
CopyProgress copy_progress();
// Changes every time a slot is written: whoever caches what a slot holds starts again when it changes.
unsigned slot_generation();

// ---- the two slots (core/slot_trust.hpp) ----
// A slot is started by hand only when what it holds is proved; an image that is refused, or whose writing was cut, is made unable to start (its first sector is erased). Never the slot
// that runs.
// "" when the other slot may be set to start, or why not ("slot_empty", "wrong_firmware", "image_invalid", "not_verified", "on_probation"). Reads the whole slot: call it between begin_ and end_manual_write.
std::string switch_refusal(const char* board_id);
// The image that runs is not confirmed yet: the other slot is the way back, so it is neither switched to nor written over.
bool on_probation();
// Writes down that the image that runs is a good one. Called by app_main once it has been confirmed (or, for a start that was not on probation, once the panel has stayed up).
void remember_running();

// One write of the other slot, from the moment it is opened: what was known of it is forgotten, and unless `accept` is called the image in it is erased when this goes away.
class SlotWrite {
 public:
  explicit SlotWrite(const esp_partition_t* slot);
  ~SlotWrite();
  SlotWrite(const SlotWrite&) = delete;
  SlotWrite& operator=(const SlotWrite&) = delete;
  // The image was taken: `sha256` of the whole of it and the signature of its manifest that came with it ("" when none did).
  void accept(const std::string& sha256, const std::string& signature);

 private:
  const esp_partition_t* slot_;
  bool accepted_ = false;
};

// The manual upload of the panel writes the same slot as an installation from GitHub and a copy of the slot: only one of them at a time. `begin_manual_write` is false while another is running;
// the caller calls `end_manual_write` when it is done (and the sizes known of the slot are forgotten, as it has been written).
bool begin_manual_write();
void end_manual_write();

// A firmware is being written to the other slot (an installation from GitHub, an upload or a copy of the running one): what the status LED shows in violet.
bool writing();

// Downloads what check() offered (and only that: the address must be one of this repository's own release files) straight into the next OTA slot - the same checks as an upload (minimum
// size, the image's own magic byte, the project name) plus three more: the image must hash to the hash the release publishes; the version inside it must be the release's own and newer than
// the one that runs (an old image, legitimately signed, cannot be installed again); and the signature of the manifest (project, board, version, hash) must verify with the key of the
// releases. Only then is it set to boot. Does not restart; the caller decides when. One install at a time: a second call while one runs is refused ("ota_busy").
InstallResult install(const CheckResult& offer);

}  // namespace armor::github_update
