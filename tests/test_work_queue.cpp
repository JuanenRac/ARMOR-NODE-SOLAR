// ARMOR-NODE-SOLAR host tests of the queue of the battery task: a flood of orders must not push out the end of a job.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <array>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <vector>

#include <cstdint>
#include <string>

#include "../core/publish_pacer.hpp"
#include "../core/work_queue.hpp"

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

using armor::workqueue::ClassedQueue;

constexpr std::size_t kInternal = 0, kOrder = 1, kProgress = 2;
using Queue = ClassedQueue<int, 3>;

static Queue make() { return Queue(std::array<std::size_t, 3>{0, 64, 8}); }

static std::vector<int> drain(Queue& queue) {
  std::vector<int> out;
  int item = 0;
  while (queue.pop(item)) out.push_back(item);
  return out;
}

static void test_order_is_kept() {
  Queue queue = make();
  queue.push(1, kInternal); queue.push(2, kOrder); queue.push(3, kProgress); queue.push(4, kInternal); queue.push(5, kOrder);
  CHECK(queue.size() == 5 && queue.waiting(kInternal) == 2 && queue.waiting(kOrder) == 2 && queue.waiting(kProgress) == 1);
  CHECK((drain(queue) == std::vector<int>{1, 2, 3, 4, 5}));
  CHECK(queue.size() == 0 && queue.waiting(kInternal) == 0 && queue.waiting(kOrder) == 0 && queue.waiting(kProgress) == 0);
  int item = 7;
  CHECK(!queue.pop(item) && item == 7);   // an empty queue leaves the item alone
}

// The case of the audit: 500 orders of junk while a job runs; the end of the job is still there, in its place.
static void test_flood_does_not_push_out_the_end_of_a_job() {
  Queue queue = make();
  queue.push(1000, kInternal);                                   // something that was waiting
  for (int i = 0; i < 500; ++i) queue.push(i, kOrder);           // the flood
  queue.push(2000, kInternal);                                   // the end of the job arrives in the middle of it
  for (int i = 500; i < 1000; ++i) queue.push(i, kOrder);
  queue.push(3000, kInternal);
  CHECK(queue.waiting(kOrder) == 64 && queue.dropped(kOrder) == 936 && queue.dropped(kInternal) == 0);
  const std::vector<int> all = drain(queue);
  std::vector<int> internal, orders;
  for (int v : all) (v >= 1000 && v % 1000 == 0 && v <= 3000 ? internal : orders).push_back(v);
  CHECK((internal == std::vector<int>{1000, 2000, 3000}));        // all three, in the order they came
  CHECK(orders.size() == 64 && orders.front() == 936 && orders.back() == 999);   // the newest 64 orders, in order
}

static void test_each_class_has_its_own_limit() {
  Queue queue = make();
  for (int i = 0; i < 20; ++i) queue.push(100 + i, kProgress);
  for (int i = 0; i < 70; ++i) queue.push(i, kOrder);
  CHECK(queue.waiting(kProgress) == 8 && queue.dropped(kProgress) == 12 && queue.waiting(kOrder) == 64 && queue.dropped(kOrder) == 6);
  CHECK(queue.push(5, kProgress) == 1 && queue.push(6, kOrder) == 1 && queue.push(7, kInternal) == 0);
  const std::vector<int> all = drain(queue);
  CHECK(all.size() == 8 + 64 + 1);
  // what stays of each class is the newest of it, and the progress reports are in the order they came
  int last_progress = 0;
  for (int v : all) if (v >= 100 && v < 120) { CHECK(v > last_progress); last_progress = v; }
  CHECK(last_progress == 119);
}

static void test_dropping_the_oldest_of_a_class_in_the_middle() {
  Queue queue(std::array<std::size_t, 3>{0, 2, 0});
  queue.push(1, kOrder); queue.push(10, kInternal); queue.push(2, kOrder); queue.push(11, kInternal);
  CHECK(queue.push(3, kOrder) == 1);                              // 1 goes, the internal ones between stay where they are
  CHECK((drain(queue) == std::vector<int>{10, 2, 11, 3}));
}

static void test_no_limit_and_odd_class() {
  Queue queue(std::array<std::size_t, 3>{0, 0, 0});
  for (int i = 0; i < 1000; ++i) queue.push(i, kOrder);
  CHECK(queue.size() == 1000 && queue.dropped(kOrder) == 0);
  // a class the queue does not have goes to class 0, which is never dropped here
  Queue small = make();
  CHECK(small.push(1, 99) == 0 && small.waiting(kInternal) == 1 && small.waiting(99) == 0 && small.dropped(99) == 0);
  // a limit of one: each new item pushes the one before
  Queue one(std::array<std::size_t, 3>{0, 1, 1});
  one.push(1, kProgress); one.push(2, kProgress); one.push(3, kProgress);
  CHECK((drain(one) == std::vector<int>{3}));
}

static void test_with_work() {
  ClassedQueue<std::function<void()>, 2> queue(std::array<std::size_t, 2>{0, 1});
  int ran = 0;
  queue.push([&ran] { ran += 1; }, 1);
  queue.push([&ran] { ran += 10; }, 0);
  queue.push([&ran] { ran += 100; }, 1);   // the first one is dropped
  std::function<void()> next;
  while (queue.pop(next)) next();
  CHECK(ran == 110);
}

// ---- the pacer that hands the readings of the ports to the broker link (core/publish_pacer.hpp) ----

using armor::pacer::Pacer;

static const std::string kBig(21700, 'x');
static const std::string kSmall(300, 'y');

// Plays the link: a message handed at `at` is through `took` ms later.
struct Link {
  std::uint64_t finished = 0;
  std::string topic, payload;
};

static void test_pacer_topics() {
  using armor::pacer::is_reading;
  CHECK(is_reading("armor/solar/nodo-solar-1/battery-1/state") && is_reading("armor/solar/n/d/state"));
  CHECK(!is_reading("armor/solar/n/system") && !is_reading("armor/solar/n/d/state/extra") && !is_reading("state") && !is_reading("/state") && !is_reading("") && !is_reading("armor/health/n"));
  CHECK(!is_reading("armor/solar/n/history/result") && !is_reading("armor/solar/n/service/session"));
}

static void test_pacer_keeps_the_newest_of_each_device() {
  Pacer pacer;
  pacer.offer("a/state", "1");
  pacer.offer("b/state", "2");
  pacer.offer("a/state", "3");   // takes the place of the first one, which never went
  CHECK(pacer.waiting() == 2 && pacer.replaced() == 1 && pacer.held_bytes() == 2);
  Link link;
  CHECK(pacer.take(1000, true, link.finished, link.topic, link.payload) && link.topic == "a/state" && link.payload == "3");   // in the order the devices first came
  CHECK(pacer.in_flight() && pacer.waiting() == 1 && pacer.held_bytes() == 1);
}

static void test_pacer_hands_one_at_a_time() {
  Pacer pacer;
  pacer.offer("a/state", kSmall);
  pacer.offer("b/state", kSmall);
  Link link;
  CHECK(pacer.take(0, true, link.finished, link.topic, link.payload) && link.topic == "a/state");
  CHECK(!pacer.take(10, true, link.finished, link.topic, link.payload));      // the first is not through
  CHECK(!pacer.take(5000, true, link.finished, link.topic, link.payload));    // still not, but not given up yet (20 s)
  link.finished = 1;                                                           // through
  CHECK(pacer.take(5100, true, link.finished, link.topic, link.payload) && link.topic == "b/state");   // a small message does not make the link rest
  CHECK(pacer.waiting() == 0 && pacer.handed() == 2 && pacer.given_up() == 0);
  CHECK(!pacer.take(5200, true, link.finished, link.topic, link.payload));    // nothing left
}

static void test_pacer_rests_after_a_big_message_as_long_as_it_took() {
  Pacer pacer;   // rest 500 ms at least
  pacer.offer("a/state", kBig);
  pacer.offer("b/state", kSmall);
  Link link;
  CHECK(pacer.take(0, true, link.finished, link.topic, link.payload));
  link.finished = 1;
  CHECK(!pacer.take(300, true, link.finished, link.topic, link.payload));     // it took 300 ms: the rest is the 500 ms, until 800
  CHECK(!pacer.take(799, true, link.finished, link.topic, link.payload));
  CHECK(pacer.take(800, true, link.finished, link.topic, link.payload) && link.topic == "b/state");
  // a message that took 4 s earns a rest of 4 s
  Pacer slow;
  slow.offer("a/state", kBig);
  slow.offer("b/state", kSmall);
  Link l2;
  CHECK(slow.take(0, true, l2.finished, l2.topic, l2.payload));
  l2.finished = 1;
  CHECK(!slow.take(4000, true, l2.finished, l2.topic, l2.payload));
  CHECK(!slow.take(7999, true, l2.finished, l2.topic, l2.payload));
  CHECK(slow.take(8000, true, l2.finished, l2.topic, l2.payload) && slow.longest_ms() == 4000);
  // a message that took 30 s (given up at 20 s) earns the ceiling, 5 s, never more
  Pacer stuck;
  stuck.offer("a/state", kBig);
  stuck.offer("b/state", kSmall);
  Link l3;
  CHECK(stuck.take(0, true, l3.finished, l3.topic, l3.payload));
  l3.finished = 1;
  CHECK(!stuck.take(30000, true, l3.finished, l3.topic, l3.payload));         // through at 30 s: rest until 35 s
  CHECK(!stuck.take(34999, true, l3.finished, l3.topic, l3.payload));
  CHECK(stuck.take(35000, true, l3.finished, l3.topic, l3.payload));
}

static void test_pacer_settings_of_the_rest() {
  armor::pacer::Settings none;
  none.rest_ms = 0;   // no rest at all, even after a slow big message
  Pacer a(none);
  a.offer("a/state", kBig);
  a.offer("b/state", kSmall);
  Link link;
  CHECK(a.take(0, true, link.finished, link.topic, link.payload));
  link.finished = 1;
  CHECK(a.take(3000, true, link.finished, link.topic, link.payload));
  armor::pacer::Settings every;
  every.big_message_bytes = 0;   // every message rests
  Pacer b(every);
  b.offer("a/state", kSmall);
  b.offer("b/state", kSmall);
  Link l2;
  CHECK(b.take(0, true, l2.finished, l2.topic, l2.payload));
  l2.finished = 1;
  // the link is found through at 100 ms and the rest of 500 ms starts then: nothing goes at 500, the next one goes at 600
  CHECK(!b.take(100, true, l2.finished, l2.topic, l2.payload) && !b.take(500, true, l2.finished, l2.topic, l2.payload) && b.take(600, true, l2.finished, l2.topic, l2.payload));
}

static void test_pacer_does_not_wait_for_ever() {
  Pacer pacer;
  pacer.offer("a/state", kSmall);
  pacer.offer("b/state", kSmall);
  Link link;
  CHECK(pacer.take(0, true, link.finished, link.topic, link.payload));
  CHECK(!pacer.take(19999, true, link.finished, link.topic, link.payload));
  CHECK(pacer.take(20000, true, link.finished, link.topic, link.payload) && link.topic == "b/state" && pacer.given_up() == 1);   // the link never said: the next goes anyway
  armor::pacer::Settings quick;
  quick.wait_ms = 10;   // held to the least the settings allow, 1 s
  Pacer held(quick);
  held.offer("a/state", kSmall);
  held.offer("b/state", kSmall);
  Link l2;
  CHECK(held.take(0, true, l2.finished, l2.topic, l2.payload) && !held.take(999, true, l2.finished, l2.topic, l2.payload) && held.take(1000, true, l2.finished, l2.topic, l2.payload));
}

static void test_pacer_holds_while_the_broker_is_away() {
  Pacer pacer;
  Link link;
  for (int round = 0; round < 50; ++round) {   // the link is down for a long time; the ports go on reading
    pacer.offer("a/state", "old" + std::to_string(round));
    pacer.offer("b/state", "old" + std::to_string(round));
    CHECK(!pacer.take(static_cast<std::uint64_t>(round) * 1000, false, link.finished, link.topic, link.payload));
  }
  CHECK(pacer.waiting() == 2 && pacer.replaced() == 98 && !pacer.in_flight());   // only the newest of each device is kept
  CHECK(pacer.take(60000, true, link.finished, link.topic, link.payload) && link.topic == "a/state" && link.payload == "old49");   // the newest goes first when it is back
  link.finished = 1;
  CHECK(pacer.take(60000 + 100, true, link.finished, link.topic, link.payload) && link.topic == "b/state" && link.payload == "old49");
}

static void test_pacer_a_link_that_drops_in_the_middle() {
  Pacer pacer;
  pacer.offer("a/state", kBig);
  pacer.offer("b/state", kSmall);
  Link link;
  CHECK(pacer.take(0, true, link.finished, link.topic, link.payload));
  CHECK(!pacer.take(500, false, link.finished, link.topic, link.payload));    // the broker went away: nothing is handed on
  pacer.offer("b/state", "newer");                                            // the newest of b replaces the old one meanwhile
  link.finished = 1;                                                          // the message in the link was dropped or sent: counted either way
  CHECK(!pacer.take(600, false, link.finished, link.topic, link.payload));
  CHECK(!pacer.take(5000, true, link.finished, link.topic, link.payload));                  // it took 5 s: the link rests 5 s from the moment it is noticed
  CHECK(pacer.take(10000, true, link.finished, link.topic, link.payload) && link.topic == "b/state" && link.payload == "newer");
}

static void test_pacer_limit_of_what_waits() {
  armor::pacer::Settings small;
  small.hold_kb = 32;
  Pacer pacer(small);
  const std::string twenty(20 * 1024, 'z');
  pacer.offer("a/state", twenty);
  pacer.offer("b/state", twenty);   // 40 KB: the oldest (a) goes
  CHECK(pacer.waiting() == 1 && pacer.dropped() == 1 && pacer.held_bytes() == twenty.size());
  Link link;
  CHECK(pacer.take(0, true, link.finished, link.topic, link.payload) && link.topic == "b/state");
  // one message alone is never dropped, however big
  armor::pacer::Settings tiny;
  tiny.hold_kb = 32;
  Pacer one(tiny);
  one.offer("a/state", std::string(100 * 1024, 'q'));
  CHECK(one.waiting() == 1 && one.dropped() == 0);
  // a newer reading of the oldest device is not dropped to make room for itself
  Pacer three(small);
  const std::string ten(10 * 1024, 'w');
  three.offer("a/state", ten);
  three.offer("b/state", ten);
  three.offer("c/state", ten);
  three.offer("a/state", std::string(15 * 1024, 'w'));   // 35 KB held: b goes, not a
  CHECK(three.dropped() == 1 && three.waiting() == 2);
  Link l3;
  CHECK(three.take(0, true, l3.finished, l3.topic, l3.payload) && l3.topic == "a/state" && l3.payload.size() == 15 * 1024);
  l3.finished = 1;
  CHECK(!three.take(10000, true, l3.finished, l3.topic, l3.payload));   // a big message that took 10 s: the rest is at most 5 s
  CHECK(three.take(15000, true, l3.finished, l3.topic, l3.payload) && l3.topic == "c/state");
}

static void test_pacer_six_ports_burst() {
  // Six battery ports of 21700 bytes arrive together every round while the link needs 3 s for each: the pacer hands one at a time, never two at once, and always the newest.
  Pacer pacer;
  Link link;
  std::uint64_t now = 0, completes_at = 0;
  bool busy = false;
  int overlaps = 0, handed = 0;
  std::string last_of_battery_1;
  for (int round = 0; round < 40; ++round) {
    for (int port = 1; port <= 6; ++port) pacer.offer("armor/solar/n/battery-" + std::to_string(port) + "/state", std::to_string(round) + std::string(21700, 'x'));
    for (int step = 0; step < 100; ++step, now += 50) {   // five seconds of 50 ms ticks
      if (busy && now >= completes_at) { busy = false; ++link.finished; }
      std::string topic, payload;
      if (pacer.take(now, true, link.finished, topic, payload)) {
        if (busy) ++overlaps;
        busy = true;
        completes_at = now + 3000;
        ++handed;
        if (topic.find("battery-1") != std::string::npos) last_of_battery_1 = payload.substr(0, payload.find('x'));
      }
    }
  }
  CHECK(overlaps == 0 && handed > 0);
  CHECK(pacer.waiting() <= 6 && pacer.held_bytes() <= 6 * 21705);   // what waits never grows past one reading per device
  CHECK(pacer.replaced() > 0);                                       // the link could not keep up: older readings were not sent
  CHECK(!last_of_battery_1.empty() && std::stoi(last_of_battery_1) >= 30);   // and what was sent late in the run is a late reading, not an old one
}

int main() {
  test_pacer_topics();
  test_pacer_keeps_the_newest_of_each_device();
  test_pacer_hands_one_at_a_time();
  test_pacer_rests_after_a_big_message_as_long_as_it_took();
  test_pacer_settings_of_the_rest();
  test_pacer_does_not_wait_for_ever();
  test_pacer_holds_while_the_broker_is_away();
  test_pacer_a_link_that_drops_in_the_middle();
  test_pacer_limit_of_what_waits();
  test_pacer_six_ports_burst();
  test_order_is_kept();
  test_flood_does_not_push_out_the_end_of_a_job();
  test_each_class_has_its_own_limit();
  test_dropping_the_oldest_of_a_class_in_the_middle();
  test_no_limit_and_odd_class();
  test_with_work();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
