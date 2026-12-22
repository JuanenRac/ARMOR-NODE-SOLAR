// ARMOR-NODE-SOLAR host tests of the exact limits of three small rules: the recovery of a panel that does not answer, the book of answers kept from the equipment and the names of the DALY fault bits.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "../core/bms_fault_names.hpp"
#include "../core/reply_book.hpp"
#include "../core/web_recovery.hpp"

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

namespace wr = armor::webrecovery;
using armor::solar::ReplyBook;
namespace faults = armor::solar::bms_faults;

static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
static long count_x(const std::string& text) { return static_cast<long>(std::count(text.begin(), text.end(), 'x')); }

// ---- the recovery of a panel that does not answer ----------------------------------------------------------------------------------------

static void test_recovery_constants() {
  CHECK(wr::kMinAfterS == 60 && wr::kMaxAfterS == 3600 && wr::kDefaultAfterS == 300);
  CHECK(wr::kDefaultAfterS >= wr::kMinAfterS && wr::kDefaultAfterS <= wr::kMaxAfterS);
  CHECK(wr::kGraceMs == 120000u && wr::kProbeEveryMs == 15000u && wr::kHeldSayEveryMs == 600000u);
  CHECK(static_cast<std::uint64_t>(wr::kProbeEveryMs) * 4 <= static_cast<std::uint64_t>(wr::kMinAfterS) * 1000u);   // at least four looks fit in the shortest wait
  CHECK(wr::kPlainSilent != wr::kTlsSilent && (wr::kPlainSilent & wr::kTlsSilent) == 0);
}

static void test_grace_edge() {
  wr::Watch watch(60);
  // the last millisecond of the grace is not judged and starts no count; the first one after it is and does
  CHECK(watch.look(wr::kGraceMs - 1, wr::kPlainSilent, false, true) == wr::Action::kNone && watch.silent_for_s(wr::kGraceMs - 1) == 0 && watch.silent() == 0);
  CHECK(watch.look(wr::kGraceMs, wr::kPlainSilent, false, true) == wr::Action::kNone && watch.silent() == wr::kPlainSilent);
  CHECK(watch.look(wr::kGraceMs + 59999, wr::kPlainSilent, false, true) == wr::Action::kNone);
  CHECK(watch.look(wr::kGraceMs + 60000, wr::kPlainSilent, false, true) == wr::Action::kRestart);
  // a restart is only said: the watch does not count a second one by itself, it says restart again on the next look
  CHECK(watch.look(wr::kGraceMs + 60001, wr::kPlainSilent, false, true) == wr::Action::kRestart);
}

static void test_wait_is_clamped() {
  const std::uint64_t t0 = wr::kGraceMs;
  const int out_of_range[] = {-2147483647 - 1, -2147483647, -1, 0, 1, 59};
  for (const int after : out_of_range) {
    wr::Watch low(after);
    CHECK(low.look(t0, 1, false, true) == wr::Action::kNone);
    CHECK(low.look(t0 + 59999, 1, false, true) == wr::Action::kNone && low.look(t0 + 60000, 1, false, true) == wr::Action::kRestart);
  }
  wr::Watch edge_low(60), edge_high(3600);
  CHECK(edge_low.look(t0, 1, false, true) == wr::Action::kNone && edge_low.look(t0 + 60000, 1, false, true) == wr::Action::kRestart);
  CHECK(edge_high.look(t0, 1, false, true) == wr::Action::kNone && edge_high.look(t0 + 3599999, 1, false, true) == wr::Action::kNone && edge_high.look(t0 + 3600000, 1, false, true) == wr::Action::kRestart);
  const int above[] = {3601, 99999, 2147483647};
  for (const int after : above) {
    wr::Watch high(after);
    CHECK(high.look(t0, 1, false, true) == wr::Action::kNone);
    CHECK(high.look(t0 + 3599999, 1, false, true) == wr::Action::kNone && high.look(t0 + 3600000, 1, false, true) == wr::Action::kRestart);
  }
}

static void test_silent_count_and_mask() {
  const std::uint64_t t0 = wr::kGraceMs + 5000;
  wr::Watch watch(60);
  CHECK(watch.look(t0, wr::kPlainSilent, false, true) == wr::Action::kNone && watch.silent_for_s(t0 + 12345) == 12);   // whole seconds, cut not rounded
  CHECK(watch.silent_for_s(t0 + 999) == 0 && watch.silent_for_s(t0 + 1000) == 1);
  // what was silent is collected over the whole count; an answer in between starts it again with the mask empty
  CHECK(watch.look(t0 + 10000, wr::kTlsSilent, false, true) == wr::Action::kNone && watch.silent() == (wr::kPlainSilent | wr::kTlsSilent));
  CHECK(watch.look(t0 + 20000, 0, false, true) == wr::Action::kNone && watch.silent_for_s(t0 + 20000) == 0);
  CHECK(watch.look(t0 + 30000, wr::kTlsSilent, false, true) == wr::Action::kNone && watch.silent() == wr::kTlsSilent && watch.silent_for_s(t0 + 31000) == 1);
  CHECK(watch.look(t0 + 89999, wr::kTlsSilent, false, true) == wr::Action::kNone);
  CHECK(watch.look(t0 + 90000, wr::kTlsSilent, false, true) == wr::Action::kRestart && watch.silent() == wr::kTlsSilent);
  // something that excuses the silence also clears the count
  CHECK(watch.look(t0 + 95000, wr::kTlsSilent, true, true) == wr::Action::kNone && watch.silent_for_s(t0 + 95000) == 0);
  CHECK(watch.look(t0 + 96000, wr::kPlainSilent, false, true) == wr::Action::kNone && watch.silent() == wr::kPlainSilent);
  // the excuse wins even when nothing answers and a restart is allowed
  wr::Watch excused(60);
  CHECK(excused.look(t0, 3, true, true) == wr::Action::kNone && excused.look(t0 + 1000000, 3, true, true) == wr::Action::kNone && excused.silent_for_s(t0 + 1000000) == 0);
}

static void test_held_limits() {
  const std::uint64_t t0 = wr::kGraceMs + 1000;
  wr::Watch held(60);
  CHECK(held.look(t0, wr::kPlainSilent, false, false) == wr::Action::kNone);
  CHECK(held.look(t0 + 59999, wr::kPlainSilent, false, false) == wr::Action::kNone);
  CHECK(held.look(t0 + 60000, wr::kPlainSilent, false, false) == wr::Action::kHeld);
  // said again only after the whole of the pause: one millisecond short is still silent
  const std::uint64_t said = t0 + 60000;
  CHECK(held.look(said + wr::kHeldSayEveryMs - 1, wr::kPlainSilent, false, false) == wr::Action::kNone);
  CHECK(held.look(said + wr::kHeldSayEveryMs, wr::kPlainSilent, false, false) == wr::Action::kHeld);
  CHECK(held.look(said + 2 * wr::kHeldSayEveryMs - 1, wr::kPlainSilent, false, false) == wr::Action::kNone);
  CHECK(held.look(said + 2 * wr::kHeldSayEveryMs, wr::kPlainSilent, false, false) == wr::Action::kHeld);
  // when a restart is allowed again it is the restart that is said, at once, and the pause of the saying does not hold it back
  wr::Watch released(60);
  CHECK(released.look(t0, 1, false, false) == wr::Action::kNone && released.look(t0 + 60000, 1, false, false) == wr::Action::kHeld);
  CHECK(released.look(t0 + 70000, 1, false, true) == wr::Action::kRestart);
  // an answer or an excuse lets it say the next one without waiting for the pause
  wr::Watch again(60);
  CHECK(again.look(t0, 1, false, false) == wr::Action::kNone && again.look(t0 + 60000, 1, false, false) == wr::Action::kHeld);
  CHECK(again.look(t0 + 61000, 1, true, false) == wr::Action::kNone);
  CHECK(again.look(t0 + 62000, 1, false, false) == wr::Action::kNone);
  CHECK(again.look(t0 + 121999, 1, false, false) == wr::Action::kNone);
  CHECK(again.look(t0 + 122000, 1, false, false) == wr::Action::kHeld);
}

static void test_record_edges() {
  // every silence the node can name is a valid record, with the longest time a number can hold
  const std::uint32_t seconds[] = {0u, 1u, 3600u, 4294967295u};
  for (std::uint32_t silent = 1; silent <= 3; ++silent)
    for (const std::uint32_t s : seconds) {
      const wr::Record r = wr::make_record(silent, s);
      CHECK(wr::record_valid(r) && r.magic == wr::kRecordMagic && r.silent == silent && r.silent_for_s == s);
    }
  // nothing silent, or a bit that does not exist, is never a record, even with a check number that matches
  const std::uint32_t bad_silent[] = {0u, 4u, 5u, 7u, 8u, 0x80000000u, 0xFFFFFFFFu};
  for (const std::uint32_t silent : bad_silent) CHECK(!wr::record_valid(wr::make_record(silent, 60)));
  // a change in any one field is found, and so is the check number itself
  const wr::Record good = wr::make_record(wr::kTlsSilent, 600);
  wr::Record r = good;
  r.magic ^= 1u;
  CHECK(!wr::record_valid(r));
  r = good; r.silent = wr::kPlainSilent;
  CHECK(!wr::record_valid(r));
  r = good; r.silent_for_s += 1;
  CHECK(!wr::record_valid(r));
  r = good; r.check += 1;
  CHECK(!wr::record_valid(r));
  r = good; r.check = 0;
  CHECK(!wr::record_valid(r));
  CHECK(wr::record_valid(good));
  // the garbage of a power-on: all zeros and all ones
  wr::Record ones;
  ones.magic = ones.silent = ones.silent_for_s = ones.check = 0xFFFFFFFFu;
  CHECK(!wr::record_valid(ones) && !wr::record_valid(wr::Record{}));
}

static void test_record_text() {
  CHECK(std::string(wr::silent_name(wr::kPlainSilent)) == "http" && std::string(wr::silent_name(wr::kTlsSilent)) == "https" && std::string(wr::silent_name(3)) == "http, https");
  CHECK(wr::restart_text(wr::make_record(wr::kPlainSilent, 0)) == "web recovery: restarted after 0 s without an answer (http)");
  CHECK(wr::restart_text(wr::make_record(wr::kTlsSilent, 4294967295u)) == "web recovery: restarted after 4294967295 s without an answer (https)");
  CHECK(wr::restart_text(wr::make_record(3, 3600)) == "web recovery: restarted after 3600 s without an answer (http, https)");
  const std::string line = wr::restart_text(wr::make_record(3, 3600));
  CHECK(line.find('\n') == std::string::npos && line.find('\r') == std::string::npos && line.size() < 120);
}

// ---- the book of answers ------------------------------------------------------------------------------------------------------------------

static void test_book_empty() {
  ReplyBook book;
  CHECK(book.empty() && book.size() == 0 && book.version() == 0 && book.json() == "[]");
  CHECK(!book.has("QPIRI") && !book.has(""));
  book.put("QPIRI", "230");
  CHECK(!book.empty() && book.size() == 1 && book.version() == 1 && book.has("QPIRI") && book.json() == "[{\"ask\":\"QPIRI\",\"answer\":\"230\"}]");
}

static void test_book_characters() {
  ReplyBook book;
  // only a line feed and the printable ASCII stay: a tab, a carriage return, a delete, a control byte, a NUL and every byte of a multi-byte letter are dropped
  book.put("a", std::string("x\ty\rz\x7F\x01", 7) + "\xC3\xA9\n" + std::string("q\0r", 3) + "\xFF~ ");
  CHECK(has(book.json(), "\"answer\":\"xyz\\nqr~ \""));
  // a book with nothing printable keeps the question with an empty answer
  ReplyBook empty;
  empty.put("b", "\t\r\x7F\xFF");
  CHECK(empty.has("b") && empty.json() == "[{\"ask\":\"b\",\"answer\":\"\"}]" && empty.version() == 1);
  // the character filter runs before the cut: what is dropped does not use up the room
  ReplyBook cut;
  cut.put("c", "\t\t\t\txx\t", 2);
  CHECK(cut.json() == "[{\"ask\":\"c\",\"answer\":\"xx\"}]");
}

static void test_book_room() {
  ReplyBook book;
  const std::string a700(ReplyBook::kMostText, 'x');
  book.put("e", a700);
  CHECK(count_x(book.json()) == static_cast<long>(ReplyBook::kMostText));
  ReplyBook over;
  over.put("e", a700 + "xxxx");   // one more than the room: cut, not refused
  CHECK(count_x(over.json()) == static_cast<long>(ReplyBook::kMostText));
  ReplyBook none;
  none.put("n", "hello", 0);   // no room at all keeps the question and no answer
  CHECK(none.has("n") && none.json() == "[{\"ask\":\"n\",\"answer\":\"\"}]");
  ReplyBook one;
  one.put("o", "hello", 1);
  CHECK(one.json() == "[{\"ask\":\"o\",\"answer\":\"h\"}]");
  // the room asked for is at most kMostLong, whatever is asked
  const std::size_t asked[] = {ReplyBook::kMostLong, ReplyBook::kMostLong + 1, ReplyBook::kMostLong * 2, static_cast<std::size_t>(-1)};
  for (const std::size_t most : asked) {
    ReplyBook big;
    big.put("g", std::string(5000, 'x'), most);
    CHECK(count_x(big.json()) == static_cast<long>(ReplyBook::kMostLong));
  }
  ReplyBook just;
  just.put("g", std::string(ReplyBook::kMostLong - 1, 'x'), ReplyBook::kMostLong);
  CHECK(count_x(just.json()) == static_cast<long>(ReplyBook::kMostLong - 1));
}

static void test_book_questions() {
  ReplyBook book;
  // a question that starts like another is another
  book.put("QPI", "1");
  book.put("QP", "2");
  book.put("QPIRI", "3");
  CHECK(book.size() == 3 && book.has("QP") && book.has("QPI") && book.has("QPIRI") && !book.has("Q") && !book.has("QPIR") && !book.has("qpi"));
  CHECK(book.json() == "[{\"ask\":\"QPI\",\"answer\":\"1\"},{\"ask\":\"QP\",\"answer\":\"2\"},{\"ask\":\"QPIRI\",\"answer\":\"3\"}]");
  // the same answer twice does nothing; a different one is one change; a longer, a shorter and an empty one leave the others whole
  const std::uint32_t version = book.version();
  book.put("QP", "2");
  CHECK(book.version() == version);
  book.put("QP", "two plus two");
  CHECK(book.version() == version + 1 && book.size() == 3);
  book.put("QPI", "");
  CHECK(book.version() == version + 2);
  CHECK(book.json() == "[{\"ask\":\"QPI\",\"answer\":\"\"},{\"ask\":\"QP\",\"answer\":\"two plus two\"},{\"ask\":\"QPIRI\",\"answer\":\"3\"}]");
  book.put("QPI", "back");
  book.put("QP", "x", 1);
  CHECK(book.json() == "[{\"ask\":\"QPI\",\"answer\":\"back\"},{\"ask\":\"QP\",\"answer\":\"x\"},{\"ask\":\"QPIRI\",\"answer\":\"3\"}]");
  // an answer put again with a smaller room is cut to it
  book.put("QP", "ZZZZ", 2);
  CHECK(has(book.json(), "{\"ask\":\"QP\",\"answer\":\"ZZ\"}"));
  // an empty question is a question like another
  ReplyBook blank;
  blank.put("", "x");
  CHECK(blank.has("") && blank.size() == 1);
  blank.put("", "y");
  CHECK(blank.size() == 1 && blank.json() == "[{\"ask\":\"\",\"answer\":\"y\"}]");
  // what is quoted or a line feed in the answer is escaped in the copy
  ReplyBook text;
  text.put("q\"", "a\"b\\c\nd");
  CHECK(text.json() == "[{\"ask\":\"q\\\"\",\"answer\":\"a\\\"b\\\\c\\nd\"}]");
}

static void test_book_is_full() {
  ReplyBook book;
  for (std::size_t i = 0; i < ReplyBook::kMost; ++i) book.put("q" + std::to_string(i), "a" + std::to_string(i));
  CHECK(book.size() == ReplyBook::kMost);
  const std::uint32_t version = book.version();
  const std::string before = book.json();
  // the one after the last is refused, whatever it says, and nothing changes
  book.put("late", "answer");
  book.put("later", "", 0);
  CHECK(book.size() == ReplyBook::kMost && !book.has("late") && !book.has("later") && book.version() == version && book.json() == before);
  // a question already there is still updated when the book is full, the first and the last included
  book.put("q0", "first changed");
  book.put("q31", "last changed");
  CHECK(book.version() == version + 2 && book.size() == ReplyBook::kMost);
  CHECK(has(book.json(), "{\"ask\":\"q0\",\"answer\":\"first changed\"},{\"ask\":\"q1\",\"answer\":\"a1\"}"));
  CHECK(has(book.json(), "{\"ask\":\"q30\",\"answer\":\"a30\"},{\"ask\":\"q31\",\"answer\":\"last changed\"}]"));
}

static char letter(std::size_t i) { return static_cast<char>('0' + i); }   // '0' to 'O': nothing a JSON string would escape

static void test_book_offsets_hold_when_full_of_long_answers() {
  // thirty-two answers of the longest size, each of its own letter: the places of the answers (which are kept in sixteen bits) stay right through every change
  ReplyBook book;
  std::vector<std::string> asks;
  for (std::size_t i = 0; i < ReplyBook::kMost; ++i) {
    asks.push_back("q" + std::to_string(i));
    book.put(asks.back(), std::string(ReplyBook::kMostLong, letter(i)), ReplyBook::kMostLong);
  }
  auto entry = [&](std::size_t i, const std::string& answer) { return "{\"ask\":\"" + asks[i] + "\",\"answer\":\"" + answer + "\"}"; };
  std::string text = book.json();
  for (std::size_t i = 0; i < ReplyBook::kMost; ++i) CHECK(has(text, entry(i, std::string(ReplyBook::kMostLong, letter(i)))));
  // the first one shrinks to nothing and the last one is whole as before; then the first grows back and the last is still whole
  book.put(asks[0], "");
  text = book.json();
  CHECK(has(text, entry(0, "")) && has(text, entry(31, std::string(ReplyBook::kMostLong, letter(31)))) && has(text, entry(1, std::string(ReplyBook::kMostLong, letter(1)))));
  book.put(asks[0], std::string(ReplyBook::kMostLong, 'z'), ReplyBook::kMostLong);
  text = book.json();
  CHECK(has(text, entry(0, std::string(ReplyBook::kMostLong, 'z'))) && has(text, entry(31, std::string(ReplyBook::kMostLong, letter(31)))));
  // a middle one changes and the ones on both sides are as they were
  book.put(asks[15], "mid");
  text = book.json();
  CHECK(has(text, entry(14, std::string(ReplyBook::kMostLong, letter(14)))) && has(text, entry(15, "mid")) && has(text, entry(16, std::string(ReplyBook::kMostLong, letter(16)))));
}

// ---- the names of the DALY fault bits -----------------------------------------------------------------------------------------------------

struct Heard {
  std::vector<std::string> warnings, protections;
  void listen(const std::uint8_t* d) {
    warnings.clear();
    protections.clear();
    faults::daly(d, [&](const char* name) { warnings.push_back(name); }, [&](const char* name) { protections.push_back(name); });
  }
};

static void test_daly_each_bit() {
  CHECK(sizeof(faults::kDalyLevels) / sizeof(faults::kDalyLevels[0]) == 14 && sizeof(faults::kDalySingles) / sizeof(faults::kDalySingles[0]) == 20);
  Heard heard;
  for (const faults::DalyLevel& l : faults::kDalyLevels) {
    CHECK(l.byte <= 3 && l.bit % 2 == 0 && l.bit <= 6);
    std::uint8_t d[7] = {};
    d[l.byte] = static_cast<std::uint8_t>(1u << l.bit);   // level one alone: a warning
    heard.listen(d);
    CHECK(heard.warnings.size() == 1 && heard.warnings[0] == l.warning && heard.protections.empty());
    d[l.byte] = static_cast<std::uint8_t>(1u << (l.bit + 1));   // level two alone: a protection
    heard.listen(d);
    CHECK(heard.protections.size() == 1 && heard.protections[0] == l.protection && heard.warnings.empty());
    d[l.byte] = static_cast<std::uint8_t>(3u << l.bit);   // both: only the protection is told
    heard.listen(d);
    CHECK(heard.protections.size() == 1 && heard.protections[0] == l.protection && heard.warnings.empty());
  }
  for (const faults::DalySingle& s : faults::kDalySingles) {
    CHECK(s.byte >= 4 && s.byte <= 6 && s.bit <= 7);
    std::uint8_t d[7] = {};
    d[s.byte] = static_cast<std::uint8_t>(1u << s.bit);
    heard.listen(d);
    CHECK(heard.protections.size() == 1 && heard.protections[0] == s.name && heard.warnings.empty());
  }
}

static void test_daly_whole_bytes() {
  Heard heard;
  // every bit of the seven bytes set: all the protections (14 pairs and 20 single faults) and not one warning
  const std::uint8_t all[7] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  heard.listen(all);
  CHECK(heard.protections.size() == 34 && heard.warnings.empty());
  // every level-one bit and nothing else: fourteen warnings
  const std::uint8_t ones[7] = {0x55, 0x55, 0x55, 0x05, 0, 0, 0};
  heard.listen(ones);
  CHECK(heard.warnings.size() == 14 && heard.protections.empty());
  // the bits no name was given to say nothing: the high half of byte 3 and of byte 6
  const std::uint8_t unnamed[7] = {0, 0, 0, 0xF0, 0, 0, 0xF0};
  heard.listen(unnamed);
  CHECK(heard.warnings.empty() && heard.protections.empty());
  // the names heard are all different and none is empty or longer than the sixteen characters of a flag
  std::set<std::string> names;
  for (const faults::DalyLevel& l : faults::kDalyLevels) { names.insert(l.warning); names.insert(l.protection); }
  for (const faults::DalySingle& s : faults::kDalySingles) names.insert(s.name);
  CHECK(names.size() == 14 * 2 + 20 && names.count("") == 0);
  for (const std::string& name : names) CHECK(name.size() >= 1 && name.size() <= 16 && name.find(' ') == std::string::npos);
  // the order is that of the tables: the levels in table order first, then the single faults
  const std::uint8_t mixed[7] = {0x01, 0, 0, 0, 0x01, 0, 0x08};
  heard.listen(mixed);
  CHECK(heard.warnings.size() == 1 && heard.warnings[0] == "CellVoltHigh");
  CHECK(heard.protections.size() == 2 && heard.protections[0] == "ChgMosOverTemp" && heard.protections[1] == "LowVoltNoChg");
}

int main() {
  test_recovery_constants();
  test_grace_edge();
  test_wait_is_clamped();
  test_silent_count_and_mask();
  test_held_limits();
  test_record_edges();
  test_record_text();
  test_book_empty();
  test_book_characters();
  test_book_room();
  test_book_questions();
  test_book_is_full();
  test_book_offsets_hold_when_full_of_long_answers();
  test_daly_each_bit();
  test_daly_whole_bytes();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
