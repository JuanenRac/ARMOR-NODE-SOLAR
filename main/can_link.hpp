// ARMOR-NODE-SOLAR - the task that reads a battery on the CAN bus (core/can_battery.hpp) through the chip's CAN controller. Off unless the settings turn it on.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <string>

#include "core/solar_config.hpp"
#include "solar_manager.hpp"

namespace armor::canbus {

void start(const config::CanBus& settings, const std::string& node_id, manager::Publish publish);

// {"state": "off" | "silent" | "receiving" | "bus_off" | "error", "tx": the gate (what may be sent and the audit of what was), "frames_total", "ids": [...], "reading": the battery message or null}
std::string status_json();

}  // namespace armor::canbus
