// ARMOR-NODE-SOLAR - the node's network: the Ethernet port (the s3-eth board), the Wi-Fi station, the Wi-Fi access point, or a mix.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/netplan.hpp"
#include "core/solar_config.hpp"

namespace armor::network {

struct Status {
  std::string layout;                 // see netplan::to_text
  bool link_up = false;               // the Ethernet cable has a link, or the station is associated with its network
  bool ethernet_available = false;    // this board has an Ethernet port (the s3-eth profile)
  bool ethernet_ok = true;            // false: the W5500 did not answer
  std::string board;                  // the profile of the board: "s3-wifi" or "s3-eth", or "lcd7box" for the touch panel
  bool has_ip = false;
  std::string ip, netmask, gateway, dns, mac;
  bool ap_active = false;
  bool ap_setup = false;              // the setup access point of a node that has no user yet
  std::string ap_ssid;
  int ap_channel = 0;
  int ap_clients = 0;
  bool sta_connected = false;
  std::string sta_ssid;
  std::string sta_error;              // why the station is not connected: "network_not_found", "wrong_password" or "failed" (empty when it is, or has not tried)
  int sta_rssi = 0;
  std::string sta_bssid;              // the access point the station is on (empty when it is on none)
  int sta_channel = 0;
  std::uint32_t sta_roams = 0;        // associations forced by the weak-signal watch since the node started
  int sta_last_reason = 0;            // the driver's reason of the last loss of the station that the watch did not ask for (0: none)
  // To tell the causes of a weak signal apart (a far access point, the association, the radio itself).
  int sta_rssi_joined = 0;            // the signal when the current association was made (0: unknown)
  std::uint32_t sta_connected_s = 0;  // how long the current association has lasted
  int sta_bandwidth_mhz = 0;          // 20 or 40
  std::string radio_mode;             // "sta", "ap" or "apsta" (the station and the access point share the radio and the channel)
  int radio_tx_dbm = 0;               // the largest transmit power the driver may use now
  std::uint32_t sta_radio_restarts = 0;   // times the watch stopped and started the radio
  std::string sta_weak_action;        // the last thing the watch did: "reassociate" or "radio_restart" (empty: nothing yet)
  int sta_weak_before_dbm = 0;        // the signal that made it act
  int sta_weak_after_dbm = 0;         // the first signal read after it (0: not read yet)
};

// Builds the network from the settings and starts it. Returns false only when nothing at all could be started; the node then keeps reading its
// equipment and says why on the console.
bool start(const config::Settings& settings, const netplan::Plan& plan);

// Whether the node can be reached: the station has an address, or an access point is up (its own address is 192.168.4.1).
// If, `after_seconds` after the start, the node has no address and no access point of its own, it opens `rescue_plan`'s access point (the set-up one) so
// that it can still be reached. Does nothing when the node already has an access point.
void arm_rescue(const netplan::Plan& rescue_plan, int after_seconds);

// What must not be cut: while `held` answers true the weak-signal watch does nothing (a firmware being written, an operation on equipment). Call it before or after start().
void set_roam_hold(bool (*held)());

bool has_ip();
bool reachable();
Status status();

// Tells the access point the station is leaving before a restart, instead of just vanishing off the air: some access points
// get stuck for a station that never sent a real disconnect, and then need restarting themselves. Does nothing on a node
// that never joined a network.
void disconnect_before_restart();

// One Wi-Fi network heard by a search.
struct ScanEntry {
  std::string ssid;
  int rssi = 0;
  int channel = 0;
  std::string security;   // open, wep, wpa, wpa2, wpa3, wpa2wpa3, enterprise
};
// Searches for Wi-Fi networks (up to 25, strongest first, one line per name). If the radio is running only as an access point it is briefly used as a
// station too (the clients of the access point may notice). False, with a code in `error`, when the radio is busy or the search fails.
bool scan(std::vector<ScanEntry>& out, std::string& error);

}  // namespace armor::network
