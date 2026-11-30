// ARMOR-NODE-SOLAR - the status LED of the board (a WS2812 on one GPIO), shown from core/status_led.hpp.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
#pragma once
#include <cstddef>

#include "core/solar_config.hpp"

namespace armor::statusled_hw {

// Starts the task that keeps the LED showing the state of the node. Does nothing, and says so, when the setting is off or the pin cannot be set up.
bool start(const config::StatusLed& setting);

void network(bool has_ip);                 // the node has an address on some network
void port_result(std::size_t port, bool ok);   // a port was read well (true) or did not answer (false)
void ports_enabled(const config::Settings& settings);   // which ports are switched on (the others never count)
void alert(bool on);                       // the node raised an alert about a device
void updating(bool on);                    // a firmware is being written

}  // namespace armor::statusled_hw
