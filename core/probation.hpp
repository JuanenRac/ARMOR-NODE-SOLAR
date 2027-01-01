// ARMOR-NODE-SOLAR - when a freshly installed firmware may be confirmed.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// A new image is on probation until the node has run a minute with its panel up and reachable. The rescue access point a configured node opens when it lost its network does not count, or a
// firmware that broke the network would confirm itself and someone would have to go to the node with a cable.
#pragma once
#include <cstdint>

#include "node_guard.hpp"

namespace armor::probation {

constexpr std::uint32_t kDeadlineS = 300;

// An address from the network, or an access point the node is meant to have. `ap_setup` is set for the setup access point of a node with no user yet and for the rescue one; a node that has users
// (`configured`) only has the second.
inline bool reachable(bool has_ip, bool ap_active, bool ap_setup, bool configured) { return has_ip || (ap_active && !(ap_setup && configured)); }

enum class Decision { kWait, kConfirm, kRollBack };
inline Decision decide(std::uint32_t seconds_running, bool reachable_now) {
  if (nodeguard::image_may_be_confirmed(seconds_running, true, reachable_now)) return Decision::kConfirm;
  return seconds_running >= kDeadlineS && !reachable_now ? Decision::kRollBack : Decision::kWait;
}

}  // namespace armor::probation
