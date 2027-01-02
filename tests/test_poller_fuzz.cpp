// ARMOR-NODE-SOLAR - host test of the poller (core/poller.hpp) and of every protocol it drives, answered with a fixed pseudo-random line: noise, a damaged echo of the question and lines
// made of the characters a real answer is made of. Whatever arrives, the poller must go on asking, must not crash, and what it publishes must be a message (a topic and a text).
// The sequence never changes (a fixed seed). It reaches the refusals every driver has (a bad check, a short frame, a wrong length) that a good answer never does. No hardware.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "../core/poller.hpp"

using namespace armor;
using namespace armor::solar;

namespace {
int g_failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++g_failures; } } while (0)

struct Rng {
  std::uint64_t state = 0x2545F4914F6CDD1DULL;
  std::uint64_t next() {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
  }
  std::uint32_t below(std::uint32_t n) { return static_cast<std::uint32_t>(next() % n); }
};

// One answer: noise, the question damaged, or text made of what the answers are made of.
std::vector<std::uint8_t> answer(Rng& rng, const std::vector<std::uint8_t>& question) {
  std::vector<std::uint8_t> out;
  switch (rng.below(5)) {
    case 4: {   // a reply with a good check and any text, so that what reads the text is reached too
      out.push_back('(');
      const std::uint32_t n = 1 + rng.below(120);
      for (std::uint32_t i = 0; i < n; ++i) out.push_back(static_cast<std::uint8_t>(0x20 + rng.below(95)));
      const std::array<std::uint8_t, 2> crc = voltronic::wire_crc(out.data(), out.size());
      out.insert(out.end(), crc.begin(), crc.end());
      out.push_back('\r');
      break;
    }
    case 0: {
      const std::uint32_t n = 1 + rng.below(300);
      for (std::uint32_t i = 0; i < n; ++i) out.push_back(static_cast<std::uint8_t>(rng.next()));
      break;
    }
    case 1: {
      out = question;
      if (!out.empty()) {
        out[rng.below(static_cast<std::uint32_t>(out.size()))] ^= static_cast<std::uint8_t>(1 + rng.below(255));
        if (rng.below(3) == 0) out.resize(1 + rng.below(static_cast<std::uint32_t>(out.size())));
        if (rng.below(3) == 0) out.insert(out.end(), question.begin(), question.end());
      }
      break;
    }
    case 2: {
      static const char kAlphabet[] = "0123456789 .-+:;,()#~$!^ABCDEFabcdef\r\n";
      out.push_back(rng.below(2) == 0 ? '(' : (rng.below(2) == 0 ? '~' : ':'));
      const std::uint32_t n = 4 + rng.below(160);
      for (std::uint32_t i = 0; i < n; ++i) out.push_back(static_cast<std::uint8_t>(kAlphabet[rng.below(sizeof(kAlphabet) - 1)]));
      out.push_back('\r');
      break;
    }
    default: {
      const std::uint8_t heads[] = {0x7E, 0xA1, 0xAA, 0x55, 0x01, 0x03, 0x04, 0x68, 0x7B, 0x4E, 0x57, 0x0D, 0x0A};
      out.push_back(heads[rng.below(sizeof(heads))]);
      const std::uint32_t n = 3 + rng.below(120);
      for (std::uint32_t i = 0; i < n; ++i) out.push_back(static_cast<std::uint8_t>(rng.below(4) == 0 ? 0 : rng.next()));
      break;
    }
  }
  return out;
}

void run(config::Kind kind, const std::string& dialect, bool extended, bool identity, int bus_mode, Rng& rng) {
  Poller poller(kind, "n1", "battery", 5, bus_mode == 2 ? 3 : 0, dialect, bus_mode == 1 ? 2 : 0);
  poller.set_identity(identity);
  poller.set_extended(extended);
  if (bus_mode == 1) poller.set_bus("1,2,3,4", "dyness");
  if (bus_mode == 2) poller.set_bus("2,5", "");
  poller.set_optional(true, 2);
  poller.set_label("Maker", "Model");
  for (std::uint64_t now = 0; now < 90000; now += 25) {
    const std::vector<std::uint8_t> question = poller.next_tx(now);
    if (!question.empty()) {
      const std::uint32_t chances = rng.below(8);
      if (chances != 0) {                                    // one time in eight the question is never answered
        const std::uint32_t pieces = 1 + rng.below(3);
        for (std::uint32_t i = 0; i < pieces; ++i) {
          const std::vector<std::uint8_t> reply = answer(rng, question);
          poller.on_rx(reply.data(), reply.size(), now + 5 * (i + 1));
        }
      }
    }
    std::string topic, payload;
    while (poller.take_message(1700000000000ULL + now, topic, payload)) {
      CHECK(!topic.empty() && !payload.empty());
      topic.clear();
      payload.clear();
    }
  }
}
}  // namespace

int main() {
  Rng rng;
  const std::vector<std::string> voltronic = {"auto", "pi30", "pi18", "revo", "pi41", "pi34", "pi00", "pi17"};
  for (int k = 0; k <= static_cast<int>(config::Kind::kPace); ++k) {
    const config::Kind kind = static_cast<config::Kind>(k);
    const std::vector<std::string> dialects = kind == config::Kind::kVoltronic ? voltronic : std::vector<std::string>{"auto"};
    for (const std::string& dialect : dialects)
      for (int bus_mode = 0; bus_mode < 3; ++bus_mode) {
        run(kind, dialect, true, true, bus_mode, rng);
        run(kind, dialect, false, false, bus_mode, rng);
      }
  }
  std::printf(g_failures == 0 ? "poller fuzz: all checks passed\n" : "poller fuzz: %d checks failed\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
