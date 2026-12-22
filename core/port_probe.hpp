// ARMOR-NODE-SOLAR - the probe of a serial port, a diagnosis for equipment that says nothing: every speed, format and polarity the port can do, with every READING question the node
// knows, and a record of everything that was sent and everything that came back.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// It can only read, by construction: the questions are a fixed table in this file, built by the same builders the readings use (which only know reading commands); nothing from outside
// becomes bytes on the wire (the panel gives a port number, start and stop, nothing else); and `read_only()` checks every frame again, independently, right before it is sent.
// There is no setting command, no Modbus function but 03 and 04, no control frame of any battery board and no VE.Direct "set".
//
// No hardware here: the firmware gives it a line (configure, discard, read, write, framing_errors) and a clock, one step at a time, so that it can be stopped between two steps and so
// that the ports sharing a multiplexed UART can take their turns in between. Nothing here has run against real equipment.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ant_bms.hpp"
#include "driver_bms.hpp"
#include "driver_bms_modbus.hpp"
#include "driver_modbus.hpp"
#include "driver_vedirect.hpp"
#include "line_test.hpp"
#include "pylontech.hpp"
#include "voltronic.hpp"
#include "voltronic_pi18.hpp"

namespace armor::solar::probe {

using Bytes = std::vector<std::uint8_t>;

enum class Format : std::uint8_t { k8N1, k8E1, k8N2 };
inline const char* format_name(Format f) { return f == Format::k8E1 ? "8E1" : f == Format::k8N2 ? "8N2" : "8N1"; }

// The speeds tried, the likeliest first (the port's own goes before all of them).
constexpr std::array<int, 8> kBauds{2400, 9600, 19200, 115200, 4800, 1200, 38400, 57600};
constexpr int kInverterMaxBaud = 19200;   // inverters talk slowly: faster speeds on their port only when asked for

// ---- the questions ------------------------------------------------------------------------------------------------------------------------------------------

enum class Family : std::uint8_t { kVoltronicCrc, kVoltronicPlain, kPi18, kPi17, kModbusHolding, kModbusInput, kDaly, kJbd, kJk, kAntOld, kAntNew, kVedirectHex, kPylontech, kGrowattBlock, kGrowattSoc, kPylontechRs485,
                                  // the extended level only (kExtended): the PACE protocol of version 2.5, a Victron HEX command with no data, and the blocks of five more Modbus devices
                                  kPaceRs485, kVedirectCommand, kSeplosV3Block, kPaceModbusBlock, kDalyModbusBlock, kJkModbusBlock, kGoodWeInfo };

struct Query {
  const char* name;
  Family family;
  const char* text;       // the command, for the text protocols
  std::uint8_t slave;     // Modbus
  std::uint16_t number;   // Modbus: the first register; DALY and JBD: the data id; VE.Direct: the register
  bool core;              // also asked in the formats other than 8N1
};

constexpr std::array<Query, 76> kQueries{{
    {"Voltronic QPI with CRC (PI30)", Family::kVoltronicCrc, "QPI", 0, 0, true},
    {"Voltronic QPIGS with CRC (PI30)", Family::kVoltronicCrc, "QPIGS", 0, 0, false},
    {"Voltronic QPI without CRC (PI00/PI16)", Family::kVoltronicPlain, "QPI", 0, 0, true},
    {"Voltronic QPIGS without CRC (PI00/PI16)", Family::kVoltronicPlain, "QPIGS", 0, 0, false},
    {"Voltronic ^P005PI (PI18)", Family::kPi18, "PI", 0, 0, false},
    {"Voltronic ^P005GS (PI18)", Family::kPi18, "GS", 0, 0, false},
    {"Voltronic ^P003PI (PI17)", Family::kPi17, "PI", 0, 0, false},
    {"Voltronic ^P003GS (PI17)", Family::kPi17, "GS", 0, 0, false},
    {"Modbus 03 slave 1 register 0x0000", Family::kModbusHolding, "", 1, 0x0000, true},
    {"Modbus 03 slave 2 register 0x0000", Family::kModbusHolding, "", 2, 0x0000, true},
    {"Modbus 03 slave 3 register 0x0000", Family::kModbusHolding, "", 3, 0x0000, true},
    {"Modbus 03 slave 4 register 0x0000", Family::kModbusHolding, "", 4, 0x0000, true},
    {"Modbus 03 slave 5 register 0x0000", Family::kModbusHolding, "", 5, 0x0000, true},
    {"Modbus 03 slave 6 register 0x0000", Family::kModbusHolding, "", 6, 0x0000, true},
    {"Modbus 03 slave 7 register 0x0000", Family::kModbusHolding, "", 7, 0x0000, true},
    {"Modbus 03 slave 8 register 0x0000", Family::kModbusHolding, "", 8, 0x0000, true},
    {"Modbus 03 slave 9 register 0x0000", Family::kModbusHolding, "", 9, 0x0000, true},
    {"Modbus 03 slave 10 register 0x0000", Family::kModbusHolding, "", 10, 0x0000, true},
    {"Modbus 04 slave 1 register 0x0000", Family::kModbusInput, "", 1, 0x0000, false},
    {"Modbus 04 slave 2 register 0x0000", Family::kModbusInput, "", 2, 0x0000, false},
    {"Modbus 04 slave 3 register 0x0000", Family::kModbusInput, "", 3, 0x0000, false},
    {"Modbus 04 slave 4 register 0x0000", Family::kModbusInput, "", 4, 0x0000, false},
    {"Modbus 04 slave 5 register 0x0000", Family::kModbusInput, "", 5, 0x0000, false},
    {"Modbus 04 slave 6 register 0x0000", Family::kModbusInput, "", 6, 0x0000, false},
    {"Modbus 04 slave 7 register 0x0000", Family::kModbusInput, "", 7, 0x0000, false},
    {"Modbus 04 slave 8 register 0x0000", Family::kModbusInput, "", 8, 0x0000, false},
    {"Modbus 04 slave 9 register 0x0000", Family::kModbusInput, "", 9, 0x0000, false},
    {"Modbus 04 slave 10 register 0x0000", Family::kModbusInput, "", 10, 0x0000, false},
    {"Modbus 03 slave 1 register 201 (SMG II)", Family::kModbusHolding, "", 1, 201, false},
    {"Modbus 03 slave 1 register 0x0100 (SRNE)", Family::kModbusHolding, "", 1, 0x0100, false},
    {"DALY 0x90 voltage and current", Family::kDaly, "", 0, 0x90, false},
    {"JBD 0x03 basic information", Family::kJbd, "", 0, 0x03, false},
    {"JK read all data", Family::kJk, "", 0, 0, false},
    {"ANT-BMS status (old protocol)", Family::kAntOld, "", 0, 0, false},
    {"ANT-BMS status (new protocol)", Family::kAntNew, "", 0, 0, false},
    {"VE.Direct HEX get 0xED8D", Family::kVedirectHex, "", 0, 0xED8D, false},
    {"Pylontech console pwr", Family::kPylontech, "pwr", 0, 0, false},
    {"Growatt BMS read slave 0 registers 0x0010 x16", Family::kGrowattBlock, "", 0, 0x0010, false},
    {"Growatt BMS read slave 0 SOC 0x0015 x1", Family::kGrowattSoc, "", 0, 0x0015, false},
    {"Growatt BMS read slave 1 registers 0x0010 x16", Family::kGrowattBlock, "", 1, 0x0010, false},
    {"Growatt BMS read slave 1 SOC 0x0015 x1", Family::kGrowattSoc, "", 1, 0x0015, false},
    {"Growatt BMS read slave 2 registers 0x0010 x16", Family::kGrowattBlock, "", 2, 0x0010, false},
    {"Growatt BMS read slave 2 SOC 0x0015 x1", Family::kGrowattSoc, "", 2, 0x0015, false},
    {"Growatt BMS read slave 3 registers 0x0010 x16", Family::kGrowattBlock, "", 3, 0x0010, false},
    {"Growatt BMS read slave 3 SOC 0x0015 x1", Family::kGrowattSoc, "", 3, 0x0015, false},
    {"Growatt BMS read slave 4 registers 0x0010 x16", Family::kGrowattBlock, "", 4, 0x0010, false},
    {"Growatt BMS read slave 4 SOC 0x0015 x1", Family::kGrowattSoc, "", 4, 0x0015, false},
    {"Growatt BMS read slave 5 registers 0x0010 x16", Family::kGrowattBlock, "", 5, 0x0010, false},
    {"Growatt BMS read slave 5 SOC 0x0015 x1", Family::kGrowattSoc, "", 5, 0x0015, false},
    {"Growatt BMS read slave 6 registers 0x0010 x16", Family::kGrowattBlock, "", 6, 0x0010, false},
    {"Growatt BMS read slave 6 SOC 0x0015 x1", Family::kGrowattSoc, "", 6, 0x0015, false},
    {"Growatt BMS read slave 7 registers 0x0010 x16", Family::kGrowattBlock, "", 7, 0x0010, false},
    {"Growatt BMS read slave 7 SOC 0x0015 x1", Family::kGrowattSoc, "", 7, 0x0015, false},
    {"Growatt BMS read slave 8 registers 0x0010 x16", Family::kGrowattBlock, "", 8, 0x0010, false},
    {"Growatt BMS read slave 8 SOC 0x0015 x1", Family::kGrowattSoc, "", 8, 0x0015, false},
    {"Growatt BMS read slave 9 registers 0x0010 x16", Family::kGrowattBlock, "", 9, 0x0010, false},
    {"Growatt BMS read slave 9 SOC 0x0015 x1", Family::kGrowattSoc, "", 9, 0x0015, false},
    {"Growatt BMS read slave 10 registers 0x0010 x16", Family::kGrowattBlock, "", 10, 0x0010, false},
    {"Growatt BMS read slave 10 SOC 0x0015 x1", Family::kGrowattSoc, "", 10, 0x0015, false},
    {"Growatt BMS read slave 11 registers 0x0010 x16", Family::kGrowattBlock, "", 11, 0x0010, false},
    {"Growatt BMS read slave 11 SOC 0x0015 x1", Family::kGrowattSoc, "", 11, 0x0015, false},
    {"Growatt BMS read slave 12 registers 0x0010 x16", Family::kGrowattBlock, "", 12, 0x0010, false},
    {"Growatt BMS read slave 12 SOC 0x0015 x1", Family::kGrowattSoc, "", 12, 0x0015, false},
    {"Growatt BMS read slave 13 registers 0x0010 x16", Family::kGrowattBlock, "", 13, 0x0010, false},
    {"Growatt BMS read slave 13 SOC 0x0015 x1", Family::kGrowattSoc, "", 13, 0x0015, false},
    {"Growatt BMS read slave 14 registers 0x0010 x16", Family::kGrowattBlock, "", 14, 0x0010, false},
    {"Growatt BMS read slave 14 SOC 0x0015 x1", Family::kGrowattSoc, "", 14, 0x0015, false},
    {"Growatt BMS read slave 15 registers 0x0010 x16", Family::kGrowattBlock, "", 15, 0x0010, false},
    {"Growatt BMS read slave 15 SOC 0x0015 x1", Family::kGrowattSoc, "", 15, 0x0015, false},
    {"Growatt BMS read slave 16 registers 0x0010 x16", Family::kGrowattBlock, "", 16, 0x0010, false},
    {"Growatt BMS read slave 16 SOC 0x0015 x1", Family::kGrowattSoc, "", 16, 0x0015, false},
    // the RS485 protocol of a Pylontech battery (and of a Dyness / Turbo Energy), the frames the node reads it with: "~" VER ADR CID1 CID2 LENGTH INFO CHKSUM CR; text is the INFO, slave the address, number the command
    {"Pylontech RS485 analogue values (0x42) address 2 info FF", Family::kPylontechRs485, "FF", 2, 0x42, false},
    {"Pylontech RS485 analogue values (0x42) address 2 info 02", Family::kPylontechRs485, "02", 2, 0x42, false},
    {"Pylontech RS485 analogue values (0x42) address 1 info 01", Family::kPylontechRs485, "01", 1, 0x42, false},
    {"Pylontech RS485 system parameters (0x47) address 2", Family::kPylontechRs485, "", 2, 0x47, false},
    {"Pylontech RS485 system parameters (0x47) address 1", Family::kPylontechRs485, "", 1, 0x47, false},
}};

// ---- the extended level -------------------------------------------------------------------------------------------------------------------------------------
//
// More questions, asked after the standard ones when the person picks "extended" (they add steps and minutes, and the standard probe stays as short as it was). Each is a READING
// question of a protocol whose frame is in a public document or a public project; the frames are those of the node's own drivers where it has one (same builder, same checksum), and
// each is asked at the speed or speeds that document gives (`baud` and `baud2`, 0: none), in the port's polarities. Where a document names no speed the likeliest ones are tried.
// Sources (all public): Voltronic / MPP Solar PI30, PI18 and PI17 documents and the mpp-solar project (MIT); the Pylontech RS485 protocol and its V3.5 system commands (the node's
// drivers), the Seplos "BMS Communication Protocol V2.0" and its public captures (syssi/esphome-seplos-bms), PACE "RS485 Common Protocol" 2.5 (nkinnan/esphome-pace-bms); Victron's
// VE.Direct HEX protocol documents (ping 1, app version 3, product id 4, get 7); the Growatt "Inverter Modbus RTU Protocol II" 1.39, the Solis, Sofar, Deye / Sunsynk and GoodWe
// register lists of the public projects wills106/homeassistant-solax-modbus, kellerza/sunsynk and marcelblijleven/goodwe, the EPEVER controller protocol and the Renogy Rover
// Modbus protocol, the SRNE documents (the node's SRNE driver); the Daly, JBD, PACE, JK and Seplos V3 documents behind the node's own drivers. Nothing here has been tried on equipment.
struct Extra {
  Query query;
  int baud;
  int baud2;
};

constexpr Extra kExtended[] = {
    // Voltronic / MPP Solar / Axpert / InfiniSolar: the other reading questions, with the CRC of PI30 and without (PI00 / PI16), at 2400 and 9600
    {{"Voltronic QMOD with CRC (PI30)", Family::kVoltronicCrc, "QMOD", 0, 0, false}, 2400, 9600},
    {{"Voltronic QPIRI with CRC (PI30)", Family::kVoltronicCrc, "QPIRI", 0, 0, false}, 2400, 9600},
    {{"Voltronic QPIWS with CRC (PI30)", Family::kVoltronicCrc, "QPIWS", 0, 0, false}, 2400, 9600},
    {{"Voltronic QID with CRC (PI30)", Family::kVoltronicCrc, "QID", 0, 0, false}, 2400, 9600},
    {{"Voltronic QVFW with CRC (PI30)", Family::kVoltronicCrc, "QVFW", 0, 0, false}, 2400, 9600},
    {{"Voltronic QMN with CRC (PI30)", Family::kVoltronicCrc, "QMN", 0, 0, false}, 2400, 9600},
    {{"Voltronic QFLAG with CRC (PI30)", Family::kVoltronicCrc, "QFLAG", 0, 0, false}, 2400, 9600},
    {{"Voltronic QDI with CRC (PI30)", Family::kVoltronicCrc, "QDI", 0, 0, false}, 2400, 9600},
    {{"Voltronic QPGS0 with CRC (PI30)", Family::kVoltronicCrc, "QPGS0", 0, 0, false}, 2400, 9600},
    {{"Voltronic QMOD without CRC (PI00/PI16)", Family::kVoltronicPlain, "QMOD", 0, 0, false}, 2400, 9600},
    {{"Voltronic QPIRI without CRC (PI00/PI16)", Family::kVoltronicPlain, "QPIRI", 0, 0, false}, 2400, 9600},
    {{"Voltronic ^P006MOD (PI18)", Family::kPi18, "MOD", 0, 0, false}, 2400, 0},
    {{"Voltronic ^P007PIRI (PI18)", Family::kPi18, "PIRI", 0, 0, false}, 2400, 0},
    {{"Voltronic ^P005ID (PI18)", Family::kPi18, "ID", 0, 0, false}, 2400, 0},
    {{"Voltronic ^P006VFW (PI18)", Family::kPi18, "VFW", 0, 0, false}, 2400, 0},
    {{"Voltronic ^P006FWS (PI18)", Family::kPi18, "FWS", 0, 0, false}, 2400, 0},
    {{"Voltronic ^P004MOD (PI17)", Family::kPi17, "MOD", 0, 0, false}, 2400, 0},
    {{"Voltronic ^P003ID (PI17)", Family::kPi17, "ID", 0, 0, false}, 2400, 0},
    {{"Voltronic ^P004VFW (PI17)", Family::kPi17, "VFW", 0, 0, false}, 2400, 0},
    // inverters and charge controllers on Modbus RTU, slave 1 (one register, so that the reply is short)
    {{"Modbus 04 slave 1 register 3000 (Growatt TL-X / MIN inverter status)", Family::kModbusInput, "", 1, 3000, false}, 9600, 19200},
    {{"Modbus 04 slave 1 register 1000 (Growatt SPA / SPH system work mode)", Family::kModbusInput, "", 1, 1000, false}, 9600, 19200},
    {{"Modbus 03 slave 1 register 43 (Growatt device type code)", Family::kModbusHolding, "", 1, 43, false}, 9600, 19200},
    {{"Modbus 04 slave 1 register 33000 (Solis model number)", Family::kModbusInput, "", 1, 33000, false}, 9600, 19200},
    {{"Modbus 04 slave 1 register 33095 (Solis inverter status)", Family::kModbusInput, "", 1, 33095, false}, 9600, 19200},
    {{"Modbus 03 slave 1 register 59 (Deye / Sunsynk overall state)", Family::kModbusHolding, "", 1, 59, false}, 9600, 19200},
    {{"Modbus 03 slave 1 register 184 (Deye / Sunsynk battery state of charge)", Family::kModbusHolding, "", 1, 184, false}, 9600, 19200},
    {{"Modbus 03 slave 1 register 0x0404 (Sofar system state)", Family::kModbusHolding, "", 1, 0x0404, false}, 9600, 19200},
    {{"Modbus 03 slave 1 register 0x0445 (Sofar serial number)", Family::kModbusHolding, "", 1, 0x0445, false}, 9600, 19200},
    {{"Modbus 03 slave 247 registers 35000 x33 (GoodWe ET device information)", Family::kGoodWeInfo, "", 247, 35000, false}, 9600, 19200},
    {{"Modbus 04 slave 1 register 0x3100 (EPEVER PV array voltage)", Family::kModbusInput, "", 1, 0x3100, false}, 115200, 0},
    {{"Modbus 04 slave 1 register 0x3200 (EPEVER battery status)", Family::kModbusInput, "", 1, 0x3200, false}, 115200, 0},
    {{"Modbus 03 slave 1 register 0x000C (Renogy controller model)", Family::kModbusHolding, "", 1, 0x000C, false}, 9600, 0},
    {{"Modbus 03 slave 1 register 0x000A (Renogy maximum voltage and current)", Family::kModbusHolding, "", 1, 0x000A, false}, 9600, 0},
    {{"Modbus 03 slave 1 register 0x0210 (SRNE hybrid machine state)", Family::kModbusHolding, "", 1, 0x0210, false}, 9600, 0},
    // batteries on Modbus RTU: the block each of the node's drivers reads first
    {{"Modbus 03 slave 1 registers 0..36 (PACE BMS Modbus)", Family::kPaceModbusBlock, "", 1, 0, false}, 9600, 0},
    {{"Modbus 03 slave 0xD2 registers 0x00..0x3D (DALY BMS Modbus)", Family::kDalyModbusBlock, "", 0xD2, 0, false}, 9600, 0},
    {{"Modbus 03 slave 1 registers 0x1200 x32 (JK BMS Modbus)", Family::kJkModbusBlock, "", 1, 0x1200, false}, 115200, 0},
    {{"Modbus 04 slave 0 registers 0x1000 x17 (Seplos V3 BMS)", Family::kSeplosV3Block, "", 0, 0x1000, false}, 19200, 9600},
    // battery management systems on a serial line of their own
    {{"DALY 0x91 minimum and maximum cell voltage", Family::kDaly, "", 0, 0x91, false}, 9600, 0},
    {{"DALY 0x92 minimum and maximum temperature", Family::kDaly, "", 0, 0x92, false}, 9600, 0},
    {{"DALY 0x93 charge and discharge MOSFET state", Family::kDaly, "", 0, 0x93, false}, 9600, 0},
    {{"DALY 0x94 status information", Family::kDaly, "", 0, 0x94, false}, 9600, 0},
    {{"DALY 0x95 cell voltages", Family::kDaly, "", 0, 0x95, false}, 9600, 0},
    {{"JBD 0x04 cell voltages", Family::kJbd, "", 0, 0x04, false}, 9600, 0},
    {{"JBD 0x05 hardware name", Family::kJbd, "", 0, 0x05, false}, 9600, 0},
    // Victron VE.Direct HEX: ping, application version, product id and the same two as registers 0x0100 and 0x0102
    {{"VE.Direct HEX ping (:154)", Family::kVedirectCommand, "", 0, 1, false}, 19200, 0},
    {{"VE.Direct HEX application version (:352)", Family::kVedirectCommand, "", 0, 3, false}, 19200, 0},
    {{"VE.Direct HEX product id (:451)", Family::kVedirectCommand, "", 0, 4, false}, 19200, 0},
    {{"VE.Direct HEX get 0x0100 (product id register)", Family::kVedirectHex, "", 0, 0x0100, false}, 19200, 0},
    {{"VE.Direct HEX get 0x0102 (application version register)", Family::kVedirectHex, "", 0, 0x0102, false}, 19200, 0},
    // the RS485 protocol of the Pylontech family (a Pylontech, a Dyness, a Seplos V2): "~" VER ADR CID1 CID2 LENGTH INFO CHKSUM CR; text is the INFO, slave the address, number the command
    {{"Pylontech RS485 protocol version (0x4F) address 0", Family::kPylontechRs485, "", 0, 0x4F, false}, 9600, 0},
    {{"Pylontech RS485 protocol version (0x4F) address 1", Family::kPylontechRs485, "", 1, 0x4F, false}, 9600, 0},
    {{"Pylontech RS485 protocol version (0x4F) address 2", Family::kPylontechRs485, "", 2, 0x4F, false}, 9600, 0},
    {{"Pylontech RS485 manufacturer information (0x51) address 0", Family::kPylontechRs485, "", 0, 0x51, false}, 9600, 0},
    {{"Pylontech RS485 manufacturer information (0x51) address 1", Family::kPylontechRs485, "", 1, 0x51, false}, 9600, 0},
    {{"Pylontech RS485 manufacturer information (0x51) address 2", Family::kPylontechRs485, "", 2, 0x51, false}, 9600, 0},
    {{"Pylontech RS485 system parameters (0x47) address 0", Family::kPylontechRs485, "", 0, 0x47, false}, 9600, 0},
    {{"Seplos V2 telemetry (0x42) address 0 info 00", Family::kPylontechRs485, "00", 0, 0x42, false}, 9600, 0},
    {{"Seplos V2 alarms (0x44) address 0 info 00", Family::kPylontechRs485, "00", 0, 0x44, false}, 9600, 0},
    {{"Pylontech RS485 alarms (0x44) address 1 info 01", Family::kPylontechRs485, "01", 1, 0x44, false}, 9600, 0},
    {{"Pylontech RS485 alarms (0x44) address 2 info 02", Family::kPylontechRs485, "02", 2, 0x44, false}, 9600, 0},
    {{"Pylontech RS485 charge and discharge management (0x92) address 1 info 01", Family::kPylontechRs485, "01", 1, 0x92, false}, 9600, 0},
    {{"Pylontech RS485 charge and discharge management (0x92) address 2 info 02", Family::kPylontechRs485, "02", 2, 0x92, false}, 9600, 0},
    {{"Pylontech RS485 serial number (0x93) address 1 info 01", Family::kPylontechRs485, "01", 1, 0x93, false}, 9600, 0},
    {{"Pylontech RS485 serial number (0x93) address 2 info 02", Family::kPylontechRs485, "02", 2, 0x93, false}, 9600, 0},
    {{"Pylontech V3.5 system analogue values (0x61) host address 0x12", Family::kPylontechRs485, "", 0x12, 0x61, false}, 9600, 0},
    {{"Pylontech V3.5 system alarms (0x62) host address 0x12", Family::kPylontechRs485, "", 0x12, 0x62, false}, 9600, 0},
    {{"Pylontech V3.5 system management (0x63) host address 0x12", Family::kPylontechRs485, "", 0x12, 0x63, false}, 9600, 0},
    // PACE (version 2.5 of the same frame)
    {{"PACE RS485 analogue values (0x42) address 1 info 01", Family::kPaceRs485, "01", 1, 0x42, false}, 9600, 0},
    {{"PACE RS485 status and alarms (0x44) address 1 info 01", Family::kPaceRs485, "01", 1, 0x44, false}, 9600, 0},
    {{"PACE RS485 protocol version (0x4F) address 1", Family::kPaceRs485, "", 1, 0x4F, false}, 9600, 0},
    {{"PACE RS485 manufacturer information (0x51) address 1", Family::kPaceRs485, "", 1, 0x51, false}, 9600, 0},
    {{"PACE RS485 hardware version (0xC1) address 1", Family::kPaceRs485, "", 1, 0xC1, false}, 9600, 0},
    {{"PACE RS485 serial number (0xC2) address 1", Family::kPaceRs485, "", 1, 0xC2, false}, 9600, 0},
};
constexpr std::size_t kExtendedCount = sizeof kExtended / sizeof kExtended[0];

// A step's question: the standard table first, then the extended one.
inline const Query& query_at(std::size_t index) { return index < kQueries.size() ? kQueries[index] : kExtended[index - kQueries.size()].query; }

// ASCII hexadecimal digit of a nibble.
inline char hex_digit(unsigned nibble) { return "0123456789ABCDEF"[nibble & 15]; }

// The bytes of a question. Only the tables above go in.
inline Bytes build(const Query& q) {
  Bytes out;
  switch (q.family) {
    case Family::kPaceRs485: {
      const std::string frame = pylontech::build_frame(0x25, q.slave, 0x46, q.number, q.text);   // the builder of the PACE driver: version 0x25, battery 0x46
      out.assign(frame.begin(), frame.end());
      break;
    }
    case Family::kVedirectCommand: {   // ":" command, checksum (0x55 less the command), LF: no data
      const unsigned check = (0x55u - q.number) & 0xFFu;
      out = {':', static_cast<std::uint8_t>(hex_digit(q.number)), static_cast<std::uint8_t>(hex_digit(check >> 4)), static_cast<std::uint8_t>(hex_digit(check)), '\n'};
      break;
    }
    case Family::kSeplosV3Block: out = drivers::BmsModbusDriver::request(0x00, 0x04, 0x1000, 17); break;
    case Family::kPaceModbusBlock: out = drivers::BmsModbusDriver::request(0x01, 0x03, 0x0000, 37); break;
    case Family::kDalyModbusBlock: out = drivers::BmsModbusDriver::request(0xD2, 0x03, 0x0000, 62); break;
    case Family::kJkModbusBlock: out = drivers::BmsModbusDriver::request(0x01, 0x03, 0x1200, 32); break;
    case Family::kGoodWeInfo: out = drivers::BmsModbusDriver::request(0xF7, 0x03, 0x88B8, 33); break;
    case Family::kVoltronicCrc: voltronic::build_command(q.text, out); break;
    case Family::kVoltronicPlain: voltronic::build_plain_command(q.text, out); break;
    case Family::kPi18: voltronic::pi18::build_command(q.text, out); break;
    case Family::kPi17: voltronic::pi17::build_command(q.text, out); break;
    case Family::kModbusHolding: out = drivers::modbus_read(q.slave, q.number, 1); break;
    case Family::kModbusInput: {
      out = {q.slave, 0x04, static_cast<std::uint8_t>(q.number >> 8), static_cast<std::uint8_t>(q.number), 0x00, 0x01};
      const std::uint16_t crc = drivers::crc16_modbus(out.data(), out.size());
      out.push_back(static_cast<std::uint8_t>(crc));
      out.push_back(static_cast<std::uint8_t>(crc >> 8));
      break;
    }
    case Family::kDaly: out = drivers::DalyDriver::request(static_cast<std::uint8_t>(q.number)); break;
    case Family::kJbd: out = drivers::JbdDriver::request(static_cast<std::uint8_t>(q.number)); break;
    case Family::kJk: out = drivers::JkDriver::request(); break;
    case Family::kAntOld: out = ant::request(ant::Protocol::kOld); break;
    case Family::kAntNew: out = ant::request(ant::Protocol::kNew); break;
    case Family::kVedirectHex: out = drivers::VedirectHexDriver::request(q.number); break;
    case Family::kPylontech: out = {'p', 'w', 'r', '\r'}; break;
    case Family::kGrowattBlock: out = drivers::modbus_read(q.slave, 0x0010, 16); break;
    case Family::kGrowattSoc: out = drivers::modbus_read(q.slave, 0x0015, 1); break;
    case Family::kPylontechRs485: {
      const std::string frame = pylontech::build_frame(0x20, q.slave, 0x46, q.number, q.text);   // the builder of the driver: version 0x20, battery 0x46
      out.assign(frame.begin(), frame.end());
      break;
    }
  }
  return out;
}

// The Growatt BMS questions (Modbus 03, 9600 8N1, slave 0 to 16 as the DIP switches of the battery set it) are asked at the four speeds an RS485 line of this kind does (2400, 4800,
// 9600 and 19200: a line that brings only garbage at 9600 may be at another speed) and in normal polarity only, so that they add a few dozen steps and not hundreds.
inline bool growatt_family(Family f) { return f == Family::kGrowattBlock || f == Family::kGrowattSoc; }
inline bool asked_at(const Query& q, int baud, bool inverted) {
  if (q.family == Family::kPylontechRs485) return !inverted && (baud == 9600 || baud == 19200);   // the RS485 protocol of a Pylontech battery: its two usual speeds, normal polarity
  return !growatt_family(q.family) || (!inverted && (baud == 2400 || baud == 4800 || baud == 9600 || baud == 19200));
}

inline bool equals_text(const Bytes& f, std::string_view text) {
  return f.size() == text.size() && std::equal(f.begin(), f.end(), text.begin(), [](std::uint8_t a, char b) { return a == static_cast<std::uint8_t>(b); });
}

// The second lock for the extended level, written apart from the table and from the standard lock: it takes only the reading requests listed here, each with its exact length,
// address, command and checksum. Every Modbus function but 03 and 04, every Victron command but ping, application version, product id and get, every command of the Pylontech family
// that is not one of the readings named below, and every Voltronic frame that is not a Q question or a ^P reading word, is refused.
inline bool read_only_extended(const Bytes& f) {
  const std::size_t n = f.size();
  if (n < 5) return false;
  // Victron VE.Direct HEX: ping (1), application version (3), product id (4) with no data, and "get" (7) of the product id and application version registers. Never 0 (boot), 6 (restart) or 8 (set).
  for (const char* text : {":154\n", ":352\n", ":451\n", ":70001004D\n", ":70201004B\n"}) if (equals_text(f, text)) return true;
  // Voltronic: the further questions, with the CRC (PI30) or without (PI00 / PI16)
  for (const char* name : {"QMOD", "QPIRI", "QPIWS", "QID", "QVFW", "QMN", "QFLAG", "QDI", "QPGS0"}) {
    const std::string_view text(name);
    if (n < text.size() + 1 || f[n - 1] != '\r' || !std::equal(text.begin(), text.end(), f.begin(), [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; })) continue;
    if (n == text.size() + 1 && (text == "QMOD" || text == "QPIRI")) return true;
    if (n == text.size() + 3) {
      const auto crc = voltronic::wire_crc(f.data(), text.size());
      if (f[text.size()] == crc[0] && f[text.size() + 1] == crc[1]) return true;
    }
  }
  if (f[0] == '^') {
    for (const char* frame : {"^P006MOD", "^P007PIRI", "^P005ID", "^P006VFW", "^P006FWS"}) {   // PI18, with CRC
      const std::string_view text(frame);
      if (n != text.size() + 3 || f[n - 1] != '\r' || !std::equal(text.begin(), text.end(), f.begin(), [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; })) continue;
      const auto crc = voltronic::wire_crc(f.data(), text.size());
      if (f[text.size()] == crc[0] && f[text.size() + 1] == crc[1]) return true;
    }
    return equals_text(f, "^P004MOD\r") || equals_text(f, "^P003ID\r") || equals_text(f, "^P004VFW\r");   // PI17, no CRC
  }
  // Modbus RTU, function 03 or 04 only: the blocks of the node's own BMS drivers and of GoodWe, each exactly (slave, function, first register, count)
  if (n == 8) {
    struct Block { std::uint8_t slave, function; std::uint16_t first, count; };
    static constexpr Block kBlocks[] = {{0x00, 0x04, 0x1000, 17}, {0x01, 0x03, 0x0000, 37}, {0xD2, 0x03, 0x0000, 62}, {0x01, 0x03, 0x1200, 32}, {0xF7, 0x03, 0x88B8, 33}};
    for (const Block& b : kBlocks) {
      if (f[0] != b.slave || f[1] != b.function) continue;
      const unsigned first = (static_cast<unsigned>(f[2]) << 8) | f[3], count = (static_cast<unsigned>(f[4]) << 8) | f[5];
      const std::uint16_t crc = drivers::crc16_modbus(f.data(), 6);
      if (first == b.first && count == b.count && f[6] == static_cast<std::uint8_t>(crc) && f[7] == static_cast<std::uint8_t>(crc >> 8)) return true;
    }
    return false;
  }
  // The Pylontech family (a Pylontech, a Dyness, a Seplos V2 at version 0x20, a PACE at 0x25): a whole, valid frame for a battery (0x46) and one of the readings, by command and INFO size
  if (f[0] == '~' && f[n - 1] == '\r' && n <= 24) {
    pylontech::Frame frame;
    if (!pylontech::parse_frame(std::string_view(reinterpret_cast<const char*>(f.data()), n), frame)) return false;
    if (frame.cid1 != 0x46 || frame.address > 254 || (frame.version != 0x20 && frame.version != 0x25)) return false;
    switch (frame.cid2) {
      case 0x47: case 0x4F: case 0x51: return frame.info.empty();                      // system parameters, protocol version, manufacturer information
      case 0x42: case 0x44: case 0x92: case 0x93: return frame.info.size() == 2;     // analogue values, alarms, management, serial number: one byte, the module
      case 0xC1: case 0xC2: return frame.version == 0x25 && frame.info.empty();      // PACE: hardware version, serial number
      case 0x61: case 0x62: case 0x63: return frame.version == 0x20 && frame.address == 0x12 && frame.info.empty();   // V3.5 system: analogue values, alarms, management
      default: return false;
    }
  }
  return false;
}

// The second lock of the standard probe, which knows nothing of the table: true only for a frame that is one of the reading requests described here. Anything else is never written to the line.
inline bool read_only_standard(const Bytes& f) {
  const std::size_t n = f.size();
  if (n < 4) return false;
  const auto is = [&f, n](std::string_view text) { return n == text.size() && std::equal(f.begin(), f.end(), text.begin(), [](std::uint8_t a, char b) { return a == static_cast<std::uint8_t>(b); }); };
  if (is("pwr\r")) return true;                 // the Pylontech console's table of the modules
  if (is(":78DED00D4\n")) return true;          // VE.Direct HEX "get" (7) of register 0xED8D; "set" is 8
  // Voltronic: a question (Q...), with CRC or without
  for (const char* name : {"QPI", "QPIGS"}) {
    const std::string_view text(name);
    if (n < text.size() + 1 || f[n - 1] != '\r' || !std::equal(text.begin(), text.end(), f.begin(), [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; })) continue;
    if (n == text.size() + 1) return true;
    if (n == text.size() + 3) {
      const auto crc = voltronic::wire_crc(f.data(), text.size());
      if (f[text.size()] == crc[0] && f[text.size() + 1] == crc[1]) return true;
    }
  }
  // PI18 (^P...CRC CR) and PI17 (^P...CR): the reading words PI and GS only; a setting begins with ^S
  if (f[0] == '^') {
    for (const char* frame : {"^P005PI", "^P005GS"}) {
      const std::string_view text(frame);
      if (n != text.size() + 3 || f[n - 1] != '\r' || !std::equal(text.begin(), text.end(), f.begin(), [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; })) continue;
      const auto crc = voltronic::wire_crc(f.data(), text.size());
      return f[text.size()] == crc[0] && f[text.size() + 1] == crc[1];
    }
    return is("^P003PI\r") || is("^P003GS\r");
  }
  // Growatt BMS, Modbus RTU function 03 only: slaves 0 to 16, sixteen registers from 0x0010 or the one of the state of charge, 0x0015
  if (n == 8 && f[0] <= 16 && f[1] == 0x03) {
    const unsigned first = (static_cast<unsigned>(f[2]) << 8) | f[3], count = (static_cast<unsigned>(f[4]) << 8) | f[5];
    if ((first == 0x0010 && count == 16) || (first == 0x0015 && count == 1)) {
      const std::uint16_t crc = drivers::crc16_modbus(f.data(), 6);
      return f[6] == static_cast<std::uint8_t>(crc) && f[7] == static_cast<std::uint8_t>(crc >> 8);
    }
  }
  // Pylontech RS485: a whole, valid frame (checksums) of version 0x20 for a battery (0x46) that asks the analogue values (0x42, INFO of one byte) or the system parameters (0x47, no INFO)
  if (f[0] == '~' && f[1] == '2' && f[n - 1] == '\r') {   // '~' then the version 20 in ASCII, ending in CR; the ANT-BMS request 7E A1 ... is another thing
    pylontech::Frame frame;
    if (n > 24 || !pylontech::parse_frame(std::string_view(reinterpret_cast<const char*>(f.data()), n), frame)) return false;
    if (frame.version != 0x20 || frame.cid1 != 0x46 || frame.address < 1 || frame.address > 254) return false;
    return (frame.cid2 == 0x42 && frame.info.size() == 2) || (frame.cid2 == 0x47 && frame.info.empty());
  }
  // Modbus RTU: functions 03 and 04 (read registers), slaves 1 to 10, one register
  if (n == 8 && f[0] >= 1 && f[0] <= 10 && (f[1] == 0x03 || f[1] == 0x04)) {
    const std::uint16_t crc = drivers::crc16_modbus(f.data(), 6);
    return f[4] == 0x00 && f[5] == 0x01 && f[6] == static_cast<std::uint8_t>(crc) && f[7] == static_cast<std::uint8_t>(crc >> 8);
  }
  // DALY: A5 40 <data id 0x90..0x98> 08, eight zeros
  if (n == 13 && f[0] == 0xA5 && f[1] == 0x40 && f[2] >= 0x90 && f[2] <= 0x98 && f[3] == 0x08) return std::all_of(f.begin() + 4, f.begin() + 12, [](std::uint8_t b) { return b == 0; });
  // JBD: DD A5 (read; 5A writes) <03, 04 or 05> 00
  if (n == 7 && f[0] == 0xDD && f[1] == 0xA5 && f[2] >= 0x03 && f[2] <= 0x05 && f[3] == 0x00 && f[6] == 0x77) return true;
  // JK: command 06, read all data
  if (n == 21 && f[0] == 0x4E && f[1] == 0x57 && f[8] == 0x06 && f[9] == 0x03 && f[11] == 0x00) return f == drivers::JkDriver::request();
  // ANT-BMS: the two requests for the readings
  if (f[0] == 0x5A) return f == Bytes{0x5A, 0x5A, 0x00, 0x00, 0x01, 0x01};
  if (f[0] == 0x7E) return n == 10 && f[1] == 0xA1 && f[2] == 0x01 && f == ant::request(ant::Protocol::kNew);
  return false;
}

// The lock every question goes through right before it is sent: the standard one, and with `extended` (the extended level) the extended one too.
inline bool read_only(const Bytes& f, bool extended = false) { return read_only_standard(f) || (extended && read_only_extended(f)); }

// ---- what came back -----------------------------------------------------------------------------------------------------------------------------------------

// The protocol whose reply is inside `data`, or "" when none of them is (at a wrong speed the bytes are noise).
inline const char* recognise(const std::uint8_t* d, std::size_t n) {
  const auto contains = [d, n](std::string_view text) {
    return std::search(d, d + n, text.begin(), text.end(), [](std::uint8_t a, char b) { return a == static_cast<std::uint8_t>(b); }) != d + n;
  };
  for (std::size_t i = 0; i < n; ++i) {
    const std::uint8_t* p = d + i;
    const std::size_t left = n - i;
    if (p[0] == '(' || p[0] == '^') {
      for (std::size_t end = 3; end < left; ++end) {
        if (p[end] != '\r') continue;
        std::string text;
        voltronic::pi18::Kind kind;
        if (p[0] == '(' && (voltronic::parse_reply(p, end + 1, text) || voltronic::parse_reply_plain(p, end + 1, text) || voltronic::parse_reply_revo(p, end + 1, text))) return "Voltronic";
        if (p[0] == '^' && voltronic::pi18::parse_reply(p, end + 1, kind, text)) return "Voltronic PI17/PI18";
      }
    }
    if (left >= 5 && p[0] <= 247) {   // a Growatt BMS may be at slave 0 (all its DIP switches off)
      std::size_t whole = 0;
      if (p[1] == 0x83 || p[1] == 0x84) whole = 5;
      else if ((p[1] == 0x03 || p[1] == 0x04) && p[2] >= 2 && (p[2] & 1) == 0) whole = 5u + p[2];
      if (whole != 0 && whole <= left) {
        const std::uint16_t crc = drivers::crc16_modbus(p, whole - 2);
        if (p[whole - 2] == static_cast<std::uint8_t>(crc) && p[whole - 1] == static_cast<std::uint8_t>(crc >> 8)) return "Modbus";
      }
    }
    if (p[0] == '~' && left >= 18 && p[1] == '2') {   // (the ANT-BMS 7E A1 is not one) a frame of the RS485 protocol of a Pylontech battery: valid checksums and length
      for (std::size_t end = 17; end < left && end < 4200; ++end) {
        pylontech::Frame frame;
        if (p[end] == '\r' && pylontech::parse_frame(std::string_view(reinterpret_cast<const char*>(p), end + 1), frame)) return "Pylontech RS485";
      }
    }
    if (left >= 13 && p[0] == 0xA5 && p[1] == 0x01 && p[3] == 0x08) {
      unsigned sum = 0;
      for (std::size_t k = 0; k < 12; ++k) sum += p[k];
      if (static_cast<std::uint8_t>(sum) == p[12]) return "DALY";
    }
    if (left >= 7 && p[0] == 0xDD && p[1] >= 0x03 && p[1] <= 0x05 && left >= 7u + p[3] && p[6u + p[3]] == 0x77) return "JBD";
    if (left >= 11 && p[0] == 0x4E && p[1] == 0x57 && p[10] != 0x00) return "JK";
    if (left >= 20 && p[0] == 0xAA && p[1] == 0x55 && p[2] == 0xAA && p[3] == 0xFF) return "ANT-BMS";
    if (left >= 10 && p[0] == 0x7E && p[1] == 0xA1 && p[2] == 0x11) return "ANT-BMS";
    if (left >= 8 && p[0] == ':' && (p[1] == '1' || p[1] == '3' || p[1] == '4' || p[1] == '5')) {   // the reply to a ping (5), or "done", "unknown" and "error" (1, 3, 4): the checksum makes the frame add up to 0x55
      unsigned sum = static_cast<unsigned>(p[1] - '0');
      std::size_t k = 2;
      const auto digit = [](std::uint8_t c) { return c >= '0' && c <= '9' ? c - '0' : (c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1); };
      while (k + 1 < left && digit(p[k]) >= 0 && digit(p[k + 1]) >= 0) { sum += static_cast<unsigned>(digit(p[k]) * 16 + digit(p[k + 1])); k += 2; }
      if (k >= 6 && k < left && p[k] == '\n' && (sum & 0xFF) == 0x55) return "VE.Direct HEX";
    }
    if (left >= 8 && p[0] == ':' && p[1] == '7') {
      std::size_t k = 2;
      while (k < left && ((p[k] >= '0' && p[k] <= '9') || (p[k] >= 'A' && p[k] <= 'F'))) ++k;
      if (k >= 10 && k < left && p[k] == '\n') return "VE.Direct HEX";
    }
  }
  if (contains("\r\nPID\t") || contains("\r\nV\t") || contains("\r\nChecksum\t")) return "VE.Direct text";
  if (contains("pylon>") || contains("pylon_debug>") || contains("Command completed")) return "Pylontech console";
  return "";
}

// Bytes that are runs of ones and zeros, such as FC F0 E0 FF F8 00 80: no frame has them. They are what a line brings at the wrong speed (a byte read at half its speed or twice it comes out
// as a run of equal bits) or when nothing biases or ends the bus (noise on a floating pair). True when most of the bytes (7 in 10, at least 4 bytes) are one of the run bytes. Pure.
inline bool run_byte(std::uint8_t b) { return b == 0x00 || b == 0x80 || b == 0xC0 || b == 0xE0 || b == 0xF0 || b == 0xF8 || b == 0xFC || b == 0xFE || b == 0xFF; }
inline bool bit_runs(const std::uint8_t* d, std::size_t n) {
  if (n < 4) return false;
  std::size_t runs = 0;
  for (std::size_t i = 0; i < n; ++i) if (run_byte(d[i])) ++runs;
  return runs * 10 >= n * 7;
}
// One or two bytes, all of them runs: what a line nobody drives lets through now and then.
inline bool lone_runs(const std::uint8_t* d, std::size_t n) {
  if (n == 0 || n > 2) return false;
  for (std::size_t i = 0; i < n; ++i) if (!run_byte(d[i])) return false;
  return true;
}
inline bool bit_runs(const Bytes& b) { return bit_runs(b.data(), b.size()); }

// What the probe says about bytes that are runs of ones and zeros, in place of a bare "unreadable".
constexpr const char* kRunsHint = "bytes with runs of ones and zeros: looks like a different speed (try 4800/2400) or line noise (bias/termination of the bus, A/B, one battery only)";

constexpr const char* kNoiseHint = "line noise: bytes come while the node only listens (or only isolated bytes of ones and zeros) and nobody answers, so nobody is transmitting on this line";
constexpr const char* kNoiseChecks =
    "  Check, in this order:\n"
    "  (1) a common ground (GND) between the node and the battery (pin 2 of the RJ45 in Pylontech and Dyness)\n"
    "  (2) A/B and the pins\n"
    "  (3) that the cable is on the battery's RS-485 port, not CAN or the link port\n"
    "  (4) the address DIP switches\n"
    "  (5) bias and termination of the bus\n"
    "  (6) measure the voltage between A and B at rest with a multimeter: a line nobody drives and nothing biases floats near 0 V\n";

enum class Result : std::uint8_t { kNothing, kEcho, kUnknown, kAnswer };

struct Verdict {
  Result result = Result::kNothing;
  bool echo = false;             // our own bytes came back (a bridge between TX and RX, or a line that echoes)
  bool runs = false;             // for kUnknown: the bytes are mostly runs of ones and zeros (bit_runs)
  bool lone = false;             // for kUnknown: one or two bytes, all of them runs (lone_runs)
  const char* protocol = "";     // for kAnswer
};

// Tells our own bytes coming back (a bridge, an echo) from an answer.
inline Verdict judge(const Bytes& sent, const Bytes& got) {
  Verdict v;
  if (got.empty()) return v;
  std::size_t skip = 0;
  if (!sent.empty()) {
    while (got.size() - skip >= sent.size() && std::equal(sent.begin(), sent.end(), got.begin() + static_cast<std::ptrdiff_t>(skip))) { skip += sent.size(); v.echo = true; }
    // part of what was sent and nothing else
    if (!v.echo && got.size() >= 3 && got.size() < sent.size() && std::equal(got.begin(), got.end(), sent.begin())) { v.echo = true; skip = got.size(); }
  }
  if (skip >= got.size()) { v.result = Result::kEcho; return v; }
  v.protocol = recognise(got.data() + skip, got.size() - skip);
  v.result = v.protocol[0] != '\0' ? Result::kAnswer : Result::kUnknown;
  v.runs = v.result == Result::kUnknown && bit_runs(got.data() + skip, got.size() - skip);
  v.lone = v.result == Result::kUnknown && lone_runs(got.data() + skip, got.size() - skip);
  return v;
}

// Sixteen bytes a line, in hexadecimal with the printable characters beside them.
inline void hex_lines(const std::uint8_t* d, std::size_t n, std::string& out) {
  static const char kDigits[] = "0123456789ABCDEF";
  for (std::size_t at = 0; at < n; at += 16) {
    out += "      ";
    for (std::size_t i = at; i < at + 16; ++i) {
      if (i < n) { out += kDigits[d[i] >> 4]; out += kDigits[d[i] & 15]; out += ' '; }
      else out += "   ";
    }
    out += " |";
    for (std::size_t i = at; i < at + 16 && i < n; ++i) out += (d[i] >= 0x20 && d[i] <= 0x7E) ? static_cast<char>(d[i]) : '.';
    out += "|\n";
  }
}

// ---- the record ---------------------------------------------------------------------------------------------------------------------------------------------

// The text of a probe, kept in pieces so that it never needs one huge block. Not locked: whoever shares it between tasks locks around it.
class Log {
 public:
  static constexpr std::size_t kPiece = 4096;
  explicit Log(std::size_t capacity = 384 * 1024) : capacity_(capacity) {}
  // Adds text; when the record is full only what is `kept` (the summary) still goes in, and `truncated` says that steps are missing.
  void append(std::string_view text, bool kept = false) {
    if (!kept && size_ + text.size() > capacity_) { truncated_ = true; return; }
    while (!text.empty()) {
      if (pieces_.empty() || pieces_.back()->size() >= kPiece) { pieces_.push_back(std::make_unique<std::string>()); pieces_.back()->reserve(kPiece); }
      const std::size_t n = std::min(text.size(), kPiece - pieces_.back()->size());
      pieces_.back()->append(text.data(), n);
      text.remove_prefix(n);
      size_ += n;
    }
  }
  std::size_t size() const { return size_; }
  bool truncated() const { return truncated_; }
  // Copies up to `capacity` bytes starting at `from`; returns how many (0 at the end).
  std::size_t read(std::size_t from, char* out, std::size_t capacity) const {
    if (from >= size_) return 0;
    const std::string& piece = *pieces_[from / kPiece];   // every piece but the last is full
    const std::size_t at = from % kPiece, n = std::min(capacity, piece.size() - at);
    std::copy(piece.begin() + static_cast<std::ptrdiff_t>(at), piece.begin() + static_cast<std::ptrdiff_t>(at + n), out);
    return n;
  }
  std::string text() const {
    std::string out;
    out.reserve(size_);
    for (const auto& piece : pieces_) out += *piece;
    return out;
  }

 private:
  std::size_t capacity_, size_ = 0;
  bool truncated_ = false;
  std::vector<std::unique_ptr<std::string>> pieces_;
};

// ---- the probe ----------------------------------------------------------------------------------------------------------------------------------------------

struct Setup {
  int port = 1;                   // 1 to 10, for the record
  bool emulated = false;          // a software port: 8N1, normal polarity and the slow speeds only
  bool can_transmit = true;       // the port has a TX pin; with none it only listens. NOT the CAN bus of a battery (that has its own gate and switch, off by default): the node always sets this from the pins of the port
  int baud = 2400;                // the port's own settings, tried first
  bool invert = false;
  int max_baud = 115200;          // what the port can do at all: softuart::kMaxBaud for an emulated one
  bool inverter = false;          // an inverter port: kInverterMaxBaud at most unless `fast`
  bool fast = false;              // the person asked for the faster speeds too (only matters to an inverter port, and never past max_baud)
  bool extended = false;          // the person asked for the extended level: the questions of kExtended after the standard ones, with more time
  bool line_test = false;         // the person asked for the line test (core/line_test.hpp), off by default: no question at all, the line is held at a level for a multimeter. Only for an emulated port with TX
  bool own_rs485 = false;         // the port is the board's own RS-485 (port 12): the line test tells the voltage of A-B of its SP3485
  std::string version;            // of the firmware, for the record
};

struct Clock {
  std::function<std::uint64_t()> uptime_ms;
  std::function<std::string()> stamp;   // the time of day (or the time since the start) for the record
};

struct Found {
  const char* query = "";
  const char* protocol = "";
  int baud = 0;
  Format format = Format::k8N1;
  bool inverted = false;
};

enum class State : std::uint8_t { kRunning, kDone, kStopped, kTimeLimit };
inline const char* state_name(State s) { return s == State::kRunning ? "running" : s == State::kDone ? "done" : s == State::kStopped ? "stopped" : "time_limit"; }

struct Progress {
  State state = State::kRunning;
  std::size_t step = 0, total = 0;
  std::size_t combinations = 0;        // speed, format and polarity tried so far
  std::size_t sent = 0;                // questions sent
  std::uint32_t rx_bytes = 0, framing_errors = 0;
  std::size_t answers = 0, unknown = 0, echoes = 0;   // steps with each
  std::size_t runs = 0;                // steps with unexplained bytes that are runs of ones and zeros (a part of `unknown`)
  std::size_t lone = 0;                // steps with one or two unexplained bytes, all runs (a part of `unknown`)
  std::size_t listen_hits = 0;         // steps that only listen and still heard bytes: nobody was asked and something came
  std::vector<Found> found;            // the answers, the first of each protocol and settings
  std::vector<Found> noise;            // where bytes came that no protocol explains
  int baud = 0;                        // being tried now
  Format format = Format::k8N1;
  bool inverted = false;
  const char* query = "";
  // "answered", "noise" (bytes came while only listening, or only isolated run bytes: nobody transmits), "runs" (what came is mostly runs of ones and zeros), "bytes" (something came
  // that nothing explains), "echo" (only our own bytes) or "silent"
  const char* verdict() const {
    if (answers > 0) return "answered";
    if (unknown > 0) return (listen_hits > 0 || lone == unknown) ? "noise" : runs * 2 > unknown ? "runs" : "bytes";
    return echoes > 0 ? "echo" : "silent";
  }
};

class Probe {
 public:
  static constexpr std::uint64_t kActiveLimitMs = 8 * 60'000;    // time spent on the line
  static constexpr std::uint64_t kWallLimitMs = 20 * 60'000;     // and from start to end (a multiplexed line is shared with the other ports)
  static constexpr std::uint64_t kExtendedActiveLimitMs = 20 * 60'000;   // the same two limits at the extended level, which asks about a hundred questions more
  static constexpr std::uint64_t kExtendedWallLimitMs = 50 * 60'000;
  static constexpr std::uint64_t kListenMs = 1'500;
  static constexpr std::uint64_t kInverterWaitMs = 700;          // a Voltronic answer may take this long to begin
  static constexpr std::uint64_t kWaitMs = 300;
  static constexpr std::uint64_t kQuietMs = 200;                 // an answer is over after this much silence
  static constexpr std::uint64_t kStepLimitMs = 2'500;
  static constexpr std::size_t kMaxKept = 1024;                  // bytes of one step written in the record (all are counted)
  static constexpr std::size_t kMaxFound = 12;

  Probe(Setup setup, Clock clock) : setup_(std::move(setup)), clock_(std::move(clock)) {
    plan();
    progress_.total = steps_.size();
    started_ms_ = clock_.uptime_ms();
  }

  bool finished() const { return progress_.state != State::kRunning; }
  const Progress& progress() const { return progress_; }

  // The first lines of the record.
  std::string header() const {
    if (setup_.line_test) {
      std::string text = "A.R.M.O.R. solar node - serial port line test\n";
      text += "port " + std::to_string(setup_.port) + (setup_.emulated ? " (emulated)" : " (UART)") + ", firmware " + setup_.version + ", started " + clock_.stamp() + "\n";
      text += "evidence: simulator, nothing here has been measured on a board\n";
      if (linetest::allowed(setup_.emulated, setup_.can_transmit)) text += std::to_string(steps_.size()) + " steps of " + std::to_string(linetest::kTickMs / 1000) + " s\n\n" + linetest::instructions(setup_.port, setup_.own_rs485);
      else text += "REFUSED: " + linetest::refusal(setup_.emulated, setup_.can_transmit) + "\n";
      return text;
    }
    std::string out = "A.R.M.O.R. solar node - serial port probe\n";
    out += "port " + std::to_string(setup_.port) + (setup_.emulated ? " (emulated)" : " (UART)") + ", firmware " + setup_.version + ", started " + clock_.stamp() + "\n";
    out += "the port's own settings: " + std::to_string(setup_.baud) + " 8N1 " + (setup_.invert ? "inverted" : "normal") + "\n";
    out += "only reading questions are sent; " + std::to_string(steps_.size()) + " steps\n";
    if (setup_.extended) out += "extended level: " + std::to_string(extended_steps_) + " of those steps, after the standard ones, ask the questions of more makers (more inverter and battery protocols); evidence: simulator, nothing here has been tried on equipment\n";
    if (setup_.emulated) out += "an emulated port: 8N1 and normal polarity only, up to " + std::to_string(setup_.max_baud) + " baud\n";
    if (!setup_.can_transmit) out += "this port has no TX pin: it only listens\n";
    std::string tried, beyond, unasked;
    std::array<int, kBauds.size()> all = kBauds;
    std::sort(all.begin(), all.end());
    for (const int baud : all) {
      std::string& into = baud > setup_.max_baud ? beyond : (baud > top_baud() && baud != setup_.baud) ? unasked : tried;
      into += (into.empty() ? "" : ", ") + std::to_string(baud);
    }
    out += "speeds tried: " + tried + "\n";
    if (!beyond.empty()) out += "speeds skipped: " + beyond + " (this port reaches " + std::to_string(setup_.max_baud) + " baud at most)\n";
    if (!unasked.empty()) out += "speeds skipped: " + unasked + " (an inverter port, and the faster speeds were not asked for)\n";
    out += "\n";
    return out;
  }

  // Stops between two steps: nothing else is sent.
  void stop() { if (!finished()) progress_.state = State::kStopped; }

  // What a line has to do for the line test, and nothing else: hold a level (or, with kNone, let the line go) and listen. A line that cannot hold answers false.
  using HoldFn = std::function<bool(linetest::Hold)>;
  using ReadFn = std::function<std::size_t(std::uint8_t*, std::size_t, unsigned)>;

  // One tick (a second) of the line test, with its own limits; the line is let go whenever the test ends, by any way (done, stopped, time limit). Returns the lines for the record.
  std::string line_tick(const HoldFn& hold_fn, const ReadFn& read_fn, const std::atomic<bool>* cancel = nullptr) {
    std::string out;
    if (!finished()) {
      const std::uint64_t begun = clock_.uptime_ms();
      if (cancel != nullptr && cancel->load()) stop();
      else if (active_ms_ >= linetest::kActiveLimitMs || begun - started_ms_ >= linetest::kWallLimitMs) progress_.state = State::kTimeLimit;
      else if (at_ >= steps_.size()) progress_.state = State::kDone;
      else out = line_step(hold_fn, read_fn, cancel, begun);
    }
    if (finished()) hold_fn(linetest::Hold::kNone);
    return out;
  }
  bool line_test() const { return setup_.line_test; }

  // One step on the line: sets it, sends one question (or none), waits for what comes. Returns the lines for the record. `cancel` cuts the wait short.
  template <class Line>
  std::string step(Line& line, const std::atomic<bool>* cancel = nullptr) {
    std::string out;
    if (finished()) return out;
    const std::uint64_t begun = clock_.uptime_ms();
    if (cancel != nullptr && cancel->load()) { stop(); return out; }
    if (active_ms_ >= (setup_.extended ? kExtendedActiveLimitMs : kActiveLimitMs) || begun - started_ms_ >= (setup_.extended ? kExtendedWallLimitMs : kWallLimitMs)) { progress_.state = State::kTimeLimit; return out; }
    if (at_ >= steps_.size()) { progress_.state = State::kDone; return out; }
    const Step s = steps_[at_++];
    progress_.step = at_;
    progress_.baud = s.baud; progress_.format = s.format; progress_.inverted = s.inverted;
    const Query* query = s.query < 0 ? nullptr : &query_at(static_cast<std::size_t>(s.query));
    progress_.query = query == nullptr ? "listen only" : query->name;
    const std::string where = std::to_string(s.baud) + " " + format_name(s.format) + (s.inverted ? " inverted" : " normal");
    out += "#" + std::to_string(at_) + " " + clock_.stamp() + "  " + where + "  " + progress_.query + "\n";
    if (!line.configure(s.baud, s.inverted, s.format)) {
      out += "    the port cannot be set like this: skipped\n";
    } else {
      note_combination(s);
      line.discard();
      const std::uint32_t errors_before = line.framing_errors();
      const Bytes frame = query == nullptr ? Bytes() : build(*query);
      Bytes got;
      std::size_t count = 0;
      bool sent = true;
      if (query == nullptr) {
        out += "    sent: nothing\n";
      } else if (!read_only(frame, setup_.extended)) {       // cannot happen with the tables above; if it ever did, nothing goes out
        out += "    NOT sent: not a reading question\n";
        sent = false;
      } else {
        out += "    sent " + std::to_string(frame.size()) + " bytes:\n";
        hex_lines(frame.data(), frame.size(), out);
        sent = line.write(frame.data(), frame.size());
        if (sent) ++progress_.sent; else out += "    the port could not send it\n";
      }
      if (sent) receive(line, query, got, count, cancel);
      const std::uint32_t errors = line.framing_errors() - errors_before;
      progress_.framing_errors += errors;
      progress_.rx_bytes += static_cast<std::uint32_t>(count);
      const Verdict v = judge(frame, got);
      if (count == 0) out += "    received: nothing\n";
      else {
        out += "    received " + std::to_string(count) + " bytes";
        if (v.result == Result::kEcho) out += " - ECHO of what was sent (a bridge between TX and RX, or a line that echoes)";
        else if (v.result == Result::kAnswer) out += std::string(v.echo ? " - after an echo," : " -") + " ANSWER (" + v.protocol + ")";
        else if (v.runs) out += std::string(v.echo ? " - an echo and then " : " - ") + kRunsHint;
        else out += std::string(v.echo ? " - an echo and then bytes" : " - bytes") + " that no protocol explains";
        out += ":\n";
        hex_lines(got.data(), got.size(), out);
        if (count > got.size()) out += "      ... and " + std::to_string(count - got.size()) + " more bytes\n";
      }
      if (errors > 0) out += "    framing or parity errors: " + std::to_string(errors) + "\n";
      tally(s, query, v);
    }
    active_ms_ += clock_.uptime_ms() - begun;
    if (cancel != nullptr && cancel->load()) stop();
    else if (at_ >= steps_.size()) progress_.state = State::kDone;
    return out;
  }

  // The end of the record: what was found.
  std::string summary() const {
    const Progress& p = progress_;
    std::string out = "\nSUMMARY (port " + std::to_string(setup_.port) + ", " + clock_.stamp() + ")\n";
    if (setup_.line_test) {
      out += std::string("  line test ") + (p.state == State::kStopped ? "stopped by hand" : p.state == State::kTimeLimit ? "stopped at the time limit" : p.state == State::kDone ? "finished" : "still running") + ": " +
             std::to_string(p.step) + " of " + std::to_string(p.total) + " steps; nothing was sent to any equipment; the line is let go\n";
      if (!linetest::allowed(setup_.emulated, setup_.can_transmit)) return out + "  refused: " + linetest::refusal(setup_.emulated, setup_.can_transmit);
      out += "  bytes heard while the line was held: " + std::to_string(p.rx_bytes) + "\n";
      out += setup_.own_rs485 ? "  A-B changed sign between mark and break: the signal reaches where you measured, so a silent battery is a protocol fault.\n"
                                "  A-B did not change: wiring fault between the SP3485 and the RJ45 (measure at the SP3485 pins to find where).\n"
                                "  A-B changed with the signs reversed: A and B are swapped; swap them.\n"
                              : "  the voltage followed the two phases: the node drives the line.\n  it did not: fault in the wiring or the pins of the port.\n";
      return out;
    }
    out += std::string("  ") + (p.state == State::kStopped ? "stopped by hand" : p.state == State::kTimeLimit ? "stopped at the time limit" : p.state == State::kDone ? "every step done" : "still running") + ": "
           + std::to_string(p.step) + " of " + std::to_string(p.total) + " steps, " + std::to_string(p.combinations) + " combinations of speed, format and polarity, " + std::to_string(p.sent) + " questions sent\n";
    out += "  bytes received: " + std::to_string(p.rx_bytes) + "; framing or parity errors: " + std::to_string(p.framing_errors) + "\n";
    out += "  steps with an answer: " + std::to_string(p.answers) + "; with unexplained bytes: " + std::to_string(p.unknown) + "; with only an echo: " + std::to_string(p.echoes) + "\n";
    for (const Found& f : p.found) out += std::string("  ANSWERED ") + f.query + " at " + std::to_string(f.baud) + " " + format_name(f.format) + (f.inverted ? " inverted" : " normal") + " (" + f.protocol + ")\n";
    for (const Found& f : p.noise) out += std::string("  bytes at ") + std::to_string(f.baud) + " " + format_name(f.format) + (f.inverted ? " inverted" : " normal") + " after " + f.query + "\n";
    if (p.answers == 0 && p.unknown == 0 && p.echoes == 0) out += "  NOT ONE BYTE in " + std::to_string(p.combinations) + " combinations\n  This is wiring, not a protocol: a wrong speed or protocol would still bring bytes or framing errors.\n  The test cannot tell whether A and B are swapped (the silence is the same). Check, in this order:\n"
                                                                    "  (1) swap A and B (the A/B polarity is the most frequent cause; this test cannot detect it)\n"
                                                                    "  (2) the RJ45 pins of the battery (Pylontech and Dyness: pin 1 = 485A, pin 2 = GND, pin 3 = 485B, as in the maker's manual; for other brands, their manual)\n"
                                                                    "  (3) the address DIP switches\n"
                                                                    "  (4) that the cable is on the battery's RS-485 port, not CAN or the link port\n"
                                                                    "  (5) connect one battery only, first\n"
                                                                    "  (6) restart the battery after each change\n";
    else if (p.answers == 0 && p.unknown == 0) out += "  only an ECHO: the node hears itself (a bridge between TX and RX) and nothing else\n";
    else if (p.answers == 0 && std::string_view(p.verdict()) == "noise") out += std::string("  ") + kNoiseHint + "\n" + kNoiseChecks;
    else if (p.answers == 0 && std::string_view(p.verdict()) == "runs") out += std::string("  ") + kRunsHint + "\n";
    return out;
  }

 private:
  struct Step {
    int baud;
    Format format;
    bool inverted;
    int query;   // index in kQueries, -1: only listen
  };

  // One tick of the line test: holds the line at the step's level for linetest::kTickMs and listens meanwhile. No byte is ever written: the only things done to the line are `hold` and `read`.
  std::string line_step(const HoldFn& hold_fn, const ReadFn& read_fn, const std::atomic<bool>* cancel, std::uint64_t begun) {
    std::string out;
    const int index = static_cast<int>(at_);
    const linetest::Hold hold = linetest::hold_of_step(index);   // the level of this step: a line test has no other thing in a step
    ++at_;
    progress_.step = at_;
    progress_.baud = setup_.baud;
    progress_.query = hold == linetest::Hold::kMark ? "line test: mark" : "line test: break";
    if (index % linetest::kStepsPerPhase == 0) out += "#" + std::to_string(at_) + " " + clock_.stamp() + "  " + linetest::phase_line(index / (2 * linetest::kStepsPerPhase) + 1, hold, setup_.own_rs485);
    if (!hold_fn(hold)) {
      out += "    the port could not hold the line: stopped, nothing was driven\n";
      progress_.state = State::kStopped;
      return out;
    }
    std::uint8_t buffer[64];
    std::size_t heard = 0;
    for (std::uint64_t now = clock_.uptime_ms(); now < begun + linetest::kTickMs; now = clock_.uptime_ms()) {
      if (cancel != nullptr && cancel->load()) break;
      heard += read_fn(buffer, sizeof buffer, 20);
    }
    progress_.rx_bytes += static_cast<std::uint32_t>(heard);
    if (index % linetest::kStepsPerPhase == linetest::kStepsPerPhase - 1) out += "    end of the phase: read the multimeter now" + std::string(heard > 0 ? " (bytes heard in the last second: " + std::to_string(heard) + ")" : "") + "\n";
    active_ms_ += clock_.uptime_ms() - begun;
    if (cancel != nullptr && cancel->load()) stop();
    else if (at_ >= steps_.size()) progress_.state = State::kDone;
    return out;
  }

  // the fastest speed this probe goes to
  int top_baud() const { return setup_.inverter && !setup_.fast ? std::min(setup_.max_baud, kInverterMaxBaud) : setup_.max_baud; }

  void plan() {
    // the line test has no question and no speed: only the level the line is held at, and only where the line can be held (an emulated port with a TX pin); anywhere else it has no step
    if (setup_.line_test) {
      if (linetest::allowed(setup_.emulated, setup_.can_transmit))
        for (int i = 0; i < linetest::kSteps; ++i) steps_.push_back({setup_.baud, Format::k8N1, false, -1});   // only their number counts: line_step takes the level from the index
      return;
    }
    std::vector<int> bauds;
    const auto add_baud = [this, &bauds](int baud) {
      // the port's own speed is the person's choice: tried whenever the port can do it
      if (baud >= 1200 && (baud <= top_baud() || (baud == setup_.baud && baud <= setup_.max_baud)) && std::find(bauds.begin(), bauds.end(), baud) == bauds.end()) bauds.push_back(baud);
    };
    add_baud(setup_.baud);
    for (const int baud : kBauds) add_baud(baud);
    std::vector<bool> polarities{!setup_.emulated && setup_.invert};
    if (!setup_.emulated) polarities.push_back(!polarities.front());
    std::vector<Format> others;
    if (!setup_.emulated) others = {Format::k8E1, Format::k8N2};
    // first only listening: whoever talks by itself is heard before anything is sent
    for (const int baud : bauds) for (const bool inverted : polarities) steps_.push_back({baud, Format::k8N1, inverted, -1});
    if (!setup_.can_transmit) {
      for (const Format format : others) for (const int baud : bauds) for (const bool inverted : polarities) steps_.push_back({baud, format, inverted, -1});
      return;
    }
    for (const int baud : bauds)
      for (const bool inverted : polarities)
        for (std::size_t q = 0; q < kQueries.size(); ++q)
          if (asked_at(kQueries[q], baud, inverted)) steps_.push_back({baud, Format::k8N1, inverted, static_cast<int>(q)});
    for (const Format format : others)
      for (const int baud : bauds)
        for (std::size_t q = 0; q < kQueries.size(); ++q)
          if (kQueries[q].core) steps_.push_back({baud, format, polarities.front(), static_cast<int>(q)});
    // the extended level goes last, so that what is likeliest is asked first: each extra question at the speed or speeds its document gives, in the port's polarities, 8N1
    if (setup_.extended) {
      const std::size_t before = steps_.size();
      for (std::size_t k = 0; k < kExtendedCount; ++k)
        for (const int baud : {kExtended[k].baud, kExtended[k].baud2})
          if (baud >= 1200 && (baud <= top_baud() || (baud == setup_.baud && baud <= setup_.max_baud)) && baud <= setup_.max_baud)
            for (const bool inverted : polarities) steps_.push_back({baud, Format::k8N1, inverted, static_cast<int>(kQueries.size() + k)});
      extended_steps_ = steps_.size() - before;
    }
  }

  template <class Line>
  void receive(Line& line, const Query* query, Bytes& got, std::size_t& count, const std::atomic<bool>* cancel) {
    const bool inverter = query != nullptr && (query->family == Family::kVoltronicCrc || query->family == Family::kVoltronicPlain || query->family == Family::kPi18 || query->family == Family::kPi17);
    const std::uint64_t begun = clock_.uptime_ms();
    std::uint64_t deadline = begun + (query == nullptr ? kListenMs : inverter ? kInverterWaitMs : kWaitMs);
    std::uint8_t buffer[64];
    for (std::uint64_t now = begun; now < deadline; now = clock_.uptime_ms()) {
      if (cancel != nullptr && cancel->load()) return;
      const std::size_t n = line.read(buffer, sizeof buffer, 20);
      if (n == 0) continue;
      count += n;
      for (std::size_t i = 0; i < n && got.size() < kMaxKept; ++i) got.push_back(buffer[i]);
      if (query != nullptr) deadline = std::min(clock_.uptime_ms() + kQuietMs, begun + kStepLimitMs);
    }
  }

  void note_combination(const Step& s) {
    const std::uint32_t key = static_cast<std::uint32_t>(s.baud) * 8u + static_cast<std::uint32_t>(s.format) * 2u + (s.inverted ? 1u : 0u);
    if (std::find(combinations_.begin(), combinations_.end(), key) == combinations_.end()) combinations_.push_back(key);
    progress_.combinations = combinations_.size();
  }

  void tally(const Step& s, const Query* query, const Verdict& v) {
    Found f{query == nullptr ? "listen only" : query->name, v.protocol, s.baud, s.format, s.inverted};
    const auto same = [&f](const Found& g) { return g.baud == f.baud && g.format == f.format && g.inverted == f.inverted && std::string_view(g.protocol) == f.protocol; };
    if (v.echo) ++progress_.echoes;
    if (v.result == Result::kAnswer) {
      ++progress_.answers;
      if (progress_.found.size() < kMaxFound && std::none_of(progress_.found.begin(), progress_.found.end(), same)) progress_.found.push_back(f);
    } else if (v.result == Result::kUnknown) {
      ++progress_.unknown;
      if (v.runs) ++progress_.runs;
      if (v.lone) ++progress_.lone;
      if (query == nullptr) ++progress_.listen_hits;
      if (progress_.noise.size() < kMaxFound && std::none_of(progress_.noise.begin(), progress_.noise.end(), same)) progress_.noise.push_back(f);
    }
  }

  Setup setup_;
  Clock clock_;
  std::vector<Step> steps_;
  std::vector<std::uint32_t> combinations_;
  std::size_t extended_steps_ = 0;   // how many of the steps are the extended level's
  Progress progress_;
  std::size_t at_ = 0;
  std::uint64_t started_ms_ = 0, active_ms_ = 0;
};

}  // namespace armor::solar::probe
