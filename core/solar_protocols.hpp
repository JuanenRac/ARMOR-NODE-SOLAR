// ARMOR-NODE-SOLAR - the catalogue of the equipment protocols the node speaks: the id every part of A.R.M.O.R. uses, the port setting that selects it and its serial line.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// The same table, with its words for people, is ARMOR-COMMON's src/armor_common/solar_protocols.json (tests/check_protocols.py compares them). A table in flash: no RAM.
#pragma once
#include <array>
#include <memory>
#include <string_view>

#include "driver_bms.hpp"
#include "driver_bms_modbus.hpp"
#include "driver_growatt.hpp"
#include "driver_growatt_bms.hpp"
#include "driver_modbus.hpp"
#include "driver_pace.hpp"
#include "driver_pylontech_rs485.hpp"
#include "driver_pylontech_system.hpp"
#include "driver_seplos.hpp"
#include "driver_vedirect.hpp"
#include "modbus_table.hpp"
#include "solar_config.hpp"

namespace armor::solar::protocols {

struct Protocol {
  const char* id;        // the catalogue id
  const char* port;      // the port's "kind" setting
  const char* dialect;   // the port's "dialect" setting ("" when the kind has a single protocol)
  int baud;              // 8N1 in all of them
  const char* message;   // which message its readings become: "inverter" or "battery"
};

constexpr std::array<Protocol, 30> kProtocols{{
    {"pi30", "voltronic", "pi30", 2400, "inverter"},
    {"pi00", "voltronic", "pi00", 2400, "inverter"},
    {"pi17", "voltronic", "pi17", 2400, "inverter"},
    {"pi30-revo", "voltronic", "revo", 2400, "inverter"},
    {"pi18", "voltronic", "pi18", 2400, "inverter"},
    {"pi41", "voltronic", "pi41", 2400, "inverter"},
    {"pi34", "voltronic", "pi34", 2400, "inverter"},
    {"modbus-smg2", "modbus", "smg2", 9600, "inverter"},
    {"modbus-srne-hybrid", "modbus", "srne-hybrid", 9600, "inverter"},
    {"modbus-srne-mppt", "modbus", "srne-mppt", 9600, "inverter"},
    {"modbus-srne-mppt-table", "modbus", "srne-mppt-table", 9600, "inverter"},
    {"vedirect-mppt", "vedirect", "mppt", 19200, "inverter"},
    {"vedirect-monitor", "vedirect", "monitor", 19200, "battery"},
    {"vedirect-inverter", "vedirect", "inverter", 19200, "inverter"},
    {"vedirect-monitor-hex", "vedirect", "monitor-hex", 19200, "battery"},
    {"pylontech-console", "pylontech", "", 115200, "battery"},
    {"pylontech-rs485", "pylontech", "rs485", 115200, "battery"},
    {"pylontech-rs485-system", "pylontech", "rs485-system", 9600, "battery"},
    {"ant-bms", "ant", "", 19200, "battery"},
    {"daly-uart", "daly", "", 9600, "battery"},
    {"jbd", "jbd", "", 9600, "battery"},
    {"jk-rs485", "jk", "", 115200, "battery"},
    {"modbus-growatt", "modbus", "growatt", 9600, "inverter"},
    {"seplos-rs485", "seplos", "", 9600, "battery"},
    {"pace-rs485", "pace", "", 9600, "battery"},
    {"pace-modbus", "pace", "modbus", 9600, "battery"},
    {"daly-modbus", "daly", "modbus", 9600, "battery"},
    {"jk-modbus", "jk", "modbus", 115200, "battery"},
    {"seplos-v3", "seplos", "v3", 19200, "battery"},
    {"growatt-bms", "pylontech", "growatt-bms", 9600, "battery"},
}};

// The driver of a binary or stream protocol, or none (the Voltronic, Pylontech console and ANT-BMS ports are handled by the poller itself). Two variants are opt-in, used only
// when the port's variant says so: a Pylontech stack over RS485 ("rs485", or "rs485-system" for the system asked as a whole) and a charge controller read from a register table ("srne-mppt-table").
inline std::unique_ptr<drivers::Driver> make_driver(config::Kind kind, std::string_view dialect) {
  if (kind == config::Kind::kPylontech && dialect == "rs485") return std::make_unique<drivers::PylontechRs485Driver>();
  if (kind == config::Kind::kPylontech && dialect == "rs485-system") return std::make_unique<drivers::PylontechSystemDriver>();
  if (kind == config::Kind::kPylontech && dialect == "growatt-bms") return std::make_unique<drivers::GrowattBmsDriver>();   // a Dyness / Turbo Energy battery set to "Growatt SPF"
  if (kind == config::Kind::kPace && dialect == "modbus") return std::make_unique<drivers::BmsModbusDriver>(drivers::BmsMap::kPace);
  if (kind == config::Kind::kDaly && dialect == "modbus") return std::make_unique<drivers::BmsModbusDriver>(drivers::BmsMap::kDaly);
  if (kind == config::Kind::kJk && dialect == "modbus") return std::make_unique<drivers::BmsModbusDriver>(drivers::BmsMap::kJk);
  if (kind == config::Kind::kSeplos && dialect == "v3") return std::make_unique<drivers::BmsModbusDriver>(drivers::BmsMap::kSeplosV3);
  if (kind == config::Kind::kSeplos) return std::make_unique<drivers::SeplosDriver>();
  if (kind == config::Kind::kPace) return std::make_unique<drivers::PaceDriver>();
  if (kind == config::Kind::kModbus && dialect == "growatt") return std::make_unique<drivers::GrowattDriver>();
  if (kind == config::Kind::kModbus && dialect == "srne-mppt-table")
    return std::make_unique<drivers::ModbusTableDriver>(drivers::kSrneMpptTable, sizeof drivers::kSrneMpptTable / sizeof drivers::kSrneMpptTable[0]);
  if (kind == config::Kind::kModbus)
    return std::make_unique<drivers::ModbusDriver>(dialect == "srne-hybrid" ? drivers::ModbusMap::kSrneHybrid : dialect == "srne-mppt" ? drivers::ModbusMap::kSrneMppt : drivers::ModbusMap::kSmg2);
  if (kind == config::Kind::kDaly) return std::make_unique<drivers::DalyDriver>();
  if (kind == config::Kind::kJbd) return std::make_unique<drivers::JbdDriver>();
  if (kind == config::Kind::kJk) return std::make_unique<drivers::JkDriver>();
  if (kind == config::Kind::kVedirect) {
    if (dialect == "monitor-hex") return std::make_unique<drivers::VedirectHexDriver>();
    return std::make_unique<drivers::VedirectDriver>(dialect == "mppt" ? drivers::VedirectUse::kCharger : dialect == "inverter" ? drivers::VedirectUse::kInverter : drivers::VedirectUse::kMonitor);
  }
  return nullptr;
}

}  // namespace armor::solar::protocols
