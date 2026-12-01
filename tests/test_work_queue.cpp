// ARMOR-NODE-SOLAR host tests of the queue of the battery task: a flood of orders must not push out the end of a job.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
#include <array>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <vector>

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

int main() {
  test_order_is_kept();
  test_flood_does_not_push_out_the_end_of_a_job();
  test_each_class_has_its_own_limit();
  test_dropping_the_oldest_of_a_class_in_the_middle();
  test_no_limit_and_odd_class();
  test_with_work();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
