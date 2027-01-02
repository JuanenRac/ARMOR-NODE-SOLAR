// ARMOR-NODE-SOLAR - host test of the pure parts of the port probe (core/port_probe.hpp) from a fixed pseudo-random sequence: every question of the table must be one the second lock lets
// through, a question that is changed in any way never is, and whatever comes back (silence, its own bytes, a damaged copy of them, noise, text and frames made like real answers)
// is judged without a crash and with a consistent verdict. No hardware.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "../core/port_probe.hpp"

namespace {
int g_failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++g_failures; } } while (0)

namespace pr = armor::solar::probe;
using Bytes = pr::Bytes;

struct Rng {
  std::uint64_t state = 0x94D049BB133111EBULL;
  std::uint64_t next() {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
  }
  std::uint32_t below(std::uint32_t n) { return static_cast<std::uint32_t>(next() % n); }
  bool coin() { return (next() & 1) != 0; }
};

Bytes text_bytes(const std::string& s) { return Bytes(s.begin(), s.end()); }

// Something that looks, at its head, like an answer of one of the families.
Bytes plausible(Rng& rng) {
  static const char* const kHeads[] = {"(230.0 49.9 230.0 49.9 0460 0380 009 400", "(NAK", "(ACK", "(PI30", "^D106", "^D0", "^0", "^1", "(B", "~", ":7", "pwr\r\n", "Power Volt Curr\r\n",
                                       "@", "$$", "Device address", "pylon>", "PIGS", "QPI"};
  Bytes out = text_bytes(kHeads[rng.below(sizeof(kHeads) / sizeof(kHeads[0]))]);
  const std::uint32_t tail = rng.below(40);
  for (std::uint32_t i = 0; i < tail; ++i) out.push_back(static_cast<std::uint8_t>(rng.below(4) == 0 ? rng.next() : ' ' + rng.below(90)));
  if (rng.below(2) == 0) out.push_back('\r');
  return out;
}

Bytes frame_like(Rng& rng) {
  Bytes out;
  switch (rng.below(5)) {
    case 0: out = {static_cast<std::uint8_t>(1 + rng.below(247)), static_cast<std::uint8_t>(rng.coin() ? 3 : 4), 2}; break;       // a Modbus answer
    case 1: out = {0xA5, 0x01, 0x90, 0x08}; break;                                                                                 // a DALY answer
    case 2: out = {0xDD, 0x03, 0x00}; break;                                                                                       // a JBD answer
    case 3: out = {0x4E, 0x57, 0x00}; break;                                                                                       // a JK answer
    default: out = {0x7E, 0xA1, 0x11, 0x00}; break;                                                                                // an ANT answer
  }
  const std::uint32_t n = rng.below(60);
  for (std::uint32_t i = 0; i < n; ++i) out.push_back(static_cast<std::uint8_t>(rng.next()));
  return out;
}
}  // namespace

int main() {
  Rng rng;
  CHECK(std::string(pr::format_name(pr::Format::k8N1)) == "8N1" && std::string(pr::format_name(pr::Format::k8E1)) == "8E1" && std::string(pr::format_name(pr::Format::k8N2)) == "8N2");

  std::size_t answers = 0, echoes = 0, unknown = 0, nothing = 0;
  // the standard questions and those of the extended level: all of them go through the lock of the extended level, the standard ones through the standard lock too
  for (std::size_t index = 0; index < pr::kQueries.size() + pr::kExtendedCount; ++index) {
    const pr::Query& q = pr::query_at(index);
    const Bytes frame = pr::build(q);
    CHECK(!frame.empty());
    CHECK(pr::read_only(frame, true));
    if (index < pr::kQueries.size()) CHECK(pr::read_only(frame));
    for (int round = 0; round < 400; ++round) {
      // a question changed in any way is no longer a reading: a byte flipped, one added, one taken off, another one in the place
      Bytes changed = frame;
      switch (rng.below(4)) {
        case 0: changed[rng.below(static_cast<std::uint32_t>(changed.size()))] ^= static_cast<std::uint8_t>(1 + rng.below(255)); break;
        case 1: changed.insert(changed.begin() + rng.below(static_cast<std::uint32_t>(changed.size() + 1)), static_cast<std::uint8_t>(rng.next())); break;
        case 2: changed.erase(changed.begin() + rng.below(static_cast<std::uint32_t>(changed.size()))); break;
        default: changed = frame_like(rng); break;
      }
      (void)pr::read_only(changed);   // a random change may leave another reading, so only its safety is tried here (test_port_probe tries the lock)
      CHECK(!pr::read_only(Bytes()));

      Bytes got;
      switch (rng.below(8)) {
        case 0: break;                                                                       // silence
        case 1: got = frame; break;                                                          // its own bytes
        case 2: got = frame; got.insert(got.end(), frame.begin(), frame.end()); break;       // twice
        case 3: got.assign(frame.begin(), frame.begin() + 1 + rng.below(static_cast<std::uint32_t>(frame.size()))); break;   // part of it
        case 4: got = frame; { const Bytes more = plausible(rng); got.insert(got.end(), more.begin(), more.end()); } break;   // an echo and then an answer
        case 5: got = plausible(rng); break;
        case 6: got = frame_like(rng); break;
        default: for (std::uint32_t i = 0, n = rng.below(80); i < n; ++i) got.push_back(static_cast<std::uint8_t>(rng.next())); break;
      }
      const pr::Verdict v = pr::judge(frame, got);
      if (got.empty()) CHECK(v.result == pr::Result::kNothing && !v.echo);
      if (v.result == pr::Result::kAnswer) { CHECK(v.protocol != nullptr && v.protocol[0] != '\0'); ++answers; }
      if (v.result == pr::Result::kEcho) { CHECK(v.echo); ++echoes; }
      if (v.result == pr::Result::kUnknown) ++unknown;
      if (v.result == pr::Result::kNothing) ++nothing;
      (void)pr::judge(Bytes(), got);                                                         // nothing was sent
      std::string dump;
      pr::hex_lines(got.data(), got.size(), dump);
      CHECK(got.empty() == dump.empty());
    }
  }
  std::printf("probe fuzz: %zu answers, %zu echoes, %zu unknown, %zu nothing\n", answers, echoes, unknown, nothing);
  CHECK(echoes > 0 && unknown > 0 && nothing > 0);

  // the log keeps what it is given up to its room, and says when it did not
  pr::Log log(64);
  log.append("0123456789");
  log.append(std::string(100, 'x'));
  log.append("kept", true);
  CHECK(log.truncated() && log.size() == 14 && log.text() == "0123456789kept");
  char part[8] = {};
  CHECK(log.read(0, part, 4) == 4 && std::string(part, 4) == "0123" && log.read(14, part, 4) == 0 && log.read(12, part, 8) == 2);
  std::printf(g_failures == 0 ? "probe fuzz: all checks passed\n" : "probe fuzz: %d checks failed\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
