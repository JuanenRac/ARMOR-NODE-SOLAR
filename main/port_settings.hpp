// ARMOR-NODE-SOLAR - the server's change of the settings of a battery port. Call start() before the broker link starts.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include "core/solar_config.hpp"

namespace armor::port_settings {
void start(const config::Settings& settings);
}
