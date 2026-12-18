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
  enum class Mode { kSilent, kEcho, kAnswerPlainQpi, kEchoThenAnswer, kNoise, kStream, kAnswerGrowatt, kRuns, kAnswerGrowatt4800, kListenNoise, kLoneAfterQuestion, kAnswerPylontech };
  Mode mode = Mode::kSilent;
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

int main() {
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
