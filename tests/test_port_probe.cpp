// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// ARMOR-NODE-SOLAR - host tests of the probe of a port (core/port_probe.hpp): it can only send reading questions, it tells an echo from an answer and from silence, it keeps to the
// speeds a port can do, it can be stopped, it ends in time, and it writes down every step. The line and the clock are stand-ins; no equipment has been probed.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

#include "../core/mux_group.hpp"
#include "../core/port_probe.hpp"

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

using namespace armor::solar;
using namespace armor::solar::probe;

static Bytes bytes(const std::string& text) { return Bytes(text.begin(), text.end()); }
static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
static Bytes with_crc_cr(const std::string& text) {
  Bytes out = bytes(text);
  const auto crc = voltronic::wire_crc(out.data(), out.size());
  out.push_back(crc[0]);
  out.push_back(crc[1]);
  out.push_back('\r');
  return out;
}
static Bytes modbus(std::initializer_list<int> head) {
  Bytes out;
  for (const int b : head) out.push_back(static_cast<std::uint8_t>(b));
  const std::uint16_t crc = drivers::crc16_modbus(out.data(), out.size());
  out.push_back(static_cast<std::uint8_t>(crc));
  out.push_back(static_cast<std::uint8_t>(crc >> 8));
  return out;
}

static std::uint64_t g_now = 0;

// What a battery at `slave` answers to the question of sixteen registers from 0x0010 (Modbus 03, 32 data bytes), made by hand: SOC 0x0015 = 87 %, voltage 0x0016 = 5280 (52.80 V).
static Bytes growatt_answer(int slave) {
  Bytes out{static_cast<std::uint8_t>(slave), 0x03, 32};
  for (int i = 0; i < 16; ++i) {
    const unsigned value = i == 5 ? 87 : i == 6 ? 5280 : 0;
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value));
  }
  const std::uint16_t crc = drivers::crc16_modbus(out.data(), out.size());
  out.push_back(static_cast<std::uint8_t>(crc));
  out.push_back(static_cast<std::uint8_t>(crc >> 8));
  return out;
}

static Bytes pylontech_frame(unsigned address, unsigned cid2, const std::string& info) {
  const std::string text = pylontech::build_frame(0x20, address, 0x46, cid2, info);
  return Bytes(text.begin(), text.end());
}

// A line that records every write and answers as told; time passes only in it.
struct FakeLine {
  enum class Mode { kSilent, kEcho, kAnswerPlainQpi, kEchoThenAnswer, kNoise, kStream, kAnswerGrowatt, kRuns, kAnswerGrowatt4800, kListenNoise, kLoneAfterQuestion, kAnswerPylontech, kAnswerExtended };
  Mode mode = Mode::kSilent;
  Bytes extended_question, extended_answer;   // kAnswerExtended: the one question that is answered, at extended_baud, and what comes back
  int extended_baud = 0;
  int baud = 0;
  bool inverted = false;
  Format format = Format::k8N1;
  std::vector<Bytes> writes;
  std::vector<int> bauds, write_bauds;
  std::vector<bool> write_inverted;
  Bytes pending;
  bool any_inverted = false, any_other_format = false;

  bool configure(int b, bool inv, Format f) {
    baud = b; inverted = inv; format = f;
    bauds.push_back(b);
    any_inverted = any_inverted || inv;
    any_other_format = any_other_format || f != Format::k8N1;
    return true;
  }
  void discard() {
    pending.clear();
    if (mode == Mode::kListenNoise && baud == 9600) pending = {0xFE, 0xFF};   // a line nobody drives lets bytes through, also while only listening
  }
  bool write(const std::uint8_t* data, std::size_t length) {
    writes.emplace_back(data, data + length);
    write_bauds.push_back(baud);
    write_inverted.push_back(inverted);
    g_now += length * 10'000 / static_cast<std::uint64_t>(baud) + 1;
    const Bytes sent = writes.back();
    if (mode == Mode::kAnswerGrowatt && baud == 9600 && !inverted && format == Format::k8N1 && sent == drivers::modbus_read(5, 0x0010, 16)) pending = growatt_answer(5);
    const bool right = baud == 2400 && !inverted && format == Format::k8N1 && sent == bytes("QPI\r");
    const Bytes answer = bytes("(PI30\r");
    if (mode == Mode::kEcho) pending = sent;
    if (mode == Mode::kAnswerPlainQpi && right) pending = answer;
    if (mode == Mode::kEchoThenAnswer && right) { pending = sent; pending.insert(pending.end(), answer.begin(), answer.end()); }
    if (mode == Mode::kNoise && baud == 9600) pending = {0x00, 0xF8, 0x80};
    // the bytes the owner heard after a Growatt BMS question: runs of ones and zeros
    if (mode == Mode::kRuns && baud == 9600) pending = {0xFC, 0xF0, 0xE0, 0xFF, 0xF8, 0xF0, 0x00, 0xFF, 0xF8, 0xFE, 0xF8, 0xFF, 0xFF, 0xF0, 0xE0, 0xFF, 0x80, 0x00, 0xFF, 0xFF, 0x00};
    if (mode == Mode::kLoneAfterQuestion && baud == 9600) pending = {0xF0};
    if (mode == Mode::kAnswerPylontech && baud == 19200 && !inverted && format == Format::k8N1 && sent == pylontech_frame(2, 0x42, "02")) pending = pylontech_frame(2, 0x00, "");
    if (mode == Mode::kAnswerExtended && baud == extended_baud && !inverted && format == Format::k8N1 && sent == extended_question) pending = extended_answer;
    if (mode == Mode::kAnswerGrowatt4800 && baud == 4800 && !inverted && format == Format::k8N1 && sent == drivers::modbus_read(5, 0x0010, 16)) pending = growatt_answer(5);
    return true;
  }
  std::size_t read(std::uint8_t* out, std::size_t capacity, unsigned wait_ms) {
    if (mode == Mode::kStream) { g_now += 5; std::fill(out, out + capacity, 0x55); return capacity; }
    if (pending.empty()) { g_now += wait_ms; return 0; }
    g_now += 5;
    const std::size_t n = std::min(capacity, pending.size());
    std::copy(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(n), out);
    pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(n));
    return n;
  }
  std::uint32_t framing_errors() { return 0; }
};

static Clock fake_clock() {
  Clock c;
  c.uptime_ms = [] { return g_now; };
  c.stamp = [] { return "+" + std::to_string(g_now) + "ms"; };
  return c;
}

static std::string run(Probe& p, FakeLine& line) {
  std::string record = p.header();
  for (int guard = 0; !p.finished() && guard < 5000; ++guard) record += p.step(line);
  record += p.summary();
  return record;
}

static void test_only_reading_questions() {
  CHECK(kQueries.size() == 76);
  for (const Query& q : kQueries) {
    const Bytes frame = build(q);
    CHECK(!frame.empty());
    CHECK(read_only(frame));
    CHECK(frame.size() <= 64);   // what an emulated port can send in one piece
    if (!read_only(frame)) std::printf("  refused: %s\n", q.name);
  }
  // setting and control orders of every family are refused
  for (const char* text : {"POP02", "PCP00", "PBT00", "MUCHGC030", "PSDV48.0", "PF", "PE", "QPOP02", "QPI9"}) {
    CHECK(!read_only(with_crc_cr(text)));
    CHECK(!read_only(bytes(std::string(text) + "\r")));
  }
  CHECK(!read_only(with_crc_cr("^S007POP0,1")));
  CHECK(!read_only(bytes("^S007POP\r")));
  CHECK(!read_only(modbus({1, 0x06, 0, 0, 0, 1})));       // write one register
  CHECK(!read_only(modbus({1, 0x05, 0, 0, 0xFF, 0})));    // write a coil
  CHECK(!read_only(modbus({1, 0x10, 0, 0, 0, 1})));       // write registers
  CHECK(!read_only(modbus({1, 0x0F, 0, 0, 0, 1})));
  CHECK(!read_only(modbus({1, 0x16, 0, 0, 0, 1})));
  CHECK(!read_only(modbus({0, 0x03, 0, 0, 0, 1})));       // broadcast
  CHECK(!read_only(modbus({11, 0x03, 0, 0, 0, 1})));
  Bytes daly = drivers::DalyDriver::request(0xD9);        // switches the discharge MOSFET
  CHECK(!read_only(daly));
  CHECK(!read_only(drivers::DalyDriver::request(0x00)));
  CHECK(!read_only(Bytes{0xDD, 0x5A, 0xE1, 0x02, 0x00, 0x02, 0xFF, 0x1B, 0x77}));   // JBD: write the MOSFETs
  CHECK(!read_only(Bytes{0xDD, 0x5A, 0x03, 0x00, 0xFF, 0xFD, 0x77}));
  Bytes jk = drivers::JkDriver::request();
  jk[8] = 0x02;                                           // JK: write
  CHECK(!read_only(jk));
  Bytes ant_write = ant::request(ant::Protocol::kNew);
  ant_write[2] = 0x51;
  CHECK(!read_only(ant_write));
  CHECK(!read_only(bytes(":8EDED0000\n")));               // VE.Direct set
  CHECK(!read_only(bytes(":6B5\n")));                     // VE.Direct restart
  for (const char* c : {"trst\r", "login debug\r", "setbaud\r", "pwr 1\r", "ctrl\r", "shut\r"}) CHECK(!read_only(bytes(c)));
  CHECK(!read_only(Bytes{}));
}

// The questions of a battery in Growatt BMS mode (the public Growatt BMS RS485 protocol): Modbus 03, slaves 0 to 16, sixteen registers from 0x0010 and the one of the state of charge.
static void test_growatt_bms_questions() {
  const auto frame = [](std::initializer_list<int> bytes_of) {
    Bytes out;
    for (const int b : bytes_of) out.push_back(static_cast<std::uint8_t>(b));
    return out;
  };
  // exact frames with their CRC (low byte first); slave 1, SOC is the example of the document: 01 03 00 15 00 01 95 CE
  const struct { int slave; Bytes block, soc; } exact[] = {
      {0, frame({0x00, 0x03, 0x00, 0x10, 0x00, 0x10, 0x44, 0x12}), frame({0x00, 0x03, 0x00, 0x15, 0x00, 0x01, 0x94, 0x1F})},
      {1, frame({0x01, 0x03, 0x00, 0x10, 0x00, 0x10, 0x45, 0xC3}), frame({0x01, 0x03, 0x00, 0x15, 0x00, 0x01, 0x95, 0xCE})},
      {2, frame({0x02, 0x03, 0x00, 0x10, 0x00, 0x10, 0x45, 0xF0}), frame({0x02, 0x03, 0x00, 0x15, 0x00, 0x01, 0x95, 0xFD})},
      {16, frame({0x10, 0x03, 0x00, 0x10, 0x00, 0x10, 0x46, 0x82}), frame({0x10, 0x03, 0x00, 0x15, 0x00, 0x01, 0x96, 0x8F})}};
  for (const auto& e : exact) {
    const std::string slave = std::to_string(e.slave);
    int found = 0;
    for (const Query& q : kQueries) {
      if (std::string(q.name) == "Growatt BMS read slave " + slave + " registers 0x0010 x16") { CHECK(build(q) == e.block && read_only(e.block)); ++found; }
      if (std::string(q.name) == "Growatt BMS read slave " + slave + " SOC 0x0015 x1") { CHECK(build(q) == e.soc && read_only(e.soc)); ++found; }
    }
    CHECK(found == 2);
  }
  // every slave from 0 to 16 has both questions, labelled with its address, and nothing else is of that family
  int growatt = 0;
  for (const Query& q : kQueries) {
    if (!growatt_family(q.family)) continue;
    ++growatt;
    CHECK(has(q.name, "Growatt BMS read slave " + std::to_string(static_cast<int>(q.slave)) + " ") && q.slave <= 16 && !q.core);
    const Bytes f = build(q);
    CHECK(f.size() == 8 && f[0] == q.slave && f[1] == 0x03 && read_only(f));
  }
  CHECK(growatt == 34);
  // nothing near them is a reading: the write functions, another slave, another start or count, a bad CRC
  CHECK(!read_only(modbus({1, 0x10, 0x00, 0x10, 0x00, 0x10})));
  CHECK(!read_only(modbus({1, 0x06, 0x00, 0x13, 0x00, 0x00})));
  CHECK(!read_only(modbus({1, 0x10, 0x00, 0x13, 0x00, 0x01, 0x02, 0x00, 0x00})));   // the preset of the document's change log: 01 10 00 13 00 01 02 00 00
  CHECK(!read_only(modbus({17, 0x03, 0x00, 0x10, 0x00, 0x10})));
  CHECK(!read_only(modbus({1, 0x04, 0x00, 0x10, 0x00, 0x10})));
  CHECK(!read_only(modbus({1, 0x03, 0x00, 0x10, 0x00, 0x11})));
  CHECK(!read_only(modbus({17, 0x03, 0x00, 0x15, 0x00, 0x01})));
  CHECK(!read_only(modbus({1, 0x03, 0x00, 0x11, 0x00, 0x10})));
  CHECK(!read_only(modbus({1, 0x03, 0x00, 0x15, 0x00, 0x02})));
  CHECK(!read_only(modbus({1, 0x03, 0x01, 0x10, 0x00, 0x10})));
  Bytes bad_crc = exact[1].soc;
  bad_crc.back() ^= 0x01;
  CHECK(!read_only(bad_crc));
  // only at 2400, 4800, 9600 and 19200, in normal polarity
  const Query& block = kQueries[37];
  CHECK(growatt_family(block.family));
  CHECK(asked_at(block, 9600, false) && asked_at(block, 19200, false) && asked_at(block, 2400, false) && asked_at(block, 4800, false));
  CHECK(!asked_at(block, 1200, false) && !asked_at(block, 38400, false) && !asked_at(block, 115200, false) && !asked_at(block, 9600, true) && !asked_at(block, 19200, true));
  CHECK(asked_at(kQueries[0], 2400, true) && asked_at(kQueries[8], 115200, false));
  // an emulated port at 19200 at most: 5 listening, 37 questions at each of five speeds, the 34 Growatt ones at four and the 5 of the RS485 protocol of a Pylontech battery at two (336 steps; 258 before)
  {
    g_now = 0;
    Setup setup;
    setup.emulated = true;
    setup.max_baud = 19200;
    Probe p(setup, fake_clock());
    FakeLine line;
    run(p, line);
    CHECK(p.progress().total == 5 + 5 * 37 + 4 * 34 + 2 * 5 && p.progress().total == 336 && p.progress().state == State::kDone);
    int growatt_writes = 0;
    for (std::size_t i = 0; i < line.writes.size(); ++i) {
      const Bytes& w = line.writes[i];
      if (w.size() == 8 && w[1] == 0x03 && w[3] == 0x10 && w[5] == 0x10 && w[2] == 0x00 && w[4] == 0x00) {
        ++growatt_writes;
        CHECK(line.write_bauds[i] == 2400 || line.write_bauds[i] == 4800 || line.write_bauds[i] == 9600 || line.write_bauds[i] == 19200);
        CHECK(!line.write_inverted[i]);
      }
    }
    CHECK(growatt_writes == 17 * 4);
  }
  // a Growatt BMS that answers at 4800 is found there
  {
    g_now = 0;
    Setup setup;
    setup.emulated = true;
    setup.max_baud = 19200;
    Probe p(setup, fake_clock());
    FakeLine line;
    line.mode = FakeLine::Mode::kAnswerGrowatt4800;
    run(p, line);
    CHECK(std::string(p.progress().verdict()) == "answered" && !p.progress().found.empty() && p.progress().found.front().baud == 4800);
  }
  // on a UART port: normal polarity only, at 9600 and 19200, whatever the port's own polarity
  {
    g_now = 0;
    Setup setup;
    setup.invert = true;
    Probe p(setup, fake_clock());
    FakeLine line;
    run(p, line);
    CHECK(p.progress().state == State::kDone && g_now < Probe::kActiveLimitMs);
    // by kind of question: the Growatt BMS ones go out at 2400, 4800, 9600 and 19200 only, the RS485 ones of a Pylontech battery at 9600 and 19200 only, both in normal polarity
    int growatt_writes = 0, pylontech_writes = 0;
    for (std::size_t i = 0; i < line.writes.size(); ++i) {
      const Bytes& w = line.writes[i];
      const int baud = line.write_bauds[i];
      if (w.size() > 2 && w[0] == '~' && w[1] == '2' && w.back() == '\r') {   // not the ANT-BMS request 7E A1 ..., which starts with the same byte and goes to every speed
        ++pylontech_writes;
        CHECK(!line.write_inverted[i] && (baud == 9600 || baud == 19200));
        continue;
      }
      if (w.size() != 8 || w[1] != 0x03 || w[2] != 0x00 || w[4] != 0x00) continue;
      if (!((w[3] == 0x10 && w[5] == 0x10) || (w[3] == 0x15 && w[5] == 0x01))) continue;
      ++growatt_writes;
      CHECK(!line.write_inverted[i] && (baud == 2400 || baud == 4800 || baud == 9600 || baud == 19200));
    }
    CHECK(growatt_writes == 34 * 4);
    CHECK(pylontech_writes == 5 * 2);
  }
  // an answer: a Modbus 03 reply of 32 bytes from slave 5 is found, and a reply from slave 0 (all switches off) is recognised too
  const Bytes answer = growatt_answer(5);
  CHECK(std::string(recognise(answer.data(), answer.size())) == "Modbus");
  const Bytes from_zero = growatt_answer(0);
  CHECK(std::string(recognise(from_zero.data(), from_zero.size())) == "Modbus");
  CHECK(judge(exact[1].block, answer).result == Result::kAnswer);
  {
    g_now = 0;
    Setup setup;
    setup.emulated = true;
    setup.max_baud = 19200;
    Probe p(setup, fake_clock());
    FakeLine line;
    line.mode = FakeLine::Mode::kAnswerGrowatt;
    const std::string record = run(p, line);
    CHECK(std::string(p.progress().verdict()) == "answered" && p.progress().found.size() == 1);
    if (!p.progress().found.empty()) {
      const Found& f = p.progress().found.front();
      CHECK(f.baud == 9600 && f.format == Format::k8N1 && !f.inverted && std::string(f.protocol) == "Modbus");
      CHECK(std::string(f.query) == "Growatt BMS read slave 5 registers 0x0010 x16");
    }
    CHECK(has(record, "ANSWERED Growatt BMS read slave 5 registers 0x0010 x16 at 9600 8N1 normal (Modbus)"));
    CHECK(has(record, "Growatt BMS read slave 5 SOC 0x0015 x1"));
  }
}

static void test_a_silent_port_is_swept_whole_and_in_time() {
  g_now = 0;
  Setup setup;
  setup.port = 5;
  Probe p(setup, fake_clock());
  FakeLine line;
  const std::string record = run(p, line);
  CHECK(p.progress().state == State::kDone);            // inside the time limit
  CHECK(p.progress().step == p.progress().total);
  CHECK(g_now < Probe::kActiveLimitMs);
  CHECK(std::string(p.progress().verdict()) == "silent");
  CHECK(p.progress().combinations == 32);               // 8 speeds x 2 polarities in 8N1, then 8 speeds in 8E1 and 8N2
  CHECK(has(record, "NOT ONE BYTE in 32 combinations"));
  // total silence cannot show swapped A and B: the verdict lists the checks, the swap first
  const size_t swap_at = record.find("(1) swap A and B");
  CHECK(swap_at != std::string::npos);
  CHECK(has(record, "cannot tell whether A and B are swapped"));
  size_t at = swap_at;
  for (const char* step : {"(2) the RJ45 pins of the battery", "(3) the address DIP switches", "(4) that the cable is on the battery's RS-485 port", "(5) connect one battery only", "(6) restart the battery"}) {
    const size_t next = record.find(step, at);
    CHECK(next != std::string::npos);
    if (next != std::string::npos) at = next;
  }
  CHECK(has(record, "pin 1 = 485A, pin 2 = GND, pin 3 = 485B"));
  CHECK(has(record, "received: nothing"));
  CHECK(has(record, "#" + std::to_string(p.progress().total) + " "));
  CHECK(line.any_inverted && line.any_other_format);
  CHECK(!line.writes.empty() && line.writes.size() == p.progress().sent);
  // every byte that went out is one of the reading questions
  std::vector<Bytes> catalogue;
  for (const Query& q : kQueries) catalogue.push_back(build(q));
  for (const Bytes& w : line.writes) {
    CHECK(read_only(w));
    CHECK(std::find(catalogue.begin(), catalogue.end(), w) != catalogue.end());
  }
  Log log;
  log.append(record);
  CHECK(!log.truncated());                              // the whole record of a silent port is kept
}

static void test_echo_answer_and_noise_are_told_apart() {
  {
    g_now = 0;
    Probe p(Setup{}, fake_clock());
    FakeLine line;
    line.mode = FakeLine::Mode::kEcho;
    const std::string record = run(p, line);
    CHECK(std::string(p.progress().verdict()) == "echo");
    CHECK(p.progress().echoes == p.progress().sent && p.progress().answers == 0 && p.progress().unknown == 0);
    CHECK(has(record, "ECHO of what was sent"));
    CHECK(has(record, "only an ECHO"));
  }
  for (const auto mode : {FakeLine::Mode::kAnswerPlainQpi, FakeLine::Mode::kEchoThenAnswer}) {
    g_now = 0;
    Probe p(Setup{}, fake_clock());
    FakeLine line;
    line.mode = mode;
    const std::string record = run(p, line);
    CHECK(std::string(p.progress().verdict()) == "answered");
    CHECK(p.progress().answers == 1 && p.progress().found.size() == 1);
    if (!p.progress().found.empty()) {
      const Found& f = p.progress().found.front();
      CHECK(f.baud == 2400 && f.format == Format::k8N1 && !f.inverted);
      CHECK(std::string(f.query) == "Voltronic QPI without CRC (PI00/PI16)");
      CHECK(std::string(f.protocol) == "Voltronic");
    }
    CHECK(has(record, "ANSWERED Voltronic QPI without CRC (PI00/PI16) at 2400 8N1 normal"));
    CHECK(has(record, "|(PI30.|") || mode == FakeLine::Mode::kEchoThenAnswer);
    CHECK((p.progress().echoes == 1) == (mode == FakeLine::Mode::kEchoThenAnswer));
  }
  {
    g_now = 0;
    Probe p(Setup{}, fake_clock());
    FakeLine line;
    line.mode = FakeLine::Mode::kNoise;
    const std::string record = run(p, line);
    CHECK(std::string(p.progress().verdict()) == "bytes");
    CHECK(p.progress().rx_bytes > 0 && !p.progress().noise.empty() && p.progress().noise.front().baud == 9600);
    CHECK(has(record, "00 F8 80"));
  }
}

// The "garbage" heuristic: bytes that are mostly runs of ones and zeros
static void test_pylontech_rs485_questions() {
  int found = 0;
  for (const Query& q : kQueries) {
    if (q.family != Family::kPylontechRs485) continue;
    ++found;
    const Bytes f = build(q);
    CHECK(f == pylontech_frame(q.slave, q.number, q.text) && read_only(f) && f.size() <= 64 && !q.core);
    CHECK(q.number == 0x42 || q.number == 0x47);
    CHECK(asked_at(q, 9600, false) && asked_at(q, 19200, false) && !asked_at(q, 4800, false) && !asked_at(q, 2400, false) && !asked_at(q, 115200, false) && !asked_at(q, 9600, true) && !asked_at(q, 19200, true));
  }
  CHECK(found == 5);
  // the ANT-BMS request starts with 0x7E too: it is not a Pylontech frame, and the guard still takes it as its own
  const Bytes ant = ant::request(ant::Protocol::kNew);
  CHECK(ant.size() == 10 && ant[0] == '~' && ant[1] == 0xA1 && read_only(ant));
  CHECK(!read_only(Bytes{'~', '2', '0', '2', '4', '6', '4', '2', '\r'}) && !read_only(Bytes{'~', 0xA1, 0x01, 0x00, 0x00, 0xBE, 0x18, 0x55, 0xAA, 0x56}));
  // the exact frame the driver sends for the analogue values of address 2 with info 02 (check sum included)
  CHECK(pylontech_frame(2, 0x42, "02") == bytes(pylontech::build_frame(0x20, 2, 0x46, 0x42, "02")));
  // nothing near them is a reading: another command (the management one, the settings, the serial number), another version or battery type, a wrong check sum or length, a longer INFO
  for (const unsigned cid2 : {0x00u, 0x43u, 0x44u, 0x45u, 0x51u, 0x92u, 0x93u, 0x2Fu, 0x81u, 0xA0u}) CHECK(!read_only(pylontech_frame(2, cid2, "02")) && !read_only(pylontech_frame(2, cid2, "")));
  CHECK(!read_only(pylontech_frame(2, 0x42, "")) && !read_only(pylontech_frame(2, 0x42, "0200")) && !read_only(pylontech_frame(2, 0x47, "02")));
  {
    const std::string other_version = pylontech::build_frame(0x21, 2, 0x46, 0x42, "02"), other_type = pylontech::build_frame(0x20, 2, 0x4A, 0x42, "02"), address0 = pylontech::build_frame(0x20, 0, 0x46, 0x42, "02");
    CHECK(!read_only(bytes(other_version)) && !read_only(bytes(other_type)) && !read_only(bytes(address0)));
    Bytes bad_sum = pylontech_frame(2, 0x42, "02");
    bad_sum[bad_sum.size() - 3] = bad_sum[bad_sum.size() - 3] == '0' ? '1' : '0';
    CHECK(!read_only(bad_sum));
    Bytes no_cr = pylontech_frame(2, 0x42, "02");
    no_cr.pop_back();
    CHECK(!read_only(no_cr));
  }
  // its reply is recognised, whole and with a leading echo
  const Bytes reply = pylontech_frame(2, 0x00, "");
  CHECK(std::string(recognise(reply.data(), reply.size())) == "Pylontech RS485");
  Bytes damaged = reply;
  damaged[5] = damaged[5] == '0' ? '1' : '0';
  CHECK(std::string(recognise(damaged.data(), damaged.size())).empty());
  {
    g_now = 0;
    Setup setup;
    setup.emulated = true;
    setup.max_baud = 19200;
    Probe p(setup, fake_clock());
    FakeLine line;
    line.mode = FakeLine::Mode::kAnswerPylontech;
    run(p, line);
    CHECK(std::string(p.progress().verdict()) == "answered" && !p.progress().found.empty());
    CHECK(p.progress().found.front().baud == 19200 && std::string(p.progress().found.front().protocol) == "Pylontech RS485");
  }
}

// Line noise: bytes while only listening, or only isolated run bytes, and nobody answers
static void test_line_noise_is_told() {
  CHECK(lone_runs(Bytes{0xFE}.data(), 1) && lone_runs(Bytes{0xFF, 0xF0}.data(), 2) && lone_runs(Bytes{0xC0}.data(), 1) && lone_runs(Bytes{0x80, 0x00}.data(), 2));
  CHECK(!lone_runs(Bytes{}.data(), 0) && !lone_runs(Bytes{0xFF, 0xFF, 0xFF}.data(), 3) && !lone_runs(Bytes{0x12}.data(), 1) && !lone_runs(Bytes{0xFF, 0x12}.data(), 2));
  for (const FakeLine::Mode mode : {FakeLine::Mode::kListenNoise, FakeLine::Mode::kLoneAfterQuestion}) {
    g_now = 0;
    Probe p(Setup{}, fake_clock());
    FakeLine line;
    line.mode = mode;
    const std::string record = run(p, line);
    CHECK(std::string(p.progress().verdict()) == "noise" && p.progress().answers == 0);
    CHECK((p.progress().listen_hits > 0) == (mode == FakeLine::Mode::kListenNoise) && p.progress().lone == p.progress().unknown);
    CHECK(has(record, "nobody is transmitting on this line") && has(record, "(1) a common ground (GND) between the node and the battery (pin 2 of the RJ45 in Pylontech and Dyness)"));
    CHECK(has(record, "(6) measure the voltage between A and B at rest with a multimeter") && !has(record, "NOT ONE BYTE"));
  }
  // longer garbage after a question is a run, not noise; an answer wins over everything
  {
    g_now = 0;
    Probe p(Setup{}, fake_clock());
    FakeLine line;
    line.mode = FakeLine::Mode::kRuns;
    run(p, line);
    CHECK(std::string(p.progress().verdict()) == "runs" && p.progress().listen_hits == 0);
  }
}

static void test_runs_of_ones_and_zeros_are_told() {
  const Bytes owner{0xFC, 0xF0, 0xE0, 0xFF, 0xF8, 0xF0, 0x00, 0xFF, 0xF8, 0xFE, 0xF8, 0xFF, 0xFF, 0xF0, 0xE0, 0xFF, 0x80, 0x00, 0xFF, 0xFF, 0x00};
  CHECK(bit_runs(owner));
  CHECK(bit_runs(Bytes{0x00, 0x00, 0x00, 0x00}) && bit_runs(Bytes{0xFF, 0xFE, 0x80, 0xF8, 0xFC, 0x34}));
  CHECK(!bit_runs(Bytes{}) && !bit_runs(Bytes{0xFF, 0xFF, 0xFF}));                                  // too few bytes to say
  CHECK(!bit_runs(Bytes{0x01, 0x03, 0x20, 0x00, 0x10, 0x00, 0xFF}));                                  // a frame
  CHECK(!bit_runs(Bytes{'(', 'P', 'I', '3', '0', '\r'}) && !bit_runs(Bytes{0xFF, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC}));
  CHECK(bit_runs(Bytes{0xFF, 0xFF, 0xFF, 0x12, 0x00, 0x00, 0xF0, 0xFC, 0x80, 0x33}));                // 7 of 10 are runs
  CHECK(!bit_runs(Bytes{0xFF, 0xFF, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0x00, 0xF0}));               // 4 of 10 are not enough
  // the verdict of the step and of the probe
  const Verdict v = judge(drivers::modbus_read(1, 0x0010, 16), owner);
  CHECK(v.result == Result::kUnknown && v.runs && !v.echo);
  CHECK(!judge(bytes("QPI\r"), Bytes{0x12, 0x34, 0x56, 0x78}).runs);
  g_now = 0;
  Probe p(Setup{}, fake_clock());
  FakeLine line;
  line.mode = FakeLine::Mode::kRuns;
  const std::string record = run(p, line);
  CHECK(std::string(p.progress().verdict()) == "runs" && p.progress().runs > 0 && p.progress().runs == p.progress().unknown);
  CHECK(has(record, "bytes with runs of ones and zeros: looks like a different speed (try 4800/2400) or line noise (bias/termination of the bus, A/B, one battery only)"));
  CHECK(has(record, "FC F0 E0 FF F8 F0 00 FF F8 FE F8 FF FF F0 E0 FF"));
  CHECK(!has(record, "NOT ONE BYTE"));
}

static void test_what_came_is_recognised() {
  const auto name = [](const Bytes& b) { return std::string(recognise(b.data(), b.size())); };
  CHECK(name(with_crc_cr("(PI30")) == "Voltronic");
  CHECK(name(modbus({5, 0x03, 2, 0x12, 0x34})) == "Modbus");
  CHECK(name(modbus({1, 0x84, 2})) == "Modbus");
  CHECK(name(bytes("PID\t0xA05F\r\nV\t13200\r\n")) == "VE.Direct text");
  CHECK(name(bytes(":78DED00D204FF\n")) == "VE.Direct HEX");
  CHECK(name(bytes("pwr\r\n@\r\npylon>")) == "Pylontech console");
  CHECK(name(Bytes{0x00, 0xFF, 0x80, 0x12, 0x00}) == "");
  CHECK(judge(bytes("QPI\r"), bytes("QPI\rQPI\r")).result == Result::kEcho);
  CHECK(judge(bytes("QPIGS\r"), bytes("QPIG")).result == Result::kEcho);
  CHECK(judge(bytes("QPI\r"), Bytes{}).result == Result::kNothing);
}

static void test_the_speeds_of_each_port() {
  {   // an emulated port: only 8N1, normal polarity, 19200 at most, and the record says what was skipped and why
    g_now = 0;
    Setup setup;
    setup.port = 9;
    setup.emulated = true;
    setup.max_baud = 19200;
    setup.inverter = true;
    setup.fast = true;   // asking for more does not make the port faster
    Probe p(setup, fake_clock());
    FakeLine line;
    const std::string record = run(p, line);
    CHECK(p.progress().state == State::kDone);
    CHECK(*std::max_element(line.bauds.begin(), line.bauds.end()) == 19200);
    CHECK(!line.any_inverted && !line.any_other_format);
    CHECK(p.progress().combinations == 5);
    CHECK(has(record, "speeds tried: 1200, 2400, 4800, 9600, 19200\n"));
    CHECK(has(record, "speeds skipped: 38400, 57600, 115200 (this port reaches 19200 baud at most)"));
  }
  {   // an inverter on a UART: 19200 at most unless the faster ones are asked for
    g_now = 0;
    Setup setup;
    setup.inverter = true;
    Probe p(setup, fake_clock());
    FakeLine line;
    const std::string record = run(p, line);
    CHECK(*std::max_element(line.bauds.begin(), line.bauds.end()) == 19200);
    CHECK(has(record, "speeds skipped: 38400, 57600, 115200 (an inverter port, and the faster speeds were not asked for)"));
    setup.fast = true;
    Probe fast(setup, fake_clock());
    FakeLine second;
    run(fast, second);
    CHECK(*std::max_element(second.bauds.begin(), second.bauds.end()) == 115200);
  }
  {   // the port's own speed and polarity go first
    g_now = 0;
    Setup setup;
    setup.baud = 9600;
    setup.invert = true;
    Probe p(setup, fake_clock());
    FakeLine line;
    p.step(line);
    CHECK(line.bauds.front() == 9600 && line.inverted);
  }
  {   // no TX pin: only listening
    g_now = 0;
    Setup setup;
    setup.can_transmit = false;
    Probe p(setup, fake_clock());
    FakeLine line;
    run(p, line);
    CHECK(p.progress().state == State::kDone && line.writes.empty() && p.progress().sent == 0);
  }
}

static void test_stop_and_time_limit() {
  {
    g_now = 0;
    Probe p(Setup{}, fake_clock());
    FakeLine line;
    std::atomic<bool> cancel{false};
    for (int i = 0; i < 30; ++i) p.step(line, &cancel);
    const std::size_t sent = line.writes.size();
    cancel = true;
    p.step(line, &cancel);
    p.step(line, &cancel);
    CHECK(p.progress().state == State::kStopped && p.progress().step == 30 && line.writes.size() == sent);
    CHECK(has(p.summary(), "stopped by hand: 30 of "));
  }
  {   // a line that never stops talking: every step is cut, and the whole probe ends at its limit
    g_now = 0;
    Probe p(Setup{}, fake_clock());
    FakeLine line;
    line.mode = FakeLine::Mode::kStream;
    Log log;
    for (int guard = 0; !p.finished() && guard < 5000; ++guard) log.append(p.step(line));
    log.append(p.summary(), true);
    CHECK(p.progress().state == State::kTimeLimit);
    CHECK(g_now <= Probe::kActiveLimitMs + 2 * Probe::kStepLimitMs);
    CHECK(log.truncated());                          // too much to keep it all: the summary is still there
    CHECK(has(log.text(), "SUMMARY"));
    CHECK(log.size() < 400 * 1024);
  }
}

static void test_the_record_is_read_in_pieces() {
  Log log(10'000);
  std::string all;
  for (int i = 0; i < 300; ++i) {
    const std::string line = "line " + std::to_string(i) + " of the record\n";
    log.append(line);
    all += line;
  }
  CHECK(all.size() > Log::kPiece && log.text() == all.substr(0, log.size()));
  std::string again;
  char piece[1000];
  for (std::size_t n; (n = log.read(again.size(), piece, sizeof piece)) > 0;) again.append(piece, n);
  CHECK(again == log.text());
  CHECK(log.read(log.size(), piece, sizeof piece) == 0);
}

// A port that is being probed gets no turns; the others of its multiplexed group go on.
struct IdleLine : MuxLine {
  std::vector<std::size_t> selected;
  void select(std::size_t channel) override { selected.push_back(channel); }
  bool configure(int, bool) override { return true; }
  void discard() override {}
  std::size_t read(std::uint8_t*, std::size_t, unsigned wait_ms) override { g_now += wait_ms; return 0; }
  bool write(const std::uint8_t*, std::size_t) override { return true; }
};

static void test_a_paused_member_leaves_the_others_reading() {
  g_now = 0;
  std::vector<MuxMember> members;
  for (std::size_t i = 0; i < 2; ++i) {
    MuxMember m;
    m.port = i;
    m.channel = i;
    m.poller = std::make_unique<Poller>(armor::config::Kind::kVoltronic, "node", "inverter-" + std::to_string(i), 2, 0, "pi30", 0);
    members.push_back(std::move(m));
  }
  MuxGroup group(std::move(members));
  group.set_paused(0, true);
  IdleLine line;
  MuxClock clock;
  clock.uptime_ms = [] { return g_now; };
  clock.wall_clock_is_set = [] { return false; };
  clock.wall_clock_ms = [] { return g_now; };
  for (int i = 0; i < 3000; ++i) group.step(line, clock, 20);
  CHECK(!line.selected.empty());
  CHECK(std::all_of(line.selected.begin(), line.selected.end(), [](std::size_t c) { return c == 1; }));
  group.set_paused(0, false);
  line.selected.clear();
  for (int i = 0; i < 3000; ++i) group.step(line, clock, 20);
  CHECK(std::find(line.selected.begin(), line.selected.end(), 0u) != line.selected.end());
}

// ---- the extended level ---------------------------------------------------------------------------------------------------------------------------------------

struct Vector {
  const char* name;
  const char* hex;
};
// What every question of kExtended is on the wire, worked out apart from the builders (a separate implementation of each frame: CRC-16/MODBUS, CRC-16/XMODEM with the delimiter rule of
// Voltronic, the length and check sum of the ASCII frames of the Pylontech family, the sums of DALY and JBD, the 0x55 rule of VE.Direct HEX).
static const Vector kExtendedVectors[] = {
    {"Voltronic QMOD with CRC (PI30)", "514D4F4449C10D"},
    {"Voltronic QPIRI with CRC (PI30)", "5150495249F8540D"},
    {"Voltronic QPIWS with CRC (PI30)", "5150495753B4DA0D"},
    {"Voltronic QID with CRC (PI30)", "514944D6EA0D"},
    {"Voltronic QVFW with CRC (PI30)", "5156465762990D"},
    {"Voltronic QMN with CRC (PI30)", "514D4EBB640D"},
    {"Voltronic QFLAG with CRC (PI30)", "51464C414798740D"},
    {"Voltronic QDI with CRC (PI30)", "514449711B0D"},
    {"Voltronic QPGS0 with CRC (PI30)", "51504753303FDA0D"},
    {"Voltronic QMOD without CRC (PI00/PI16)", "514D4F440D"},
    {"Voltronic QPIRI without CRC (PI00/PI16)", "51504952490D"},
    {"Voltronic ^P006MOD (PI18)", "5E503030364D4F44DDBE0D"},
    {"Voltronic ^P007PIRI (PI18)", "5E5030303750495249EE380D"},
    {"Voltronic ^P005ID (PI18)", "5E50303035494419CD0D"},
    {"Voltronic ^P006VFW (PI18)", "5E50303036564657F6E60D"},
    {"Voltronic ^P006FWS (PI18)", "5E50303036465753C5430D"},
    {"Voltronic ^P004MOD (PI17)", "5E503030344D4F440D"},
    {"Voltronic ^P003ID (PI17)", "5E5030303349440D"},
    {"Voltronic ^P004VFW (PI17)", "5E503030345646570D"},
    {"Modbus 04 slave 1 register 3000 (Growatt TL-X / MIN inverter status)", "01040BB80001B3CB"},
    {"Modbus 04 slave 1 register 1000 (Growatt SPA / SPH system work mode)", "010403E80001B1BA"},
    {"Modbus 03 slave 1 register 43 (Growatt device type code)", "0103002B0001F402"},
    {"Modbus 04 slave 1 register 33000 (Solis model number)", "010480E80001983E"},
    {"Modbus 04 slave 1 register 33095 (Solis inverter status)", "010481470001A9E3"},
    {"Modbus 03 slave 1 register 59 (Deye / Sunsynk overall state)", "0103003B0001F5C7"},
    {"Modbus 03 slave 1 register 184 (Deye / Sunsynk battery state of charge)", "010300B80001042F"},
    {"Modbus 03 slave 1 register 0x0404 (Sofar system state)", "010304040001C4FB"},
    {"Modbus 03 slave 1 register 0x0445 (Sofar serial number)", "01030445000194EF"},
    {"Modbus 03 slave 247 registers 35000 x33 (GoodWe ET device information)", "F70388B800213AC1"},
    {"Modbus 04 slave 1 register 0x3100 (EPEVER PV array voltage)", "0104310000013F36"},
    {"Modbus 04 slave 1 register 0x3200 (EPEVER battery status)", "0104320000013F72"},
    {"Modbus 03 slave 1 register 0x000C (Renogy controller model)", "0103000C00014409"},
    {"Modbus 03 slave 1 register 0x000A (Renogy maximum voltage and current)", "0103000A0001A408"},
    {"Modbus 03 slave 1 register 0x0210 (SRNE hybrid machine state)", "0103021000018477"},
    {"Modbus 03 slave 1 registers 0..36 (PACE BMS Modbus)", "0103000000258411"},
    {"Modbus 03 slave 0xD2 registers 0x00..0x3D (DALY BMS Modbus)", "D2030000003ED7B9"},
    {"Modbus 03 slave 1 registers 0x1200 x32 (JK BMS Modbus)", "010312000020416A"},
    {"Modbus 04 slave 0 registers 0x1000 x17 (Seplos V3 BMS)", "0004100000113517"},
    {"DALY 0x91 minimum and maximum cell voltage", "A540910800000000000000007E"},
    {"DALY 0x92 minimum and maximum temperature", "A540920800000000000000007F"},
    {"DALY 0x93 charge and discharge MOSFET state", "A5409308000000000000000080"},
    {"DALY 0x94 status information", "A5409408000000000000000081"},
    {"DALY 0x95 cell voltages", "A5409508000000000000000082"},
    {"JBD 0x04 cell voltages", "DDA50400FFFC77"},
    {"JBD 0x05 hardware name", "DDA50500FFFB77"},
    {"VE.Direct HEX ping (:154)", "3A3135340A"},
    {"VE.Direct HEX application version (:352)", "3A3335320A"},
    {"VE.Direct HEX product id (:451)", "3A3435310A"},
    {"VE.Direct HEX get 0x0100 (product id register)", "3A3730303031303034440A"},
    {"VE.Direct HEX get 0x0102 (application version register)", "3A3730323031303034420A"},
    {"Pylontech RS485 protocol version (0x4F) address 0", "7E323030303436344630303030464439410D"},
    {"Pylontech RS485 protocol version (0x4F) address 1", "7E323030313436344630303030464439390D"},
    {"Pylontech RS485 protocol version (0x4F) address 2", "7E323030323436344630303030464439380D"},
    {"Pylontech RS485 manufacturer information (0x51) address 0", "7E323030303436353130303030464441450D"},
    {"Pylontech RS485 manufacturer information (0x51) address 1", "7E323030313436353130303030464441440D"},
    {"Pylontech RS485 manufacturer information (0x51) address 2", "7E323030323436353130303030464441430D"},
    {"Pylontech RS485 system parameters (0x47) address 0", "7E323030303436343730303030464441390D"},
    {"Seplos V2 telemetry (0x42) address 0 info 00", "7E3230303034363432453030323030464433370D"},
    {"Seplos V2 alarms (0x44) address 0 info 00", "7E3230303034363434453030323030464433350D"},
    {"Pylontech RS485 alarms (0x44) address 1 info 01", "7E3230303134363434453030323031464433330D"},
    {"Pylontech RS485 alarms (0x44) address 2 info 02", "7E3230303234363434453030323032464433310D"},
    {"Pylontech RS485 charge and discharge management (0x92) address 1 info 01", "7E3230303134363932453030323031464433300D"},
    {"Pylontech RS485 charge and discharge management (0x92) address 2 info 02", "7E3230303234363932453030323032464432450D"},
    {"Pylontech RS485 serial number (0x93) address 1 info 01", "7E3230303134363933453030323031464432460D"},
    {"Pylontech RS485 serial number (0x93) address 2 info 02", "7E3230303234363933453030323032464432440D"},
    {"Pylontech V3.5 system analogue values (0x61) host address 0x12", "7E323031323436363130303030464441410D"},
    {"Pylontech V3.5 system alarms (0x62) host address 0x12", "7E323031323436363230303030464441390D"},
    {"Pylontech V3.5 system management (0x63) host address 0x12", "7E323031323436363330303030464441380D"},
    {"PACE RS485 analogue values (0x42) address 1 info 01", "7E3235303134363432453030323031464433300D"},
    {"PACE RS485 status and alarms (0x44) address 1 info 01", "7E3235303134363434453030323031464432450D"},
    {"PACE RS485 protocol version (0x4F) address 1", "7E323530313436344630303030464439340D"},
    {"PACE RS485 manufacturer information (0x51) address 1", "7E323530313436353130303030464441380D"},
    {"PACE RS485 hardware version (0xC1) address 1", "7E323530313436433130303030464439410D"},
    {"PACE RS485 serial number (0xC2) address 1", "7E323530313436433230303030464439390D"},
};

static constexpr std::size_t kExtendedTotal = 74;           // the questions of the extended level
static constexpr std::size_t kExtendedSteps19200 = 93;      // its steps on a port that reaches 19200 baud at most (a question at two speeds is two steps)

static std::string hex_of(const Bytes& b) {
  std::string out;
  for (const std::uint8_t v : b) {
    out += hex_digit(v >> 4);
    out += hex_digit(v & 15);
  }
  return out;
}

static Bytes family_frame(unsigned version, unsigned address, unsigned cid1, unsigned cid2, const std::string& info) { return bytes(pylontech::build_frame(version, address, cid1, cid2, info)); }

static Bytes question_named(const char* name) {
  for (const Extra& e : kExtended) if (std::string(e.query.name) == name) return build(e.query);
  return Bytes();
}

static void test_extended_questions_are_the_documented_frames() {
  constexpr std::size_t kVectors = sizeof kExtendedVectors / sizeof kExtendedVectors[0];
  CHECK(kExtendedCount == kVectors && kExtendedCount == kExtendedTotal);
  std::vector<std::string> names;
  for (const Query& q : kQueries) names.push_back(q.name);
  for (std::size_t i = 0; i < kExtendedCount && i < kVectors; ++i) {
    const Query& q = kExtended[i].query;
    const Bytes frame = build(q);
    CHECK(std::string(q.name) == kExtendedVectors[i].name);
    CHECK(hex_of(frame) == kExtendedVectors[i].hex);
    CHECK(read_only(frame, true) && frame.size() <= 64 && !q.core);
    CHECK(std::find(names.begin(), names.end(), q.name) == names.end());   // no name twice, none of the standard table's
    names.push_back(q.name);
    CHECK(&query_at(kQueries.size() + i) == &q);
    CHECK(kExtended[i].baud >= 1200 && (kExtended[i].baud2 == 0 || kExtended[i].baud2 >= 1200));
  }
  // frames published by the makers or by the public projects, byte for byte (the Seplos ones are the examples of syssi/esphome-seplos-bms, the VE.Direct one is Victron's own example)
  CHECK(family_frame(0x20, 0, 0x46, 0x42, "00") == bytes("~20004642E00200FD37\r"));
  CHECK(family_frame(0x20, 0, 0x46, 0x47, "") == bytes("~200046470000FDA9\r"));
  CHECK(family_frame(0x20, 0, 0x46, 0x4F, "") == bytes("~2000464F0000FD9A\r"));
  CHECK(family_frame(0x20, 0, 0x46, 0x51, "") == bytes("~200046510000FDAE\r"));
  CHECK(question_named("Seplos V2 telemetry (0x42) address 0 info 00") == bytes("~20004642E00200FD37\r"));
  CHECK(question_named("Pylontech RS485 protocol version (0x4F) address 0") == bytes("~2000464F0000FD9A\r"));
  CHECK(question_named("Pylontech RS485 manufacturer information (0x51) address 0") == bytes("~200046510000FDAE\r"));
  CHECK(question_named("Pylontech RS485 system parameters (0x47) address 0") == bytes("~200046470000FDA9\r"));
  CHECK(drivers::VedirectHexDriver::request(0x0FFF) == bytes(":7FF0F0040\n"));
  CHECK(question_named("VE.Direct HEX ping (:154)") == bytes(":154\n") && question_named("VE.Direct HEX application version (:352)") == bytes(":352\n") && question_named("VE.Direct HEX product id (:451)") == bytes(":451\n"));
  CHECK(question_named("VE.Direct HEX get 0x0100 (product id register)") == bytes(":70001004D\n") && question_named("VE.Direct HEX get 0x0102 (application version register)") == bytes(":70201004B\n"));
  CHECK(question_named("Modbus 03 slave 1 registers 0..36 (PACE BMS Modbus)") == modbus({1, 3, 0, 0, 0, 37}));
  CHECK(question_named("Modbus 04 slave 0 registers 0x1000 x17 (Seplos V3 BMS)") == modbus({0, 4, 0x10, 0, 0, 17}));
  CHECK(question_named("Modbus 03 slave 247 registers 35000 x33 (GoodWe ET device information)") == modbus({0xF7, 3, 0x88, 0xB8, 0, 33}));
  CHECK(question_named("DALY 0x91 minimum and maximum cell voltage") == drivers::DalyDriver::request(0x91));
  CHECK(question_named("JBD 0x04 cell voltages") == (Bytes{0xDD, 0xA5, 0x04, 0x00, 0xFF, 0xFC, 0x77}));
  CHECK(question_named("JBD 0x05 hardware name") == (Bytes{0xDD, 0xA5, 0x05, 0x00, 0xFF, 0xFB, 0x77}));
  CHECK(question_named("Voltronic QMOD without CRC (PI00/PI16)") == bytes("QMOD\r"));
  CHECK(question_named("Voltronic ^P004MOD (PI17)") == bytes("^P004MOD\r") && question_named("Voltronic ^P003ID (PI17)") == bytes("^P003ID\r"));
  CHECK(question_named("not a question").empty());
}

static void test_the_extended_lock_takes_only_those_readings() {
  const auto ext = [](const Bytes& f) { return read_only(f, true); };
  // what only the extended lock lets through: the standard probe never sends any of it
  for (const char* name : {"Pylontech RS485 protocol version (0x4F) address 0", "PACE RS485 analogue values (0x42) address 1 info 01", "VE.Direct HEX ping (:154)", "Voltronic QMOD with CRC (PI30)",
                           "Modbus 04 slave 0 registers 0x1000 x17 (Seplos V3 BMS)", "Voltronic ^P006MOD (PI18)", "Voltronic ^P004MOD (PI17)", "Pylontech V3.5 system alarms (0x62) host address 0x12"}) {
    const Bytes f = question_named(name);
    CHECK(!f.empty() && ext(f) && !read_only(f));
  }
  // the Pylontech family: version 0x20 or 0x25, a battery, one of the readings with its INFO size
  CHECK(ext(family_frame(0x20, 0, 0x46, 0x4F, "")) && ext(family_frame(0x25, 1, 0x46, 0xC1, "")) && ext(family_frame(0x25, 1, 0x46, 0xC2, "")) && ext(family_frame(0x20, 0x12, 0x46, 0x61, "")));
  CHECK(ext(family_frame(0x20, 254, 0x46, 0x93, "FE")) && ext(family_frame(0x20, 3, 0x46, 0x92, "03")) && ext(family_frame(0x20, 0, 0x46, 0x47, "")));
  for (const unsigned version : {0x20u, 0x25u}) {
    for (const unsigned cid2 : {0x00u, 0x43u, 0x45u, 0x46u, 0x49u, 0x4Au, 0x4Eu, 0x80u, 0x90u, 0x91u, 0x94u, 0x95u, 0x96u, 0xA0u, 0xA1u, 0xA2u, 0xB0u, 0xC0u, 0xC3u, 0xE0u, 0xFFu}) {
      for (const char* info : {"", "02", "0200", "0102030405"}) CHECK(!ext(family_frame(version, 2, 0x46, cid2, info)));   // anything that is not one of the readings (the settings and the controls)
    }
  }
  CHECK(!ext(family_frame(0x20, 2, 0x46, 0x42, "")) && !ext(family_frame(0x20, 2, 0x46, 0x42, "0200")) && !ext(family_frame(0x20, 2, 0x46, 0x4F, "00")) && !ext(family_frame(0x20, 2, 0x46, 0x51, "02")));
  CHECK(!ext(family_frame(0x20, 2, 0x46, 0x47, "02")) && !ext(family_frame(0x20, 2, 0x46, 0x92, "")) && !ext(family_frame(0x20, 2, 0x46, 0x93, "0200")) && !ext(family_frame(0x20, 2, 0x46, 0x44, "")));
  CHECK(!ext(family_frame(0x21, 2, 0x46, 0x4F, "")) && !ext(family_frame(0x22, 2, 0x46, 0x4F, "")) && !ext(family_frame(0x26, 2, 0x46, 0x4F, "")) && !ext(family_frame(0x20, 2, 0x4A, 0x4F, "")));
  CHECK(!ext(family_frame(0x20, 255, 0x46, 0x4F, "")) && !ext(family_frame(0x20, 2, 0x46, 0xC1, "")) && !ext(family_frame(0x20, 2, 0x46, 0xC2, "")));   // PACE's own commands, only at its version
  CHECK(!ext(family_frame(0x20, 2, 0x46, 0x61, "")) && !ext(family_frame(0x25, 0x12, 0x46, 0x61, "")) && !ext(family_frame(0x20, 0x12, 0x46, 0x64, "")) && !ext(family_frame(0x20, 0x12, 0x46, 0x61, "00")));
  {
    Bytes damaged = family_frame(0x20, 0, 0x46, 0x4F, "");
    damaged[damaged.size() - 3] = damaged[damaged.size() - 3] == '0' ? '1' : '0';
    CHECK(!ext(damaged));
    Bytes no_cr = family_frame(0x20, 0, 0x46, 0x4F, "");
    no_cr.pop_back();
    CHECK(!ext(no_cr));
    Bytes too_long = family_frame(0x20, 0, 0x46, 0x42, "00");
    too_long.insert(too_long.end() - 1, 4, '0');
    CHECK(!ext(too_long));
  }
  // Modbus: only the blocks of the drivers and GoodWe's, exactly, and function 03 or 04 as each says
  CHECK(ext(modbus({0, 4, 0x10, 0, 0, 17})) && ext(modbus({1, 3, 0, 0, 0, 37})) && ext(modbus({0xD2, 3, 0, 0, 0, 62})) && ext(modbus({1, 3, 0x12, 0, 0, 32})) && ext(modbus({0xF7, 3, 0x88, 0xB8, 0, 33})));
  for (const int function : {0x01, 0x02, 0x05, 0x06, 0x0F, 0x10, 0x16, 0x17, 0x2B}) CHECK(!ext(modbus({0xF7, function, 0x88, 0xB8, 0, 33})) && !ext(modbus({0, function, 0x10, 0, 0, 17})) && !ext(modbus({0xD2, function, 0, 0, 0, 62})));
  CHECK(!ext(modbus({0, 3, 0x10, 0, 0, 17})) && !ext(modbus({0, 4, 0x10, 0, 0, 18})) && !ext(modbus({0, 4, 0x10, 1, 0, 17})) && !ext(modbus({0xD3, 3, 0, 0, 0, 62})) && !ext(modbus({0xD2, 4, 0, 0, 0, 62})));
  CHECK(!ext(modbus({0xF7, 3, 0x88, 0xB8, 0, 1})) && !ext(modbus({0xF7, 3, 0x88, 0xB9, 0, 33})) && !ext(modbus({0xF8, 3, 0x88, 0xB8, 0, 33})) && !ext(modbus({1, 3, 0x12, 0, 0, 33})));
  {
    Bytes bad_crc = modbus({0xF7, 3, 0x88, 0xB8, 0, 33});
    bad_crc.back() ^= 0x01;
    CHECK(!ext(bad_crc));
  }
  // VE.Direct HEX: ping, application version, product id and get of two registers; never boot (0), restart (6), set (8), a wrong checksum or another register
  CHECK(ext(bytes(":154\n")) && ext(bytes(":352\n")) && ext(bytes(":451\n")) && ext(bytes(":70001004D\n")) && ext(bytes(":70201004B\n")));
  for (const char* text : {":0A5\n", ":6AF\n", ":8EDED0000\n", ":155\n", ":154", ":154\r\n", ":153\n", ":7FF0F0040\n", ":70001004E\n", ":A0000\n", ":451", ":8000100\n"}) CHECK(!ext(bytes(text)));
  CHECK(!read_only(bytes(":154\n")) && !read_only(bytes(":352\n")) && !read_only(bytes(":451\n")) && !read_only(bytes(":70001004D\n")));
  // Voltronic: Q questions with the CRC and two of them without it; the ^P words of PI18 with the CRC and of PI17 without it; never a setting
  for (const char* name : {"QMOD", "QPIRI", "QPIWS", "QID", "QVFW", "QMN", "QFLAG", "QDI", "QPGS0"}) CHECK(ext(with_crc_cr(name)) && !read_only(with_crc_cr(name)));
  CHECK(ext(bytes("QMOD\r")) && ext(bytes("QPIRI\r")) && !ext(bytes("QID\r")) && !ext(bytes("QFLAG\r")) && !ext(bytes("QPGS0\r")));
  for (const char* name : {"POP02", "PCP02", "PBT01", "PSDV56.4", "MCHGV56.4,54.0", "QMODX", "QPIRIX", "QMO", "Q", "QPGS", "QPGS1", "PE", "PF", "^S006POP", "^P006POP", "^P006MOP"}) CHECK(!ext(with_crc_cr(name)));
  {
    Bytes bad = with_crc_cr("QMOD");
    bad[bad.size() - 2] ^= 0x01;
    CHECK(!ext(bad));
  }
  for (const char* name : {"^P006MOD", "^P007PIRI", "^P005ID", "^P006VFW", "^P006FWS"}) CHECK(ext(with_crc_cr(name)) && !read_only(with_crc_cr(name)));
  CHECK(!ext(bytes("^P006MOD\r")) && !ext(with_crc_cr("^P005MOD")) && !ext(with_crc_cr("^P006MOE")) && !ext(with_crc_cr("^P009PIRIX")) && !ext(with_crc_cr("^S006MOD")) && !ext(with_crc_cr("^P006POP")));
  CHECK(ext(bytes("^P004MOD\r")) && ext(bytes("^P003ID\r")) && ext(bytes("^P004VFW\r")) && !read_only(bytes("^P004MOD\r")));
  CHECK(!ext(bytes("^P004MOD")) && !ext(bytes("^P004MODX\r")) && !ext(bytes("^S004MOD\r")) && !ext(bytes("^P003MOD\r")) && !ext(bytes("^P004POP\r")) && !ext(bytes("^P004MOD\n")));
  CHECK(!ext(Bytes{}) && !ext(bytes("\r")) && !ext(Bytes{':'}) && !ext(Bytes{0x00, 0x00, 0x00, 0x00, 0x00}));
}

static void test_the_extended_probe_asks_more_and_the_standard_one_does_not() {
  size_t expected = 0;   // the steps of the extended level on a port that reaches 19200 baud at most
  for (const Extra& e : kExtended)
    for (const int baud : {e.baud, e.baud2}) if (baud >= 1200 && baud <= 19200) ++expected;
  CHECK(expected == kExtendedSteps19200);
  CHECK(Probe::kExtendedActiveLimitMs > Probe::kActiveLimitMs && Probe::kExtendedWallLimitMs > Probe::kWallLimitMs);
  std::vector<Bytes> standard, only_extended;
  for (const Query& q : kQueries) standard.push_back(build(q));
  for (const Extra& e : kExtended) {
    const Bytes f = build(e.query);
    if (std::find(standard.begin(), standard.end(), f) == standard.end()) only_extended.push_back(f);
  }
  CHECK(only_extended.size() + 3 >= kExtendedCount);   // nearly every question is new
  {   // the standard probe: the same 336 steps as before and not one of the extended questions
    g_now = 0;
    Setup setup;
    setup.emulated = true;
    setup.max_baud = 19200;
    Probe p(setup, fake_clock());
    FakeLine line;
    const std::string record = run(p, line);
    CHECK(p.progress().total == 336 && !has(record, "extended level"));
    for (const Bytes& w : line.writes) CHECK(std::find(only_extended.begin(), only_extended.end(), w) == only_extended.end());
  }
  {   // the extended probe on a port emulated at 19200 baud at most: the 336 steps and then the extended ones, in time
    g_now = 0;
    Setup setup;
    setup.emulated = true;
    setup.max_baud = 19200;
    setup.extended = true;
    Probe p(setup, fake_clock());
    FakeLine line;
    const std::string record = run(p, line);
    CHECK(p.progress().total == 336 + expected && p.progress().state == State::kDone && g_now < Probe::kExtendedActiveLimitMs);
    CHECK(has(record, "extended level: " + std::to_string(expected) + " of those steps, after the standard ones") && has(record, "evidence: simulator"));
    CHECK(has(record, "only reading questions are sent; " + std::to_string(336 + expected) + " steps"));
    CHECK(!line.any_inverted && !line.any_other_format);
    std::vector<Bytes> catalogue = standard;
    for (const Extra& e : kExtended) catalogue.push_back(build(e.query));
    for (const Bytes& w : line.writes) {
      CHECK(read_only(w, true));
      CHECK(std::find(catalogue.begin(), catalogue.end(), w) != catalogue.end());
    }
    // each question that is new went out once per speed it gives (up to 19200), and at no other
    for (const Extra& e : kExtended) {
      const Bytes f = build(e.query);
      if (std::find(standard.begin(), standard.end(), f) != standard.end()) continue;
      std::size_t wanted = 0, sent = 0;
      for (const int baud : {e.baud, e.baud2}) if (baud >= 1200 && baud <= 19200) ++wanted;
      for (std::size_t i = 0; i < line.writes.size(); ++i) {
        if (line.writes[i] != f) continue;
        ++sent;
        CHECK(line.write_bauds[i] == e.baud || line.write_bauds[i] == e.baud2);
      }
      CHECK(sent == wanted);
    }
  }
  {   // on a UART port, the extended level is asked in both polarities, and the whole probe still ends in time
    g_now = 0;
    Setup setup;
    setup.extended = true;
    Probe p(setup, fake_clock());
    FakeLine line;
    run(p, line);
    CHECK(p.progress().state == State::kDone && g_now < Probe::kExtendedActiveLimitMs);
    const Bytes ping = question_named("VE.Direct HEX ping (:154)");
    int normal = 0, inverted = 0;
    for (std::size_t i = 0; i < line.writes.size(); ++i) if (line.writes[i] == ping) (line.write_inverted[i] ? inverted : normal)++;
    CHECK(normal == 1 && inverted == 1);
  }
  {   // an inverter port stays at 19200 unless the faster speeds were asked for: the EPEVER and JK questions (115200) wait for them
    g_now = 0;
    Setup setup;
    setup.extended = true;
    setup.inverter = true;
    Probe slow(setup, fake_clock());
    FakeLine first;
    run(slow, first);
    const Bytes epever = question_named("Modbus 04 slave 1 register 0x3100 (EPEVER PV array voltage)");
    CHECK(std::find(first.writes.begin(), first.writes.end(), epever) == first.writes.end());
    g_now = 0;
    setup.fast = true;
    Probe fast(setup, fake_clock());
    FakeLine second;
    run(fast, second);
    CHECK(std::find(second.writes.begin(), second.writes.end(), epever) != second.writes.end());
  }
  {   // a line that never stops talking ends the extended probe at its own, longer limit
    g_now = 0;
    Setup setup;
    setup.extended = true;
    Probe p(setup, fake_clock());
    FakeLine line;
    line.mode = FakeLine::Mode::kStream;
    Log log;
    for (int guard = 0; !p.finished() && guard < 5000; ++guard) log.append(p.step(line));
    CHECK(p.progress().state == State::kTimeLimit && g_now > Probe::kActiveLimitMs && g_now <= Probe::kExtendedActiveLimitMs + 2 * Probe::kStepLimitMs);
  }
}

// An answer of an extended question is found at the speed it was asked at, and named for the protocol it speaks.
static void test_extended_answers_are_found() {
  const auto answered = [](const char* question, const Bytes& answer, int baud, const char* protocol) {
    g_now = 0;
    Setup setup;
    setup.emulated = true;
    setup.max_baud = 19200;
    setup.extended = true;
    Probe p(setup, fake_clock());
    FakeLine line;
    line.mode = FakeLine::Mode::kAnswerExtended;
    line.extended_baud = baud;
    line.extended_question = question_named(question);
    line.extended_answer = answer;
    CHECK(!line.extended_question.empty());
    run(p, line);
    CHECK(std::string(p.progress().verdict()) == "answered" && p.progress().found.size() == 1);
    if (!p.progress().found.empty()) {
      const Found& f = p.progress().found.front();
      CHECK(std::string(f.query) == question && f.baud == baud && std::string(f.protocol) == protocol && f.format == Format::k8N1 && !f.inverted);
    }
  };
  answered("VE.Direct HEX ping (:154)", bytes(":5044408\n"), 19200, "VE.Direct HEX");                                                        // a SmartShunt's reply to the ping, as users report it
  answered("VE.Direct HEX application version (:352)", bytes(":104440C\n"), 19200, "VE.Direct HEX");
  answered("Pylontech RS485 protocol version (0x4F) address 0", family_frame(0x20, 0, 0x46, 0x00, "20"), 9600, "Pylontech RS485");
  answered("PACE RS485 hardware version (0xC1) address 1", family_frame(0x25, 1, 0x46, 0x00, "3130"), 9600, "Pylontech RS485");
  answered("Modbus 04 slave 1 register 33000 (Solis model number)", modbus({1, 4, 2, 0x01, 0x2C}), 19200, "Modbus");
  answered("Modbus 03 slave 247 registers 35000 x33 (GoodWe ET device information)", modbus({0xF7, 0x83, 2}), 9600, "Modbus");                // a refusal is an answer too: somebody is there
  answered("Voltronic QMOD with CRC (PI30)", with_crc_cr("(B"), 9600, "Voltronic");
  answered("Voltronic ^P006MOD (PI18)", with_crc_cr("^D004B"), 2400, "Voltronic PI17/PI18");   // ^D<length>: the payload "B" is 1 and the length counts 3 more
  // what is not a frame is not an answer
  const auto name = [](const Bytes& b) { return std::string(recognise(b.data(), b.size())); };
  CHECK(name(bytes(":5044408\n")) == "VE.Direct HEX" && name(bytes(":104440C\n")) == "VE.Direct HEX" && name(bytes(":5044409\n")).empty() && name(bytes(":5044408")).empty() && name(bytes(":5\n")).empty());
  CHECK(name(family_frame(0x25, 1, 0x46, 0x00, "")) == "Pylontech RS485" && name(modbus({0xF7, 0x83, 2})) == "Modbus");
  CHECK(judge(bytes(":154\n"), bytes(":154\n:5044408\n")).result == Result::kAnswer && judge(bytes(":154\n"), bytes(":154\n")).result == Result::kEcho);
}

// A probe whose port has no TX pin never writes a byte, whatever else was asked for (the extended level, the faster speeds, an inverter or an emulated port). `can_transmit` is the TX pin of a serial
// port, not the CAN bus of a battery: the CAN side has its own gate and switch (tests/test_can_transmit.cpp). The node always sets this field from the pins of the port (main/solar_manager.cpp).
static void test_a_port_without_tx_never_writes_whatever_is_asked() {
  for (int mask = 0; mask < 32; ++mask) {
    g_now = 0;
    Setup setup;
    setup.can_transmit = false;
    setup.emulated = (mask & 1) != 0;
    setup.inverter = (mask & 2) != 0;
    setup.fast = (mask & 4) != 0;
    setup.extended = (mask & 8) != 0;
    setup.invert = (mask & 16) != 0;
    setup.max_baud = setup.emulated ? 19200 : 115200;
    Probe p(setup, fake_clock());
    FakeLine line;
    line.mode = FakeLine::Mode::kEcho;   // a line that would repeat anything written: any write would show
    run(p, line);
    CHECK(line.writes.empty() && p.progress().sent == 0);
    CHECK(p.progress().total > 0);   // it did listen
  }
}

int main() {
  test_a_port_without_tx_never_writes_whatever_is_asked();
  test_extended_questions_are_the_documented_frames();
  test_the_extended_lock_takes_only_those_readings();
  test_the_extended_probe_asks_more_and_the_standard_one_does_not();
  test_extended_answers_are_found();
  test_only_reading_questions();
  test_growatt_bms_questions();
  test_a_silent_port_is_swept_whole_and_in_time();
  test_echo_answer_and_noise_are_told_apart();
  test_runs_of_ones_and_zeros_are_told();
  test_pylontech_rs485_questions();
  test_line_noise_is_told();
  test_what_came_is_recognised();
  test_the_speeds_of_each_port();
  test_stop_and_time_limit();
  test_the_record_is_read_in_pieces();
  test_a_paused_member_leaves_the_others_reading();
  std::printf("port probe: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
