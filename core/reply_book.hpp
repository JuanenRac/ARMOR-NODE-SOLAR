// ARMOR-NODE-SOLAR - what the equipment answered to the questions about itself (who it is, how it is set up), kept as it came for the copy an owner can export.
// Only answers of reading questions are put here. Nothing of the node's own settings is ever in it. Bounded: a book holds at most kMost answers of kMostText characters.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "json.hpp"

namespace armor::solar {

class ReplyBook {
 public:
  static constexpr std::size_t kMost = 32;
  static constexpr std::size_t kMostText = 700;

  // The latest answer to a question; a new question beyond the limit is not kept.
  void put(std::string_view ask, std::string_view answer) {
    std::string text;
    for (const char c : answer) {
      if (text.size() >= kMostText) break;
      if (c == '\n' || (c >= 0x20 && c < 0x7F)) text += c;
    }
    for (Entry& e : entries_) {
      if (e.ask != ask) continue;
      if (e.answer != text) { e.answer = std::move(text); ++version_; }
      return;
    }
    if (entries_.size() >= kMost) return;
    entries_.push_back({std::string(ask), std::move(text)});
    ++version_;
  }

  bool empty() const { return entries_.empty(); }
  std::size_t size() const { return entries_.size(); }
  std::uint32_t version() const { return version_; }   // changes when an answer is new or different

  // [{"ask":"QPIRI","answer":"..."}]
  std::string json() const {
    json::Writer w;
    w.begin_array();
    for (const Entry& e : entries_) w.begin_object().field("ask", e.ask).field("answer", e.answer).end_object();
    w.end_array();
    return w.str();
  }

 private:
  struct Entry { std::string ask, answer; };
  std::vector<Entry> entries_;
  std::uint32_t version_ = 0;
};

}  // namespace armor::solar
