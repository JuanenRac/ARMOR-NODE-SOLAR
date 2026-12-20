// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// ARMOR-NODE-SOLAR - host test of core/restart_hold.hpp. No hardware.
#include <cstdio>

#include "../core/restart_hold.hpp"

namespace {
int g_failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++g_failures; } } while (0)
}  // namespace

int main() {
  using namespace armor::restarthold;
  Hold idle;
  CHECK(idle.may_restart(false, 0));
  Hold held;
  CHECK(!held.may_restart(true, 0));                       // an operation under way holds the restart, also at time 0
  CHECK(!held.may_restart(true, kRetryMs));
  CHECK(held.may_restart(false, 2 * kRetryMs));            // it ended: restart
  Hold stuck;
  CHECK(!stuck.may_restart(true, 1000));
  CHECK(!stuck.may_restart(true, 1000 + kMaxHoldMs - 1));
  CHECK(stuck.may_restart(true, 1000 + kMaxHoldMs));       // never for ever
  CHECK(!imminent(0, 5000));
  CHECK(imminent(5000, 5000) && imminent(4000, 5000));
  CHECK(imminent(5000 + kImminentMs, 5000));
  CHECK(!imminent(5001 + kImminentMs, 5000));              // a periodic restart hours away refuses nothing
  std::printf(g_failures == 0 ? "restart_hold: all checks passed\n" : "restart_hold: %d checks failed\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
