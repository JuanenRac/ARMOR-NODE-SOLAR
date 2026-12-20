// ARMOR-NODE-SOLAR - what the node keeps in flash about a firmware update of a battery that did not end well, so that a restart in the middle of it does not lose the way to resume it.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// A battery whose firmware update is cut (a restart, a power cut, a failure) stays in its bootloader and answers nothing until the SAME image is sent again: that is a "resume", which needs to know
// whose battery it was and which image (FailedUpdate, core/battery_ops.hpp). That record lived in memory only. Now the node writes it to flash BEFORE the first byte of an image is sent
// (failed_update_begun), and the end of the update replaces it with what it was or with nothing (failed_update_ended). A record found at the start is only an offer: a resume still needs the battery to
// say it is in its bootloader, the same serial number typed and the same image (resume_check). No hardware, no flash here: only the rules and the text kept.
#pragma once
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "battery_runner.hpp"
#include "json.hpp"

namespace armor::solar::battery {

// The record to keep before the first byte of the image goes out: the update of this plan is under way. It is what the end of the update would also make if it ended badly after writing (so the
// two never differ): the count of resumes goes up only when it is the same battery and the same image as the last record.
inline FailedUpdate failed_update_begun(const FailedUpdate& before, const Plan& plan) {
  const bool again = before.valid && before.image_crc32 == plan.image_crc32 && before.identity.serial == plan.expected.serial;
  return FailedUpdate{true, plan.expected, plan.image_size, plan.image_crc32, again ? before.resumes + 1 : 0};
}

// What the port keeps when an update ends: nothing after a good one; the record of the try when it wrote something and did not end well; what it had before when nothing was written.
inline FailedUpdate failed_update_ended(const FailedUpdate& before, const Plan& plan, const RunResult& result) {
  if (result.outcome == "ok") return FailedUpdate{};
  if (result.wrote) return failed_update_begun(before, plan);
  return before;
}

// ---- the text kept in flash ---------------------------------------------------------------------------------------------------------------------

constexpr int kResumeFormat = 1;
constexpr std::size_t kResumeTextMax = 48;   // no text of a battery is longer; a longer one in the flash is damage

namespace detail {
inline std::string resume_text(const json::Value& member, std::string_view name) {
  std::string text = member.string_or(name, "");
  if (text.size() > kResumeTextMax) text.resize(kResumeTextMax);
  return text;
}
}  // namespace detail

// The records of the ports (index 0 is port 1), the valid ones only. `count` is the number of ports. When `instead` is given it is the record of port `instead_port` in place of the one in the list (the
// text of what is about to be kept, made without copying the whole list on a small stack).
inline std::string failed_updates_to_json(const FailedUpdate* records, std::size_t count, int instead_port = 0, const FailedUpdate* instead = nullptr) {
  json::Writer w;
  w.begin_object().field("v", kResumeFormat).key("ports").begin_array();
  for (std::size_t i = 0; i < count; ++i) {
    const FailedUpdate& f = (instead != nullptr && instead_port == static_cast<int>(i + 1)) ? *instead : records[i];
    if (!f.valid) continue;
    const Identity& id = f.identity;
    w.begin_object().field("port", static_cast<int>(i + 1)).field("model", id.model).field("board", id.board).field("board_version", id.board_version).field("soft_version", id.soft_version)
        .field("main_soft_version", id.main_soft_version).field("serial", id.serial).field("specification", id.specification).field("capacity_ah", id.capacity_ah).field("cells", id.cells)
        .field("image_size", static_cast<long long>(f.image_size)).field("image_crc32", static_cast<long long>(f.image_crc32)).field("resumes", f.resumes).end_object();
  }
  w.end_array().end_object();
  return w.str();
}

// Reads the text back into `records` (all of them made empty first). False when the text is not what this file writes (another format, damaged): then every record is empty, never half of them. One
// record that makes no sense (a port that does not exist, a size or a CRC outside what an image can be, a repeated port) makes the whole text refused.
inline bool failed_updates_from_json(std::string_view text, FailedUpdate* records, std::size_t count) {
  for (std::size_t i = 0; i < count; ++i) records[i] = FailedUpdate{};
  json::Value document;
  if (!json::parse(text, document) || !document.is_object()) return false;
  if (document.integer_or("v", 0, 0, 1000) != kResumeFormat) return false;
  const json::Value* ports = document.get("ports");
  if (ports == nullptr || !ports->is_array() || ports->items.size() > count) return false;
  std::vector<FailedUpdate> found(count);
  for (const json::Value& entry : ports->items) {
    if (!entry.is_object()) return false;
    const long long port = entry.integer_or("port", 0, 1, static_cast<long long>(count));
    const long long size = entry.integer_or("image_size", 0, static_cast<long long>(kImageMinBytes), static_cast<long long>(kImageMaxBytes));
    const long long crc = entry.integer_or("image_crc32", -1, 0, 4294967295LL);
    const long long resumes = entry.integer_or("resumes", -1, 0, kMaxResumes);
    if (port == 0 || size == 0 || crc < 0 || resumes < 0) return false;
    FailedUpdate& f = found[static_cast<std::size_t>(port - 1)];
    if (f.valid) return false;
    f.valid = true;
    f.identity.valid = true;
    f.identity.model = detail::resume_text(entry, "model");
    f.identity.board = detail::resume_text(entry, "board");
    f.identity.board_version = detail::resume_text(entry, "board_version");
    f.identity.soft_version = detail::resume_text(entry, "soft_version");
    f.identity.main_soft_version = detail::resume_text(entry, "main_soft_version");
    f.identity.serial = detail::resume_text(entry, "serial");
    f.identity.specification = detail::resume_text(entry, "specification");
    f.identity.capacity_ah = static_cast<int>(entry.integer_or("capacity_ah", -1, -1, 100000));
    f.identity.cells = static_cast<int>(entry.integer_or("cells", -1, -1, 1000));
    f.image_size = static_cast<std::size_t>(size);
    f.image_crc32 = static_cast<std::uint32_t>(crc);
    f.resumes = static_cast<int>(resumes);
  }
  for (std::size_t i = 0; i < count; ++i) records[i] = found[i];
  return true;
}

}  // namespace armor::solar::battery
