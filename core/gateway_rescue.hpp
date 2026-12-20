// ARMOR-NODE-SOLAR - a fixed address that is wrong: the rules by which the node opens its rescue Wi-Fi network so that the address can be corrected, and closes it again. No hardware.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// With a fixed address the node counts as having one whether or not it is any good, so the set-up access point of a node with no address never opens for a wrong one: the only way back was the
// BOOT button, which erases everything. With system.gateway_rescue (on by default) and a fixed address, the node looks every few seconds whether anything on its network answers it: a ping to the
// gateway, the gateway's answer to an address (ARP) request - a router that refuses pings still answers that - or its connection to the broker. When none of them has answered without a break for
// system.gateway_rescue_after_s seconds, it opens the rescue network (the set-up one, with its password; never an open one). Nothing is erased. When the gateway answers again a few rounds in a
// row, the network is closed. One answer starts the count again, so a short outage never opens it.
#pragma once
#include <cstddef>
#include <cstdint>

namespace armor::gatewayrescue {

constexpr int kMinAfterS = 120, kMaxAfterS = 3600, kDefaultAfterS = 300;
constexpr std::uint32_t kProbeEveryMs = 15u * 1000u;
constexpr std::uint64_t kGraceMs = 120u * 1000u;   // after a start nothing is judged: the cable, the Wi-Fi and the router are still coming up
constexpr int kGoodRoundsToClose = 3;              // answered rounds in a row before the network is closed: a link that comes and goes does not take the person's connection away
constexpr std::size_t kMinPassword = 8;            // WPA2; a rescue network is never opened without one

// Whether a node needs the rule at all: set up, on a fixed address, with a way in (the cable or the Wi-Fi station) and no access point of its own (one that has it can be reached already).
inline bool applies(bool enabled, bool setup, bool dhcp, bool own_access_point, bool station, bool wired) {
  return enabled && !setup && !dhcp && !own_access_point && (station || wired);
}

// One sign of life is enough.
inline bool answered(bool ping, bool arp, bool broker) { return ping || arp || broker; }

enum class Action {
  kNone,
  kOpen,    // open the rescue network now
  kClose,   // the gateway is back: close it
};

class Watch {
 public:
  explicit Watch(int after_s) : after_ms_(static_cast<std::uint64_t>(after_s < kMinAfterS ? kMinAfterS : after_s > kMaxAfterS ? kMaxAfterS : after_s) * 1000u) {}

  // One round. `answered`: something answered. `other_access_point`: an access point that is not ours is up (the one of a node with no address). `keep_open`: something that must not be cut is
  // going on over the node (a firmware upload).
  Action look(std::uint64_t now_ms, bool answered, bool other_access_point, bool keep_open) {
    if (open_) {
      if (!answered) {
        good_ = 0;
        return Action::kNone;
      }
      if (good_ < kGoodRoundsToClose) ++good_;
      if (good_ < kGoodRoundsToClose || keep_open) return Action::kNone;
      open_ = false;
      failing_ = false;
      good_ = 0;
      return Action::kClose;
    }
    if (now_ms < kGraceMs || answered || other_access_point) {
      failing_ = false;
      return Action::kNone;
    }
    if (!failing_) {
      failing_ = true;
      since_ms_ = now_ms;
    }
    if (now_ms - since_ms_ < after_ms_) return Action::kNone;
    open_ = true;
    good_ = 0;
    return Action::kOpen;
  }
  // The network could not be opened: it is asked for again at the next round.
  void open_failed() { open_ = false; }
  bool open() const { return open_; }
  std::uint32_t silent_for_s(std::uint64_t now_ms) const { return failing_ ? static_cast<std::uint32_t>((now_ms - since_ms_) / 1000u) : 0u; }

 private:
  std::uint64_t after_ms_;
  std::uint64_t since_ms_ = 0;
  int good_ = 0;
  bool failing_ = false, open_ = false;
};

// The node's own address on the rescue network (192.168.4.1, host order).
constexpr std::uint32_t kRescueAddress = 0xC0A80401u;

// Whether a ping to this gateway says anything about the node's network. While the rescue network is open, a gateway with the same address as the node's own on it is answered by the node
// itself, which would close the network a few rounds after opening it; the ARP answer and the broker still count.
inline bool ping_tells(bool open, std::uint32_t gateway) { return !(open && gateway == kRescueAddress); }

// Whether a request comes from somebody on the open rescue network (192.168.4.0/24): the panel lets them in even when web.admin_sources names other networks, or the address could not be
// corrected from there. They still need the password of the network and the one of the panel. `node_address` is the node's address on its own network (host order, 0 when unknown): when that
// network (`node_netmask`) covers any of 192.168.4.0/24 the two cannot be told apart, and nobody is let in by this rule.
inline bool admits(bool open, std::uint32_t source, std::uint32_t node_address, std::uint32_t node_netmask = 0xFFFFFF00u) {
  constexpr std::uint32_t kRescueNet = 0xC0A80400u, kMask = 0xFFFFFF00u;
  const std::uint32_t shared = node_netmask & kMask;
  const bool overlaps = node_address != 0 && (node_address & shared) == (kRescueNet & shared);
  return open && (source & kMask) == kRescueNet && !overlaps;
}

}  // namespace armor::gatewayrescue
