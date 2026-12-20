// ARMOR-NODE-SOLAR - the server asks for the history a Pylontech battery keeps itself (core/battery_history.hpp): the request is taken from the broker here and read by the port's task.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include "core/solar_config.hpp"

namespace armor::batteryhistory {

// Subscribes to armor/solar/<node>/history/command. A request is read only when it is signed with battery.command_key whenever battery.require_sig is on (a signed one is always
// checked); with battery_history.enabled off it is answered `disabled` and nothing is read.
void start(const config::Settings& settings);
// The settings changed: the limits, the switch and the signature rules apply to the next request.
void apply(const config::Settings& settings);

}  // namespace armor::batteryhistory
