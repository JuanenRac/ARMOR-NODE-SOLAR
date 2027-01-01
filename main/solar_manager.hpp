// ARMOR-NODE-SOLAR - the ports at work: one task per enabled port opens it, asks its equipment (core/poller.hpp) and hands every whole reading to the broker link.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <cstddef>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/battery_history.hpp"
#include "core/battery_ops.hpp"
#include "core/pylontech.hpp"
#include "core/battery_runner.hpp"
#include "core/port_probe.hpp"
#include "core/solar_config.hpp"

namespace armor::manager {

// A job on a Pylontech battery's console (core/battery_ops.hpp), run by the port's own task: the port's readings wait while it runs. The plan is the checked one; the password is the node's
// own setting. `on_done` is called by the port's task when the job ends, `on_progress` now and then while it runs.
struct BatteryJob {
  solar::battery::Plan plan;
  std::string secret;
  std::shared_ptr<const std::vector<std::uint8_t>> image;   // a firmware update's image, staged beforehand
  std::atomic<bool> cancel{false};          // asked to stop (honoured between two steps, and never in the middle of a sequence that must not be cut)
  std::atomic<bool> committed{false};       // the port's task says: from now on it cannot be cancelled
  std::function<void(const solar::battery::RunResult&)> on_done;
  std::function<void(const solar::battery::RunResult&)> on_progress;
};

// What the port knows about its battery from its last reading, for the preconditions of a write.
struct BatteryPortFacts {
  bool pylontech = false;
  bool present = false;
  bool slave = false;          // the console answered with the sheet of one battery of a stack
  bool critical_alarm = false;
  long current_ma = 0;
  std::string chemistry = "lfp";   // of the port's settings: the ranges a limit may be written in
  int cells = 0;
};
BatteryPortFacts battery_port_facts(std::size_t index);
// Hands a job to the port (0 to 9). Returns "" when it was accepted, or why not: no_port, not_pylontech, busy.
std::string start_battery_job(std::size_t index, std::shared_ptr<BatteryJob> job);
// Asks the job running on the port to stop. False when there is none or it can no longer be cancelled.
bool cancel_battery_job(std::size_t index);

using Publish = std::function<void(const std::string& topic, const std::string& payload)>;

// Starts a task for every enabled port (in the mux profile, one for every group that has an enabled port: the ports of a group take turns on its UART). `publish` gets each reading (topic, JSON).
void start(const config::Settings& settings, Publish publish);

struct PortStatus {
  int number = 0;             // 1 to 10
  bool enabled = false;
  bool rs485_frames = false;  // a Pylontech port read by RS485 frames: no console, so nothing is typed or written there
  bool soft = false;
  std::string kind, name;
  int baud = 0, rx = -1, tx = -1, de = -1, poll_s = 0;
  int group = -1;             // the mux profile: the group of ports this one belongs to (0 to 2: A, B, C), or -1 when the port has pins of its own
  int channel = 0;            // ... and its channel on the group's multiplexer
  bool invert = false;        // the port's line is flipped
  bool usb = false;           // read through the chip's native USB, not through pins (core/usb_hid_link.hpp)
  std::string state;          // disabled, starting, error, waiting, reporting, silent, garbled, listening, probing
  std::string error;          // why the port did not open, or the last error of an exchange
  std::string detail;   // what the equipment said besides the readings (an ANT-BMS: the protocol and its MOSFET codes)
  std::string cause, sample;   // a port that is "garbled": what its bytes look like (core/port_diag.hpp) and the last ones, in hexadecimal
  int slave_module = 0;        // cause "slave": the place of that battery in its stack
  std::uint32_t bytes_rx = 0, bytes_tx = 0, replies_ok = 0, replies_bad = 0, timeouts = 0, readings = 0, overruns = 0, framing_errors = 0;
};
PortStatus status(std::size_t index);

// Reading the settings of an ANT-BMS (its model, its version, its protection and balancing values): READ ONLY, one operation at a time per port, run by the port's own task.
struct BmsSettingsStatus {
  std::string state = "idle";   // idle, running, done, error
  std::string error;             // when state is error: silent
  std::size_t step = 0, total = 0;
  std::string result;            // when state is done: the JSON of ant::SettingsReader::result_json()
};
// Starts it on port `index` (0 to 9). Returns "" when it started, or why not: no_port, not_ant, protocol_unknown (the BMS has not answered yet), old_protocol (this BMS
// has no settings request here) or busy.
std::string start_bms_settings(std::size_t index);
BmsSettingsStatus bms_settings(std::size_t index);

// Asking a Pylontech battery's console one question that only reads (core/console_probe.hpp), from the panel: what the battery answers is shown as it came. One at a time per port,
// run by the port's own task, which pauses its readings meanwhile. Returns "" when it started, or why not: no_port, not_pylontech, not_allowed, busy.
struct ConsoleStatus {
  std::string state = "idle";   // idle, running, done, error
  std::string command;          // what was asked, as it went on the wire
  std::string text;             // what the battery answered (what came, when it did not finish)
  std::string error;            // when state is error: timeout
  bool truncated = false;
};
std::string start_console(std::size_t index, const std::string& command);
ConsoleStatus console_status(std::size_t index);

// Reading the history a Pylontech battery keeps itself (core/battery_history.hpp), asked by the server: run once by the port's own task between two readings, which wait meanwhile, and
// answered in pieces on armor/solar/<node>/history/result as they are read. Returns "" when it was taken, or why not: no_port, not_pylontech, busy (the answer to the server says so).
std::string start_history(std::size_t index, const solar::history::Request& request, const solar::history::Limits& limits);

// The owner forgets the battery modules of a Pylontech port that do not answer (core/module_absence.hpp): they leave its list and its totals at once, and the settings saved for the port
// are not touched. Run by the port's own task on its next turn. Returns "" when it was asked, or why not: no_port, not_pylontech.
std::string forget_absent_modules(std::size_t index);

// The probe of a port (core/port_probe.hpp), a diagnosis launched by hand: every speed, format and polarity the port can do with every READING question the node knows, and a record of
// all of it. One at a time on the node, run by the port's own task: that port's readings wait, the others go on, and the port is set back as it was when it ends (a restart sets it back too,
// nothing of it is stored in the settings). The record stays in the external memory until the next probe; its summary also survives a restart (not a power cut).
struct ProbeStatus {
  int port = 0;                      // 1 to 10; 0: no probe since the node started
  bool fast = false;                 // the faster speeds were asked for
  bool extended = false;             // the extended level was asked for: the questions of more makers after the standard ones
  bool line_test = false;            // the line test was asked for (core/line_test.hpp): no question, the line is held at a level for a multimeter
  solar::probe::Progress progress;
  std::uint64_t elapsed_ms = 0;
  std::size_t log_size = 0;
  bool truncated = false;
  std::string previous;              // the summary left by the last probe before the node restarted ("" when none)
};
// Returns "" when it started, or why not: no_port, port_off, busy, no_memory, and for the line test (off unless asked) line_not_available (not an emulated port) or no_tx.
std::string start_probe(std::size_t index, bool fast, bool extended = false, bool line_test = false);
// False when none is running.
bool stop_probe();
ProbeStatus probe_status();
// Copies up to `capacity` bytes of the record from `from`; returns how many (0 at the end).
std::size_t probe_log_read(std::size_t from, char* out, std::size_t capacity);

// The last bytes a port received, as hexadecimal lines with the printable characters beside them.
std::string raw_dump(std::size_t index);

// The capture of the exchanges of the polling (core/frame_capture.hpp): turned on or off and sized by the settings, applies at once; the text has one FRAME line per entry.
void set_capture(bool enabled, int frames);
std::string capture_text();
std::string capture_json();
void capture_clear();

// What the equipment of a port (0 to 10) answered about itself, as a JSON array ("" while nothing).
std::string equipment_replies(std::size_t index);
// The battery on CAN, for the summary, its alerts and its LED: `module` is nullptr while it says nothing; `fell_silent` then says it did speak before.
void note_can(const std::string& device, const solar::pylontech::Module* module, bool fell_silent);

// The last whole reading of a port (0 to 9) as the JSON the node publishes, or nullptr when it has none. It is shared, never copied: a stack of eight batteries is some 15 kB.
std::shared_ptr<const std::string> reading(std::size_t index);

}  // namespace armor::manager
