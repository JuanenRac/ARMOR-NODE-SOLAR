// ARMOR-NODE-SOLAR - opens the rescue Wi-Fi network of a node whose fixed address leaves it with no gateway, and closes it when the gateway answers again. Nothing here has run on a board.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
#pragma once
#include <cstdint>
#include <string>

#include "core/netplan.hpp"

namespace armor::gatewayrescue {

// Starts the task when the node needs it (core/gateway_rescue.hpp, applies). `running` is the plan the network was started with, `rescue` the plan of the set-up network. Called once, after the
// network was started.
void start(const config::Settings& settings, const netplan::Plan& running, const netplan::Plan& rescue, bool setup);

// Whether the rescue network of this rule is open, and its name.
bool is_open();
std::string ssid();

// Whether the panel takes a request from this address because it comes from the open rescue network (core/gateway_rescue.hpp, admits).
bool admits_source(std::uint32_t source);

}  // namespace armor::gatewayrescue
