// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// ARMOR-NODE-SOLAR - host tests of reading the history a Pylontech battery keeps itself (`datalist history`), on demand: what is sent (one reading command and the keys of the
// pager, nothing else), how the pages are read and handed over in pieces, the limits of points and time, what is said when the battery does not answer, the messages against the
// contract and the settings. The answers are the real captures of a US2KBPL (pylontech_logs_real.hpp); the pages are made of its real rows, renumbered. No battery was asked here.
#include <cstdio>
#include <string>
#include <vector>

#include "../core/battery_history.hpp"
#include "../core/battery_ops.hpp"
#include "../core/solar_config.hpp"
#include "pylontech_logs_real.hpp"

static int failures = 0;
static int checks = 0;
#define CHECK(condition)                                                              \
  do {                                                                                \
    ++checks;                                                                         \
    if (!(condition)) {                                                               \
      ++failures;                                                                     \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #condition);                \
    }                                                                                 \
  } while (0)

using namespace armor;
using namespace armor::solar;
namespace h = armor::solar::history;

static std::string text_of(const std::vector<std::uint8_t>& bytes) { return std::string(bytes.begin(), bytes.end()); }

// The rows of the real history capture (each line that starts with its item number).
static std::vector<std::string> real_history_rows() {
  std::vector<std::string> rows;
  std::string line;
  for (const char* p = kRealDatalistHistory; *p != '\0'; ++p) {
    if (*p == '\n') { if (!line.empty() && line[0] >= '0' && line[0] <= '9') rows.push_back(line); line.clear(); } else line += *p;
  }
  return rows;
}

// The header lines of the real capture (the save interval and the names of the columns).
static std::string real_history_head() {
  const std::string all = kRealDatalistHistory;
  const std::size_t first_row = all.find("\n0     ");
  return all.substr(0, first_row + 1);
}

// A console that prints a history of `count` points from `from`, fifteen to a page, as the real one does: it waits after each page with the pager's question, Enter gives the next
// page, any other key leaves the table, and the end of the table or the leaving prints the prompt. It records every byte it was sent.
struct Console {
  int count = 40, from = 0, page = 15, shown = 0;
  bool newline_after_question = true;   // the capture shows one; another firmware may not
  bool asked = false, ended = false, silent = false;
  std::string sent, out;

  void feed(const std::vector<std::uint8_t>& bytes) {
    for (std::uint8_t b : bytes) {
      sent += static_cast<char>(b);
      if (silent) continue;
      if (!asked) { if (b == '\r') { asked = true; out += "@\r\n" + real_history_head(); next_page(); } continue; }
      if (ended) continue;
      if (b == '\r') next_page();
      else { out += "\r\n$$\r\npylon_debug>"; ended = true; }
    }
  }
  void next_page() {
    const std::vector<std::string> real = real_history_rows();
    int written = 0;
    while (shown < count && written < page) {
      std::string row = real[static_cast<std::size_t>(shown) % real.size()];
      const std::size_t gap = row.find(' ');
      row = std::to_string(from + shown) + row.substr(gap);   // the real row, with its item number
      out += (written == 0 && shown > 0 ? std::string(50, ' ') : std::string()) + row + "\n";
      ++shown; ++written;
    }
    if (shown < count) { out += "Press [Enter] to be continued,other key to exit"; if (newline_after_question) out += "\r\n"; }
    else { out += "Command completed successfully\r\n$$\r\npylon_debug>"; ended = true; }
  }
  std::string take() { std::string t; t.swap(out); return t; }
};

struct Run {
  std::vector<std::vector<pylontech::DataRow>> pieces;
  h::End end = h::End::kNone;
  std::uint64_t at = 0;
};

// Drives a reader against the console in steps of 40 ms, as the port's task does, handing every piece over as soon as it is ready.
static Run drive(h::Reader& reader, Console& console, std::uint64_t now = 1000, std::uint64_t until = 10'000'000) {
  Run run;
  std::vector<pylontech::DataRow> rows;
  while (reader.running() && now < until) {
    console.feed(reader.next_tx(now));
    const std::string answer = console.take();
    if (!answer.empty()) reader.on_rx(reinterpret_cast<const std::uint8_t*>(answer.data()), answer.size(), now);
    reader.tick(now);
    while (reader.running() && reader.take_piece(rows)) run.pieces.push_back(rows);
    now += 40;
  }
  while (reader.take_piece(rows)) run.pieces.push_back(rows);
  run.end = reader.end();
  run.at = now;
  return run;
}

static std::size_t points_of(const Run& run) { std::size_t n = 0; for (const auto& p : run.pieces) n += p.size(); return n; }

static void test_the_first_item() {
  CHECK(h::first_item(7, 96, 2045) == 7);            // the request names it
  CHECK(h::first_item(20000, 96, 0) == 9999);        // never past what the console takes
  CHECK(h::first_item(-1, 96, 2045) == 1949);        // the newest 96 of the 2045 the real US2KBPL said it keeps (stat: HisData Items)
  CHECK(h::first_item(-1, 96, 50) == 0);             // fewer than asked: all of them
  CHECK(h::first_item(-1, 96, 0) == 0);              // the count is not known: from the oldest
  CHECK(h::first_item(-1, 10, 50000) == 9999);
}

static void test_only_a_reading_and_the_pager_keys_are_ever_sent() {
  h::Reader reader;
  std::string why;
  CHECK(reader.start(1949, 20, h::Limits{}, 0, why) && reader.command() == "datalist history 1949");
  std::string canonical;
  CHECK(console::allowed(reader.command(), canonical) && canonical == reader.command());                 // the console's own list of readings takes it as it is
  CHECK(battery::expert_line(reader.command(), battery::ExpertMode::kStrict) == reader.command());         // and so does the strictest expert console: a plain reading
  Console console;
  console.count = 60; console.from = 1949;
  const Run run = drive(reader, console);
  CHECK(run.end == h::End::kDone && points_of(run) == 20);
  // every byte: the command once, Enter for the one more page wanted, Escape to leave the table
  CHECK(console.sent == std::string("datalist history 1949\r") + "\r" + "\x1b");
  for (char c : console.sent) CHECK(c == '\r' || c == 0x1B || (c >= ' ' && c <= '~'));
  // no word of a command that writes, ever
  for (const char* word : {"ctrl", "login", "eep", "tbar", "setlowcfg", "totalcoul", "updata", "trst", "datac", "logc", "statc", "shut", "config", "prot", "time", "rtcw", "socw"})
    CHECK(console.sent.find(word) == std::string::npos);
}

static void test_the_real_capture_in_one_go() {
  h::Reader reader;
  std::string why;
  CHECK(reader.start(0, 96, h::Limits{}, 0, why));
  std::vector<std::uint8_t> asked = reader.next_tx(0);
  CHECK(text_of(asked) == "datalist history 0\r");
  const std::string answer = kRealDatalistHistory;
  reader.on_rx(reinterpret_cast<const std::uint8_t*>(answer.data()), answer.size(), 100);
  CHECK(!reader.running() && reader.end() == h::End::kDone && !reader.may_be_in_pager());
  std::vector<pylontech::DataRow> rows;
  CHECK(reader.take_piece(rows) && rows.size() == 6 && !reader.take_piece(rows));
  CHECK(reader.save_every_s() == 1800);
  reader.start(0, 96, h::Limits{}, 0, why);
  reader.next_tx(0);
  reader.on_rx(reinterpret_cast<const std::uint8_t*>(answer.data()), answer.size(), 100);
  reader.take_piece(rows);
  CHECK(rows[0].item == 0 && rows[0].date == "25-05-28" && rows[0].time == "18:18:04" && rows[0].voltage_v > 50.523 && rows[0].voltage_v < 50.525);
  CHECK(rows[4].current_a < -1.805 && rows[4].current_a > -1.807 && rows[4].base_state == "Dischg" && rows[4].percent == 89);
  CHECK(rows[5].percent == 97 && rows[5].cell_low_v > 3.418 && rows[5].cell_high_v < 3.515 && rows[5].error_code == "0x0" && rows[5].mosfet_state == "Normal");
  // the piece the node publishes is a message of the contract, every point of it
  std::size_t kept = 0;
  const std::string payload = h::piece_json("solar-1", 1700000000000LL, "a1a1a1a112345678", 2, "done", "", 0, 6, reader.save_every_s(), rows, &kept);
  json::Value doc;
  CHECK(kept == 6 && json::parse(payload, doc) && wire::validate_solar_history_result(doc));
  CHECK(payload.find("\"total\":6") != std::string::npos && payload.find("\"save_every_s\":1800") != std::string::npos && payload.find("\"current_a\":-1.806") != std::string::npos);
}

static void test_the_pages_and_the_pieces() {
  for (const bool newline : {true, false}) {
    h::Reader reader;
    std::string why;
    h::Limits limits;
    limits.max_points = 512;
    CHECK(reader.start(0, 40, limits, 0, why));
    Console console;
    console.count = 40;
    console.newline_after_question = newline;
    const Run run = drive(reader, console);
    CHECK(run.end == h::End::kDone && points_of(run) == 40 && !reader.may_be_in_pager());
    // a piece at the end of each page: 15, 15, 10; the whole table was read, so no key but Enter was sent
    CHECK(run.pieces.size() == 3 && run.pieces[0].size() == 15 && run.pieces[1].size() == 15 && run.pieces[2].size() == 10);
    CHECK(console.sent == "datalist history 0\r\r\r");
    CHECK(run.pieces[1][0].item == 15 && run.pieces[2].back().item == 39);   // the row after the pager's blanks is read too
  }
  // a console that prints more than a piece before it stops: never more than 32 points in one
  h::Reader reader;
  std::string why;
  h::Limits limits;
  limits.max_points = 512;
  reader.start(0, 100, limits, 0, why);
  Console console;
  console.count = 100; console.page = 70;
  const Run run = drive(reader, console);
  CHECK(run.end == h::End::kDone && points_of(run) == 100);
  for (const auto& piece : run.pieces) CHECK(piece.size() <= h::kPiece);
}

static void test_the_limit_of_points_is_the_node_s() {
  h::Reader reader;
  std::string why;
  h::Limits limits;
  limits.max_points = 24;
  CHECK(reader.start(0, 500, limits, 0, why) && reader.wanted() == 24);   // the request asks for more than the setting allows: the setting wins
  Console console;
  console.count = 200;
  const Run run = drive(reader, console);
  CHECK(run.end == h::End::kDone && points_of(run) == 24);
  CHECK(console.sent == std::string("datalist history 0\r\r\x1b"));       // one more page, then out of the table
  // a request with no number takes the setting
  h::Reader other;
  CHECK(other.start(0, 0, limits, 0, why) && other.wanted() == 24);
}

static void test_a_silent_battery_and_the_time_limit() {
  // it stops answering in the middle: what came stands, the end says timeout, and the console may be left inside its table
  h::Reader reader;
  std::string why;
  h::Limits limits;
  limits.max_points = 512; limits.quiet_s = 3;
  reader.start(0, 100, limits, 0, why);
  Console console;
  console.count = 100;
  std::vector<pylontech::DataRow> rows;
  console.feed(reader.next_tx(0));
  std::string answer = console.take();
  reader.on_rx(reinterpret_cast<const std::uint8_t*>(answer.data()), answer.size(), 10);
  console.silent = true;
  const Run run = drive(reader, console, 20);
  std::size_t got = points_of(run);
  CHECK(run.end == h::End::kTimeout && got == 15 && reader.may_be_in_pager());
  CHECK(run.at <= 20 + 3000 + 200);
  CHECK(text_of(h::Reader::farewell()) == "\x1b");
  // it keeps answering, slowly, past the whole time allowed
  h::Reader slow;
  limits.timeout_s = 10; limits.quiet_s = 60;
  slow.start(0, 512, limits, 0, why);
  Console endless;
  endless.count = 5000; endless.page = 1;
  const Run long_run = drive(slow, endless, 0, 60'000);
  CHECK(long_run.end == h::End::kTimeout && long_run.at <= 10'000 + 100);
  // nothing at all came
  h::Reader none;
  none.start(0, 10, h::Limits{}, 0, why);
  none.next_tx(0);
  none.tick(11'000);
  CHECK(!none.running() && none.end() == h::End::kTimeout && none.read() == 0);
}

static void test_an_answer_that_is_not_a_history() {
  // a battery that does not know the command: it says so and its prompt follows, with no table
  h::Reader reader;
  std::string why;
  reader.start(0, 10, h::Limits{}, 0, why);
  reader.next_tx(0);
  const std::string refusal = "@\r\nInvalid command or fail to excute.\r\n$$\r\npylon>";
  reader.on_rx(reinterpret_cast<const std::uint8_t*>(refusal.data()), refusal.size(), 50);
  CHECK(!reader.running() && reader.end() == h::End::kNoAnswer);
  // the event log of the real capture is not a history: none of its rows is taken
  h::Reader events;
  events.start(0, 10, h::Limits{}, 0, why);
  events.next_tx(0);
  const std::string table = kRealDatalistEvent;
  events.on_rx(reinterpret_cast<const std::uint8_t*>(table.data()), table.size(), 50);
  std::vector<pylontech::DataRow> rows;
  CHECK(events.end() == h::End::kDone && events.read() == 0 && !events.take_piece(rows));
  // an empty history: the header and the prompt
  h::Reader empty;
  empty.start(0, 10, h::Limits{}, 0, why);
  empty.next_tx(0);
  const std::string head = "@\r\n" + real_history_head() + "Command completed successfully\r\n$$\r\npylon_debug>";
  empty.on_rx(reinterpret_cast<const std::uint8_t*>(head.data()), head.size(), 50);
  CHECK(empty.end() == h::End::kDone && empty.read() == 0 && empty.save_every_s() == 1800);
  // bytes that come before the command is sent are not the answer
  h::Reader early;
  early.start(0, 10, h::Limits{}, 0, why);
  early.on_rx(reinterpret_cast<const std::uint8_t*>(head.data()), head.size(), 0);
  CHECK(early.running() && early.read() == 0);
  // a line far too long (noise on the line) is dropped, not kept
  h::Reader noisy;
  noisy.start(0, 10, h::Limits{}, 0, why);
  noisy.next_tx(0);
  const std::string noise(20000, 'x');
  noisy.on_rx(reinterpret_cast<const std::uint8_t*>(noise.data()), noise.size(), 10);
  CHECK(noisy.running() && noisy.read() == 0);
}

static void test_the_request_of_the_server() {
  h::Request r;
  std::string why;
  CHECK(h::parse_request(R"({"kind":"solar_history_command","node_id":"solar-1","timestamp_ms":9000,"command_id":"a1a1a1a112345678","port":2})", "solar-1", r, why));
  CHECK(r.command_id == "a1a1a1a112345678" && r.port == 2 && r.from_item == -1 && r.max_points == 0);
  CHECK(h::parse_request(R"({"kind":"solar_history_command","node_id":"solar-1","timestamp_ms":9000,"command_id":"a1a1a1a112345678","port":10,"from_item":0,"max_points":48})", "solar-1", r, why));
  CHECK(r.port == 10 && r.from_item == 0 && r.max_points == 48);
  CHECK(!h::parse_request(R"({"kind":"solar_history_command","node_id":"solar-2","timestamp_ms":9000,"command_id":"a1a1a1a112345678","port":2})", "solar-1", r, why) && why == "other_node");
  for (const char* bad : {R"({"kind":"solar_history_command","node_id":"solar-1","timestamp_ms":9000,"command_id":"a1a1a1a112345678","port":11})",
                          R"({"kind":"solar_history_command","node_id":"solar-1","timestamp_ms":9000,"command_id":"a1a1a1a112345678","port":2,"line":"ctrl cfet off"})",
                          R"({"kind":"solar_history_command","node_id":"solar-1","timestamp_ms":9000,"command_id":"a1a1a1a112345678","port":2,"max_points":513})",
                          R"({"kind":"solar_battery_command","node_id":"solar-1","timestamp_ms":9000,"command_id":"a1a1a1a112345678","port":2})", "not json", ""}) {
    CHECK(!h::parse_request(bad, "solar-1", r, why) && why == "invalid");
  }
  CHECK(!h::parse_request(std::string(2000, ' '), "solar-1", r, why));
  CHECK(h::command_topic("solar-1") == "armor/solar/solar-1/history/command" && h::result_topic("solar-1") == "armor/solar/solar-1/history/result");
}

static void test_the_pieces_are_messages_of_the_contract() {
  json::Value doc;
  // an error answer: no points, a total of zero
  const std::string refused = h::piece_json("solar-1", 5, "a1a1a1a112345678", 3, "error", "not_pylontech", 0, 0, -1, {});
  CHECK(json::parse(refused, doc) && wire::validate_solar_history_result(doc) && refused.find("\"error\":\"not_pylontech\"") != std::string::npos);
  for (const char* why : {"no_port", "busy", "not_allowed", "no_answer", "disabled"}) {
    CHECK(json::parse(h::piece_json("solar-1", 5, "a1a1a1a112345678", 3, "error", why, 0, 0, -1, {}), doc) && wire::validate_solar_history_result(doc));
  }
  // a running piece has no total; a garbled row is left out, the others stay
  h::Reader reader;
  std::string why;
  reader.start(0, 96, h::Limits{}, 0, why);
  reader.next_tx(0);
  const std::string answer = kRealDatalistHistory;
  reader.on_rx(reinterpret_cast<const std::uint8_t*>(answer.data()), answer.size(), 1);
  std::vector<pylontech::DataRow> rows;
  reader.take_piece(rows);
  rows[1].date = "2x-05-28";
  rows[2].temperature_c = 999;
  rows[3].base_state = "Charge now";   // a word with a space is left out, not the point
  std::size_t kept = 0;
  const std::string running = h::piece_json("solar-1", 5, "a1a1a1a112345678", 2, "running", "", 1, 0, 1800, rows, &kept);
  CHECK(kept == 4 && json::parse(running, doc) && wire::validate_solar_history_result(doc) && running.find("\"total\"") == std::string::npos);
  // never more than 32 points in one message
  std::vector<pylontech::DataRow> many(40, rows[0]);
  CHECK(json::parse(h::piece_json("solar-1", 5, "a1a1a1a112345678", 2, "timeout", "", 2, 40, 1800, many, &kept), doc) && kept == 32 && wire::validate_solar_history_result(doc));
  CHECK(std::string(h::state_of(h::End::kNone)) == "running" && std::string(h::state_of(h::End::kDone)) == "done" && std::string(h::state_of(h::End::kTimeout)) == "timeout"
        && std::string(h::state_of(h::End::kNoAnswer)) == "error");
}

static void test_the_settings() {
  config::Settings s = config::default_settings("a1b2c3");
  CHECK(s.battery_history.enabled && s.battery_history.max_points == 96 && s.battery_history.timeout_s == 120 && s.battery_history.quiet_s == 10);
  s.sta.enabled = true;   // a base the checks accept, so that only the history decides
  s.sta.ssid = "casa";
  s.sta.password = "una-clave-larga";
  CHECK(config::validate(s).empty());
  config::Settings out;
  config::Problems problems;
  CHECK(config::load(R"({"battery_history":{"enabled":false,"max_points":48,"timeout_s":300,"quiet_s":5}})", s, out, problems));
  CHECK(!out.battery_history.enabled && out.battery_history.max_points == 48 && out.battery_history.timeout_s == 300 && out.battery_history.quiet_s == 5);
  const std::string written = config::to_json(out, false);
  CHECK(written.find("\"battery_history\":{\"enabled\":false,\"max_points\":48,\"timeout_s\":300,\"quiet_s\":5}") != std::string::npos);
  for (const char* bad : {R"({"battery_history":{"max_points":0}})", R"({"battery_history":{"max_points":513}})", R"({"battery_history":{"timeout_s":5}})", R"({"battery_history":{"quiet_s":61}})",
                          R"({"battery_history":{"enabled":"yes"}})"}) {
    config::Problems p;
    config::Settings o;
    CHECK(!config::load(bad, s, o, p) && !p.empty());
  }
  config::Settings wrong = s;
  wrong.battery_history.max_points = 1000;
  CHECK(!config::validate(wrong).empty());
}

int main() {
  test_the_first_item();
  test_only_a_reading_and_the_pager_keys_are_ever_sent();
  test_the_real_capture_in_one_go();
  test_the_pages_and_the_pieces();
  test_the_limit_of_points_is_the_node_s();
  test_a_silent_battery_and_the_time_limit();
  test_an_answer_that_is_not_a_history();
  test_the_request_of_the_server();
  test_the_pieces_are_messages_of_the_contract();
  test_the_settings();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
