// ARMOR-NODE-SOLAR - the arithmetic of an emulated (software) UART: turning the times of the edges of a line into bytes, and a byte into the bits to send.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// The chip has three hardware UARTs; the node gets more serial ports by timing the line in software. Receiving does not need a fast loop: an interrupt
// on every edge of the pin notes the time and the new level, and the bytes are worked out afterwards from those times, so a busy processor (Wi-Fi) delays
// the decoding, never the timing. Sending needs a timer that changes the pin at every bit; this file only says which bits, in which order.
// 8 data bits, no parity, one stop bit (8N1), the framing of every equipment this node reads. Emulated ports are for slow lines (up to 19200 baud): the
// firmware refuses more, because the timing of an interrupt is only good to a few microseconds.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace armor::softuart {

constexpr unsigned kMaxBaud = 19200;
constexpr std::size_t kFrameBits = 10;   // start, eight data bits, stop

// How long the task that works out the bytes may stop (a write to the flash keeps the cache off, and every task that runs from the flash with it) before the ring the interrupt fills
// with edges overflows. The worst line changes level at every bit (the byte 0x55 sent without a gap: one edge per bit), so the edges arrive as fast as the baud rate says, and a ring
// of `slots` places (one is always kept empty) lasts (slots - 1) bits. Real traffic changes level about every second bit and lasts twice as long.
constexpr unsigned max_stall_ms(unsigned baud, std::size_t slots) { return baud == 0 || slots < 2 ? 0 : static_cast<unsigned>((slots - 1) * 1000ULL / baud); }
// The other way round: the places a ring needs to ride out a stall of `stall_ms` on a line of `baud`.
constexpr std::size_t slots_needed(unsigned baud, unsigned stall_ms) { return static_cast<std::size_t>((static_cast<unsigned long long>(baud) * stall_ms + 999ULL) / 1000ULL) + 1; }

// The bits of one byte as they go on the line: false is a low level. The start bit first, then the data least significant bit first, then the stop bit.
constexpr std::array<bool, kFrameBits> frame_bits(std::uint8_t byte) {
  std::array<bool, kFrameBits> bits{};
  bits[0] = false;
  for (std::size_t i = 0; i < 8; ++i) bits[1 + i] = ((byte >> i) & 1U) != 0;
  bits[9] = true;
  return bits;
}

// The bits of a message, byte after byte.
inline std::vector<bool> message_bits(const std::uint8_t* data, std::size_t length) {
  std::vector<bool> bits;
  bits.reserve(length * kFrameBits);
  for (std::size_t i = 0; i < length; ++i) for (const bool bit : frame_bits(data[i])) bits.push_back(bit);
  return bits;
}

// The receiving side. Feed it the edges (time in microseconds, the level after the edge) and ask for the bytes.
class Receiver {
 public:
  explicit Receiver(unsigned baud) : bit_us_(1000000.0 / static_cast<double>(baud)) {}

  void edge(std::uint64_t time_us, bool level) { edges_.push_back({time_us, level}); }

  // Works out every byte that is complete at `now_us` and appends it to `out`. A frame whose stop bit is low counts as a framing error and is dropped.
  void poll(std::uint64_t now_us, std::vector<std::uint8_t>& out) {
    for (;;) {
      if (!in_frame_) {
        // the next falling edge after the end of the last frame is a start bit
        while (!edges_.empty() && (edges_.front().level || static_cast<double>(edges_.front().time) <= last_end_)) edges_.pop_front();
        if (edges_.empty()) return;
        start_ = edges_.front().time;
        in_frame_ = true;
      }
      const double stop_at = static_cast<double>(start_) + 9.5 * bit_us_;
      if (static_cast<double>(now_us) < stop_at + 0.1 * bit_us_) return;   // the stop bit has not been on the line long enough to be sure of
      // A real start bit stays low for a whole bit. A low pulse that ends before the middle of it (a spike on a line at rest, with no bias on the transceiver) is no start bit: it would
      // otherwise be read as the byte 0xFF (the line high for every data bit and the stop bit). Only that edge is dropped; the next falling edge is looked at as a start bit.
      if (!start_is_held(static_cast<double>(start_))) {
        ++start_glitches_;
        edges_.pop_front();
        in_frame_ = false;
        continue;
      }
      std::uint8_t value = 0;
      for (std::size_t bit = 0; bit < 8; ++bit) if (level_at(static_cast<double>(start_) + (1.5 + static_cast<double>(bit)) * bit_us_)) value = static_cast<std::uint8_t>(value | (1U << bit));
      if (level_at(stop_at)) out.push_back(value);
      else ++framing_errors_;
      last_end_ = stop_at;
      in_frame_ = false;
      // the edges up to the end of this frame are of no use to the next one
      while (!edges_.empty() && static_cast<double>(edges_.front().time) <= stop_at) edges_.pop_front();
    }
  }

  std::uint32_t framing_errors() const { return framing_errors_; }
  // The low pulses too short to be a start bit that were thrown away (not counted as framing errors).
  std::uint32_t start_glitches() const { return start_glitches_; }

 private:
  struct Edge { std::uint64_t time; bool level; };

  // Whether the line stays low from the falling edge at `start` to the middle of the start bit (no rising edge in between, and low when the middle is sampled).
  bool start_is_held(double start) const {
    const double middle = start + 0.5 * bit_us_;
    for (const Edge& e : edges_) {
      const double t = static_cast<double>(e.time);
      if (t <= start) continue;
      if (t > middle) break;
      if (e.level) return false;
    }
    return !level_at(middle);
  }

  // The level of the line at a moment: that of the last edge before it (the line rests high before the start bit).
  bool level_at(double moment) const {
    bool level = true;
    for (const Edge& e : edges_) {
      if (static_cast<double>(e.time) > moment) break;
      level = e.level;
    }
    return level;
  }

  double bit_us_;
  std::deque<Edge> edges_;
  bool in_frame_ = false;
  std::uint64_t start_ = 0;
  double last_end_ = -1.0;
  std::uint32_t framing_errors_ = 0;
  std::uint32_t start_glitches_ = 0;
};

// One turn of the task that reads an emulated port. The time is taken before the ring is emptied: a task stopped between the two (a busier task, the radio) must not decide a byte from edges that
// are still waiting in the ring, or it drops it as a framing error.
template <class Clock, class Drain>
void decode_round(Receiver& receiver, Clock&& clock, Drain&& drain, std::vector<std::uint8_t>& out) {
  const std::uint64_t at = clock();
  drain();
  receiver.poll(at, out);
}

}  // namespace armor::softuart
