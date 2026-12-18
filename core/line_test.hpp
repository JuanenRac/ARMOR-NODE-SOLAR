// ARMOR-NODE-SOLAR - the line test of a serial port, a check for a multimeter: the node holds the line of an emulated port at one fixed level for a while and then at the opposite one, so
// that the owner can measure the voltage of the pair (A-B of an RS-485 line) with a multimeter and tell a wiring fault from a protocol fault.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
//
// It sends no frame of any protocol and writes nothing to any equipment: the only thing the node does is to keep its TX pin high (mark, the idle level of a UART) or low (break), with the
// direction pin of an RS-485 transceiver (DE with /RE) on, so that the transceiver drives the pair. It is only for an emulated port that has a TX pin (the board's own RS-485, port 12,
// and the other emulated ports); a hardware UART and the ports behind the multiplexer are refused. It has its own time limit and it lets the line go whenever it ends, by any way.
//
// Nothing here has been measured on a board: the voltages named are those of the data sheet of the SP3485 (3.3 V RS-485 transceiver of the base board) and the test is evidence=simulator.
#pragma once
#include <cstdint>
#include <string>

namespace armor::solar::linetest {

enum class Hold : std::uint8_t { kNone = 0, kMark = 1, kBreak = 2 };   // kNone: let the line go (TX idle high, DE off)

constexpr std::uint64_t kPhaseMs = 15'000;           // how long the line is held at each level
constexpr std::uint64_t kTickMs = 1'000;             // one step of the probe: short, so that the task of the port keeps beating and a stop is heard at once
constexpr int kRounds = 2;                           // mark then break, this many times: the owner can measure twice
constexpr int kStepsPerPhase = static_cast<int>(kPhaseMs / kTickMs);
constexpr int kSteps = kRounds * 2 * kStepsPerPhase;
constexpr std::uint64_t kActiveLimitMs = 2 * 60'000;   // time spent holding the line: the whole test takes kSteps ticks (a minute) and never more than this
constexpr std::uint64_t kWallLimitMs = 150'000;        // and from start to end

// Holds (or, with kNone, lets go) the line of a line that can do it (a `Line` with `bool hold(Hold)`); a line that cannot (a hardware UART, the line of a multiplexed group, every
// stand-in of the other tests) answers false, so that nothing is ever driven there.
template <class Line>
auto hold_line(Line& line, Hold h, int) -> decltype(static_cast<bool>(line.hold(h))) { return line.hold(h); }
template <class Line>
bool hold_line(Line&, Hold, long) { return false; }

// Only an emulated port with a TX pin: the only ones whose line the firmware can hold at a level.
inline bool allowed(bool emulated, bool can_transmit) { return emulated && can_transmit; }

inline const char* hold_name(Hold h) { return h == Hold::kMark ? "mark" : h == Hold::kBreak ? "break" : "released"; }

// The level of the step `index` (0 based) of a test: mark and break by turns, kStepsPerPhase ticks each, kRounds times.
inline Hold hold_of_step(int index) { return (index / kStepsPerPhase) % 2 == 0 ? Hold::kMark : Hold::kBreak; }

// What the owner has to see on the multimeter in each phase, one line.
inline std::string expectation(Hold h, bool own_rs485) {
  if (own_rs485) return h == Hold::kMark ? "A-B must read POSITIVE (about +1.5 V or more, up to about +3.3 V; less when a termination loads the pair)"
                                         : "A-B must read NEGATIVE (about -1.5 V or less, down to about -3.3 V)";
  return h == Hold::kMark ? "the TX pin must read about +3.3 V against GND (and, behind an RS-485 transceiver driven by the node, A-B positive)"
                          : "the TX pin must read about 0 V against GND (and, behind an RS-485 transceiver driven by the node, A-B negative)";
}

// The explanation at the start of the record: what is done, what is not, what to measure and where.
inline std::string instructions(int port, bool own_rs485) {
  std::string out;
  out += "LINE TEST for a multimeter, port " + std::to_string(port) + (own_rs485 ? " (the board's own RS-485)" : " (an emulated port)") + "\n";
  out += "The node holds the line at one fixed level for " + std::to_string(kPhaseMs / 1000) + " s, then at the opposite level for " + std::to_string(kPhaseMs / 1000) + " s, " + std::to_string(kRounds) + " times (" +
         std::to_string(kRounds * 2 * kPhaseMs / 1000) + " s in all).\n";
  out += "NOTHING is sent: no frame of any protocol and nothing written to any battery or inverter; only the level of the TX pin changes";
  out += own_rs485 ? " (the SP3485: TX = DI on GPIO 9, DE with /RE on GPIO 11, switched on while the line is held).\n" : " (and the DE pin of the port, when it has one, is switched on while the line is held).\n";
  if (own_rs485) {
    out += "Measure the DC voltage between A and B (red lead on A, black lead on B) at the RJ45 end of the cable, the end that goes to the battery (Pylontech and Dyness: pin 1 = 485A, pin 3 = 485B, pin 2 = GND), with the battery connected or not.\n";
    out += "  MARK phase (the idle state of the line, TX high): " + expectation(Hold::kMark, true) + ".\n";
    out += "  BREAK phase (TX low): " + expectation(Hold::kBreak, true) + ".\n";
    out += "How to read it:\n";
    out += "  (1) the voltage changes sign between the two phases: the node's signal reaches the end of the cable you measured; if the battery still says nothing, the fault is of protocol (speed, address, dialect, mode and DIP switches of the battery), not of wiring between the SP3485 and the RJ45.\n";
    out += "  (2) the voltage does not change (about 0 V in both phases, or the same sign in both): the fault is in the wiring between the SP3485 and the RJ45 (A and B not on the pins, a broken or cold joint, the wrong socket, DE not driven, a short). Measure again at the A and B pins of the SP3485: if it changes there and not at the RJ45, the fault lies between the two.\n";
    out += "  (3) the voltage changes but with the opposite signs (negative in mark): the pair reaches the end but with A and B reversed with respect to the transceiver; makers name the two wires in different ways, so swap A and B and run the probe again.\n";
  } else {
    out += "Measure the DC voltage of the TX pin of the port against GND (and, if an RS-485 transceiver whose DE pin the node drives is wired to it, between A and B).\n";
    out += "  MARK phase (the idle state of the line, TX high): " + expectation(Hold::kMark, false) + ".\n";
    out += "  BREAK phase (TX low): " + expectation(Hold::kBreak, false) + ".\n";
    out += "How to read it: if the voltage follows the two phases, the node drives the line and a silent equipment is a matter of protocol or of the equipment; if it does not, the fault is in the wiring or the pins of the port.\n";
  }
  out += "A multimeter shows the average of the level and takes a second to settle: read it in the last seconds of each phase. The test can be run again as often as needed and it can be stopped at any time; the line is let go whenever it ends.\n\n";
  return out;
}

// The line of the record at the start of a phase.
inline std::string phase_line(int round, Hold h, bool own_rs485) {
  std::string out = "ROUND " + std::to_string(round) + " of " + std::to_string(kRounds) + ", " + (h == Hold::kMark ? "MARK (idle, TX high)" : "BREAK (TX low)") + " for " + std::to_string(kPhaseMs / 1000) + " s: ";
  out += expectation(h, own_rs485) + "\n";
  return out;
}

// What was refused, when the port cannot do it.
inline std::string refusal(bool emulated, bool can_transmit) {
  if (!emulated) return "the line test is only for the emulated ports (the board's own RS-485, port 12, and the other emulated ports): this port is a hardware UART or sits behind the multiplexer. Nothing was driven.\n";
  if (!can_transmit) return "this port has no TX pin: there is nothing to hold. Nothing was driven.\n";
  return "";
}

}  // namespace armor::solar::linetest
