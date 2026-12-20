// ARMOR-NODE-SOLAR - the names of the fault bits of a battery management system, as the flags of a module carry them (at most sixteen characters each).
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// DALY, data id 0x98: seven bytes. The first four are pairs of bits, level one (a warning) and level two (a protection); the next three are single faults. The layout is that of
// the maker's public UART/RS485 protocol document; it has not been checked against a board.
#pragma once
#include <cstdint>

namespace armor::solar::bms_faults {

struct DalyLevel { std::uint8_t byte, bit; const char* warning; const char* protection; };   // bit: level one; bit + 1: level two
struct DalySingle { std::uint8_t byte, bit; const char* name; };

inline constexpr DalyLevel kDalyLevels[] = {
    {0, 0, "CellVoltHigh", "CellOverVolt"},   {0, 2, "CellVoltLow", "CellUnderVolt"},     {0, 4, "PackVoltHigh", "PackOverVolt"},
    {0, 6, "PackVoltLow", "PackUnderVolt"},   {1, 0, "ChgTempHigh", "ChgOverTemp"},       {1, 2, "ChgTempLow", "ChgUnderTemp"},
    {1, 4, "DsgTempHigh", "DsgOverTemp"},     {1, 6, "DsgTempLow", "DsgUnderTemp"},       {2, 0, "ChgCurrentHigh", "ChgOverCurrent"},
    {2, 2, "DsgCurrentHigh", "DsgOverCurrent"}, {2, 4, "SocHigh", "SocTooHigh"},          {2, 6, "SocLow", "SocTooLow"},
    {3, 0, "CellDiffHigh", "CellDiffFault"},  {3, 2, "TempDiffHigh", "TempDiffFault"}};

inline constexpr DalySingle kDalySingles[] = {
    {4, 0, "ChgMosOverTemp"},  {4, 1, "DsgMosOverTemp"},  {4, 2, "ChgMosSensor"},   {4, 3, "DsgMosSensor"},   {4, 4, "ChgMosStuck"},    {4, 5, "DsgMosStuck"},
    {4, 6, "ChgMosOpen"},      {4, 7, "DsgMosOpen"},      {5, 0, "FrontEndError"},  {5, 1, "CellDropOff"},    {5, 2, "TempSensorError"}, {5, 3, "EepromError"},
    {5, 4, "ClockError"},      {5, 5, "PrechargeFail"},   {5, 6, "VehicleComm"},    {5, 7, "InternalComm"},   {6, 0, "CurrentSensor"},  {6, 1, "VoltSensor"},
    {6, 2, "ShortCircuit"},    {6, 3, "LowVoltNoChg"}};

// Calls `warn(name)` and `fault(name)` for every bit set. A pair with its level two set tells only the protection.
template <typename Warn, typename Fault>
inline void daly(const std::uint8_t* d, Warn warn, Fault fault) {
  for (const DalyLevel& l : kDalyLevels) {
    if ((d[l.byte] >> (l.bit + 1)) & 1) fault(l.protection);
    else if ((d[l.byte] >> l.bit) & 1) warn(l.warning);
  }
  for (const DalySingle& s : kDalySingles) if ((d[s.byte] >> s.bit) & 1) fault(s.name);
}

}  // namespace armor::solar::bms_faults
