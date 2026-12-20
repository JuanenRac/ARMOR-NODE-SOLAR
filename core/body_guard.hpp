// ARMOR - how long a web request may take to bring its body, and how the rest of a body that nobody wanted is read away. No hardware.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// Each of the two servers (plain and HTTPS) has ONE thread. A client that sends a body a few bytes at a time used to keep it for as long as it liked: the limit of fifteen seconds
// without a byte was renewed with every byte. Two more places kept the thread: a request refused BEFORE its body was read (wrong login, no session, a body that is too large) leaves the
// body to the server's own clean-up, which reads it away with no limit at all. This file holds the rules (the same in every node), web_server.cpp applies them.
#pragma once
#include <cstddef>
#include <cstdint>

namespace armor::bodyguard {

// A body that comes before anybody has signed in (the login) is a name, a password and a flag: a kilobyte is plenty.
constexpr std::size_t kLoginBodyMax = 1024;

// Longest time without a single byte, and the longest time to read away the part of a body a refused request left.
constexpr std::int64_t kStallUs = 15'000'000;
constexpr std::int64_t kDrainUs = 20'000'000;

// A JSON body (a few kilobytes): 20 s plus 1 s per KB.
inline std::int64_t json_total_us(std::size_t length) { return 20'000'000 + static_cast<std::int64_t>(length) * 1000; }

// A firmware image or a file for a battery (megabytes, from an administrator): 60 s plus one second per 2 KB, that is, at least 2 KB/s on average. A link that is slower than that is not used to
// write a flash.
constexpr std::int64_t kUploadBaseUs = 60'000'000;
constexpr std::size_t kUploadBytesPerS = 2048;
inline std::int64_t upload_total_us(std::size_t length) { return kUploadBaseUs + static_cast<std::int64_t>(length / kUploadBytesPerS) * 1'000'000; }

// The two clocks of a body being read: the time since the last byte and the time since the start. Times are in microseconds.
class BodyClock {
 public:
  BodyClock(std::int64_t now_us, std::int64_t total_us, std::int64_t stall_us = kStallUs) : start_(now_us), last_(now_us), total_(total_us), stall_(stall_us) {}
  void got_data(std::int64_t now_us) { last_ = now_us; }
  bool stalled(std::int64_t now_us) const { return now_us - last_ > stall_; }
  bool over(std::int64_t now_us) const { return now_us - start_ > total_; }
  bool give_up(std::int64_t now_us) const { return over(now_us) || stalled(now_us); }

 private:
  std::int64_t start_, last_, total_, stall_;
};

// Reads away what is left of a body. `recv(buffer, size)` is the server's read (the number of bytes, 0 when nothing is left, a negative number on an error and `timeout_code` when a byte did not
// come in its own wait); `now_us()` the clock. True when nothing is left; false when the limit passed or the connection failed: the caller then closes the connection (an error from the handler does).
// The buffer is small and on the stack of the caller.
template <typename Recv, typename Now>
bool drain(Recv recv, Now now_us, int timeout_code, std::int64_t limit_us = kDrainUs) {
  char waste[256];
  const std::int64_t start = now_us();
  for (;;) {
    if (now_us() - start > limit_us) return false;
    const int n = recv(waste, sizeof waste);
    if (n == 0) return true;
    if (n == timeout_code) continue;
    if (n < 0) return false;
  }
}

}  // namespace armor::bodyguard
