// ARMOR-NODE-SOLAR - reading the history a Pylontech battery keeps itself (its console's `datalist history`), once, when the server asks for it.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// A Pylontech battery keeps one point every 1800 s (voltage, current, temperatures, lowest and highest cell, charge, states) and its console prints them as a table, a page at a time:
// after each page it waits with "Press [Enter] to be continued,other key to exit". This reads that table on demand, never on a schedule (the table has thousands of rows), between
// two readings of the port: the poller waits meanwhile and goes on afterwards.
//
// It only reads. The one command it sends is built from the console's list of readings (console::allowed, the same list the panel's console question uses) and is refused if
// that list does not take it; besides it, only the two keys of the pager are ever sent: Enter for the next page and Escape to leave the table. Nothing that writes, nothing typed
// by a person. A limit of points and of time (the node's settings) ends it in any case, and what was read before stays.
//
// The rows are handed over as they come (at most `kPiece` at a time) so that the node never keeps the whole table: a page is parsed line by line and its text dropped.
// It touches no hardware: the firmware sends what `next_tx` returns and gives `on_rx` what arrives. Nothing here has run against a real battery.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "armor_wire.hpp"
#include "console_probe.hpp"
#include "json.hpp"
#include "pylontech.hpp"

namespace armor::solar::history {

// The settings of the node (battery_history in the configuration file): the most points a request may read, the most seconds it may last, and how long the battery may stay silent.
struct Limits {
  int max_points = 96;     // two days at one point every 1800 s; 1 to 512
  int timeout_s = 120;     // the whole reading; 10 to 600
  int quiet_s = 10;        // no byte from the battery for this long ends it; 2 to 60
};

constexpr std::size_t kPiece = 32;          // the most points of one message (the contract's limit)
constexpr std::size_t kMaxLine = 4096;      // a history row of a stack of sixteen cells is some 700 characters; a longer line is noise and is dropped
constexpr std::uint8_t kEnter = '\r', kEscape = 0x1B;

enum class End { kNone, kDone, kTimeout, kNoAnswer };

// The first item to ask: the one the request names, or the newest `wanted` points when the battery's count of history points is known (`stat`: HisData Items), else the oldest.
inline int first_item(int requested, int wanted, long long items_known) {
  if (requested >= 0) return std::min(requested, 9999);
  if (items_known > 0) return static_cast<int>(std::max<long long>(0, std::min<long long>(9999, items_known - wanted)));
  return 0;
}

class Reader {
 public:
  // Starts a reading from `item` of at most `wanted` points (both bounded by the limits). False, and the reason in `why`, when the command is not one the console list allows.
  bool start(int item, int wanted, const Limits& limits, std::uint64_t now_ms, std::string& why) {
    *this = Reader();
    const int most = std::clamp(limits.max_points, 1, 512);
    wanted_ = static_cast<std::size_t>(std::clamp(wanted <= 0 ? most : wanted, 1, most));
    timeout_ms_ = static_cast<std::uint64_t>(std::clamp(limits.timeout_s, 10, 600)) * 1000ULL;
    quiet_ms_ = static_cast<std::uint64_t>(std::clamp(limits.quiet_s, 2, 60)) * 1000ULL;
    std::string canonical;
    if (!console::allowed("datalist history " + std::to_string(std::clamp(item, 0, 9999)), canonical)) { why = "not_allowed"; return false; }
    command_ = canonical;
    started_ms_ = heard_ms_ = now_ms;
    running_ = true;
    return true;
  }

  bool running() const { return running_; }
  End end() const { return end_; }
  const std::string& command() const { return command_; }
  int save_every_s() const { return save_every_s_; }
  std::size_t read() const { return read_; }        // the points kept so far (handed over or waiting)
  std::size_t wanted() const { return wanted_; }
  // True when the console may still be inside its table (the reading ended before the battery said it was over): the firmware sends `farewell()` before it goes back to polling.
  bool may_be_in_pager() const { return sent_ && !prompt_seen_; }
  static std::vector<std::uint8_t> farewell() { return {kEscape}; }

  // The bytes to send now: the command once, then Enter after each page while points are wanted, or Escape once enough were read.
  std::vector<std::uint8_t> next_tx(std::uint64_t now_ms) {
    if (!running_) return {};
    if (expired(now_ms)) return {};
    if (!sent_) {
      sent_ = true;
      heard_ms_ = now_ms;
      std::vector<std::uint8_t> out(command_.begin(), command_.end());
      out.push_back(kEnter);
      return out;
    }
    if (!page_waiting_) return {};
    page_waiting_ = false;
    heard_ms_ = now_ms;
    if (read_ < wanted_ && !leaving_) return {kEnter};
    leaving_ = true;
    leave_ms_ = now_ms;
    return {kEscape};
  }

  void on_rx(const std::uint8_t* data, std::size_t length, std::uint64_t now_ms) {
    if (!running_ || !sent_) return;   // nothing was asked yet: what arrives is not the answer
    if (length > 0) heard_ms_ = now_ms;
    for (std::size_t i = 0; i < length; ++i) {
      const char c = static_cast<char>(data[i]);
      tail_ += c;
      if (tail_.size() > 64) tail_.erase(0, tail_.size() - 64);
      if (c == '\n') { line(line_); line_.clear(); continue; }
      if (line_.size() < kMaxLine) line_ += c;
      else overflow_ = true;
    }
    // the pager's question has no end of line of its own on some firmware: it is looked for in the unfinished line too
    if (line_.find("Press [Enter]") != std::string::npos) { page_waiting_ = true; page_end_ = true; line_.clear(); }
    if (pylontech::console_done(tail_)) { prompt_seen_ = true; finish(answered_ ? End::kDone : End::kNoAnswer); return; }
    expired(now_ms);
  }

  // Called now and then while waiting, so that a silent battery ends the reading.
  void tick(std::uint64_t now_ms) { if (running_) expired(now_ms); }

  // The points read since the last call, when there is a piece to send: a full one, the end of a page, or the end of the reading.
  bool take_piece(std::vector<pylontech::DataRow>& out) {
    out.clear();
    if (pending_.empty()) return false;
    if (pending_.size() < kPiece && !page_end_ && running_) return false;
    const std::size_t n = std::min(pending_.size(), kPiece);
    out.assign(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(n));
    pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(n));
    if (pending_.empty()) page_end_ = false;
    return true;
  }

 private:
  void line(const std::string& text) {
    if (text.find("Press [Enter]") != std::string::npos) { page_waiting_ = true; page_end_ = true; return; }
    pylontech::DataList list;
    pylontech::parse_datalist(text, list);
    if (list.save_every_s > 0) { save_every_s_ = list.save_every_s; answered_ = true; }
    if (text.find("Vlowest") != std::string::npos) answered_ = true;   // the header of the table: the battery knows the command, even with no point to give
    for (const pylontech::DataRow& row : list.rows) {
      if (!row.history) continue;   // an event row would mean the console printed another table: it is not a point of the history
      answered_ = true;
      if (read_ >= wanted_) continue;
      pending_.push_back(row);
      ++read_;
    }
  }
  bool expired(std::uint64_t now_ms) {
    if (!running_) return true;
    if (leaving_ && now_ms - leave_ms_ > 2000) { finish(End::kDone); return true; }   // after Escape a console that prints no prompt is not waited for
    if (now_ms - started_ms_ > timeout_ms_ || now_ms - heard_ms_ > quiet_ms_) { finish(leaving_ || (read_ >= wanted_ && read_ > 0) ? End::kDone : End::kTimeout); return true; }
    return false;
  }
  void finish(End end) { running_ = false; end_ = end; page_end_ = true; }

  std::string command_, line_, tail_;
  std::vector<pylontech::DataRow> pending_;
  std::size_t wanted_ = 0, read_ = 0;
  std::uint64_t started_ms_ = 0, heard_ms_ = 0, leave_ms_ = 0, timeout_ms_ = 0, quiet_ms_ = 0;
  int save_every_s_ = -1;
  bool running_ = false, sent_ = false, page_waiting_ = false, page_end_ = false, leaving_ = false, prompt_seen_ = false, answered_ = false, overflow_ = false;
  End end_ = End::kNone;
};

// ---- the messages ------------------------------------------------------------------------------------------------------------------------------

// A request of the server, read and checked against the contract. False (and why: invalid, other_node) when it is not one this node takes.
struct Request {
  std::string command_id;
  int port = 0;            // 1 to 10
  int from_item = -1;      // -1: the newest points
  int max_points = 0;      // 0: the node's own limit
};
inline bool parse_request(std::string_view text, std::string_view node_id, Request& out, std::string& why) {
  json::Value document;
  wire::SolarHistoryCommand message;
  if (text.size() > 1024 || !json::parse(text, document) || !wire::validate_solar_history_command(document)) { why = "invalid"; return false; }
  wire::take(document, message);
  if (message.node_id != node_id) { why = "other_node"; return false; }
  out = Request();
  out.command_id = message.command_id;
  out.port = static_cast<int>(message.port);
  if (message.from_item) out.from_item = static_cast<int>(*message.from_item);
  if (message.max_points) out.max_points = static_cast<int>(*message.max_points);
  return true;
}

inline std::string result_topic(std::string_view node_id) { return "armor/solar/" + std::string(node_id) + "/history/result"; }
inline std::string command_topic(std::string_view node_id) { return "armor/solar/" + std::string(node_id) + "/history/command"; }

inline const char* state_of(End end) { return end == End::kNone ? "running" : end == End::kDone ? "done" : end == End::kTimeout ? "timeout" : "error"; }

// One piece of the answer. `state` "running" for every piece but the last; the last carries the total. A row whose words do not fit the contract leaves them out, never the row.
inline std::string piece_json(std::string_view node_id, long long stamp_ms, const std::string& command_id, int port, const char* state, const std::string& error, int part,
                              long long total, int save_every_s, const std::vector<pylontech::DataRow>& rows, std::size_t* kept = nullptr) {
  wire::SolarHistoryResult m;
  m.node_id = std::string(node_id);
  m.timestamp_ms = stamp_ms < 0 ? 0 : stamp_ms;
  m.command_id = command_id;
  m.port = port;
  m.state = state;
  if (!error.empty()) m.error = error;
  m.part = std::clamp(part, 0, 127);
  if (std::string_view(state) != "running") m.total = std::clamp<long long>(total, 0, 512);
  if (save_every_s > 0 && save_every_s <= 86400) m.save_every_s = save_every_s;
  const auto word = [](const std::string& text) {
    if (text.empty() || text.size() > 16) return false;
    for (char c : text) if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return false;
    return true;
  };
  const auto hex = [](const std::string& text) {
    if (text.size() < 3 || text.size() > 10 || text[0] != '0' || text[1] != 'x') return false;
    for (std::size_t i = 2; i < text.size(); ++i) { const char c = text[i]; if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false; }
    return true;
  };
  const auto digits = [](const std::string& text, char gap) {
    if (text.size() != 8 || text[2] != gap || text[5] != gap) return false;
    for (std::size_t i = 0; i < 8; ++i) if (i != 2 && i != 5 && (text[i] < '0' || text[i] > '9')) return false;
    return true;
  };
  const auto within = [](double v, double low, double high) { return v >= low && v <= high; };
  for (const pylontech::DataRow& row : rows) {
    if (m.points.size() >= kPiece) break;
    // a row the contract cannot carry (a date or a number the battery garbled) is left out: the server would refuse the whole piece for it
    if (row.item < 0 || row.item > 99999 || !digits(row.date, '-') || !digits(row.time, ':') || !within(row.voltage_v, 0, 1000) || !within(row.current_a, -1000, 1000)
        || !within(row.temperature_c, -100, 200) || !within(row.temperature_low_c, -100, 200) || !within(row.temperature_high_c, -100, 200)) continue;
    wire::SolarHistoryPoint p;
    p.item = row.item;
    p.date = row.date;
    p.time = row.time;
    p.voltage_v = row.voltage_v;
    p.current_a = row.current_a;
    p.temperature_c = row.temperature_c;
    p.temperature_low_c = row.temperature_low_c;
    p.temperature_high_c = row.temperature_high_c;
    p.cell_low_v = row.cell_low_v;
    p.cell_high_v = row.cell_high_v;
    if (row.percent >= 0) p.soc_percent = row.percent;
    if (word(row.base_state)) p.base_state = row.base_state;
    if (hex(row.error_code)) p.error_code = row.error_code;
    if (word(row.mosfet_state)) p.mosfet_state = row.mosfet_state;
    m.points.push_back(p);
  }
  if (kept != nullptr) *kept = m.points.size();
  return wire::write_solar_history_result(m);
}

}  // namespace armor::solar::history
