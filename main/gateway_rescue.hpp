// ARMOR-NODE-SOLAR - opens the rescue Wi-Fi network of a node whose fixed address leaves it with no gateway, and closes it when the gateway answers again. Nothing here has run on a board.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <cstdint>
#include <string>

#include "core/gateway_rescue.hpp"

namespace armor::gatewayrescue {

// The set-up network the rescue network is made of (its name and password are the ones of the node's set-up access point).
struct AccessPoint {
  std::string ssid, password, country;
  int channel = 1;
  int max_clients = 4;
  int tx_power_dbm = 15;
};

// What the node tells the rule about itself. The hooks are plain functions (no state is kept in them) and may be null: a missing one counts as "no".
struct Config {
  bool enabled = false;           // system.gateway_rescue
  bool setup = false;             // the node is still being set up (its set-up network is open anyway)
  bool dhcp = true;               // the node gets its address from the router: nothing to correct
  bool own_access_point = false;  // the node has an access point of its own: it can be reached already
  bool station = false;           // a way in: the Wi-Fi station
  bool wired = false;             // a way in: the cable
  int after_s = kDefaultAfterS;   // system.gateway_rescue_after_s
  AccessPoint ap;
  bool (*has_ip)() = nullptr;             // the node holds an address on its own network
  bool (*other_access_point)() = nullptr; // an access point that is not this rule's is up (the set-up network of a node with no address)
  bool (*broker_connected)() = nullptr;   // the node is connected to its broker: a sign of life of the network
  bool (*upload_running)() = nullptr;     // a firmware upload is going on over the node: the network is not closed under it
};

// Starts the task when the node needs it (core/gateway_rescue.hpp, applies). Called once, after the network was started.
void start(const Config& config);

// Whether the rescue network of this rule is open, and its name.
bool is_open();
std::string ssid();

// Whether the panel takes a request from this address because it comes from the open rescue network (core/gateway_rescue.hpp, admits).
bool admits_source(std::uint32_t source);

}  // namespace armor::gatewayrescue
