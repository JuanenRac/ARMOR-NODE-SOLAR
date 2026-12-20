// ARMOR-NODE-SOLAR - which of the two application slots may be started by hand. An upload can leave in the idle slot an image whose signature was never checked, so a slot is only started when
// what it holds now is proved: the signature of the releases over its manifest (project, the board of THIS node, version and the hash computed from the flash now), or the very bytes
// of an image that already ran on this node and was confirmed. Nothing stored is believed on its own. Pure: tested on a computer.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <string>
#include <string_view>

#include "fw_trust.hpp"
#include "json.hpp"

namespace armor::slots {

// What the node keeps about a slot, written when an image is installed or copied there and when the one that runs is confirmed.
struct Record {
  std::string sha256;      // of the image the record speaks of
  std::string signature;   // the text of its `.sig2`, "" when none came with it (written by cable)
  bool ran = false;        // these bytes ran on this node and were confirmed
};

// What is in a slot now, read from the flash.
struct Image {
  bool present = false;    // a description of an application could be read
  std::string project, version;
  std::string hash;        // of the whole image, "" when it is not a whole one
};

inline std::string record_json(const Record& record) {
  json::Writer w;
  w.begin_object().field("sha256", record.sha256).field("signature", record.signature).field("ran", record.ran).end_object();
  return w.str();
}

inline Record read_record(std::string_view text) {
  Record record;
  json::Value document;
  if (!json::parse(text, document) || !document.is_object()) return record;
  record.sha256 = document.string_or("sha256", "");
  record.signature = document.string_or("signature", "");
  record.ran = document.bool_or("ran", false);
  return record;
}

// "" when the slot may be started; otherwise the first reason that stops it. `board` is the variant of this node (board::kId); `signed_ok` is the check of the releases' signature.
template <typename SignedOk>
std::string refusal(const Image& image, const Record& record, const std::string& board, const std::string& running_project, SignedOk signed_ok) {
  if (!image.present) return "slot_empty";
  if (image.project != running_project) return "other_program";
  if (image.hash.empty()) return "image_invalid";
  if (record.ran && record.sha256 == image.hash) return "";
  if (!record.signature.empty() && signed_ok(image.project, board, image.version, image.hash, record.signature)) return "";
  return "not_verified";
}

inline std::string refusal(const Image& image, const Record& record, const std::string& board, const std::string& running_project) {
  return refusal(image, record, board, running_project, fw_trust::manifest_signature_ok);
}

// The record of an image that has just been confirmed (or copied from the one that runs): the signature it came with is kept when it is the same image.
inline Record confirmed(const Record& before, const std::string& hash) {
  return {hash, before.sha256 == hash ? before.signature : std::string(), true};
}

}  // namespace armor::slots
