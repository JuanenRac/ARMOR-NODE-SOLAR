// ARMOR-NODE-SOLAR - what the panel does over HTTP: the status, the ports, the readings, the settings and the search for Wi-Fi networks.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <mutex>
#include <string>
#include <string_view>

#include "core/solar_config.hpp"

namespace armor::api {

std::string version_text();
std::string status_json();          // node, network, broker and ports, as the Overview page shows them
std::string ports_json();           // {"ports":[...],"catalog":[...]}: the state of the ten ports and the pins the board offers
std::string config_get_json();      // {"config":{...},"channel_auto":n,"firmware":"x.y.z"}: no password ever leaves the node
// The same document the flash keeps, secrets and all: an admin downloading the node's whole configuration to load onto an identical
// unit (manufacturing a batch of nodes), not something the ordinary panel pages ever call.
std::string config_export_json(bool battery_secrets);
std::string problems_json(const config::Problems& problems);   // [{"path":..,"code":..}]

// Held from the moment the stored settings are read to the moment the changed ones are saved, by everyone who changes them: two changes at once would otherwise keep only the last.
std::mutex& settings_lock();

enum class PutResult { kSaved, kInvalid, kStorage };
// Applies a (partial) settings document on top of the stored one: checked in full, and stored only when nothing is wrong.
PutResult put_config(std::string_view document, config::Problems& problems, bool& restart_required);

// The Wi-Fi networks in range: {"networks":[{"ssid","rssi","channel","security"}]}, strongest first. False, with a code, when the radio is busy.
bool wifi_scan_json(std::string& data, std::string& error);

}  // namespace armor::api
