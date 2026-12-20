// ARMOR-NODE-SOLAR - a queue of work with classes: some of it may be dropped when it piles up (an order from the broker, a progress report), the rest never. No hardware.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// The battery task takes everything that thinks from one queue. It used to be one list of 64 with the OLDEST dropped when it was full, whatever it was: a flood of orders on the broker's topic
// pushed out the report that ends a job (the port stayed "busy" for ever, which holds back every restart and every update from the panel). Now every item has a class with a limit of its own: when a class
// is full its oldest item goes, and the others are not touched. A class with the limit 0 is never dropped. The order of the work is kept.
#pragma once
#include <array>
#include <cstddef>
#include <deque>
#include <utility>

namespace armor::workqueue {

template <typename Item, std::size_t Classes>
class ClassedQueue {
 public:
  static_assert(Classes >= 1, "a queue needs a class");

  // caps[c]: the most items of class c that may wait; 0 = no limit (never dropped). Class 0 is where an item goes when its class is not one of the queue's.
  explicit ClassedQueue(const std::array<std::size_t, Classes>& caps) : caps_(caps) {}

  // Adds an item to the back. When its class is full the oldest item of that class is dropped to make room. Returns how many items were dropped (0 or 1).
  std::size_t push(Item item, std::size_t item_class) {
    if (item_class >= Classes) item_class = 0;
    std::size_t dropped = 0;
    if (caps_[item_class] != 0 && waiting_[item_class] >= caps_[item_class]) {
      for (auto it = queue_.begin(); it != queue_.end(); ++it) {
        if (it->item_class != item_class) continue;
        queue_.erase(it);
        --waiting_[item_class];
        ++dropped_[item_class];
        dropped = 1;
        break;
      }
    }
    queue_.push_back(Entry{std::move(item), item_class});
    ++waiting_[item_class];
    return dropped;
  }

  // Takes the oldest item of all. False when there is none.
  bool pop(Item& out) {
    if (queue_.empty()) return false;
    out = std::move(queue_.front().item);
    --waiting_[queue_.front().item_class];
    queue_.pop_front();
    return true;
  }

  std::size_t size() const { return queue_.size(); }
  std::size_t waiting(std::size_t item_class) const { return item_class < Classes ? waiting_[item_class] : 0; }
  std::size_t dropped(std::size_t item_class) const { return item_class < Classes ? dropped_[item_class] : 0; }

 private:
  struct Entry {
    Item item;
    std::size_t item_class;
  };
  std::deque<Entry> queue_;
  std::array<std::size_t, Classes> caps_;
  std::array<std::size_t, Classes> waiting_{};
  std::array<std::size_t, Classes> dropped_{};
};

}  // namespace armor::workqueue
