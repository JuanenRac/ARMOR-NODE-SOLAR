// ARMOR host tests of the time a web request may take to bring its body, and of reading away the rest of a refused body.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#if __has_include("../core/body_guard.hpp")
#include "../core/body_guard.hpp"
#else
#include "../main/core/body_guard.hpp"   // RADAR keeps the shared core files under main/
#endif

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

using namespace armor::bodyguard;

constexpr int kTimeout = -3;   // the value of HTTPD_SOCK_ERR_TIMEOUT: the test does not need the server's header

static void test_limits() {
  CHECK(kLoginBodyMax == 1024);
  CHECK(json_total_us(0) == 20'000'000 && json_total_us(1024) == 21'024'000);
  CHECK(json_total_us(12 * 1024) == 20'000'000 + 12 * 1024 * 1000);
  CHECK(upload_total_us(0) == 60'000'000);
  CHECK(upload_total_us(2048) == 61'000'000 && upload_total_us(2047) == 60'000'000);
  CHECK(upload_total_us(0x2E0000) == 60'000'000 + static_cast<std::int64_t>(0x2E0000 / 2048) * 1'000'000);
  CHECK(upload_total_us(3 * 1024 * 1024) > 60'000'000 && upload_total_us(3 * 1024 * 1024) < 2'000'000'000);   // minutes, not hours
}

static void test_clock() {
  BodyClock clock(1000, 100, 30);
  CHECK(!clock.stalled(1030) && clock.stalled(1031));
  CHECK(!clock.over(1100) && clock.over(1101));
  CHECK(!clock.give_up(1020));
  clock.got_data(1025);
  CHECK(!clock.stalled(1055) && clock.stalled(1056));   // a byte renews the stall limit...
  clock.got_data(1090);
  clock.got_data(1100);
  CHECK(clock.over(1101) && clock.give_up(1101));        // ...but never the total one: one byte at a time does not hold a thread for ever
  // the default stall is the old fifteen seconds
  BodyClock normal(0, upload_total_us(1000));
  CHECK(!normal.stalled(15'000'000) && normal.stalled(15'000'001));
}

// One byte every 14 seconds never "stalls" and still ends: the total limit is what stops it.
static void test_drip_is_stopped() {
  BodyClock clock(0, json_total_us(12000));
  std::int64_t now = 0;
  int bytes = 0;
  while (!clock.give_up(now) && bytes < 100000) {
    now += 14'000'000;
    if (clock.give_up(now)) break;
    clock.got_data(now);
    ++bytes;
  }
  CHECK(bytes < 10);                       // about 32 s of total limit allow two bytes at this pace
  CHECK(now < json_total_us(12000) + 14'000'000);
}

// A fake server: bytes that come, and what each read answers.
struct Wire {
  std::int64_t now = 0;
  std::size_t left = 0;
  std::int64_t gap_us = 0;          // time each read takes
  std::size_t per_read = 100000;    // bytes a read gives at most
  int fail_after = -1;              // reads before an error
  int reads = 0;
  bool timeouts = false;            // every read times out
  int recv(char*, std::size_t size) {
    ++reads;
    now += gap_us;
    if (fail_after >= 0 && reads > fail_after) return -1;
    if (left == 0) return 0;
    if (timeouts) return kTimeout;
    const std::size_t n = left < size ? left : size;
    const std::size_t given = n < per_read ? n : per_read;
    left -= given;
    return static_cast<int>(given);
  }
};

static bool run_drain(Wire& wire, std::int64_t limit = kDrainUs) {
  return drain([&wire](char* buffer, std::size_t size) { return wire.recv(buffer, size); }, [&wire] { return wire.now; }, kTimeout, limit);
}

static void test_drain() {
  { Wire w; w.left = 0; CHECK(run_drain(w) && w.reads == 1); }                       // nothing left: no time lost
  { Wire w; w.left = 12000; w.gap_us = 1000; CHECK(run_drain(w) && w.left == 0); }   // a quick client: read away at once
  { Wire w; w.left = 3 * 1024 * 1024; w.gap_us = 100; CHECK(run_drain(w) && w.left == 0 && w.reads == 3 * 1024 * 1024 / 256 + 1); }   // the buffer is 256 bytes
  { Wire w; w.left = 12000; w.gap_us = 10'000'000; w.per_read = 1; CHECK(!run_drain(w) && w.left > 11990); }   // one byte per ten seconds: given up after the limit
  { Wire w; w.left = 12000; w.gap_us = 10'000'000; w.timeouts = true; CHECK(!run_drain(w)); }                   // not a single byte: the limit, not for ever
  { Wire w; w.left = 12000; w.gap_us = 1000; w.fail_after = 3; CHECK(!run_drain(w) && w.reads == 4); }            // a connection that fails ends it
  { Wire w; w.left = 500; w.gap_us = 6'000'000; w.per_read = 100; CHECK(run_drain(w, 40'000'000) && w.left == 0); }   // slow but inside a longer limit
  { Wire w; w.left = 500; w.gap_us = 6'000'000; w.per_read = 100; CHECK(!run_drain(w, 20'000'000) && w.left > 0); }
}

int main() {
  test_limits();
  test_clock();
  test_drip_is_stopped();
  test_drain();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
