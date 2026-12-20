// ARMOR-NODE-SOLAR - what the equipment answered to the questions about itself (who it is, how it is set up), kept as it came for the copy an owner can export.
// Only answers of reading questions are put here. Nothing of the node's own settings is ever in it. Bounded: a book holds at most kMost answers of kMostText characters.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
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
  static constexpr std::size_t kMostLong = 1600;   // the most any answer may be given room for (see put)

  // The latest answer to a question; a new question beyond the limit is not kept.
  // `most` is how long the kept answer may be: a longer one is cut (the answer of `pwrsys` of a stack of eight modules is longer than the usual one).
  void put(std::string_view ask, std::string_view answer, std::size_t most = kMostText) {
    if (most > kMostLong) most = kMostLong;
    std::string text;
    for (const char c : answer) {
      if (text.size() >= most) break;
      if (c == '\n' || (c >= 0x20 && c < 0x7F)) text += c;
    }
    for (std::size_t i = 0; i < entries_.size(); ++i) {
      Entry& e = entries_[i];
      if (ask_of(e) != ask) continue;
      if (answer_of(e) == text) return;
      const int grown = static_cast<int>(text.size()) - static_cast<int>(e.length);
      all_.replace(e.at + e.ask, e.length, text);
      e.length = static_cast<std::uint16_t>(text.size());
      for (std::size_t j = i + 1; j < entries_.size(); ++j) entries_[j].at = static_cast<std::uint16_t>(entries_[j].at + grown);
      ++version_;
      return;
    }
    if (entries_.size() >= kMost) return;
    // One block above 4 KB for all the answers: a block of that size goes to the external RAM of the board, many small strings would fill the internal one.
    if (all_.capacity() < kBlock) all_.reserve(kBlock);
    entries_.push_back({static_cast<std::uint16_t>(all_.size()), static_cast<std::uint16_t>(ask.size()), static_cast<std::uint16_t>(text.size())});
    all_ += ask;
    all_ += text;
    ++version_;
  }

  // Whether a question has an answer kept already (so an answer that only needs to be taken once is not written again).
  bool has(std::string_view ask) const {
    for (const Entry& e : entries_) if (ask_of(e) == ask) return true;
    return false;
  }
  bool empty() const { return entries_.empty(); }
  std::size_t size() const { return entries_.size(); }
  std::uint32_t version() const { return version_; }   // changes when an answer is new or different

  // [{"ask":"QPIRI","answer":"..."}]
  std::string json() const {
    json::Writer w;
    w.begin_array();
    for (const Entry& e : entries_) w.begin_object().field("ask", ask_of(e)).field("answer", answer_of(e)).end_object();
    w.end_array();
    return w.str();
  }

 private:
  static constexpr std::size_t kBlock = 4608;
  struct Entry { std::uint16_t at, ask, length; };   // where the question starts in all_, its length and the length of the answer after it
  std::string_view ask_of(const Entry& e) const { return std::string_view(all_).substr(e.at, e.ask); }
  std::string_view answer_of(const Entry& e) const { return std::string_view(all_).substr(e.at + e.ask, e.length); }
  std::vector<Entry> entries_;
  std::string all_;
  std::uint32_t version_ = 0;
};

}  // namespace armor::solar
