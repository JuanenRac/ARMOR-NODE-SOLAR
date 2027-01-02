// ARMOR-NODE-SOLAR - host test of the battery service mode driven by a fixed pseudo-random sequence of orders (core/service_session.hpp): the verification of a group against every plan,
// the warnings before a change, and the machine that opens, steps, watches, answers, cancels, keeps and restores sessions. The sequence never changes (a fixed seed), so a failure is always the
// same failure. It checks what must hold whatever is asked: the limits of the lists, the names of the enums and that nothing leaves the machine in a state it cannot write. No hardware.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "../core/service_session.hpp"

namespace {
int g_failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++g_failures; } } while (0)

namespace sv = armor::solar::service;

struct Rng {
  std::uint64_t state = 0x9E3779B97F4A7C15ULL;
  std::uint64_t next() {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
  }
  std::uint32_t below(std::uint32_t n) { return static_cast<std::uint32_t>(next() % n); }
  bool coin() { return (next() & 1) != 0; }
};

const char* const kPool[] = {"", "A1", "B2", "C3", "D4", "E5"};

std::string pick_serial(Rng& rng) { return kPool[rng.below(6)]; }

std::vector<sv::Seen> random_seen(Rng& rng) {
  std::vector<sv::Seen> seen;
  const std::uint32_t count = rng.below(7);
  for (std::uint32_t i = 0; i < count; ++i) {
    sv::Seen m;
    m.n = static_cast<int>(rng.below(18));
    m.serial = pick_serial(rng);
    m.voltage_mv = rng.below(4) == 0 ? -1 : 48000 + static_cast<int>(rng.below(2000)) - 1000 + (rng.below(5) == 0 ? 3000 : 0);
    seen.push_back(m);
  }
  return seen;
}

void names_and_tables() {
  using namespace sv;
  for (int i = 0; i < 9; ++i) CHECK(std::string(name(static_cast<Phase>(i))).size() > 0);
  for (int i = 0; i < 6; ++i) CHECK(std::string(name(static_cast<Case>(i))).size() > 0);
  for (int i = 0; i < 8; ++i) CHECK(std::string(name(static_cast<Question>(i))).size() > 0);
  for (int i = 0; i < 6; ++i) CHECK(std::string(name(static_cast<Answer>(i))).size() > 0 && std::string(name(static_cast<Warning>(i))).size() > 0);
  for (int i = 0; i < 3; ++i) CHECK(std::string(name(static_cast<GroupData>(i))).size() > 0);
  for (int i = 1; i < 7; ++i) CHECK(std::string(name(static_cast<Outcome>(i))).size() > 0);
  CHECK(std::string(name(Outcome::kNone)).empty());
  int moves = 0;
  for (int from = 0; from < 9; ++from)
    for (int to = 0; to < 9; ++to) {
      if (allowed(static_cast<Phase>(from), static_cast<Phase>(to))) ++moves;
      if (is_final(static_cast<Phase>(from))) CHECK(!allowed(static_cast<Phase>(from), static_cast<Phase>(to)));
    }
  CHECK(moves > 10);
  CHECK(!allowed(static_cast<Phase>(99), Phase::kClosed));
  int fits = 0;
  for (int q = 0; q < 8; ++q)
    for (int a = 0; a < 6; ++a)
      if (answer_fits(static_cast<Question>(q), static_cast<Answer>(a))) ++fits;
  CHECK(fits > 8);
  CHECK(!answer_fits(Question::kNone, Answer::kKeepWaiting) && !answer_fits(static_cast<Question>(99), Answer::kKeepWaiting));
  CHECK(serial_ok("AB-12_x") && !serial_ok("") && !serial_ok(std::string(25, 'a')) && serial_ok(std::string(24, 'a')) && !serial_ok("a b") && !serial_ok("a.b"));
  CHECK(synthetic("SYN-1") && !synthetic("SY") && !synthetic("xSYN-1"));
  CHECK(detail::hex16(0) == "0000000000000000" && detail::hex16(0xABCDEF0123456789ULL) == "abcdef0123456789");
  CHECK(detail::safe_name("node-1_a") && !detail::safe_name("") && !detail::safe_name("Node") && !detail::safe_name(std::string(65, 'a')));
}

void verification_and_warnings() {
  Rng rng;
  sv::Settings settings;
  std::size_t questions = 0, outcomes = 0, waits = 0;
  for (int round = 0; round < 30000; ++round) {
    sv::Session s;
    s.kase = static_cast<sv::Case>(rng.below(6));
    s.battery = pick_serial(rng);
    s.new_serial = pick_serial(rng);
    s.registered = rng.coin();
    s.voltage_accepted = rng.below(4) == 0;
    s.position = static_cast<int>(rng.below(18));
    const std::uint32_t expected = rng.below(5);
    for (std::uint32_t i = 0; i < expected; ++i) s.expected.push_back(kPool[1 + rng.below(5)]);
    const std::vector<sv::Seen> seen = random_seen(rng);
    const std::int64_t in_phase = rng.below(3) == 0 ? 500000 : static_cast<std::int64_t>(rng.below(200000));
    const sv::Verdict v = sv::evaluate(s, seen, in_phase, settings);
    CHECK(static_cast<int>(v.question) >= 0 && static_cast<int>(v.question) < 8);
    CHECK(v.outcome == sv::Outcome::kNone || v.question == sv::Question::kNone);       // a verdict is a question or an outcome, never both
    CHECK(!(v.wait && v.question != sv::Question::kNone));
    if (v.question != sv::Question::kNone) ++questions;
    if (v.outcome != sv::Outcome::kNone) ++outcomes;
    if (v.wait) ++waits;

    sv::GroupView view;
    view.known = rng.coin();
    view.current_a = rng.below(3) == 0 ? std::nan("") : static_cast<double>(rng.below(60)) / 10.0 - 3.0;
    view.seen = seen;
    const std::vector<sv::Warning> warnings = sv::warnings_for(s, view, settings);
    CHECK(warnings.size() >= 2 && warnings.size() <= 6);
    CHECK(warnings[warnings.size() - 2] == sv::Warning::kPowerCycleRequired && warnings.back() == sv::Warning::kVoltageCheckNeeded);
  }
  CHECK(questions > 0 && outcomes > 0 && waits > 0);                          // the sequence reaches every kind of verdict
}

void machine_run() {
  Rng rng;
  sv::Settings settings;
  settings.local = true;
  const char* const nodes[] = {"n1", "n2"};
  const char* const devices[] = {"d1", "d2", "d3"};
  const char* const stickers[] = {"ARMOR-BAT:pylontech:A1", "ARMOR-BAT:pylontech:B2", "ARMOR-SLOT:n1:d1:1", "ARMOR-SLOT:n1:d1:2", "ARMOR-SLOT:n2:d2:3", "ARMOR-SLOT:bad", "hello", "ARMOR-BAT:x"};
  sv::Machine machine;
  std::int64_t now = 1000;
  std::int64_t wall = 1700000000000LL;
  std::size_t started = 0, restored = 0;
  for (int step = 0; step < 6000; ++step) {
    now += static_cast<std::int64_t>(rng.below(90000));
    wall += 1000;
    const std::string node = nodes[rng.below(2)], device = devices[rng.below(3)];
    switch (rng.below(13)) {
      case 0:
      case 1:
      case 2: {
        sv::StartRequest r;
        r.node = node;
        r.device = device;
        r.kase = static_cast<sv::Case>(rng.below(6));
        r.position = static_cast<int>(rng.below(19));
        r.battery = pick_serial(rng);
        r.minutes = static_cast<int>(rng.below(300)) - 10;
        r.bridge = rng.coin();
        r.admin = rng.coin();
        r.entropy = rng.next();
        r.by = rng.coin() ? "screen" : "studio";
        r.origin = rng.coin() ? "screen" : "server";
        r.wall_ms = wall;
        if (rng.below(5) == 0) r.id = sv::detail::hex16(rng.next());
        if (!machine.sessions().empty() && rng.below(3) == 0) r.link_session_id = machine.sessions()[rng.below(static_cast<std::uint32_t>(machine.sessions().size()))].id;
        sv::GroupView view;
        view.known = rng.below(5) != 0;
        view.seen = random_seen(rng);
        if (machine.start(r, view, settings, now).empty()) ++started;
        break;
      }
      case 3:
      case 4:
        machine.step(node, device, static_cast<sv::Phase>(rng.below(9)), settings, now, wall);
        break;
      case 5:
      case 6:
      case 7: {
        sv::GroupView view;
        view.known = rng.below(6) != 0;
        view.stale = rng.below(6) == 0;
        view.current_a = static_cast<double>(rng.below(50)) / 10.0;
        view.seen = random_seen(rng);
        machine.observe(node, device, view, settings, now, wall);
        break;
      }
      case 8:
        if (rng.coin()) machine.cancel(node, device, rng.coin() ? "no longer needed" : "", now, wall);
        else machine.extend(node, device, static_cast<int>(rng.below(400)) - 20, now, wall);
        break;
      case 9:
        machine.read_sticker(node, device, stickers[rng.below(8)]);
        break;
      case 10:
        machine.tick(now);
        machine.take_reminder(node, device, settings, now);
        break;
      case 11:
        if (rng.coin()) machine.outbox_sent(rng.below(8));
        else if (!machine.sessions().empty()) machine.dismiss(machine.sessions()[rng.below(static_cast<std::uint32_t>(machine.sessions().size()))].id);
        else machine.dismiss("unknown");
        break;
      default: {
        machine.checkpoint(now);
        const std::string saved = machine.to_json();
        CHECK(!saved.empty());
        sv::Machine again;
        if (again.from_json(saved)) {
          again.resume(now);
          ++restored;
        }
        CHECK(!again.from_json("not json"));
        break;
      }
    }
    CHECK(machine.open_count() <= sv::kMaxSessions);
    CHECK(machine.outbox().size() <= sv::kMaxOutbox);
    CHECK(machine.open_count() <= machine.sessions().size());
    for (const sv::Session& s : machine.sessions()) {
      CHECK(static_cast<int>(s.phase) >= 0 && static_cast<int>(s.phase) < 9);
      CHECK(std::string(sv::name(s.phase)).size() > 0 && std::string(sv::name(s.question)).size() > 0);
    }
  }
  std::printf("service fuzz: %zu sessions opened, %zu restored\n", started, restored);
  CHECK(started > 0 && restored > 0);
  CHECK(machine.find("zz", "zz") == nullptr && machine.find_id("nope") == nullptr);
}
}  // namespace

int main() {
  names_and_tables();
  verification_and_warnings();
  machine_run();
  std::printf(g_failures == 0 ? "service fuzz: all checks passed\n" : "service fuzz: %d checks failed\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
