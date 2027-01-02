// ARMOR-NODE-SOLAR - the settings of a solar gateway node: what the web panel edits, what is stored in flash and what the firmware obeys.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// One document (JSON) holds everything that differs from node to node, so the same firmware image serves every node and nothing secret has to be
// compiled in. This file only reads, checks and writes that document; it touches no hardware, so all of it is tested on a computer. Passwords are never
// written back to the panel: a section sent without a password (or with an empty one) keeps the stored one, and "password_set" tells the panel that
// there is one.
//
// A node has ten serial ports: three hardware UARTs and seven emulated ones (armor::board), an eleventh place, independent of them, for an inverter on the native USB
// (port 11, no pins) and a twelfth for the RS-485 transceiver of the base board (port 12, emulated, pins fixed). A port can read an inverter of the Voltronic / MPP Solar
// family, a Pylontech battery through its console, or just show what arrives ("raw", to look at a protocol that is not decoded yet). A node may read only
// inverters, only batteries or a mix: each port is independent.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "board_s3.hpp"
#include "calibration.hpp"
#include "admin_sources.hpp"
#include "web_recovery.hpp"
#include "link_watch.hpp"
#include "gateway_rescue.hpp"
#include "command_sig.hpp"
#include "json.hpp"
#include "frame_capture.hpp"
#include "mqtt_tls.hpp"
#include "publish_pacer.hpp"
#include "net_text.hpp"
#include "store_check.hpp"
#include "node_id.hpp"
#include "stored_load.hpp"
#include "usb_guard.hpp"
#include "usb_hid_link.hpp"
#include "status_led.hpp"

namespace armor::config {

constexpr int kVersion = 1;
constexpr std::size_t kMaxPasswordText = 64;
// The ten serial ports, and the places of the settings: those ten and the eleventh, the inverter on the native USB (index kUsbSlot, port number 11), which is no serial port.
constexpr std::size_t kPortCount = static_cast<std::size_t>(board::kPortCount);
constexpr std::size_t kSlotCount = static_cast<std::size_t>(board::kSlotCount);
constexpr std::size_t kUsbSlot = static_cast<std::size_t>(board::kUsbSlot);
// The twelfth place, port 12: the RS-485 transceiver of the base board, emulated, on fixed pins (GPIO 9, 10 and 11), whatever the profile.
constexpr std::size_t kRs485Slot = static_cast<std::size_t>(board::kRs485Slot);
// The "mux" profile: a base board with 74HC4052 multiplexers in front of the UARTs, so that up to three hardware UARTs serve up to ten ports (4, 4 and 2 in the default wiring).
constexpr std::size_t kMuxGroups = 3;
constexpr std::size_t kMuxPorts = 10;

enum class WifiSecurity { kOpen, kWpa2, kWpa3, kWpa2Wpa3 };
// The panel over plain HTTP only, over HTTP and HTTPS (a certificate the node made for itself), or over HTTPS only (port 80 sends the browser to HTTPS).
enum class WebMode { kHttp, kBoth, kHttps };
enum class BleMode { kOff, kSetup, kAlways };
// Where the Bluetooth pairing PIN comes from: derived from the setup code on the label (the default) or a random one made for each pairing and shown only on the node's own console.
enum class BlePasskeyMode { kDerived, kRandomDisplay, kFixed };   // when the node listens to a phone over Bluetooth
// When the node listens on its USB serial line for an Improv Wi-Fi packet (ESP Web Tools): never, only while no Wi-Fi network is stored (the default), or always.
enum class ImprovMode { kOff, kSetup, kAlways };
// How the node reaches the network: over the Ethernet cable (only the s3-eth board has one) or as a Wi-Fi station.
enum class Uplink { kWifi, kEthernet };

// The address of the Ethernet port: DHCP, or a fixed address, mask, gateway and DNS.
struct IpSettings {
  bool dhcp = true;
  std::string address, netmask = "255.255.255.0", gateway, dns1, dns2;
};

struct AccessPoint {
  bool enabled = false;
  std::string ssid = "ARMOR-NODE-SOLAR";
  WifiSecurity security = WifiSecurity::kWpa2;
  std::string password;
  int channel = 0;  // 0: one of 1, 6 or 11 chosen from the node's MAC
  bool hidden = false;
  int max_clients = 8;
  int tx_power_dbm = 15;
  int bandwidth_mhz = 20;
  std::string country = "ES";  // two capital letters: sets which channels and how much power the radio may use
  // The Wi-Fi password of the set-up access point (the one a node without users opens). Empty, as it always was: the setup code of the label is the password. With a key of its own
  // (8 to 63 characters) the label's code no longer opens that Wi-Fi, and a node already installed keeps working: nothing changes until this is set.
  std::string setup_password;
};

struct Network { std::string ssid, password; bool enabled = true; };
constexpr std::size_t kMaxBackupNetworks = 3;

struct Station {
  bool enabled = false;
  std::string ssid, password;
  // Tried in order, after the network above, whenever the current one cannot be joined for a while (main/network.cpp); never while the
  // network above still works. The same Wi-Fi password rules apply to each.
  std::vector<Network> backup;
};

struct Broker { std::string uri, username, password; bool enabled = true; };
constexpr std::size_t kMaxBackupBrokers = 2;

// A saved backup network or broker that is switched off keeps its name and its secret but is never tried. How many are on, and the one at `position` among them (null past the last).
template <typename Entry>
std::size_t enabled_count(const std::vector<Entry>& list) {
  std::size_t count = 0;
  for (const Entry& entry : list) if (entry.enabled) ++count;
  return count;
}
template <typename Entry>
const Entry* enabled_at(const std::vector<Entry>& list, std::size_t position) {
  for (const Entry& entry : list) if (entry.enabled && position-- == 0) return &entry;
  return nullptr;
}

struct Mqtt {
  bool enabled = false;  // a node that was never configured has no broker yet
  std::string uri, username, password;
  // Off by default: plain MQTT, as always. On: mqtts:// with the broker's certificate checked against ca_pem ONLY (the installation's own authority, PEM, see mqtt_tls.hpp).
  bool tls = false;
  std::string ca_pem;
  int heartbeat_s = 10;  // the keep-alive of the connection is twice this
  // Tried in order, after the broker above, whenever it cannot be reached for a while (main/mqtt_link.cpp); never while it still works.
  std::vector<Broker> backup;
};

// What a port reads.
enum class Kind { kVoltronic, kPylontech, kAnt, kRaw, kModbus, kDaly, kJbd, kJk, kVedirect, kSeplos, kPace };   // the protocols of each: core/solar_protocols.hpp
struct KindInfo {
  Kind kind;
  const char* id;
  int default_baud;
  int default_poll_s;
  bool needs_tx;     // the node has to send a request; a "raw" port only listens
  bool publishes;    // it produces solar messages for the server
};
constexpr KindInfo kKinds[] = {
    {Kind::kVoltronic, "voltronic", 2400, 5, true, true},
    {Kind::kPylontech, "pylontech", 115200, 10, true, true},
    {Kind::kAnt, "ant", 19200, 5, true, true},
    {Kind::kRaw, "raw", 9600, 0, false, false},
    {Kind::kModbus, "modbus", 9600, 5, true, true},
    {Kind::kDaly, "daly", 9600, 10, true, true},
    {Kind::kJbd, "jbd", 9600, 10, true, true},
    {Kind::kJk, "jk", 115200, 10, true, true},
    {Kind::kVedirect, "vedirect", 19200, 3, false, true},
    {Kind::kSeplos, "seplos", 9600, 10, true, true},
    {Kind::kPace, "pace", 9600, 10, true, true},
};
inline bool kind_from_text(std::string_view text, Kind& out) {
  for (const KindInfo& info : kKinds) if (text == info.id) { out = info.kind; return true; }
  return false;
}
inline const KindInfo& info_of(Kind kind) {
  for (const KindInfo& info : kKinds) if (info.kind == kind) return info;
  return kKinds[0];
}

// The limits that mark a battery as faulty in the panel: the cells, the spread between the cells of one battery and its temperature. Each battery port has its own, set by the
// chemistry of its cells (chemistry_limits below); the node-wide ones are those of lithium iron phosphate, the chemistry of every Pylontech, and are what an older settings file had.
struct CellLimits {
  int low_alarm_mv = 2800, low_warn_mv = 3000;     // a cell below these
  int high_warn_mv = 3550, high_alarm_mv = 3650;   // a cell above these
  int delta_warn_mv = 50, delta_bad_mv = 100;      // highest less lowest cell of a battery, at or above these
  int temp_low_c = 0, temp_high_c = 50;            // a temperature at or below, at or above
  bool operator==(const CellLimits& o) const {
    return low_alarm_mv == o.low_alarm_mv && low_warn_mv == o.low_warn_mv && high_warn_mv == o.high_warn_mv && high_alarm_mv == o.high_alarm_mv && delta_warn_mv == o.delta_warn_mv &&
           delta_bad_mv == o.delta_bad_mv && temp_low_c == o.temp_low_c && temp_high_c == o.temp_high_c;
  }
};

// The chemistries of the cells a battery port can be set to: "lfp" (lithium iron phosphate, 3.2 V a cell, the default and every Pylontech), "lto" (lithium titanate, 2.3 V a cell)
// and "li-ion" (nickel manganese cobalt and the like, 3.6-3.7 V a cell). Their limits are the usual ones of the cell makers' data sheets; the owner can change every number per port.
struct ChemistryInfo {
  const char* id;
  int cell_nominal_mv;
  CellLimits limits = CellLimits{};
  int cells_12v, cells_24v, cells_48v;   // the cells in series of a pack of that nominal voltage
};
inline constexpr ChemistryInfo kChemistries[] = {
    {"lfp", 3200, CellLimits{2800, 3000, 3550, 3650, 50, 100, 0, 50}, 4, 8, 16},
    {"lto", 2300, CellLimits{1800, 2000, 2700, 2800, 50, 100, -30, 55}, 5, 10, 21},
    {"li-ion", 3650, CellLimits{3000, 3300, 4150, 4200, 50, 100, 0, 45}, 3, 7, 14},
};
inline const ChemistryInfo* chemistry_of(std::string_view id) {
  for (const ChemistryInfo& c : kChemistries) if (id == c.id) return &c;
  return nullptr;
}
// The limits a port of that chemistry starts with (those of lithium iron phosphate for a name that is not known).
inline CellLimits chemistry_limits(std::string_view id) {
  const ChemistryInfo* c = chemistry_of(id);
  return c != nullptr ? c->limits : kChemistries[0].limits;
}
constexpr int kNominalVolts[] = {0, 12, 24, 48};   // 0: not said
// The cells in series of a pack of `nominal_v` volts of that chemistry; 0 when the nominal voltage is not said.
inline int default_cells(std::string_view chemistry, int nominal_v) {
  const ChemistryInfo* c = chemistry_of(chemistry);
  if (c == nullptr) c = &kChemistries[0];
  return nominal_v == 12 ? c->cells_12v : nominal_v == 24 ? c->cells_24v : nominal_v == 48 ? c->cells_48v : 0;
}

// The addresses of the batteries a Pylontech RS485 port asks: "" is the master at address 2, as the node always asked; otherwise a list of numbers from 1 to 16 and ranges ("2-9",
// "1,3,16"), sixteen at most. False for anything else.
inline bool parse_addresses(std::string_view text, std::vector<int>& out, int lowest = 1) {
  out.clear();
  if (text.empty()) { out.push_back(2); return true; }
  std::size_t at = 0;
  const auto number = [&](int& n) {
    if (at >= text.size() || text[at] < '0' || text[at] > '9') return false;
    n = 0;
    while (at < text.size() && text[at] >= '0' && text[at] <= '9') { n = n * 10 + (text[at] - '0'); if (n > 99) return false; ++at; }
    return n >= lowest && n <= 16;
  };
  for (;;) {
    while (at < text.size() && text[at] == ' ') ++at;
    int first = 0, last = 0;
    if (!number(first)) { out.clear(); return false; }
    last = first;
    if (at < text.size() && text[at] == '-') { ++at; if (!number(last) || last < first) { out.clear(); return false; } }
    for (int a = first; a <= last; ++a) {
      for (const int seen : out) if (seen == a) { out.clear(); return false; }
      out.push_back(a);
    }
    if (out.size() > 16) { out.clear(); return false; }
    while (at < text.size() && text[at] == ' ') ++at;
    if (at == text.size()) return true;
    if (text[at] != ',') { out.clear(); return false; }
    ++at;
  }
}

// A Pylontech port set to a variant that talks frames over RS485 (each module, "rs485", the system as a whole, "rs485-system", or a battery in its Growatt BMS mode, "growatt-bms") and
// not to the console.
inline bool pylontech_on_rs485(std::string_view dialect) { return dialect == "rs485" || dialect == "rs485-system" || dialect == "growatt-bms"; }

struct PortConfig {
  bool enabled = false;
  std::string kind = "voltronic";
  std::string name;   // the device name in the topic (armor/solar/<node>/<name>/state); for a raw port only a label
  int baud = 0;       // 0: the kind's own speed
  int rx = -1;        // the GPIO that receives the equipment's TX line
  int tx = -1;        // the GPIO that sends to the equipment's RX line (not needed by a raw port)
  int de = -1;        // an RS485 transceiver's driver-enable (and receiver-enable) pin, high while sending; -1: RS232 or none
  int poll_s = 0;     // seconds between two readings; 0: the kind's own
  int modules = 0;    // Pylontech: how many modules to ask cell by cell (0: all that answer, up to 16)
  std::string dialect = "auto";   // inverter: "auto" (looks for it), "pi30", "pi00" (no CRC, also PI16), "revo", "pi17", "pi18", "pi41" or "pi34"; modbus: "smg2", "srne-hybrid", "srne-mppt"; vedirect: "monitor", "mppt"
  bool invert = false;            // the signals of the line arrive upside down (a device with TTL levels wired through a MAX3232 does): the UART flips them
  int cells_per_cycle = 0;        // Pylontech: the cells of this many modules per cycle, in rotation (0: every module every cycle); the others keep their last cells
  bool pv2 = false;               // inverter (standard dialect): also ask the second PV input (QPIGS2)
  int parallel = 0;               // inverter (standard dialect): also ask this many units of a parallel system (QPGS0 to QPGS<n-1>); 0: none
  // Inverter: correction of the readings against an external meter, applied once on the node (core/calibration.hpp). 1.0 changes nothing; 0.5 to 2.0, two decimals.
  double current_factor = 1.0;    // multiplies the battery and PV currents
  double power_factor = 1.0;      // multiplies the output and PV power
  int grid_idle_w = 30;           // inverter: a grid power within this many watts either way is told as idle, not as taking or feeding (grid_direction of the message); 0 to 1000
  int absent_after_min = 30;      // Pylontech: a module that was there and does not answer for this many minutes is counted out of the stack and told as absent (0: never by itself); the owner can also forget it by hand
  // A battery: the chemistry of its cells, the nominal voltage of the pack (0: not said; 12, 24 or 48) and its cells in series (0: those of that chemistry and voltage), and the limits
  // that mark it as faulty in the panel and raise the node's alerts for it. Lithium iron phosphate unless the owner says otherwise, so a port set before keeps what it had.
  std::string chemistry = "lfp";
  int nominal_v = 0;
  int cells = 0;
  CellLimits limits = CellLimits{};
  // Pylontech over RS485: the addresses asked ("" = the master at 2, see parse_addresses) and what the battery answers: "pylontech" (0x42, 0x92 and the further readings) or
  // "dyness" (a Dyness B4850 or a Turbo Energy, which only know 0x42 and 0x47: nothing else is asked, so nothing else is missed).
  std::string addresses = "";
  std::string rs485_profile = "pylontech";
  // A battery whose electronics do not say who made them or what they are: what the owner writes here goes into the message instead (the maker marked as "configured").
  std::string maker = "";
  std::string model = "";
  // Pylontech console: an older console (US2000B, US2000 Plus) that starts at 1200 baud and has to be woken to 115200 first. Off: no unit of the owner has been seen to need it.
  bool wake_1200 = false;
  // Keep, as it came and for the copy the owner can export, what the equipment answers about its model: the answer to `pwrsys` of a Pylontech stack, and the register map and the main
  // block of an SMG II. Read only (nothing more is asked than without it). Off: the answers are read as before and not kept.
  bool keep_replies = false;
};

// A battery that talks only CAN, read through the chip's CAN controller and an external transceiver (core/can_battery.hpp). OFF unless the owner turns it on. The pins are the suggested
// wiring of a TJA1057 (or the like) on the ESP32-S3-WIFI board; `silent` is the transceiver's S pin (-1: not wired).
struct CanBus {
  bool enabled = false;
  std::string name = "battery-can";   // the device name in the topic
  int tx = 12, rx = 13, silent = 14;
  int bitrate = 500000;
  bool listen_only = true;            // the node does not even acknowledge a frame. With only the node and the battery on the bus it has to be off, or the battery repeats itself unheard
  bool keepalive = false;             // send 0x305 once a second (some batteries wait for it): the only frame the node can send; not possible while listening only
  bool transmit = false;              // the master switch of everything the node sends on this bus (core/can_transmit.hpp): off, nothing leaves, not even the keepalive. Not possible while listening only
  int transmit_min_ms = 1000;         // the owner's minimum between two frames of one kind, 1000 to 60000 (a frame kind never goes out sooner than its own minimum either)
  int poll_s = 10;                    // seconds between two readings published
  int led = 0;                        // the port LED (1 to 10) that shows this battery: a pulse for a reading, a blink when it falls silent or has an alert; 0: none
  // The maker and model of the battery, as the panel's CAN profile names them: what the owner chose, kept here so that the panel shows it again and the message carries it when the battery
  // does not say it itself on the bus (a maker the battery sends in 0x35E is never replaced). The same limits as the maker and the model of a port.
  std::string maker = "";
  std::string model = "";
};
constexpr int kCanBitrates[] = {125000, 250000, 500000, 1000000};

// One group of the mux profile: a hardware UART (TX, RX) in front of which a 74HC4052 chooses the port with two select pins.
struct MuxGroup {
  int tx = -1, rx = -1;
  int s0 = -1;
  int s1 = -1;          // -1: tied to ground on the board (at most two ports in the group)
  int channels = 2;     // how many ports the group serves (1 to 4)
};
// The 74HC595 that lights the LEDs of ports 1 to 8: the pin of its serial data, of its shift clock and of its latch. All -1: no LEDs. The LEDs of ports 9 and 10 (the inverters)
// hang straight on a GPIO each (`led9`, `led10`; -1: not fitted), so no second register is needed for two LEDs.
struct LedPins {
  int data = -1, clock = -1, latch = -1;
  int led9 = -1, led10 = -1;
  bool any() const { return data >= 0 || clock >= 0 || latch >= 0; }
};

// What time the node believes it is: a time server on the Internet (or the browser's clock when that is off) and the zone the local time is
// shown in. The zone is a POSIX TZ rule, so summer time changes by itself ("CET-1CEST,M3.5.0,M10.5.0/3" is Spain); "UTC0" is no offset.
struct Clock {
  bool ntp_enabled = true;
  std::string ntp = "pool.ntp.org";
  std::string zone = "UTC0";
};

// Writing to the batteries (core/battery_ops.hpp). OFF unless the owner turns it on; the battery's service password is a secret like the others: stored here,
// never written to the panel (which only learns that there is one), never in a log or an answer.
struct BatteryWrite {
  bool enabled = false;
  std::string service_password;
  // The key of this node for the orders of the server (the `command_key` of GET /api/v1/admin/nodes/{id}/token): 64 lowercase hexadecimal digits, a secret like the password, never shown again.
  // With `require_sig` on (the default) a battery order is read only when the server signed it with this key; with the writes on and no valid key none is read. A signed order is checked even with it off.
  std::string command_key;
  bool require_sig = true;
  std::string expert_mode = "strict";   // the expert console: "strict" (default; the plain readings only) or "off" (anything but what must never be sent, each line accepted as a risk)
};

// Reading the history a Pylontech battery keeps itself (core/battery_history.hpp), only when the server asks for it: whether the node answers such a request, the most points one request
// may read, the most seconds it may last and how long the battery may stay silent before it ends. It only reads (one command of the console's list of readings and the keys of its pager).
struct HistorySettings {
  bool enabled = true;
  int max_points = 96;     // 1 to 512
  int timeout_s = 120;     // 10 to 600
  int quiet_s = 10;        // 2 to 60
};

// The summary of the whole system (core/solar_system.hpp) and the alerts the node raises on its own. Everything is OFF until the owner turns it on: the message needs the broker to
// let the node write armor/solar/<node>/system (mqtt_identity.sh of ARMOR-DEVOPS gives that line to the nodes it makes from now on; an older node needs `upgrade-node`), and an alert is a
// decision about the owner's battery, so it is never taken for them. The limits are the owner's, in the configuration file; the numbers here are only where a panel starts.
struct SummarySettings {
  bool publish = false;                 // send the summary message
  bool alerts = false;                  // raise alerts (in the message and on the LEDs of the ports)
  int every_s = 10;                     // seconds between two summaries
  int soc_low_percent = 20;             // soc_low: the state of charge is at or below this
  int cell_over_mv = 3650;              // cell_over_voltage: the highest cell is at or above this, in millivolts
  int temperature_high_c = 50;          // temperature_high: the hottest module is at or above this
  int temperature_low_c = 0;            // temperature_low: the coldest module is at or below this
};

// An inverter on the chip's native USB, as host (core/usb_hid_link.hpp; the s3-wifi board only). OFF unless the owner turns it on: while it is on, that socket is no longer the console or a way to flash.
// The inverter is port 11 (settings.ports[kUsbSlot]): a place of its own that takes no serial port, no pins and no LED; its name, dialect, reading interval and (for a serial converter inside the
// inverter) speed are those of any inverter port, and it is on exactly when `enabled` is. `vid` and `pid`: four hexadecimal digits, empty takes any HID device.
// Older settings named one of the ten serial ports here ("port", 1 to 10); that is still read (see read_settings) and its settings move to port 11, but it is never written.
struct UsbHost {
  bool enabled = false;
  std::string vid, pid;
  // When something is on the socket and cannot be enumerated (core/usb_guard.hpp): hide the error lines of the USB host and space its retries.
  usbguard::Limits errors;
};
// Whether port `index` (0 to 10) is the one read through the USB: only the eleventh, and only while it is on.
inline bool on_usb(const UsbHost& usb, std::size_t index) { return usb.enabled && index == kUsbSlot; }

// The RGB LED of the board as a status light (core/status_led.hpp): green all well, yellow or orange a port does not read, red blinking an alert, amber blinking no network. OFF unless the owner turns it on.
// `pin` is the data pin of the WS2812: GPIO 48 on the s3-wifi board (its on-board LED); the s3-eth board has none (-1) and an owner who fits one names its pin. `brightness` is a percent.
struct StatusLed {
  bool enabled = false;
  std::string purpose = "status";   // what it shows: "status", "alerts", "network" or "ports" (core/status_led.hpp)
  int pin = board::kHasEthernet ? -1 : 48;
  int brightness = 10;
};

// The figures of the battery service mode (core/service_session.hpp).
struct ServiceSettings {
  int max_voltage_delta_mv = 500;   // a battery that comes back with more difference than this to its group is told (it only warns)
  int cable_check_after_s = 120;    // the group is given this long to answer again before the cable is asked about
  int default_minutes = 60;         // the time of a session whose order names none
  int max_minutes = 10080;          // a session this old is a long one
};

struct Settings {
  // The question to the server's store of firmware packages ("firmware_store": the switch, off by default, the address of the server and the node's token; see core/store_check.hpp).
  store_check::Setup firmware_store;
  std::string node_id;
  std::string node_name;
  Uplink uplink = board::kHasEthernet ? Uplink::kEthernet : Uplink::kWifi;   // the board's own way in until the panel says otherwise
  IpSettings ip;
  std::string hostname;  // empty: "armor-" + the node id
  AccessPoint ap;
  Station sta;
  Mqtt mqtt;
  Clock time;
  std::array<PortConfig, kSlotCount> ports;   // the ten serial ports, then the inverter on the USB (ports[kUsbSlot]: `enabled` follows usb.enabled)
  std::string profile = "direct";     // "direct": every port has its own pins; "mux": the eight ports of the base board with multiplexers
  std::array<MuxGroup, kMuxGroups> mux;
  LedPins leds;
  WebMode web = WebMode::kBoth;
  std::string admin_sources;   // the networks that may use the panel; empty = the private ranges of a house (see admin_sources.hpp)
  BlePasskeyMode ble_passkey = BlePasskeyMode::kDerived;   // "derived" (default), "random_display" or "fixed"
  std::string ble_passkey_pin;   // the six digits of the mode "fixed" (a secret like the passwords); empty or not six digits: the PIN derived from the setup code
  BleMode ble = BleMode::kSetup;   // "setup": only while the node has no user; "always"; "off": the Bluetooth stack is not even started
  // Improv Wi-Fi over the USB cable: "setup" (only while the node has no Wi-Fi network stored), "always" or "off". See core/improv.hpp (should_listen).
  ImprovMode improv = ImprovMode::kSetup;
  // The waits before a retry. The defaults are the waits the firmware has always used (1 s growing to 30 s for the Wi-Fi, to 60 s for the broker, 20 % scatter).
  int retry_wifi_first_ms = 1000, retry_wifi_max_ms = 30000, retry_mqtt_first_ms = 1000, retry_mqtt_max_ms = 60000, retry_scatter_percent = 20;
  // How the readings of the ports go to the broker ("publish"): one at a time, only the newest of each device, with a rest after a big message. See core/publish_pacer.hpp.
  pacer::Settings publish;
  // The weak-signal watch of the Wi-Fi station ("wifi_watch"): off by default. See core/link_watch.hpp.
  linkwatch::SignalSettings wifi_watch;
  std::string language = "en";
  // A periodic, unconditional restart (disconnect_before_restart() then esp_restart()), independent of any fault: 0 means never. One of
  // {0, 1, 2, 3, 4, 6, 12, 24, 48} hours (auto_restart_hours_is_valid()).
  int auto_restart_hours = 0;
  // Wrong passwords the whole node lets through in a minute, from all addresses and names together (auth::LoginThrottle). 30 is how the node has always behaved; 0 turns this limit off (the limit of
  // each address and each person stays); at most 120.
  int login_limit_per_minute = 30;
  // Restart the node when its own panel has not answered it for `web_recovery_after_s` seconds (core/web_recovery.hpp). Off, as the node always was.
  bool web_recovery = false;
  int web_recovery_after_s = webrecovery::kDefaultAfterS;
  // With a fixed address and no answer from the gateway for `gateway_rescue_after_s` seconds, open the rescue Wi-Fi network (the set-up one, with its password) so that the address can be
  // corrected, and close it when the gateway answers again (core/gateway_rescue.hpp). On: the other way back was the BOOT button, which erases everything.
  bool gateway_rescue = true;
  int gateway_rescue_after_s = gatewayrescue::kDefaultAfterS;
  // Keep the secrets this node stores (the passwords of its networks and users, tokens, keys, PINs) sealed in its flash (core/secret_seal.hpp). On for a node set up from now on; a node whose stored
  // settings say off stays off. It needs no eFuse and does not encrypt the flash, so it does not protect against someone who reads the whole chip; the panel says so.
  bool seal_secrets = true;
  // What an upload of a firmware image does about the board the image was built for (image_board.hpp). Both boards run the same project, so an image for the other one is
  // accepted by the project name alone; on the Ethernet board it would leave the node off the cable for good. On by default: an image that names another board is refused. The second one
  // also refuses an image that carries no mark at all (an old image); turn it off to go back to a version that predates the marks.
  bool ota_check_board = true;
  bool ota_require_board_mark = true;
  // A firmware uploaded by hand in the panel must come with the signature of its manifest (project, board, version and hash, made with the key of the releases) in the header X-Armor-Signature, and the
  // node checks it with fw_trust::manifest_signature_ok before it boots the image, as it does with an update from GitHub. On by default; a node whose stored settings say off stays off.
  bool ota_require_sig = true;
  // The orders of the server to the node itself (armor/control/...) are read only when signed with battery.command_key (on by default; it applies once the node has a key: without one
  // there is nothing to check a signature with, and the orders are taken as the broker delivers them).
  bool control_require_sig = true;
  bool remote_port_settings = false;   // security.remote_port_settings: the server may change the chemistry and cell limits of a battery port (core/port_settings.hpp)
  // security.remote_service: the server may open and close battery service sessions on this node (core/service_node.hpp). The "service" object holds their figures.
  bool remote_service = false;
  ServiceSettings service;
  // A firmware upload, a change or copy of the firmware slot, the download of the settings and a change that loosens a protection need HTTPS and the password again (core/sensitive_lock.hpp).
  bool sensitive_lock = true;
  // No longer used, and kept so that stored settings and what reads them stay as they are: an image that is refused, or whose writing was cut, is now always made unable to start
  // (core/slot_trust.hpp).
  bool ota_invalidate_rejected = false;
  // The capture of the exchanges with the inverters and batteries for the bench (core/frame_capture.hpp): off, and 48 entries when it is turned on. It applies at once.
  bool capture_enabled = false;
  int capture_frames = framecap::kDefaultFrames;
  BatteryWrite battery;
  HistorySettings battery_history;
  SummarySettings summary;
  CellLimits cell_limits;
  UsbHost usb;
  CanBus can;
  StatusLed status_led;
};

// The limits of the node's own alerts for the battery of port `index`: a lithium iron phosphate port keeps the node-wide ones of `summary`, as the node always did; a port of another
// chemistry uses its own limits (its highest cell, its coldest and its hottest temperature), so a lithium titanate or a 14S lithium-ion pack does not raise false alerts.
struct AlertLimits { int cell_over_mv = 3650, temperature_high_c = 50, temperature_low_c = 0, cell_under_mv = 2800; };
inline AlertLimits alert_limits(const Settings& s, std::size_t index) {
  AlertLimits a{s.summary.cell_over_mv, s.summary.temperature_high_c, s.summary.temperature_low_c, s.cell_limits.low_alarm_mv};
  if (index < s.ports.size()) a.cell_under_mv = s.ports[index].limits.low_alarm_mv;
  if (index >= s.ports.size() || s.ports[index].chemistry == "lfp") return a;
  const CellLimits& l = s.ports[index].limits;
  return AlertLimits{l.high_alarm_mv, l.temp_high_c, l.temp_low_c, l.low_alarm_mv};
}

struct Problem {
  std::string path;  // "ports.2.baud"
  std::string code;  // "required", "too_long", "range", "invalid", "conflict", "reserved" ...
};
using Problems = std::vector<Problem>;

inline const char* to_text(WifiSecurity v) {
  switch (v) { case WifiSecurity::kOpen: return "open"; case WifiSecurity::kWpa2: return "wpa2"; case WifiSecurity::kWpa3: return "wpa3"; case WifiSecurity::kWpa2Wpa3: return "wpa2wpa3"; }
  return "wpa2";
}
inline const char* to_text(Uplink v) { return v == Uplink::kEthernet ? "ethernet" : "wifi"; }
inline const char* to_text(ImprovMode v) { return v == ImprovMode::kAlways ? "always" : v == ImprovMode::kOff ? "off" : "setup"; }
inline const char* to_text(BlePasskeyMode v) { return v == BlePasskeyMode::kRandomDisplay ? "random_display" : v == BlePasskeyMode::kFixed ? "fixed" : "derived"; }
inline const char* to_text(BleMode v) { return v == BleMode::kAlways ? "always" : v == BleMode::kOff ? "off" : "setup"; }
inline const char* to_text(WebMode v) { return v == WebMode::kHttps ? "https" : v == WebMode::kHttp ? "http" : "both"; }

// Whether a port is an emulated UART, from its index (0 to 9, and 11 for the RS-485 transceiver of the base board); the hardware ones come first. The USB inverter (index 10) is no serial port at all.
constexpr bool is_soft_port(std::size_t index) { return (index >= static_cast<std::size_t>(board::kHardwarePorts) && index < kPortCount) || index == kRs485Slot; }
// Whether port `index` runs as an emulated UART under that profile: in the mux profile the ten ports are served by hardware UARTs, but the RS-485 port of the board is emulated in either.
constexpr bool runs_soft(bool mux, std::size_t index) { return is_soft_port(index) && (!mux || index == kRs485Slot); }
// The port the pins of which are the board's, fixed: the RS-485 transceiver. Its pins are not read from a document and not offered to the panel.
constexpr bool has_fixed_pins(std::size_t index) { return index == kRs485Slot; }

// The speeds a port may use: a hardware UART any common one; an emulated one only the slow ones (it is timed by software: 19200 is the limit).
inline const std::vector<int>& allowed_bauds(bool soft) {
  static const std::vector<int> hardware{1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800};
  static const std::vector<int> emulated{1200, 2400, 4800, 9600, 19200};
  return soft ? emulated : hardware;
}
inline bool profile_is_mux(const std::string& profile) { return profile == "mux"; }

// Where port `index` (0 to 9) sits in the mux profile: its group and its channel there. False when the groups have no such port.
struct MuxSlot { std::size_t group = 0, channel = 0; };
inline bool mux_slot_of(const std::array<MuxGroup, kMuxGroups>& groups, std::size_t index, MuxSlot& out) {
  std::size_t first = 0;
  for (std::size_t g = 0; g < kMuxGroups; ++g) {
    const std::size_t size = groups[g].channels >= 1 && groups[g].channels <= 4 ? static_cast<std::size_t>(groups[g].channels) : 0;
    if (index < first + size) { out.group = g; out.channel = index - first; return true; }
    first += size;
  }
  return false;
}
// How many ports the groups serve in all.
inline std::size_t mux_port_count(const std::array<MuxGroup, kMuxGroups>& groups) {
  std::size_t n = 0;
  for (const MuxGroup& g : groups) n += g.channels >= 1 && g.channels <= 4 ? static_cast<std::size_t>(g.channels) : 0;
  return n;
}

// The variants of the protocol a kind of equipment can be set to; "auto" is the kind's usual one. The kinds with a single protocol ignore the setting.
inline bool valid_dialect(Kind kind, const std::string& dialect) {
  const auto among = [&dialect](std::initializer_list<const char*> names) {
    for (const char* name : names) if (dialect == name) return true;
    return false;
  };
  if (kind == Kind::kVoltronic) return among({"auto", "pi30", "pi00", "revo", "pi17", "pi18", "pi41", "pi34"});
  if (kind == Kind::kModbus) return among({"auto", "smg2", "srne-hybrid", "srne-mppt", "srne-mppt-table", "growatt"});
  if (kind == Kind::kVedirect) return among({"auto", "monitor", "mppt", "inverter", "monitor-hex"});
  return true;
}

inline int effective_baud(const PortConfig& port) {
  Kind kind;
  if (port.baud != 0 || !kind_from_text(port.kind, kind)) return port.baud;
  if (kind == Kind::kPylontech && port.dialect == "growatt-bms") return 9600;   // the Growatt BMS protocol is 9600 8N1, not the 115200 of the console
  return kind == Kind::kSeplos && port.dialect == "v3" ? 19200 : info_of(kind).default_baud;   // Seplos V3 (Modbus) is faster than 2.0
}
inline int effective_poll_s(const PortConfig& port) {
  Kind kind;
  return port.poll_s != 0 || !kind_from_text(port.kind, kind) ? port.poll_s : info_of(kind).default_poll_s;
}

// ---- the defaults of a node that has never been configured ---------------------------------------------------------------------

// A port as a node that was never configured has it: off, with the pins and the name of its place. The USB inverter (index kUsbSlot) has no pins, is called "inverter-usb" and reads at 9600.
inline PortConfig default_port(std::size_t index) {
  PortConfig port;
  if (index < kPortCount) {
    port.rx = board::kDefaultPins[index].rx;
    port.tx = board::kDefaultPins[index].tx;
    port.de = board::kDefaultPins[index].de;
    port.name = "port" + std::to_string(index + 1);
  } else if (index == kRs485Slot) {
    port.rx = board::kRs485Rx;   // the pins of the board's SP3485, always these
    port.tx = board::kRs485Tx;
    port.de = board::kRs485De;
    port.name = "rs485";         // the speed stays the kind's own (0), as on every port; the line is emulated, so 19200 is its limit
  } else {
    port.name = "inverter-usb";
    port.baud = 9600;   // only for a serial converter inside the inverter (most Voltronic inverters talk at 9600); a HID inverter ignores it
  }
  return port;
}

// `mac_tail` is the last three bytes of the node's MAC as six lowercase hexadecimal digits: it makes the first identity unique.
inline Settings default_settings(std::string_view mac_tail) {
  Settings s;
  s.node_id = "solar-" + std::string(mac_tail);
  s.node_name = s.node_id;
  for (std::size_t i = 0; i < kPortCount; ++i) s.ports[i] = default_port(i);
  s.ports[kUsbSlot] = default_port(kUsbSlot);
  s.ports[kRs485Slot] = default_port(kRs485Slot);
  // The wiring of the base board (ESP32-S3-WROOM-1 N16R8 or the Waveshare ESP32-S3-ETH; none of these is a reserved pin on either): three UARTs and their multiplexers, and the LEDs' shift register.
  s.mux[0] = {15, 16, 17, 18, 4};
  s.mux[1] = {1, 2, 38, 46, 4};
  s.mux[2] = {40, 41, 42, -1, 2};
  s.leds = {21, 39, 47, 3, 45};   // LED 9 on GPIO 3, LED 10 on GPIO 45 (as the base board is wired): both on the header of both boards (GPIO 8 is the ETH board's camera connector)
  return s;
}

// Whether the RS-485 port of the board (port 12) is as a node that never used it has it: off and with nothing set in it.
inline bool rs485_port_untouched(const PortConfig& p) {
  const PortConfig d = default_port(kRs485Slot);
  return !p.enabled && p.kind == d.kind && p.name == d.name && p.baud == d.baud && p.rx == d.rx && p.tx == d.tx && p.de == d.de && p.poll_s == d.poll_s && p.modules == d.modules &&
         p.dialect == d.dialect && p.invert == d.invert && p.cells_per_cycle == d.cells_per_cycle && p.pv2 == d.pv2 && p.parallel == d.parallel && p.current_factor == d.current_factor &&
         p.power_factor == d.power_factor && p.grid_idle_w == d.grid_idle_w && p.absent_after_min == d.absent_after_min && p.chemistry == d.chemistry && p.nominal_v == d.nominal_v &&
         p.cells == d.cells && p.limits == d.limits && p.addresses == d.addresses && p.rs485_profile == d.rs485_profile && p.maker == d.maker && p.model == d.model && p.wake_1200 == d.wake_1200 && p.keep_replies == d.keep_replies;
}

inline int effective_channel(const AccessPoint& ap, unsigned mac_sum) {
  if (ap.channel >= 1 && ap.channel <= 13) return ap.channel;
  constexpr int kNonOverlapping[3] = {1, 6, 11};
  return kNonOverlapping[mac_sum % 3];
}

// ---- reading -------------------------------------------------------------------------------------------------------------------

namespace detail {
template <typename E>
bool read_choice(const json::Value& parent, const char* name, std::initializer_list<std::pair<const char*, E>> options, E& target) {
  const json::Value* member = parent.get(name);
  if (member == nullptr) return true;
  if (!member->is_string()) return false;
  for (const auto& option : options) if (member->text == option.first) { target = option.second; return true; }
  return false;
}

inline void bad(Problems& problems, std::string path, const char* code) { problems.push_back({std::move(path), code}); }

// The host of a broker address ("mqtt://host:1883/path" -> "host"), lower case: what a stored password is tied to.
inline std::string broker_host(const std::string& uri) {
  const std::size_t scheme = uri.find("://");
  std::string rest = scheme == std::string::npos ? uri : uri.substr(scheme + 3);
  const std::size_t end = rest.find_first_of(":/");
  if (end != std::string::npos) rest.resize(end);
  for (char& c : rest) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return rest;
}

inline void read_text(const json::Value& parent, const char* name, std::string& target, std::size_t longest, const std::string& path, Problems& problems) {
  const json::Value* member = parent.get(name);
  if (member == nullptr) return;
  if (!member->is_string()) { bad(problems, path, "invalid"); return; }
  if (member->text.size() > longest) { bad(problems, path, "too_long"); return; }
  target = member->text;
}

// A secret: absent or empty keeps the stored one; "<name>_clear": true erases it.
inline void read_secret(const json::Value& parent, const char* name, std::string& target, const std::string& path, Problems& problems) {
  if (parent.bool_or(std::string(name) + "_clear", false)) { target.clear(); return; }
  const json::Value* member = parent.get(name);
  if (member == nullptr) return;
  if (!member->is_string()) { bad(problems, path, "invalid"); return; }
  if (member->text.empty()) return;
  if (member->text.size() > kMaxPasswordText) { bad(problems, path, "too_long"); return; }
  target = member->text;
}

inline void read_bool(const json::Value& parent, const char* name, bool& target, const std::string& path, Problems& problems) {
  const json::Value* member = parent.get(name);
  if (member == nullptr) return;
  if (!member->is_bool()) { bad(problems, path, "invalid"); return; }
  target = member->boolean;
}

inline void read_int(const json::Value& parent, const char* name, int& target, long long lowest, long long highest, const std::string& path, Problems& problems) {
  const json::Value* member = parent.get(name);
  if (member == nullptr) return;
  if (!member->is_number()) { bad(problems, path, "invalid"); return; }
  const long long value = parent.integer_or(name, lowest - 1, lowest, highest);
  if (value < lowest || value > highest) { bad(problems, path, "range"); return; }
  target = static_cast<int>(value);
}
// A calibration factor: absent keeps the stored one (an older document has none), a number outside 0.5 to 2.0 is refused, the rest is kept with two decimals.
inline void read_factor(const json::Value& parent, const char* name, double& target, const std::string& path, Problems& problems) {
  const json::Value* member = parent.get(name);
  if (member == nullptr) return;
  if (!member->is_number()) { bad(problems, path, "invalid"); return; }
  if (!solar::calibration::valid_factor(member->number)) { bad(problems, path, "range"); return; }
  target = solar::calibration::rounded(member->number);
}
// The limits of a battery, node-wide ("cell_limits.") or of one port ("ports.N.cell_limits."). A cell from 1.5 V (lithium titanate) to 4.5 V.
inline void read_limits(const json::Value& limits, CellLimits& l, const std::string& base, Problems& problems) {
  read_int(limits, "low_alarm_mv", l.low_alarm_mv, 1500, 4500, base + "low_alarm_mv", problems);
  read_int(limits, "low_warn_mv", l.low_warn_mv, 1500, 4500, base + "low_warn_mv", problems);
  read_int(limits, "high_warn_mv", l.high_warn_mv, 1500, 4500, base + "high_warn_mv", problems);
  read_int(limits, "high_alarm_mv", l.high_alarm_mv, 1500, 4500, base + "high_alarm_mv", problems);
  read_int(limits, "delta_warn_mv", l.delta_warn_mv, 5, 1000, base + "delta_warn_mv", problems);
  read_int(limits, "delta_bad_mv", l.delta_bad_mv, 5, 1000, base + "delta_bad_mv", problems);
  read_int(limits, "temp_low_c", l.temp_low_c, -40, 60, base + "temp_low_c", problems);
  read_int(limits, "temp_high_c", l.temp_high_c, 0, 120, base + "temp_high_c", problems);
}
// The order the limits of a battery must keep.
inline void check_limits(const CellLimits& l, const std::string& base, Problems& problems) {
  if (l.low_alarm_mv > l.low_warn_mv) bad(problems, base + "low_alarm_mv", "range");
  if (l.low_warn_mv >= l.high_warn_mv) bad(problems, base + "low_warn_mv", "range");
  if (l.high_warn_mv > l.high_alarm_mv) bad(problems, base + "high_warn_mv", "range");
  if (l.delta_warn_mv > l.delta_bad_mv) bad(problems, base + "delta_warn_mv", "range");
  if (l.temp_low_c >= l.temp_high_c) bad(problems, base + "temp_low_c", "range");
}
inline void write_limits(json::Writer& w, const CellLimits& l) {
  w.begin_object().field("low_alarm_mv", l.low_alarm_mv).field("low_warn_mv", l.low_warn_mv).field("high_warn_mv", l.high_warn_mv).field("high_alarm_mv", l.high_alarm_mv)
      .field("delta_warn_mv", l.delta_warn_mv).field("delta_bad_mv", l.delta_bad_mv).field("temp_low_c", l.temp_low_c).field("temp_high_c", l.temp_high_c).end_object();
}
}  // namespace detail

// Applies the members present in `document` on top of `settings`; whatever the document omits stays as it was. The result is checked
// with validate(): read_settings() only reports a member of the wrong type or size.
inline void read_settings(const json::Value& document, Settings& s, Problems& problems) {
  using namespace detail;
  if (!document.is_object()) { bad(problems, "", "invalid"); return; }
  store_check::read_setup(document, s.firmware_store, [&](const std::string& path, const char* code) { bad(problems, path, code); });
  std::array<bool, kSlotCount> port_limits_given{};   // the ports of the document that carry limits of their own (see "cell_limits" below)
  if (const json::Value* node = document.get("node"); node != nullptr && node->is_object()) {
    read_text(*node, "id", s.node_id, kMaxNodeIdLength, "node.id", problems);
    read_text(*node, "name", s.node_name, 48, "node.name", problems);
    read_text(*node, "hostname", s.hostname, 32, "node.hostname", problems);
  }
  if (document.get("uplink") != nullptr && !read_choice<Uplink>(document, "uplink", {{"wifi", Uplink::kWifi}, {"ethernet", Uplink::kEthernet}}, s.uplink)) bad(problems, "uplink", "invalid");
  if (const json::Value* ip = document.get("ip"); ip != nullptr && ip->is_object()) {
    read_bool(*ip, "dhcp", s.ip.dhcp, "ip.dhcp", problems);
    read_text(*ip, "address", s.ip.address, 15, "ip.address", problems);
    read_text(*ip, "netmask", s.ip.netmask, 15, "ip.netmask", problems);
    read_text(*ip, "gateway", s.ip.gateway, 15, "ip.gateway", problems);
    read_text(*ip, "dns1", s.ip.dns1, 15, "ip.dns1", problems);
    read_text(*ip, "dns2", s.ip.dns2, 15, "ip.dns2", problems);
  }
  if (const json::Value* ap = document.get("ap"); ap != nullptr && ap->is_object()) {
    read_bool(*ap, "enabled", s.ap.enabled, "ap.enabled", problems);
    read_text(*ap, "ssid", s.ap.ssid, 32, "ap.ssid", problems);
    if (!read_choice<WifiSecurity>(*ap, "security", {{"open", WifiSecurity::kOpen}, {"wpa2", WifiSecurity::kWpa2}, {"wpa3", WifiSecurity::kWpa3}, {"wpa2wpa3", WifiSecurity::kWpa2Wpa3}}, s.ap.security)) bad(problems, "ap.security", "invalid");
    read_secret(*ap, "password", s.ap.password, "ap.password", problems);
    read_secret(*ap, "setup_password", s.ap.setup_password, "ap.setup_password", problems);
    read_int(*ap, "channel", s.ap.channel, 0, 13, "ap.channel", problems);
    read_bool(*ap, "hidden", s.ap.hidden, "ap.hidden", problems);
    read_int(*ap, "max_clients", s.ap.max_clients, 1, 10, "ap.max_clients", problems);
    read_int(*ap, "tx_power_dbm", s.ap.tx_power_dbm, 2, 20, "ap.tx_power_dbm", problems);
    {   // 20 or 40 MHz only: anything between would be run as 20 by the radio, so it is refused rather than accepted and ignored
      int bandwidth = s.ap.bandwidth_mhz;
      read_int(*ap, "bandwidth_mhz", bandwidth, 20, 40, "ap.bandwidth_mhz", problems);
      if (bandwidth == 20 || bandwidth == 40) s.ap.bandwidth_mhz = bandwidth;
      else if (bandwidth != s.ap.bandwidth_mhz) bad(problems, "ap.bandwidth_mhz", "range");
    }
    read_text(*ap, "country", s.ap.country, 2, "ap.country", problems);
  }
  if (const json::Value* sta = document.get("sta"); sta != nullptr && sta->is_object()) {
    read_bool(*sta, "enabled", s.sta.enabled, "sta.enabled", problems);
    read_text(*sta, "ssid", s.sta.ssid, 32, "sta.ssid", problems);
    read_secret(*sta, "password", s.sta.password, "sta.password", problems);
    if (const json::Value* backup = sta->get("backup"); backup != nullptr) {
      if (!backup->is_array()) bad(problems, "sta.backup", "invalid");
      // A "backup" the document sends replaces the stored list, never adds to it - a save after removing one in the panel must not
      // leave the one just removed behind (found for real: deleting backup brokers and saving brought them straight back).
      else {
        // The panel never holds a stored password (it only learns that there is one), so an entry that arrives without one is the same
        // network as before and keeps its password; one with a new name is a different network and starts without.
        const std::vector<Network> before = std::move(s.sta.backup);
        s.sta.backup.clear();
        // More than fit is never fatal: an older or hand-edited document with extra entries loses only the ones past the limit, not
        // the whole node (a broker and the rest of the settings have nothing to do with how many backup networks were once saved).
        for (std::size_t i = 0; i < backup->items.size() && i < kMaxBackupNetworks; ++i) {
          const json::Value& item = backup->items[i];
          const std::string base = "sta.backup." + std::to_string(i) + ".";
          Network network;
          if (!item.is_object()) { bad(problems, base + "ssid", "invalid"); continue; }
          read_text(item, "ssid", network.ssid, 32, base + "ssid", problems);
          for (const Network& old : before) if (old.ssid == network.ssid) { network.password = old.password; network.enabled = old.enabled; break; }
          read_secret(item, "password", network.password, base + "password", problems);
          read_bool(item, "enabled", network.enabled, base + "enabled", problems);
          s.sta.backup.push_back(network);
        }
      }
    }
  }
  if (const json::Value* mqtt = document.get("mqtt"); mqtt != nullptr && mqtt->is_object()) {
    read_bool(*mqtt, "enabled", s.mqtt.enabled, "mqtt.enabled", problems);
    const std::string stored_broker_host = broker_host(s.mqtt.uri);
    read_text(*mqtt, "uri", s.mqtt.uri, 160, "mqtt.uri", problems);
    read_text(*mqtt, "username", s.mqtt.username, 64, "mqtt.username", problems);
    // The stored password follows the broker it was made for: pointing the node at another host without typing a password does not send the old one there.
    if (broker_host(s.mqtt.uri) != stored_broker_host) s.mqtt.password.clear();
    read_secret(*mqtt, "password", s.mqtt.password, "mqtt.password", problems);
    read_int(*mqtt, "heartbeat_s", s.mqtt.heartbeat_s, 2, 300, "mqtt.heartbeat_s", problems);
    read_bool(*mqtt, "tls", s.mqtt.tls, "mqtt.tls", problems);
    if (mqtt->get("ca_pem") != nullptr) {
      read_text(*mqtt, "ca_pem", s.mqtt.ca_pem, mqtt_tls::kMaxCaPem, "mqtt.ca_pem", problems);
      s.mqtt.ca_pem = mqtt_tls::normalize(s.mqtt.ca_pem);
    }
    read_text(*mqtt, "ntp", s.time.ntp, 64, "mqtt.ntp", problems);   // where older documents kept it
    if (const json::Value* backup = mqtt->get("backup"); backup != nullptr) {
      if (!backup->is_array()) bad(problems, "mqtt.backup", "invalid");
      // A "backup" the document sends replaces the stored list, never adds to it (see sta.backup above - the same bug, found on the
      // broker page: removing backup brokers and saving brought them straight back).
      else {
        // Same as the backup networks: an entry that arrives without a password is the same account as before (same user, same host,
        // on the same slot or at the same address) and keeps it; one pointed at another host starts without.
        const std::vector<Broker> before = std::move(s.mqtt.backup);
        s.mqtt.backup.clear();
        // Same as sta.backup above: more entries than fit just lose the extras, not the rest of the node's settings.
        for (std::size_t i = 0; i < backup->items.size() && i < kMaxBackupBrokers; ++i) {
          const json::Value& item = backup->items[i];
          const std::string base = "mqtt.backup." + std::to_string(i) + ".";
          Broker broker;
          if (!item.is_object()) { bad(problems, base + "uri", "invalid"); continue; }
          read_text(item, "uri", broker.uri, 160, base + "uri", problems);
          read_text(item, "username", broker.username, 64, base + "username", problems);
          for (std::size_t k = 0; k < before.size(); ++k) {
            if (before[k].username == broker.username && broker_host(before[k].uri) == broker_host(broker.uri) && (k == i || before[k].uri == broker.uri)) { broker.password = before[k].password; broker.enabled = before[k].enabled; break; }
          }
          read_secret(item, "password", broker.password, base + "password", problems);
          read_bool(item, "enabled", broker.enabled, base + "enabled", problems);
          s.mqtt.backup.push_back(broker);
        }
      }
    }
  }
  if (const json::Value* ports = document.get("ports"); ports != nullptr) {
    if (!ports->is_array() || ports->items.size() > kSlotCount) bad(problems, "ports", "invalid");
    else for (std::size_t i = 0; i < ports->items.size(); ++i) {
      const json::Value& item = ports->items[i];
      const std::string base = "ports." + std::to_string(i) + ".";
      if (!item.is_object()) { bad(problems, base + "enabled", "invalid"); continue; }
      PortConfig& port = s.ports[i];
      const bool usb_slot = i == kUsbSlot;   // port 11: no serial line, so no pins, no inversion, and it is on when usb_host.enabled is (set below)
      if (!usb_slot) read_bool(item, "enabled", port.enabled, base + "enabled", problems);
      read_text(item, "kind", port.kind, 12, base + "kind", problems);
      read_text(item, "name", port.name, 32, base + "name", problems);
      read_int(item, "baud", port.baud, 0, 921600, base + "baud", problems);
      if (!usb_slot && !has_fixed_pins(i)) {   // port 12 has the board's pins and no choice: what a document says about them is not read
        read_int(item, "rx", port.rx, -1, board::kLastGpio, base + "rx", problems);
        read_int(item, "tx", port.tx, -1, board::kLastGpio, base + "tx", problems);
        read_int(item, "de", port.de, -1, board::kLastGpio, base + "de", problems);
      }
      read_int(item, "poll_s", port.poll_s, 0, 3600, base + "poll_s", problems);
      read_int(item, "modules", port.modules, 0, 16, base + "modules", problems);
      read_text(item, "dialect", port.dialect, 12, base + "dialect", problems);
      if (!usb_slot && !has_fixed_pins(i)) read_bool(item, "invert", port.invert, base + "invert", problems);
      read_int(item, "cells_per_cycle", port.cells_per_cycle, 0, 8, base + "cells_per_cycle", problems);
      read_int(item, "absent_after_min", port.absent_after_min, 0, 1440, base + "absent_after_min", problems);
      read_bool(item, "pv2", port.pv2, base + "pv2", problems);
      read_int(item, "parallel", port.parallel, 0, 10, base + "parallel", problems);
      read_factor(item, "current_factor", port.current_factor, base + "current_factor", problems);
      read_factor(item, "power_factor", port.power_factor, base + "power_factor", problems);
      read_int(item, "grid_idle_w", port.grid_idle_w, 0, 1000, base + "grid_idle_w", problems);
      const std::string chemistry_before = port.chemistry;
      read_text(item, "chemistry", port.chemistry, 8, base + "chemistry", problems);
      read_int(item, "nominal_v", port.nominal_v, 0, 48, base + "nominal_v", problems);
      read_int(item, "cells", port.cells, 0, 32, base + "cells", problems);
      if (const json::Value* limits = item.get("cell_limits"); limits != nullptr && limits->is_object()) {
        read_limits(*limits, port.limits, base + "cell_limits.", problems);
        port_limits_given[i] = true;
      } else if (port.chemistry != chemistry_before) {
        port.limits = chemistry_limits(port.chemistry);   // another chemistry and no limits of its own: the usual ones of that chemistry
        port_limits_given[i] = true;
      }
      read_text(item, "addresses", port.addresses, 48, base + "addresses", problems);
      read_text(item, "rs485_profile", port.rs485_profile, 12, base + "rs485_profile", problems);
      read_text(item, "maker", port.maker, 32, base + "maker", problems);
      read_text(item, "model", port.model, 24, base + "model", problems);
      read_bool(item, "wake_1200", port.wake_1200, base + "wake_1200", problems);
      read_bool(item, "keep_replies", port.keep_replies, base + "keep_replies", problems);
    }
  }
  read_text(document, "profile", s.profile, 8, "profile", problems);
  if (const json::Value* mux = document.get("mux"); mux != nullptr) {
    if (!mux->is_array() || mux->items.size() > kMuxGroups) bad(problems, "mux", "invalid");
    else for (std::size_t i = 0; i < mux->items.size(); ++i) {
      const json::Value& item = mux->items[i];
      const std::string base = "mux." + std::to_string(i) + ".";
      if (!item.is_object()) { bad(problems, base + "tx", "invalid"); continue; }
      MuxGroup& group = s.mux[i];
      read_int(item, "tx", group.tx, -1, board::kLastGpio, base + "tx", problems);
      read_int(item, "rx", group.rx, -1, board::kLastGpio, base + "rx", problems);
      read_int(item, "s0", group.s0, -1, board::kLastGpio, base + "s0", problems);
      read_int(item, "s1", group.s1, -1, board::kLastGpio, base + "s1", problems);
      read_int(item, "channels", group.channels, 1, 4, base + "channels", problems);
    }
  }
  if (const json::Value* leds = document.get("leds"); leds != nullptr && leds->is_object()) {
    read_int(*leds, "data", s.leds.data, -1, board::kLastGpio, "leds.data", problems);
    read_int(*leds, "clock", s.leds.clock, -1, board::kLastGpio, "leds.clock", problems);
    read_int(*leds, "latch", s.leds.latch, -1, board::kLastGpio, "leds.latch", problems);
    read_int(*leds, "led9", s.leds.led9, -1, board::kLastGpio, "leds.led9", problems);
    read_int(*leds, "led10", s.leds.led10, -1, board::kLastGpio, "leds.led10", problems);
  }
  if (const json::Value* web = document.get("web"); web != nullptr && web->is_object()) {
    if (!read_choice<WebMode>(*web, "mode", {{"http", WebMode::kHttp}, {"both", WebMode::kBoth}, {"https", WebMode::kHttps}}, s.web)) bad(problems, "web.mode", "invalid");
    if (web->get("admin_sources") != nullptr) {
      std::string sources = s.admin_sources;
      read_text(*web, "admin_sources", sources, adminsrc::kMaxText, "web.admin_sources", problems);
      if (!adminsrc::valid_list(sources)) bad(problems, "web.admin_sources", "invalid"); else s.admin_sources = sources;
    }
  }
  if (const json::Value* improv = document.get("improv"); improv != nullptr && improv->is_object()) {
    if (!read_choice<ImprovMode>(*improv, "mode", {{"off", ImprovMode::kOff}, {"setup", ImprovMode::kSetup}, {"always", ImprovMode::kAlways}}, s.improv)) bad(problems, "improv.mode", "invalid");
  }
  if (const json::Value* retry = document.get("retry"); retry != nullptr && retry->is_object()) {
    read_int(*retry, "wifi_first_ms", s.retry_wifi_first_ms, 200, 60000, "retry.wifi_first_ms", problems);
    read_int(*retry, "wifi_max_ms", s.retry_wifi_max_ms, 200, 600000, "retry.wifi_max_ms", problems);
    read_int(*retry, "mqtt_first_ms", s.retry_mqtt_first_ms, 200, 60000, "retry.mqtt_first_ms", problems);
    read_int(*retry, "mqtt_max_ms", s.retry_mqtt_max_ms, 200, 600000, "retry.mqtt_max_ms", problems);
    read_int(*retry, "scatter_percent", s.retry_scatter_percent, 0, 90, "retry.scatter_percent", problems);
  }
  if (const json::Value* publish = document.get("publish"); publish != nullptr && publish->is_object()) {
    read_bool(*publish, "pace", s.publish.enabled, "publish.pace", problems);
    read_int(*publish, "big_message_bytes", s.publish.big_message_bytes, 0, pacer::kMaxBigBytes, "publish.big_message_bytes", problems);
    read_int(*publish, "rest_ms", s.publish.rest_ms, 0, pacer::kMaxRestMs, "publish.rest_ms", problems);
    read_int(*publish, "wait_ms", s.publish.wait_ms, pacer::kMinWaitMs, pacer::kMaxWaitMs, "publish.wait_ms", problems);
    read_int(*publish, "hold_kb", s.publish.hold_kb, pacer::kMinHoldKb, pacer::kMaxHoldKb, "publish.hold_kb", problems);
  }
  if (const json::Value* watch = document.get("wifi_watch"); watch != nullptr && watch->is_object()) {
    read_bool(*watch, "enabled", s.wifi_watch.enabled, "wifi_watch.enabled", problems);
    read_int(*watch, "weak_dbm", s.wifi_watch.weak_dbm, linkwatch::kMinWeakDbm, linkwatch::kMaxWeakDbm, "wifi_watch.weak_dbm", problems);
    read_int(*watch, "weak_minutes", s.wifi_watch.weak_minutes, linkwatch::kMinWeakMinutes, linkwatch::kMaxWeakMinutes, "wifi_watch.weak_minutes", problems);
  }
  if (const json::Value* ble = document.get("ble"); ble != nullptr && ble->is_object()) {
    if (!read_choice<BleMode>(*ble, "mode", {{"off", BleMode::kOff}, {"setup", BleMode::kSetup}, {"always", BleMode::kAlways}}, s.ble)) bad(problems, "ble.mode", "invalid");
    if (!read_choice<BlePasskeyMode>(*ble, "passkey_mode", {{"derived", BlePasskeyMode::kDerived}, {"random_display", BlePasskeyMode::kRandomDisplay}, {"fixed", BlePasskeyMode::kFixed}}, s.ble_passkey)) bad(problems, "ble.passkey_mode", "invalid");
    read_secret(*ble, "passkey_pin", s.ble_passkey_pin, "ble.passkey_pin", problems);
  }
  if (const json::Value* time = document.get("time"); time != nullptr && time->is_object()) {
    read_bool(*time, "ntp_enabled", s.time.ntp_enabled, "time.ntp_enabled", problems);
    read_text(*time, "ntp", s.time.ntp, 64, "time.ntp", problems);
    read_text(*time, "zone", s.time.zone, 48, "time.zone", problems);
  }
  if (const json::Value* ui = document.get("ui"); ui != nullptr && ui->is_object()) read_text(*ui, "language", s.language, 4, "ui.language", problems);
  if (const json::Value* system = document.get("system"); system != nullptr && system->is_object()) {
    read_int(*system, "auto_restart_hours", s.auto_restart_hours, 0, 48, "system.auto_restart_hours", problems);
    read_int(*system, "login_limit_per_minute", s.login_limit_per_minute, 0, 120, "system.login_limit_per_minute", problems);
    read_bool(*system, "web_recovery", s.web_recovery, "system.web_recovery", problems);
    read_int(*system, "web_recovery_after_s", s.web_recovery_after_s, webrecovery::kMinAfterS, webrecovery::kMaxAfterS, "system.web_recovery_after_s", problems);
    read_bool(*system, "gateway_rescue", s.gateway_rescue, "system.gateway_rescue", problems);
    read_int(*system, "gateway_rescue_after_s", s.gateway_rescue_after_s, gatewayrescue::kMinAfterS, gatewayrescue::kMaxAfterS, "system.gateway_rescue_after_s", problems);
  }
  if (const json::Value* security = document.get("security"); security != nullptr && security->is_object()) {
    read_bool(*security, "seal_secrets", s.seal_secrets, "security.seal_secrets", problems);
    read_bool(*security, "ota_check_board", s.ota_check_board, "security.ota_check_board", problems);
    read_bool(*security, "ota_require_board_mark", s.ota_require_board_mark, "security.ota_require_board_mark", problems);
    read_bool(*security, "ota_require_sig", s.ota_require_sig, "security.ota_require_sig", problems);
    read_bool(*security, "control_require_sig", s.control_require_sig, "security.control_require_sig", problems);
    read_bool(*security, "remote_port_settings", s.remote_port_settings, "security.remote_port_settings", problems);
    read_bool(*security, "remote_service", s.remote_service, "security.remote_service", problems);
    read_bool(*security, "sensitive_lock", s.sensitive_lock, "security.sensitive_lock", problems);
    read_bool(*security, "ota_invalidate_rejected", s.ota_invalidate_rejected, "security.ota_invalidate_rejected", problems);
  }
  if (const json::Value* service = document.get("service"); service != nullptr && service->is_object()) {
    read_int(*service, "max_voltage_delta_mv", s.service.max_voltage_delta_mv, 50, 5000, "service.max_voltage_delta_mv", problems);
    read_int(*service, "cable_check_after_s", s.service.cable_check_after_s, 10, 3600, "service.cable_check_after_s", problems);
    read_int(*service, "default_minutes", s.service.default_minutes, 1, 43200, "service.default_minutes", problems);
    read_int(*service, "max_minutes", s.service.max_minutes, 60, 525600, "service.max_minutes", problems);
  }
  if (const json::Value* can = document.get("can"); can != nullptr && can->is_object()) {
    read_bool(*can, "enabled", s.can.enabled, "can.enabled", problems);
    read_text(*can, "name", s.can.name, 32, "can.name", problems);
    read_int(*can, "tx", s.can.tx, -1, board::kLastGpio, "can.tx", problems);
    read_int(*can, "rx", s.can.rx, -1, board::kLastGpio, "can.rx", problems);
    read_int(*can, "silent", s.can.silent, -1, board::kLastGpio, "can.silent", problems);
    read_int(*can, "bitrate", s.can.bitrate, 125000, 1000000, "can.bitrate", problems);
    read_bool(*can, "listen_only", s.can.listen_only, "can.listen_only", problems);
    read_bool(*can, "keepalive", s.can.keepalive, "can.keepalive", problems);
    read_bool(*can, "transmit", s.can.transmit, "can.transmit", problems);
    read_int(*can, "transmit_min_ms", s.can.transmit_min_ms, 1000, 60000, "can.transmit_min_ms", problems);
    read_int(*can, "poll_s", s.can.poll_s, 2, 3600, "can.poll_s", problems);
    read_int(*can, "led", s.can.led, 0, 10, "can.led", problems);
    read_text(*can, "maker", s.can.maker, 32, "can.maker", problems);
    read_text(*can, "model", s.can.model, 24, "can.model", problems);
  }
  if (const json::Value* usb = document.get("usb_host"); usb != nullptr && usb->is_object()) {
    read_bool(*usb, "enabled", s.usb.enabled, "usb_host.enabled", problems);
    read_text(*usb, "vid", s.usb.vid, 4, "usb_host.vid", problems);
    read_text(*usb, "pid", s.usb.pid, 4, "usb_host.pid", problems);
    read_bool(*usb, "quiet_log", s.usb.errors.quiet_log, "usb_host.quiet_log", problems);
    read_int(*usb, "storm_after_s", s.usb.errors.storm_after_s, usbguard::kMinStormAfterS, usbguard::kMaxStormAfterS, "usb_host.storm_after_s", problems);
    read_int(*usb, "calm_s", s.usb.errors.calm_s, usbguard::kMinCalmS, usbguard::kMaxCalmS, "usb_host.calm_s", problems);
    read_int(*usb, "retry_pause_ms", s.usb.errors.retry_pause_ms, 0, usbguard::kMaxRetryPauseMs, "usb_host.retry_pause_ms", problems);
    // An older document names the serial port the inverter used to take ("port", 1 to 10) and carries no port 11. Its settings move to port 11 and that serial port is free again; the
    // number itself is never kept nor written. A document that carries port 11 is the new form: the number is only checked.
    int legacy_port = 0;
    read_int(*usb, "port", legacy_port, 1, static_cast<long long>(kUsbSlot + 1), "usb_host.port", problems);
    const json::Value* ports = document.get("ports");
    const bool carries_slot = ports != nullptr && ports->is_array() && ports->items.size() > kUsbSlot;
    if (legacy_port >= 1 && legacy_port <= static_cast<int>(kPortCount) && s.usb.enabled && !carries_slot) {
      const std::size_t from = static_cast<std::size_t>(legacy_port - 1);
      PortConfig moved = s.ports[from];
      if (!moved.enabled || moved.kind != "voltronic") bad(problems, "usb_host.port", "invalid");   // as before: the port named has to be an inverter that is on
      else {
        moved.rx = moved.tx = moved.de = -1;
        moved.invert = false;
        moved.modules = moved.cells_per_cycle = 0;
        moved.absent_after_min = PortConfig{}.absent_after_min;
        s.ports[kUsbSlot] = moved;
        s.ports[from] = default_port(from);
      }
    }
  }
  s.ports[kUsbSlot].enabled = s.usb.enabled;   // port 11 is on exactly when the USB inverter is
  if (const json::Value* led = document.get("status_led"); led != nullptr && led->is_object()) {
    read_bool(*led, "enabled", s.status_led.enabled, "status_led.enabled", problems);
    read_text(*led, "purpose", s.status_led.purpose, 12, "status_led.purpose", problems);
    read_int(*led, "pin", s.status_led.pin, -1, board::kLastGpio, "status_led.pin", problems);
    read_int(*led, "brightness", s.status_led.brightness, 1, 100, "status_led.brightness", problems);
  }
  if (const json::Value* capture = document.get("capture"); capture != nullptr && capture->is_object()) {
    read_bool(*capture, "enabled", s.capture_enabled, "capture.enabled", problems);
    read_int(*capture, "frames", s.capture_frames, framecap::kMinFrames, framecap::kMaxFrames, "capture.frames", problems);
  }
  if (const json::Value* limits = document.get("cell_limits"); limits != nullptr && limits->is_object()) {
    read_limits(*limits, s.cell_limits, "cell_limits.", problems);
    // The move to limits per port: a document whose ports carry none of their own (a settings file from before, or a panel that only knows the node-wide ones) gives the node-wide
    // ones to every lithium iron phosphate port, which is what they marked before.
    bool any_given = false;
    for (const bool given : port_limits_given) any_given = any_given || given;
    if (!any_given) for (PortConfig& port : s.ports) if (port.chemistry == "lfp") port.limits = s.cell_limits;
  }
  if (const json::Value* summary = document.get("summary"); summary != nullptr && summary->is_object()) {
    read_bool(*summary, "publish", s.summary.publish, "summary.publish", problems);
    read_bool(*summary, "alerts", s.summary.alerts, "summary.alerts", problems);
    read_int(*summary, "every_s", s.summary.every_s, 5, 3600, "summary.every_s", problems);
    read_int(*summary, "soc_low_percent", s.summary.soc_low_percent, 1, 99, "summary.soc_low_percent", problems);
    read_int(*summary, "cell_over_mv", s.summary.cell_over_mv, 3000, 4500, "summary.cell_over_mv", problems);
    read_int(*summary, "temperature_high_c", s.summary.temperature_high_c, 0, 120, "summary.temperature_high_c", problems);
    read_int(*summary, "temperature_low_c", s.summary.temperature_low_c, -40, 60, "summary.temperature_low_c", problems);
  }
  if (const json::Value* history = document.get("battery_history"); history != nullptr && history->is_object()) {
    read_bool(*history, "enabled", s.battery_history.enabled, "battery_history.enabled", problems);
    read_int(*history, "max_points", s.battery_history.max_points, 1, 512, "battery_history.max_points", problems);
    read_int(*history, "timeout_s", s.battery_history.timeout_s, 10, 600, "battery_history.timeout_s", problems);
    read_int(*history, "quiet_s", s.battery_history.quiet_s, 2, 60, "battery_history.quiet_s", problems);
  }
  if (const json::Value* battery = document.get("battery"); battery != nullptr && battery->is_object()) {
    read_bool(*battery, "write_enabled", s.battery.enabled, "battery.write_enabled", problems);
    read_secret(*battery, "service_password", s.battery.service_password, "battery.service_password", problems);
    read_secret(*battery, "command_key", s.battery.command_key, "battery.command_key", problems);
    read_bool(*battery, "require_sig", s.battery.require_sig, "battery.require_sig", problems);
    if (const json::Value* mode = battery->get("expert_mode"); mode != nullptr) {
      // "blocklist" is what earlier versions stored: the console now works from a list of what is allowed, so it reads as "strict".
      if (mode->is_string() && (mode->text == "strict" || mode->text == "off")) s.battery.expert_mode = mode->text;
      else if (mode->is_string() && mode->text == "blocklist") s.battery.expert_mode = "strict";
      else bad(problems, "battery.expert_mode", "invalid");
    }
  }
}

// ---- checking ------------------------------------------------------------------------------------------------------------------

// A POSIX TZ rule: letters, digits, signs, commas, dots, colons, slashes and angle brackets, nothing else (it goes to setenv()).
inline bool time_zone_is_valid(std::string_view zone) {
  if (zone.empty() || zone.size() > 48) return false;
  for (const char c : zone) {
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '-' || c == ',' || c == '.' || c == ':' || c == '/' || c == '<' || c == '>';
    if (!ok) return false;
  }
  return true;
}

inline bool language_is_known(std::string_view code) {
  for (const char* known : {"en", "es", "de", "fr", "it", "ja", "zh", "pt"}) if (code == known) return true;
  return false;
}

inline bool auto_restart_hours_is_valid(int hours) {
  for (const int known : {0, 1, 2, 3, 4, 6, 12, 24, 48}) if (hours == known) return true;
  return false;
}

// A device name: it becomes a piece of an MQTT topic (the same rule as the contract's device name).
inline bool valid_device_name(std::string_view name) {
  if (name.empty() || name.size() > 32 || name.front() == '-' || name.front() == '_') return false;
  for (const char c : name) if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
  return true;
}

inline bool broker_uri_is_valid(std::string_view uri) {
  std::string_view rest;
  if (uri.substr(0, 7) == "mqtt://") rest = uri.substr(7);
  else if (uri.substr(0, 8) == "mqtts://") rest = uri.substr(8);
  else return false;
  const std::size_t colon = rest.find(':');
  const std::string_view host = rest.substr(0, colon);
  if (!net::valid_host(host)) return false;
  if (colon == std::string_view::npos) return true;
  const std::string_view port = rest.substr(colon + 1);
  if (port.empty() || port.size() > 5) return false;
  unsigned value = 0;
  for (const char c : port) { if (c < '0' || c > '9') return false; value = value * 10 + static_cast<unsigned>(c - '0'); }
  return value >= 1 && value <= 65535;
}

namespace detail {
// The pins already claimed, to catch two uses of one GPIO.
struct PinClaims {
  std::array<std::string, board::kLastGpio + 1> owner;
  bool claim(int gpio, const std::string& who) {
    if (gpio < 0 || gpio > board::kLastGpio) return true;
    if (!owner[static_cast<std::size_t>(gpio)].empty()) return false;
    owner[static_cast<std::size_t>(gpio)] = who;
    return true;
  }
};
}  // namespace detail

// Whether an order about a battery must be signed: when the setting says so and there is something to protect (writing is on) or something to check it with (a key). With writing on
// and no key every order from the broker is refused; with writing off and no key, a request that only reads is answered as before.
inline bool battery_signature_required(const Settings& s) { return s.battery.require_sig && (s.battery.enabled || !s.battery.command_key.empty()); }
// Whether an order to the node itself (restart, pause, standby...) must be signed: once the node has a key.
inline bool control_signature_required(const Settings& s) { return s.control_require_sig && !s.battery.command_key.empty(); }

inline Problems validate(const Settings& s) {
  using detail::bad;
  Problems problems;
  if (!node_id_is_valid(s.node_id)) bad(problems, "node.id", "invalid");
  std::size_t name_characters = 0;
  if (s.node_name.empty()) bad(problems, "node.name", "required");
  else if (!net::valid_utf8(s.node_name, &name_characters) || name_characters > 48) bad(problems, "node.name", "invalid");
  if (!language_is_known(s.language)) bad(problems, "ui.language", "invalid");
  if (!auto_restart_hours_is_valid(s.auto_restart_hours)) bad(problems, "system.auto_restart_hours", "invalid");
  if (s.retry_wifi_max_ms < s.retry_wifi_first_ms) bad(problems, "retry.wifi_max_ms", "invalid");     // the ceiling is never below the first wait
  if (s.retry_mqtt_max_ms < s.retry_mqtt_first_ms) bad(problems, "retry.mqtt_max_ms", "invalid");
  if (s.battery.enabled && s.battery.service_password.empty()) bad(problems, "battery.service_password", "required");
  if (!s.battery.command_key.empty() && !command_sig::key_is_valid(s.battery.command_key)) bad(problems, "battery.command_key", "invalid");
  for (const char c : s.battery.service_password) if (static_cast<unsigned char>(c) < 0x21 || static_cast<unsigned char>(c) > 0x7E) { bad(problems, "battery.service_password", "invalid"); break; }
  if (!s.hostname.empty() && !net::valid_hostname(s.hostname)) bad(problems, "node.hostname", "invalid");

  // the way in: the Ethernet cable (only the s3-eth board has one), with DHCP or a fixed address, or Wi-Fi
  if (s.uplink == Uplink::kEthernet && !board::kHasEthernet) bad(problems, "uplink", "not_available");
  if (!s.ip.dhcp) {   // a fixed address is for whichever connection the node uses, the cable or the Wi-Fi station
    std::uint32_t address = 0, mask = 0, gateway = 0, dns = 0;
    const bool address_ok = net::parse_ipv4(s.ip.address, address), mask_ok = net::parse_ipv4(s.ip.netmask, mask) && net::valid_netmask(mask);
    if (!address_ok || !net::usable_host_address(address)) bad(problems, "ip.address", s.ip.address.empty() ? "required" : "invalid");
    if (!mask_ok) bad(problems, "ip.netmask", s.ip.netmask.empty() ? "required" : "invalid");
    if (address_ok && mask_ok && net::is_network_or_broadcast(address, mask)) bad(problems, "ip.address", "invalid");
    if (!net::parse_ipv4(s.ip.gateway, gateway) || !net::usable_host_address(gateway)) bad(problems, "ip.gateway", s.ip.gateway.empty() ? "required" : "invalid");
    else if (address_ok && mask_ok && !net::same_subnet(address, gateway, mask)) bad(problems, "ip.gateway", "outside_subnet");
    else if (address_ok && gateway == address) bad(problems, "ip.gateway", "conflict");
    if (!s.ip.dns1.empty() && !net::parse_ipv4(s.ip.dns1, dns)) bad(problems, "ip.dns1", "invalid");
    if (!s.ip.dns2.empty() && !net::parse_ipv4(s.ip.dns2, dns)) bad(problems, "ip.dns2", "invalid");
  }

  // Wi-Fi: a node on Wi-Fi has no other way in, so at least one of its two ways in must be on
  if (s.ap.enabled) {
    if (!net::valid_ssid(s.ap.ssid)) bad(problems, "ap.ssid", s.ap.ssid.empty() ? "required" : "invalid");
    if (s.ap.security != WifiSecurity::kOpen && !net::valid_wpa_passphrase(s.ap.password)) bad(problems, "ap.password", s.ap.password.empty() ? "required" : "invalid_key");
  }
  if (!s.ap.setup_password.empty() && !net::valid_wpa_passphrase(s.ap.setup_password)) bad(problems, "ap.setup_password", "invalid_key");
  {   // the fixed PIN of the Bluetooth pairing: six digits when it is given, and given when the mode asks for it
    const auto six_digits = [](const std::string& text) { return text.size() == 6 && std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; }); };
    if (!s.ble_passkey_pin.empty() && !six_digits(s.ble_passkey_pin)) bad(problems, "ble.passkey_pin", "invalid");
    else if (s.ble_passkey == BlePasskeyMode::kFixed && s.ble_passkey_pin.empty()) bad(problems, "ble.passkey_pin", "required");
  }
  if (s.ap.country.size() != 2 || !(s.ap.country[0] >= 'A' && s.ap.country[0] <= 'Z' && s.ap.country[1] >= 'A' && s.ap.country[1] <= 'Z')) bad(problems, "ap.country", "invalid");
  if (s.sta.enabled) {
    if (!net::valid_ssid(s.sta.ssid)) bad(problems, "sta.ssid", s.sta.ssid.empty() ? "required" : "invalid");
    if (!s.sta.password.empty() && !net::valid_wpa_passphrase(s.sta.password)) bad(problems, "sta.password", "invalid_key");
    for (std::size_t i = 0; i < s.sta.backup.size(); ++i) {
      const std::string base = "sta.backup." + std::to_string(i) + ".";
      const Network& network = s.sta.backup[i];
      if (!network.enabled) continue;   // switched off: nothing is asked of it
      if (!net::valid_ssid(network.ssid)) bad(problems, base + "ssid", network.ssid.empty() ? "required" : "invalid");
      if (!network.password.empty() && !net::valid_wpa_passphrase(network.password)) bad(problems, base + "password", "invalid_key");
    }
  }
  if (s.uplink == Uplink::kWifi && !s.ap.enabled && !s.sta.enabled) bad(problems, "sta.enabled", "required");

  // clock
  if (s.time.ntp_enabled && !net::valid_host(s.time.ntp)) bad(problems, "time.ntp", "invalid");
  if (!time_zone_is_valid(s.time.zone)) bad(problems, "time.zone", "invalid");

  // broker
  mqtt_tls::validate(s.mqtt, problems);
  if (s.mqtt.enabled) {
    if (s.mqtt.uri.empty()) bad(problems, "mqtt.uri", "required");
    else if (!broker_uri_is_valid(s.mqtt.uri)) bad(problems, "mqtt.uri", "invalid");
    for (std::size_t i = 0; i < s.mqtt.backup.size(); ++i) {
      const std::string base = "mqtt.backup." + std::to_string(i) + ".";
      if (s.mqtt.backup[i].enabled && !broker_uri_is_valid(s.mqtt.backup[i].uri)) bad(problems, base + "uri", s.mqtt.backup[i].uri.empty() ? "required" : "invalid");
    }
  }

  // ports: the pins of the enabled ones may not be reserved nor shared, the names are unique and the speeds are ones the port can keep
  detail::PinClaims claims;
  std::vector<std::string> names;
  const auto claim = [&](int gpio, const std::string& who, const std::string& path) {
    if (!board::assignable(gpio)) { bad(problems, path, "reserved"); return; }
    if (!claims.claim(gpio, who)) bad(problems, path, "conflict");
  };
  if (s.profile != "direct" && s.profile != "mux") bad(problems, "profile", "invalid");
  const bool mux = profile_is_mux(s.profile);
  if (mux) {
    // the base board: each group's UART pins and select pins, and the LEDs' three pins, are claimed once; the ports have no pins of their own
    static const char* const kGroupNames[kMuxGroups] = {"mux-A", "mux-B", "mux-C"};
    for (std::size_t g = 0; g < kMuxGroups; ++g) {
      const MuxGroup& group = s.mux[g];
      const std::string base = "mux." + std::to_string(g) + ".";
      if (group.channels < 1 || group.channels > 4) { bad(problems, base + "channels", "range"); continue; }
      if (group.tx < 0) bad(problems, base + "tx", "required"); else claim(group.tx, kGroupNames[g], base + "tx");
      if (group.rx < 0) bad(problems, base + "rx", "required"); else claim(group.rx, kGroupNames[g], base + "rx");
      if (group.s0 < 0) bad(problems, base + "s0", "required"); else claim(group.s0, kGroupNames[g], base + "s0");
      if (group.channels > 2) { if (group.s1 < 0) bad(problems, base + "s1", "required"); else claim(group.s1, kGroupNames[g], base + "s1"); }
      else if (group.s1 >= 0) claim(group.s1, kGroupNames[g], base + "s1");
    }
    if (s.leds.any()) {
      if (s.leds.data < 0) bad(problems, "leds.data", "required"); else claim(s.leds.data, "leds", "leds.data");
      if (s.leds.clock < 0) bad(problems, "leds.clock", "required"); else claim(s.leds.clock, "leds", "leds.clock");
      if (s.leds.latch < 0) bad(problems, "leds.latch", "required"); else claim(s.leds.latch, "leds", "leds.latch");
    }
    if (s.leds.led9 >= 0) claim(s.leds.led9, "leds", "leds.led9");
    if (s.leds.led10 >= 0) claim(s.leds.led10, "leds", "leds.led10");
  }
  if (!statusled::valid_purpose(s.status_led.purpose)) bad(problems, "status_led.purpose", "invalid");
  if (s.status_led.enabled) {
    if (s.status_led.pin < 0) bad(problems, "status_led.pin", "required"); else claim(s.status_led.pin, "status_led", "status_led.pin");
  }
  if (s.summary.temperature_low_c >= s.summary.temperature_high_c) bad(problems, "summary.temperature_low_c", "range");
  if (s.battery_history.max_points < 1 || s.battery_history.max_points > 512) bad(problems, "battery_history.max_points", "range");
  if (s.battery_history.timeout_s < 10 || s.battery_history.timeout_s > 600) bad(problems, "battery_history.timeout_s", "range");
  if (s.battery_history.quiet_s < 2 || s.battery_history.quiet_s > 60) bad(problems, "battery_history.quiet_s", "range");
  // the limits keep their order: an alarm is never inside the warning it follows
  detail::check_limits(s.cell_limits, "cell_limits.", problems);
  // each battery port: its chemistry, nominal voltage, cells and limits; and what only a Pylontech port has
  for (std::size_t i = 0; i < s.ports.size(); ++i) {
    const PortConfig& port = s.ports[i];
    const std::string base = "ports." + std::to_string(i) + ".";
    if (chemistry_of(port.chemistry) == nullptr) bad(problems, base + "chemistry", "invalid");
    if (std::find(std::begin(kNominalVolts), std::end(kNominalVolts), port.nominal_v) == std::end(kNominalVolts)) bad(problems, base + "nominal_v", "invalid");
    if (port.cells < 0 || port.cells > 32) bad(problems, base + "cells", "range");
    detail::check_limits(port.limits, base + "cell_limits.", problems);
    std::vector<int> addresses;
    if (!parse_addresses(port.addresses, addresses, port.kind == "seplos" && port.dialect != "v3" ? 0 : 1)) bad(problems, base + "addresses", "invalid");
    if (port.rs485_profile != "pylontech" && port.rs485_profile != "dyness") bad(problems, base + "rs485_profile", "invalid");
    for (const char ch : port.maker) if (static_cast<unsigned char>(ch) < 0x20) { bad(problems, base + "maker", "invalid"); break; }
    for (const char ch : port.model) if (static_cast<unsigned char>(ch) < 0x20) { bad(problems, base + "model", "invalid"); break; }
    if (port.wake_1200 && (port.kind != "pylontech" || pylontech_on_rs485(port.dialect) || i == kUsbSlot)) bad(problems, base + "wake_1200", "invalid");   // only an older console wakes this way
  }
  std::uint16_t usb_id = 0;
  if (!usbhid::parse_id(s.usb.vid, usb_id)) bad(problems, "usb_host.vid", "invalid");
  if (!usbhid::parse_id(s.usb.pid, usb_id)) bad(problems, "usb_host.pid", "invalid");
  if (s.usb.enabled) {
    if (board::kHasEthernet) bad(problems, "usb_host.enabled", "invalid");   // one socket and no second way to flash it
  }
  // port 11 is the USB inverter and is on exactly when usb_host is (read_settings keeps it so)
  if (s.ports[kUsbSlot].enabled != s.usb.enabled) bad(problems, "ports." + std::to_string(kUsbSlot) + ".enabled", "invalid");
  const std::size_t mux_ports = mux_port_count(s.mux);
  for (std::size_t i = 0; i < kSlotCount; ++i) {
    const PortConfig& port = s.ports[i];
    if (!port.enabled) continue;
    const std::string base = "ports." + std::to_string(i) + ".", who = "port" + std::to_string(i + 1);
    const bool usb = i == kUsbSlot;   // read through the USB: no pins, no inversion, a line speed only for a serial converter inside the inverter
    const bool module = i == kRs485Slot;   // port 12: the board's RS-485 transceiver, emulated, on the board's own pins whatever the profile; the s3-eth board has none (GPIO 9 to 14 are its W5500)
    if (module) {
      if (!board::kHasRs485Module) { bad(problems, base + "enabled", "not_available"); continue; }
      if (port.rx != board::kRs485Rx) bad(problems, base + "rx", "invalid");
      if (port.tx != board::kRs485Tx) bad(problems, base + "tx", "invalid");
      if (port.de != board::kRs485De) bad(problems, base + "de", "invalid");
    }
    if (usb) {
      if (port.kind != "voltronic") bad(problems, base + "kind", "invalid");   // only an inverter of the Voltronic family speaks through that socket
      if (port.rx >= 0) bad(problems, base + "rx", "invalid");
      if (port.tx >= 0) bad(problems, base + "tx", "invalid");
      if (port.de >= 0) bad(problems, base + "de", "invalid");
    }
    if (mux && i >= mux_ports && !usb && !module) { bad(problems, base + "enabled", "not_in_profile"); continue; }
    if (port.invert && (usb || runs_soft(mux, i))) bad(problems, base + "invert", "invalid");
    if (port.cells_per_cycle < 0 || port.cells_per_cycle > 8) bad(problems, base + "cells_per_cycle", "range");
    if (port.absent_after_min < 0 || port.absent_after_min > 1440) bad(problems, base + "absent_after_min", "range");
    if (!solar::calibration::valid_factor(port.current_factor)) bad(problems, base + "current_factor", "range");
    if (!solar::calibration::valid_factor(port.power_factor)) bad(problems, base + "power_factor", "range");
    if (port.grid_idle_w < 0 || port.grid_idle_w > 1000) bad(problems, base + "grid_idle_w", "range");
    if ((port.current_factor != 1.0 || port.power_factor != 1.0) && port.kind != "voltronic" && port.kind != "modbus" && port.kind != "vedirect") bad(problems, port.current_factor != 1.0 ? base + "current_factor" : base + "power_factor", "invalid");   // only the kinds that make an inverter message
    if ((port.pv2 || port.parallel != 0) && (port.kind != "voltronic" || (port.dialect != "auto" && port.dialect != "pi30"))) bad(problems, port.pv2 ? base + "pv2" : base + "parallel", "invalid");   // only the standard dialect has QPIGS2 and QPGS
    Kind kind = Kind::kVoltronic;
    const bool kind_ok = kind_from_text(port.kind, kind);
    if (!kind_ok) bad(problems, base + "kind", "invalid");
    if (kind_ok && !valid_dialect(kind, port.dialect)) bad(problems, base + "dialect", "invalid");
    if (!valid_device_name(port.name)) bad(problems, base + "name", port.name.empty() ? "required" : "invalid");
    else if (std::find(names.begin(), names.end(), port.name) != names.end()) bad(problems, base + "name", "conflict");
    else names.push_back(port.name);
    const bool soft = runs_soft(mux, i);   // in the mux profile every one of the ten ports is served by a hardware UART; the RS-485 port of the board is emulated in either profile
    const std::vector<int>& speeds = allowed_bauds(soft);
    const int baud = kind_ok ? effective_baud(port) : port.baud;
    if (kind_ok && std::find(speeds.begin(), speeds.end(), baud) == speeds.end()) bad(problems, base + "baud", soft ? "too_fast_for_emulated" : "range");   // port 11: the speed of a converter inside the inverter
    if ((!mux || module) && !usb) {
      if (port.rx < 0) bad(problems, base + "rx", "required"); else claim(port.rx, who, base + "rx");
      if (port.tx >= 0) claim(port.tx, who, base + "tx"); else if (kind_ok && info_of(kind).needs_tx) bad(problems, base + "tx", "required");
      if (port.de >= 0) claim(port.de, who, base + "de");
    }
    if (port.poll_s != 0 && (port.poll_s < 2 || port.poll_s > 3600)) bad(problems, base + "poll_s", "range");
  }
  for (const char ch : s.can.maker) if (static_cast<unsigned char>(ch) < 0x20) { bad(problems, "can.maker", "invalid"); break; }
  for (const char ch : s.can.model) if (static_cast<unsigned char>(ch) < 0x20) { bad(problems, "can.model", "invalid"); break; }
  if (s.can.enabled) {
    // its pins are claimed like any other, so a port or a group that has one of them is told
    if (s.can.tx < 0) bad(problems, "can.tx", "required"); else claim(s.can.tx, "can", "can.tx");
    if (s.can.rx < 0) bad(problems, "can.rx", "required"); else claim(s.can.rx, "can", "can.rx");
    if (s.can.silent >= 0) claim(s.can.silent, "can", "can.silent");
    if (std::find(std::begin(kCanBitrates), std::end(kCanBitrates), s.can.bitrate) == std::end(kCanBitrates)) bad(problems, "can.bitrate", "range");
    if (!valid_device_name(s.can.name)) bad(problems, "can.name", s.can.name.empty() ? "required" : "invalid");
    else if (std::find(names.begin(), names.end(), s.can.name) != names.end()) bad(problems, "can.name", "conflict");
    if (s.can.keepalive && s.can.listen_only) bad(problems, "can.keepalive", "invalid");
    if (s.can.transmit && s.can.listen_only) bad(problems, "can.transmit", "invalid");
    if (s.can.led > 0 && s.ports[static_cast<std::size_t>(s.can.led - 1)].enabled) bad(problems, "can.led", "conflict");   // a LED shows one thing
  }
  store_check::check_setup(s.firmware_store, [&](const std::string& path, const char* code) { detail::bad(problems, path, code); });
  return problems;
}

// Whether these settings give a function to one GPIO (a port, a group of the multiplexer board, the LEDs, the CAN link): used before a pin is taken for something else, as the BOOT button is.
inline bool uses_gpio(const Settings& s, int gpio) {
  const bool mux = profile_is_mux(s.profile);
  for (std::size_t i = 0; i < s.ports.size(); ++i) {
    const PortConfig& port = s.ports[i];
    if (port.enabled && (port.rx == gpio || port.tx == gpio || port.de == gpio)) return true;
  }
  if (mux) {
    for (const MuxGroup& group : s.mux) if (group.tx == gpio || group.rx == gpio || group.s0 == gpio || group.s1 == gpio) return true;
    if (s.leds.data == gpio || s.leds.clock == gpio || s.leds.latch == gpio || s.leds.led9 == gpio || s.leds.led10 == gpio) return true;
  }
  if (s.status_led.enabled && s.status_led.pin == gpio) return true;
  return s.can.enabled && (s.can.tx == gpio || s.can.rx == gpio || s.can.silent == gpio);
}

// ---- writing -------------------------------------------------------------------------------------------------------------------

// `secrets`: true writes the passwords (for flash storage); false replaces them with "password_set" flags (for the panel).
inline std::string to_json(const Settings& s, bool secrets, bool battery_secrets = true) {
  json::Writer w;
  w.begin_object();
  w.field("v", kVersion);
  w.key("node").begin_object().field("id", s.node_id).field("name", s.node_name).field("hostname", s.hostname).end_object();
  w.field("uplink", to_text(s.uplink));
  w.key("ip").begin_object().field("dhcp", s.ip.dhcp).field("address", s.ip.address).field("netmask", s.ip.netmask).field("gateway", s.ip.gateway)
      .field("dns1", s.ip.dns1).field("dns2", s.ip.dns2).end_object();
  w.key("ap").begin_object().field("enabled", s.ap.enabled).field("ssid", s.ap.ssid).field("security", to_text(s.ap.security));
  if (secrets) w.field("password", s.ap.password); else w.field("password_set", !s.ap.password.empty());
  if (secrets) w.field("setup_password", s.ap.setup_password); else w.field("setup_password_set", !s.ap.setup_password.empty());
  w.field("channel", s.ap.channel).field("hidden", s.ap.hidden).field("max_clients", s.ap.max_clients).field("tx_power_dbm", s.ap.tx_power_dbm)
      .field("bandwidth_mhz", s.ap.bandwidth_mhz).field("country", s.ap.country).end_object();
  w.key("sta").begin_object().field("enabled", s.sta.enabled).field("ssid", s.sta.ssid);
  if (secrets) w.field("password", s.sta.password); else w.field("password_set", !s.sta.password.empty());
  w.key("backup").begin_array();
  for (const Network& network : s.sta.backup) {
    w.begin_object().field("ssid", network.ssid).field("enabled", network.enabled);
    if (secrets) w.field("password", network.password); else w.field("password_set", !network.password.empty());
    w.end_object();
  }
  w.end_array();
  w.end_object();
  w.key("mqtt").begin_object().field("enabled", s.mqtt.enabled).field("uri", s.mqtt.uri).field("username", s.mqtt.username);
  if (secrets) w.field("password", s.mqtt.password); else w.field("password_set", !s.mqtt.password.empty());
  w.field("heartbeat_s", s.mqtt.heartbeat_s).field("tls", s.mqtt.tls).field("ca_pem", s.mqtt.ca_pem);
  w.key("backup").begin_array();
  for (const Broker& broker : s.mqtt.backup) {
    w.begin_object().field("uri", broker.uri).field("username", broker.username).field("enabled", broker.enabled);
    if (secrets) w.field("password", broker.password); else w.field("password_set", !broker.password.empty());
    w.end_object();
  }
  w.end_array();
  w.end_object();
  w.key("ports").begin_array();
  // What is stored leaves out the twelfth place (the RS-485 port of the board) while nothing is set in it, so a node that never used it keeps a document of eleven ports, which an image from
  // before that port still reads if the node is ever put back to it. The panel always gets every place.
  const std::size_t written = secrets && s.ports.size() == kSlotCount && rs485_port_untouched(s.ports[kRs485Slot]) ? kRs485Slot : s.ports.size();
  for (std::size_t at = 0; at < written; ++at) {
    const PortConfig& port = s.ports[at];
    w.begin_object().field("enabled", port.enabled).field("kind", port.kind).field("name", port.name).field("baud", port.baud).field("rx", port.rx).field("tx", port.tx)
        .field("de", port.de).field("poll_s", port.poll_s).field("modules", port.modules).field("dialect", port.dialect).field("invert", port.invert)
        .field("cells_per_cycle", port.cells_per_cycle).field("absent_after_min", port.absent_after_min).field("pv2", port.pv2).field("parallel", port.parallel);
    w.key("current_factor").number(port.current_factor).key("power_factor").number(port.power_factor).field("grid_idle_w", port.grid_idle_w);
    w.field("chemistry", port.chemistry).field("nominal_v", port.nominal_v).field("cells", port.cells).key("cell_limits");
    detail::write_limits(w, port.limits);
    w.field("addresses", port.addresses).field("rs485_profile", port.rs485_profile).field("wake_1200", port.wake_1200).field("keep_replies", port.keep_replies).field("maker", port.maker).field("model", port.model).end_object();
  }
  w.end_array();
  w.field("profile", s.profile);
  w.key("mux").begin_array();
  for (const MuxGroup& group : s.mux) w.begin_object().field("tx", group.tx).field("rx", group.rx).field("s0", group.s0).field("s1", group.s1).field("channels", group.channels).end_object();
  w.end_array();
  w.key("can").begin_object().field("enabled", s.can.enabled).field("name", s.can.name).field("tx", s.can.tx).field("rx", s.can.rx).field("silent", s.can.silent).field("bitrate", s.can.bitrate)
      .field("listen_only", s.can.listen_only).field("keepalive", s.can.keepalive).field("transmit", s.can.transmit).field("transmit_min_ms", s.can.transmit_min_ms).field("poll_s", s.can.poll_s).field("led", s.can.led)
      .field("maker", s.can.maker).field("model", s.can.model).end_object();
  w.key("leds").begin_object().field("data", s.leds.data).field("clock", s.leds.clock).field("latch", s.leds.latch).field("led9", s.leds.led9).field("led10", s.leds.led10).end_object();
  w.key("web").begin_object().field("mode", to_text(s.web)).field("admin_sources", s.admin_sources).end_object();
  w.key("ble").begin_object().field("mode", to_text(s.ble)).field("passkey_mode", to_text(s.ble_passkey));
  if (secrets) w.field("passkey_pin", s.ble_passkey_pin); else w.field("passkey_pin_set", !s.ble_passkey_pin.empty());
  w.end_object();
  w.key("improv").begin_object().field("mode", to_text(s.improv)).end_object();
  w.key("retry").begin_object().field("wifi_first_ms", s.retry_wifi_first_ms).field("wifi_max_ms", s.retry_wifi_max_ms).field("mqtt_first_ms", s.retry_mqtt_first_ms).field("mqtt_max_ms", s.retry_mqtt_max_ms).field("scatter_percent", s.retry_scatter_percent).end_object();
  w.key("publish").begin_object().field("pace", s.publish.enabled).field("big_message_bytes", s.publish.big_message_bytes).field("rest_ms", s.publish.rest_ms).field("wait_ms", s.publish.wait_ms).field("hold_kb", s.publish.hold_kb).end_object();
  w.key("wifi_watch").begin_object().field("enabled", s.wifi_watch.enabled).field("weak_dbm", s.wifi_watch.weak_dbm).field("weak_minutes", s.wifi_watch.weak_minutes).end_object();
  w.key("ui").begin_object().field("language", s.language).end_object();
  w.key("time").begin_object().field("ntp_enabled", s.time.ntp_enabled).field("ntp", s.time.ntp).field("zone", s.time.zone).end_object();
  w.key("system").begin_object().field("auto_restart_hours", s.auto_restart_hours).field("login_limit_per_minute", s.login_limit_per_minute).field("web_recovery", s.web_recovery).field("web_recovery_after_s", s.web_recovery_after_s).field("gateway_rescue", s.gateway_rescue).field("gateway_rescue_after_s", s.gateway_rescue_after_s).end_object();
  w.key("security").begin_object().field("seal_secrets", s.seal_secrets).field("ota_check_board", s.ota_check_board).field("ota_require_board_mark", s.ota_require_board_mark).field("ota_require_sig", s.ota_require_sig).field("control_require_sig", s.control_require_sig).field("remote_port_settings", s.remote_port_settings).field("remote_service", s.remote_service).field("sensitive_lock", s.sensitive_lock).field("ota_invalidate_rejected", s.ota_invalidate_rejected).end_object();
  w.key("usb_host").begin_object().field("enabled", s.usb.enabled).field("vid", s.usb.vid).field("pid", s.usb.pid).field("quiet_log", s.usb.errors.quiet_log)
      .field("storm_after_s", s.usb.errors.storm_after_s).field("calm_s", s.usb.errors.calm_s).field("retry_pause_ms", s.usb.errors.retry_pause_ms).end_object();
  w.key("status_led").begin_object().field("enabled", s.status_led.enabled).field("purpose", s.status_led.purpose).field("pin", s.status_led.pin).field("brightness", s.status_led.brightness).end_object();
  w.key("service").begin_object().field("max_voltage_delta_mv", s.service.max_voltage_delta_mv).field("cable_check_after_s", s.service.cable_check_after_s)
      .field("default_minutes", s.service.default_minutes).field("max_minutes", s.service.max_minutes).end_object();
  w.key("capture").begin_object().field("enabled", s.capture_enabled).field("frames", s.capture_frames).end_object();
  w.key("cell_limits").begin_object().field("low_alarm_mv", s.cell_limits.low_alarm_mv).field("low_warn_mv", s.cell_limits.low_warn_mv).field("high_warn_mv", s.cell_limits.high_warn_mv)
      .field("high_alarm_mv", s.cell_limits.high_alarm_mv).field("delta_warn_mv", s.cell_limits.delta_warn_mv).field("delta_bad_mv", s.cell_limits.delta_bad_mv)
      .field("temp_low_c", s.cell_limits.temp_low_c).field("temp_high_c", s.cell_limits.temp_high_c).end_object();
  w.key("summary").begin_object().field("publish", s.summary.publish).field("alerts", s.summary.alerts).field("every_s", s.summary.every_s).field("soc_low_percent", s.summary.soc_low_percent)
      .field("cell_over_mv", s.summary.cell_over_mv).field("temperature_high_c", s.summary.temperature_high_c).field("temperature_low_c", s.summary.temperature_low_c).end_object();
  w.key("battery_history").begin_object().field("enabled", s.battery_history.enabled).field("max_points", s.battery_history.max_points).field("timeout_s", s.battery_history.timeout_s)
      .field("quiet_s", s.battery_history.quiet_s).end_object();
  w.key("battery").begin_object().field("write_enabled", s.battery.enabled).field("expert_mode", s.battery.expert_mode);
  // The two secrets that write to a battery are left out of a copy of the settings unless it was asked for with them: a document without the fields leaves a node's own as they are.
  if (!secrets) w.field("service_password_set", !s.battery.service_password.empty());
  else if (battery_secrets) w.field("service_password", s.battery.service_password);
  w.field("require_sig", s.battery.require_sig);
  if (!secrets) w.field("command_key_set", !s.battery.command_key.empty());
  else if (battery_secrets) w.field("command_key", s.battery.command_key);
  w.end_object();
  store_check::write_setup(w, s.firmware_store, secrets);
  w.end_object();
  return w.str();
}

// Reads a stored or received document on top of `base` and checks the result. Nothing is applied unless `problems` stays empty.
inline bool load(std::string_view text, const Settings& base, Settings& out, Problems& problems) {
  json::Value document;
  if (!json::parse(text, document)) { problems.push_back({"", "not_json"}); return false; }
  out = base;
  read_settings(document, out, problems);
  if (problems.empty()) problems = validate(out);
  return problems.empty();
}

}  // namespace armor::config
