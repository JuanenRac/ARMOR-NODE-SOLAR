// ARMOR-NODE-SOLAR - the way the readings of the ports go to the broker link: one at a time, the newest of each device (the rules are core/publish_pacer.hpp's).
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <string>

#include "core/publish_pacer.hpp"

namespace armor::solar_out {

// Starts the task that hands the readings on. With the pacer off (settings `publish.pace`), or when the task cannot be made, publish() goes straight to the link as before.
void start(const pacer::Settings& settings);

// Publishes one message of the node. A reading of a device (.../state) waits its turn behind the one before and is replaced by a newer one of the same device; any other message goes
// to the link at once.
void publish(const std::string& topic, const std::string& payload);

}  // namespace armor::solar_out
