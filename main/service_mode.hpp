// ARMOR-NODE-SOLAR - the battery service mode on the board: the orders of the server, the state of the sessions, and what stays quiet while a group is being worked on. Call start() before the broker
// link starts; the port tasks call observe() and blocked(). Nothing here has run on a board.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <string>

#include "core/service_session.hpp"
#include "core/solar_config.hpp"

namespace armor::service_mode {

void start(const config::Settings& settings);

// What the port of a battery reads now (about once a second, also while it hears nothing).
void observe(const std::string& device, const solar::service::GroupView& view);

// Whether the group of this port is in a session: no order to its batteries, no change of its port settings, no module counted out as absent, no alert of its own.
bool blocked(const std::string& device);

}  // namespace armor::service_mode
