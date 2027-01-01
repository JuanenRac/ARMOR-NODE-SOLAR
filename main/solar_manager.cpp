// ARMOR-NODE-SOLAR - the ports at work.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// One task per enabled port: it opens the port, asks its equipment whenever the poller says so, feeds the poller what arrives and hands every whole reading to
// the broker link. A port that cannot be opened says why (pins, speed, driver) and stays out of the way of the others. Nothing here has run on a board.
#include "solar_manager.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <string_view>
extern "C" {
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
}
#include "core/ant_settings.hpp"
#include "core/console_probe.hpp"
#include "core/console_wake.hpp"
#include "core/mux_group.hpp"
#include "core/poller.hpp"
#include "core/port_leds.hpp"
#include "core/soft_uart.hpp"
#include "core/solar_system.hpp"
#include "mqtt_link.hpp"
#include "node_guard.hpp"
#include "mux_board.hpp"
#include "port_leds_hw.hpp"
#include "network.hpp"
#include "status_led_hw.hpp"
#include "psram_mem.hpp"
#include "psram_new.hpp"
#include "service_mode.hpp"
#include "uart_ports.hpp"
#include "usb_port.hpp"

namespace armor::manager {
namespace {
constexpr char kTag[] = "armor-ports";

struct Slot {
  std::mutex lock;
  PortStatus status;
  std::shared_ptr<const std::string> reading;   // the last whole reading (JSON)
  BatteryPortFacts facts;                       // of that reading, for the preconditions of a write
  std::string raw;
  std::atomic<std::uint64_t> raw_wanted_until_ms{0};   // the dump is only made while the panel is looking at it (see raw_dump)
  std::string node_id;
  config::PortConfig config;
  std::size_t index = 0;
  // the ANT-BMS settings operation: asked by the web server, run by the port's task
  std::atomic<bool> settings_requested{false};
  bool ant_new_protocol = false;
  BmsSettingsStatus settings;
  // the console question asked from the panel
  std::atomic<bool> console_requested{false};
  ConsoleStatus console;
  // the history the battery keeps itself, asked by the server (core/battery_history.hpp)
  std::atomic<bool> history_requested{false};
  bool history_running = false;
  solar::history::Request history_request;
  solar::history::Limits history_limits;
  // a battery maintenance job (core/battery_ops.hpp), handed over by battery_maintenance.cpp and run by the port's task
  std::atomic<bool> battery_requested{false};
  std::shared_ptr<BatteryJob> battery_job;
  bool battery_running = false;
  // the probe of this port, and whether a task holds the port open
  std::atomic<bool> probe_requested{false};
  // the owner asked to forget the battery modules that do not answer (core/module_absence.hpp): done by the port's task, which owns the poller
  std::atomic<bool> forget_requested{false};
  bool open = false;
  std::string replies;                 // what the equipment answered about itself, as JSON (core/reply_book.hpp)
  std::uint32_t replies_version = 0;
};
std::array<Slot, config::kSlotCount> g_slots;
config::UsbHost g_usb;
// The native USB stays a console and a way to flash for this long after a start, before it becomes a host.
constexpr unsigned kUsbHostDelayMs = 15000;
Publish g_publish;

std::uint64_t uptime_ms() { return static_cast<std::uint64_t>(esp_timer_get_time()) / 1000ULL; }

// A battery module that stopped answering was counted out of the stack, or one that was out answers again: said once in the log of the node (the reading itself carries `absent`).
void note_absence(const Slot& slot, solar::Poller& poller) {
  const std::uint32_t gone = poller.take_absent_gone(), back = poller.take_absent_back();
  for (int n = 1; n <= 16; ++n) {
    if (gone & (1u << n)) ESP_LOGW(kTag, "port %u: battery module %d does not answer: counted out of the stack as absent", static_cast<unsigned>(slot.index + 1), n);
    if (back & (1u << n)) ESP_LOGI(kTag, "port %u: battery module %d answers again", static_cast<unsigned>(slot.index + 1), n);
  }
}

// ---- the summary of the whole system and the alerts of the node (core/solar_system.hpp) -----------------------------------------------------------
// Off until the settings turn on the message or the alerts: with both off nothing here takes a lock. Every reading that a port takes is noted; once a second one of the tasks decides the
// alerts again (a battery that stopped answering keeps its own and raises battery_silent), lights the slow blink of the port LEDs and sends the message when it is due.
std::mutex g_summary_lock;
solar::SystemSummary g_summary;
std::string g_summary_node;
std::atomic<bool> g_summary_wanted{false};
std::atomic<std::uint64_t> g_summary_next_tick_ms{0};
std::atomic<int> g_can_led{0};   // the port LED of the battery on CAN (1 to 10), 0: none

void summary_note(const solar::Poller& poller, std::size_t port, std::uint64_t now_ms) {
  if (!g_summary_wanted.load()) return;
  const bool in_service = !poller.is_inverter() && service_mode::blocked(poller.device());
  std::lock_guard<std::mutex> guard(g_summary_lock);
  if (in_service) g_summary.forget(port);   // its alerts wait until the work is over
  else if (poller.is_inverter()) g_summary.note_inverter(port, poller.device(), poller.pv_power_w(), poller.out_power_w(), now_ms);
  else if (poller.kind() != config::Kind::kRaw) g_summary.note_battery(port, poller.device(), poller.modules(), now_ms);
}

// What the service mode needs to know of a battery port, about once a second (also while it hears nothing), and what the port does about a session of its group.
void service_note(solar::Poller& poller, std::size_t port, std::uint64_t now_ms) {
  if (poller.is_inverter() || poller.kind() == config::Kind::kRaw || port >= config::kSlotCount) return;
  static std::array<std::atomic<std::uint64_t>, config::kSlotCount> next{};
  if (now_ms < next[port].load()) return;
  next[port].store(now_ms + 1000);
  solar::service::GroupView view;
  const std::vector<solar::pylontech::Module>& modules = poller.modules();
  view.known = !modules.empty();
  view.stale = poller.state(now_ms) != "reporting";
  double current = 0;
  bool have_current = false;
  for (const solar::pylontech::Module& m : modules) {
    if (!m.present || m.absent || m.number < 1 || m.number > solar::service::kMaxModules) continue;
    view.seen.push_back(solar::service::Seen{m.number, m.plate.serial, m.has_voltage ? static_cast<int>(m.voltage_v * 1000.0 + 0.5) : -1});
    if (m.has_current) { current += m.current_a; have_current = true; }
  }
  if (have_current) view.current_a = current;
  service_mode::observe(poller.device(), view);
  const bool held = service_mode::blocked(poller.device());
  poller.hold_absence(held);
  if (held && g_summary_wanted.load()) {
    std::lock_guard<std::mutex> guard(g_summary_lock);
    g_summary.forget(port);
  }
}

void summary_tick(std::uint64_t now_ms) {
  if (!g_summary_wanted.load() || now_ms < g_summary_next_tick_ms.load()) return;
  g_summary_next_tick_ms.store(now_ms + 1000);
  std::string payload, topic;
  std::array<bool, solar::PortLeds::kCount> lit{};
  bool can_alert = false;
  {
    std::lock_guard<std::mutex> guard(g_summary_lock);
    const std::vector<solar::Alert> alerts = g_summary.evaluate(now_ms);
    for (const solar::Alert& alert : alerts) {
      if (alert.port < lit.size()) lit[alert.port] = true;
      else if (alert.port == solar::SystemSummary::kCanSlot) { const int led = g_can_led.load(); if (led > 0) lit[static_cast<std::size_t>(led - 1)] = true; can_alert = true; }
    }
    if (g_summary.due(now_ms)) {
      topic = solar::system_topic(g_summary_node);
      payload = g_summary.json(g_summary_node, mqtt_link::clock_is_set() ? mqtt_link::wall_clock_ms() : now_ms, now_ms, alerts);
      g_summary.mark_sent(now_ms);
    }
  }
  for (std::size_t port = 0; port < lit.size(); ++port) leds::alert(port, lit[port]);
  {
    bool any = can_alert;
    for (bool on : lit) any = any || on;
    statusled_hw::alert(any);
    statusled_hw::network(network::has_ip());
  }
  if (!topic.empty() && g_publish) g_publish(topic, payload);
}

// A port that hears bytes and reads none says so in the log, one port at a time: the health report carries the last error line to the server (core/port_diag.hpp).
std::mutex g_unreadable_lock;
solar::portdiag::LogSchedule g_unreadable;

void tell_unreadable(const PortStatus& s, std::uint64_t now_ms) {
  const std::size_t port = static_cast<std::size_t>(s.number - 1);
  {
    std::lock_guard<std::mutex> guard(g_unreadable_lock);
    if (s.readings > 0 && s.state == "reporting") g_unreadable.clear(port);
    if (s.cause.empty() || !g_unreadable.take(port, now_ms)) return;
  }
  ESP_LOGE(kTag, "%s", solar::portdiag::log_line(s.number, s.cause, s.baud, s.rx, s.tx, s.invert, s.bytes_rx, s.cause == "slave" ? std::string() : s.sample, s.slave_module).c_str());
}

// The capture of the exchanges of the polling: off until the settings turn it on. The flag is read first so that a node with the capture off takes no lock for it.
std::mutex g_capture_lock;
framecap::Capture g_capture;
std::atomic<bool> g_capture_on{false};
std::function<void(bool, const std::uint8_t*, std::size_t)> capture_sink(std::size_t port) {
  return [port](bool tx, const std::uint8_t* data, std::size_t length) {
    if (!g_capture_on.load()) return;
    std::lock_guard<std::mutex> guard(g_capture_lock);
    g_capture.push(static_cast<unsigned>(port), tx, data, length);
  };
}

// ---- the probe of a port (core/port_probe.hpp) ----------------------------------------------------------------------------------------------------

namespace probe = solar::probe;

// One probe at a time on the node: which port has it (-1: none) and what it has found so far.
std::atomic<int> g_probe_port{-1};
std::atomic<bool> g_probe_cancel{false};
struct ProbeShared {
  std::mutex lock;
  int port = -1;
  bool fast = false;
  bool extended = false;
  bool line_test = false;   // the line test (core/line_test.hpp): no question, the line is held at a level for a multimeter
  probe::Progress progress;
  std::unique_ptr<probe::Log> log;   // made by the port's task, so in the external memory
  std::uint64_t started_ms = 0, ended_ms = 0;
} g_probe;

// The summary of the last probe, in the memory of the clock domain: it survives a restart of the node (not a power cut) and nothing is written to the flash.
struct ProbeKept {
  std::uint32_t magic, length, sum;
  char text[1200];
};
constexpr std::uint32_t kProbeKeptMagic = 0x50524F42;   // "PROB"
RTC_NOINIT_ATTR ProbeKept g_probe_kept;

std::uint32_t kept_sum(const char* text, std::size_t length) {
  std::uint32_t sum = 2166136261u;
  for (std::size_t i = 0; i < length; ++i) sum = (sum ^ static_cast<std::uint8_t>(text[i])) * 16777619u;
  return sum;
}
void keep_probe_summary(const std::string& text) {
  const std::size_t n = std::min(text.size(), sizeof g_probe_kept.text);
  std::memcpy(g_probe_kept.text, text.data(), n);
  g_probe_kept.length = static_cast<std::uint32_t>(n);
  g_probe_kept.sum = kept_sum(g_probe_kept.text, n);
  g_probe_kept.magic = kProbeKeptMagic;
}
// What the last start left (read once, before any probe of this start overwrites it).
const std::string& kept_before_restart() {
  static const std::string text = [] {
    const ProbeKept& k = g_probe_kept;
    if (k.magic != kProbeKeptMagic || k.length > sizeof k.text || kept_sum(k.text, k.length) != k.sum) return std::string();
    return std::string(k.text, k.length);
  }();
  return text;
}

std::string probe_stamp() {
  char out[48];
  if (mqtt_link::clock_is_set()) {
    const std::uint64_t ms = mqtt_link::wall_clock_ms();
    const std::time_t seconds = static_cast<std::time_t>(ms / 1000);
    std::tm parts{};
    gmtime_r(&seconds, &parts);
    char date[32] = {};
    std::strftime(date, sizeof date, "%Y-%m-%d %H:%M:%S", &parts);
    std::snprintf(out, sizeof out, "%s.%03uZ", date, static_cast<unsigned>(ms % 1000));
  } else {
    const std::uint64_t ms = uptime_ms();
    std::snprintf(out, sizeof out, "+%llu.%03us", static_cast<unsigned long long>(ms / 1000), static_cast<unsigned>(ms % 1000));
  }
  return out;
}

// A UART port or the line of a multiplexed group, as the probe wants them.
struct PortProbeLine {
  ports::Port& port;
  bool configure(int baud, bool invert, probe::Format f) { return port.set_line(baud, invert) && port.set_format(f == probe::Format::k8E1, f == probe::Format::k8N2); }
  void discard() { port.discard(); }
  std::size_t read(std::uint8_t* out, std::size_t capacity, unsigned wait_ms) { return port.read(out, capacity, wait_ms); }
  bool write(const std::uint8_t* data, std::size_t length) { return port.write(data, length); }
  std::uint32_t framing_errors() { return port.framing_errors(); }
  bool hold(solar::linetest::Hold level) { return port.hold(level); }   // the line test: only an emulated port can hold a level
};
struct MuxProbeLine {
  solar::MuxLine& line;
  bool configure(int baud, bool invert, probe::Format f) { return line.configure(baud, invert) && line.set_format(f == probe::Format::k8E1, f == probe::Format::k8N2); }
  void discard() { line.discard(); }
  std::size_t read(std::uint8_t* out, std::size_t capacity, unsigned wait_ms) { return line.read(out, capacity, wait_ms); }
  bool write(const std::uint8_t* data, std::size_t length) { return line.write(data, length); }
  std::uint32_t framing_errors() { return line.framing_errors(); }
  bool hold(solar::linetest::Hold) { return false; }   // the line of a multiplexed group cannot hold a level: the line test is refused there
};

// The port's task takes the probe that was asked: from here on the port says "probing".
std::unique_ptr<probe::Probe> probe_begin(Slot& slot, bool emulated, bool has_tx) {
  probe::Setup setup;
  setup.port = static_cast<int>(slot.index + 1);
  setup.emulated = emulated;
  setup.can_transmit = has_tx;
  setup.baud = config::effective_baud(slot.config);
  setup.invert = slot.config.invert && !emulated;
  setup.max_baud = emulated ? static_cast<int>(softuart::kMaxBaud) : 115200;
  setup.inverter = slot.config.kind == "voltronic" || slot.config.kind == "modbus" || slot.config.kind == "vedirect";
  setup.version = esp_app_get_description()->version;
  setup.own_rs485 = slot.index == config::kRs485Slot;   // port 12: the board's own SP3485
  { std::lock_guard<std::mutex> guard(g_probe.lock); setup.fast = g_probe.fast; setup.extended = g_probe.extended; setup.line_test = g_probe.line_test; }
  probe::Clock clock;
  clock.uptime_ms = uptime_ms;
  clock.stamp = probe_stamp;
  auto prober = std::make_unique<probe::Probe>(std::move(setup), std::move(clock));
  auto log = std::make_unique<probe::Log>();
  log->append(prober->header());
  kept_before_restart();
  keep_probe_summary("port " + std::to_string(slot.index + 1) + ": a probe was running when the node restarted (started " + probe_stamp() + ")\n");
  ESP_LOGW(kTag, "port %u: probe started, %u steps; its readings wait", static_cast<unsigned>(slot.index + 1), static_cast<unsigned>(prober->progress().total));
  {
    std::lock_guard<std::mutex> guard(g_probe.lock);
    g_probe.log = std::move(log);
    g_probe.progress = prober->progress();
    g_probe.started_ms = uptime_ms();
    g_probe.ended_ms = 0;
  }
  std::lock_guard<std::mutex> guard(slot.lock);
  slot.status.state = "probing";
  slot.status.error.clear();
  return prober;
}

// One step (or none, when it was stopped). True when the probe is over: its summary is written and the node is free for another one.
template <class Line>
bool probe_step(Slot& slot, probe::Probe& prober, Line line) {
  if (g_probe_cancel.load()) prober.stop();
  // the line test only holds a level and listens (Probe::line_tick); every other probe asks its questions (Probe::step)
  const std::string entry = prober.line_test()
      ? prober.line_tick([&line](solar::linetest::Hold level) { return line.hold(level); }, [&line](std::uint8_t* out, std::size_t capacity, unsigned wait_ms) { return line.read(out, capacity, wait_ms); }, &g_probe_cancel)
      : prober.step(line, &g_probe_cancel);
  const bool over = prober.finished();
  const std::string summary = over ? prober.summary() : std::string();
  {
    std::lock_guard<std::mutex> guard(g_probe.lock);
    if (g_probe.log) {
      g_probe.log->append(entry);
      if (over) g_probe.log->append(summary, true);
    }
    g_probe.progress = prober.progress();
    if (over) g_probe.ended_ms = uptime_ms();
  }
  if (!over) return false;
  keep_probe_summary(summary);
  const probe::Progress& p = prober.progress();
  ESP_LOGW(kTag, "port %u: probe %s: %s, %u of %u steps, %u combinations, %u bytes received, %u answers", static_cast<unsigned>(slot.index + 1), probe::state_name(p.state), p.verdict(),
           static_cast<unsigned>(p.step), static_cast<unsigned>(p.total), static_cast<unsigned>(p.combinations), static_cast<unsigned>(p.rx_bytes), static_cast<unsigned>(p.answers));
  for (const probe::Found& f : p.found)
    ESP_LOGW(kTag, "port %u: answered %s at %d %s %s", static_cast<unsigned>(slot.index + 1), f.query, f.baud, probe::format_name(f.format), f.inverted ? "inverted" : "normal");
  g_probe_port.store(-1);
  return true;
}

void fill(Slot& slot, const solar::Poller& poller, std::uint32_t overruns, std::uint32_t framing_errors, std::string payload) {
  const solar::PortStats& stats = poller.stats();
  std::shared_ptr<const std::string> whole;
  BatteryPortFacts facts;
  if (!payload.empty()) {
    whole = std::make_shared<const std::string>(std::move(payload));
    // the console answers for the module it is connected to (the first of the stack)
    const std::vector<solar::pylontech::Module>& modules = poller.modules();
    if (poller.kind() == config::Kind::kPylontech && !modules.empty()) {
      facts.present = modules.front().present && modules.front().has_current;   // a current that is not known is not taken for an idle battery
      facts.current_ma = static_cast<long>(modules.front().current_a * 1000.0);
      facts.critical_alarm = solar::pylontech::summarise(modules).alarm;
    }
  }
  // The console of another battery of a stack gives no reading, but a firmware update has to be able to start on it.
  bool slave = false;
  if (poller.kind() == config::Kind::kPylontech && poller.slave_sheet().place > 0) {
    const solar::pylontech::SlaveSheet& sheet = poller.slave_sheet();
    slave = true;
    facts = BatteryPortFacts{};
    facts.present = sheet.current_known;
    facts.slave = true;
    facts.current_ma = sheet.current_ma;
    facts.critical_alarm = !sheet.quiet;
  }
  const std::uint64_t now = uptime_ms();
  const std::string cause = poller.unreadable_cause(now);
  const std::string sample = cause.empty() ? std::string() : poller.heard_sample();
  PortStatus said;
  {
    std::lock_guard<std::mutex> guard(slot.lock);
    PortStatus& s = slot.status;
    s.cause = cause;
    s.sample = sample;
    s.slave_module = poller.slave_module();
    s.state = poller.state(now);
    s.error = stats.last_error;
    if (!cause.empty()) statusled_hw::port_result(slot.index, false); else if (stats.readings > 0) statusled_hw::port_result(slot.index, true);
    s.detail = poller.detail();
    s.bytes_rx = stats.bytes_rx; s.bytes_tx = stats.bytes_tx; s.replies_ok = stats.replies_ok; s.replies_bad = stats.replies_bad; s.timeouts = stats.timeouts; s.readings = stats.readings;
    s.overruns = overruns;
    s.framing_errors = framing_errors;
    if (whole) slot.reading = std::move(whole);
    if (poller.replies().version() != slot.replies_version) { slot.replies_version = poller.replies().version(); slot.replies = poller.replies().json(); }
    if (whole || slave) slot.facts = facts;
    slot.ant_new_protocol = poller.ant_new_protocol();
    said = s;
  }
  tell_unreadable(said, now);   // outside the slot's lock: writing the log may take its time
}

// Reads the settings of the BMS on this port: one request at a time, nothing written, the poller waits. The result is left in the slot for the web server to give.
template <class Line>   // a Port, or the MuxLine of a group
void run_bms_settings(Slot& slot, Line& port) {
  solar::ant::SettingsReader reader;
  std::uint8_t buffer[128];
  std::size_t reported = static_cast<std::size_t>(-1);
  while (!reader.done()) {
    const std::vector<std::uint8_t> request = reader.next_tx(uptime_ms());
    if (!request.empty() && !port.write(request.data(), request.size())) ESP_LOGW(kTag, "port %u: a settings request could not be sent", static_cast<unsigned>(slot.index + 1));
    const std::size_t n = port.read(buffer, sizeof buffer, 30);
    if (n > 0) reader.on_rx(buffer, n);
    if (reader.step() != reported) {
      reported = reader.step();
      std::lock_guard<std::mutex> guard(slot.lock);
      slot.settings.step = reported;
    }
  }
  std::lock_guard<std::mutex> guard(slot.lock);
  slot.settings.step = solar::ant::SettingsReader::total();
  if (reader.failed()) { slot.settings.state = "error"; slot.settings.error = reader.error(); }
  else { slot.settings.state = "done"; slot.settings.result = reader.result_json(); }
}

// Asks the console the question that was requested and waits for its answer; the port's readings wait meanwhile.
template <class Line>
void run_console(Slot& slot, Line& port) {
  solar::console::Probe probe;
  std::string command, why;
  { std::lock_guard<std::mutex> guard(slot.lock); command = slot.console.command; }
  probe.start(command, uptime_ms(), why);
  std::uint8_t buffer[256];
  while (probe.running()) {
    const std::vector<std::uint8_t> request = probe.next_tx(uptime_ms());
    if (!request.empty() && !port.write(request.data(), request.size())) ESP_LOGW(kTag, "port %u: the console question could not be sent", static_cast<unsigned>(slot.index + 1));
    const std::size_t n = port.read(buffer, sizeof buffer, 40);
    if (n > 0) probe.on_rx(buffer, n, uptime_ms());
    probe.tick(uptime_ms());
  }
  std::lock_guard<std::mutex> guard(slot.lock);
  slot.console.state = probe.state();
  slot.console.text = probe.text();
  slot.console.error = probe.error();
  slot.console.truncated = probe.truncated();
}

// The count of history points the battery said in `stat` (HisData Items), so that a request for the newest points starts at the right item; 0 when it has not said it.
long long history_items(const solar::Poller& poller) {
  long long items = 0;
  int number = 1000;
  for (const solar::pylontech::Module& m : poller.modules()) {
    for (const auto& counter : m.counters) {
      if (counter.first == "hisdata_items" && counter.second > 0 && m.number < number) { items = counter.second; number = m.number; }
    }
  }
  return items;
}

// Reads the history the server asked for and publishes it in pieces as it comes: the console's `datalist history` (one reading command) and the keys of its pager, nothing else.
// The port's readings wait meanwhile; the battery is left at its prompt afterwards (Escape when the reading stopped inside the table), so the next reading finds the console free.
template <class Line>
void run_history(Slot& slot, Line& port, long long items_known, const std::function<void()>& beat) {
  solar::history::Request request;
  solar::history::Limits limits;
  {
    std::lock_guard<std::mutex> guard(slot.lock);
    request = slot.history_request;
    limits = slot.history_limits;
  }
  const std::string topic = solar::history::result_topic(slot.node_id);
  const auto stamp = [] { return static_cast<long long>(mqtt_link::clock_is_set() ? mqtt_link::wall_clock_ms() : uptime_ms()); };
  int part = 0;
  long long total = 0;
  const auto send = [&](const char* state, const std::string& error, int save_every_s, const std::vector<solar::pylontech::DataRow>& rows) {
    std::size_t kept = 0;
    std::string payload = solar::history::piece_json(slot.node_id, stamp(), request.command_id, request.port, state, error, part, total, save_every_s, rows, &kept);
    if (std::string_view(state) != "running") {   // the last piece says the total, its own points included
      total += static_cast<long long>(kept);
      payload = solar::history::piece_json(slot.node_id, stamp(), request.command_id, request.port, state, error, part, total, save_every_s, rows);
    } else {
      total += static_cast<long long>(kept);
    }
    ++part;
    if (g_publish) g_publish(topic, payload);
  };
  const int wanted = request.max_points > 0 ? std::min(request.max_points, limits.max_points) : limits.max_points;
  const int item = solar::history::first_item(request.from_item, wanted, items_known);
  std::unique_ptr<solar::history::Reader> reader = std::make_unique<solar::history::Reader>();   // its rows and its lines go to the external memory with the rest of the port's data
  std::string why;
  if (!reader->start(item, wanted, limits, uptime_ms(), why)) {
    send("error", why, -1, {});
  } else {
    ESP_LOGI(kTag, "port %u: reading the battery's own history (%s, at most %u points)", static_cast<unsigned>(slot.index + 1), reader->command().c_str(), static_cast<unsigned>(reader->wanted()));
    port.discard();
    std::uint8_t buffer[256];
    std::vector<solar::pylontech::DataRow> rows;
    std::uint64_t last_beat = uptime_ms();
    while (reader->running()) {
      const std::vector<std::uint8_t> request_bytes = reader->next_tx(uptime_ms());
      if (!request_bytes.empty() && !port.write(request_bytes.data(), request_bytes.size())) ESP_LOGW(kTag, "port %u: the history could not be asked", static_cast<unsigned>(slot.index + 1));
      const std::size_t n = port.read(buffer, sizeof buffer, 40);
      if (n > 0) reader->on_rx(buffer, n, uptime_ms());
      reader->tick(uptime_ms());
      while (reader->running() && reader->take_piece(rows)) send("running", "", reader->save_every_s(), rows);
      if (uptime_ms() - last_beat >= 1000) { last_beat = uptime_ms(); if (beat) beat(); summary_tick(last_beat); }
    }
    // what is left: every piece but the last goes as running, the last one says how it ended (an empty one when nothing is left)
    std::vector<std::vector<solar::pylontech::DataRow>> left;
    while (reader->take_piece(rows)) left.push_back(rows);
    const solar::history::End end = reader->end();
    const char* final_state = solar::history::state_of(end);
    const std::string error = end == solar::history::End::kNoAnswer ? "no_answer" : "";
    for (std::size_t i = 0; i + 1 < left.size(); ++i) send("running", "", reader->save_every_s(), left[i]);
    send(final_state, error, reader->save_every_s(), end == solar::history::End::kNoAnswer || left.empty() ? std::vector<solar::pylontech::DataRow>() : left.back());
    if (reader->may_be_in_pager()) {
      const std::vector<std::uint8_t> bye = solar::history::Reader::farewell();
      port.write(bye.data(), bye.size());
      port.read(buffer, sizeof buffer, 300);
    }
    port.discard();
    ESP_LOGI(kTag, "port %u: the battery's own history: %s, %lld points", static_cast<unsigned>(slot.index + 1), final_state, total);
  }
  std::lock_guard<std::mutex> guard(slot.lock);
  slot.history_running = false;
}

// Runs the battery maintenance job that was handed over, line by line, and tells how it went. The port's readings wait meanwhile (this is the port's own task). Nothing here
// has run on a board; the plan and the runner are tested on a computer against a simulated console.
template <class Line>
void run_battery(Slot& slot, Line& port) {
  std::shared_ptr<BatteryJob> job;
  { std::lock_guard<std::mutex> guard(slot.lock); job = slot.battery_job; }
  if (!job) return;
  const std::unique_ptr<solar::battery::Runner> runner = std::make_unique<solar::battery::Runner>(job->plan, job->secret, job->image ? job->image.get() : nullptr);
  runner->start(uptime_ms());
  std::uint8_t buffer[256];
  std::uint64_t last_progress_ms = uptime_ms();
  while (!runner->finished()) {
    if (job->cancel.load()) runner->cancel();
    job->committed = runner->committed();
    const std::vector<std::uint8_t> request = runner->next_tx(uptime_ms());
    if (!request.empty() && !port.write(request.data(), request.size())) ESP_LOGW(kTag, "port %u: a maintenance line could not be sent", static_cast<unsigned>(slot.index + 1));
    const std::size_t n = port.read(buffer, sizeof buffer, 20);
    if (n > 0) runner->on_rx(buffer, n, uptime_ms());
    const std::uint64_t now = uptime_ms();
    if (job->on_progress && now - last_progress_ms >= 2000) { last_progress_ms = now; job->on_progress(runner->result()); }
  }
  const solar::battery::RunResult result = runner->result();
  { std::lock_guard<std::mutex> guard(slot.lock); slot.battery_running = false; slot.battery_job.reset(); }
  if (job->on_done) job->on_done(result);
}

void port_task(void* argument) {
  Slot& slot = *static_cast<Slot*>(argument);
  const config::PortConfig& cfg = slot.config;
  config::Kind kind = config::Kind::kVoltronic;
  config::kind_from_text(cfg.kind, kind);
  ports::Options options;
  options.index = slot.index;
  options.baud = config::effective_baud(cfg);
  options.rx = cfg.rx; options.tx = cfg.tx; options.de = cfg.de; options.invert = cfg.invert;
  std::string error;
  const bool usb = config::on_usb(g_usb, slot.index);
  std::unique_ptr<ports::Port> port;
  if (usb) {
    vTaskDelay(pdMS_TO_TICKS(kUsbHostDelayMs));
    std::uint16_t vid = 0, pid = 0;
    usbhid::parse_id(g_usb.vid, vid);
    usbhid::parse_id(g_usb.pid, pid);
    usbhost::set_limits(g_usb.errors);
    port = usbhost::open(vid, pid, error);
    if (port) port->set_line(options.baud, false);   // the speed of a serial converter inside the inverter (a HID inverter ignores it)
  } else {
    port = ports::open(options, error);
  }
  if (!port) {
    ESP_LOGE(kTag, "port %u could not be opened (%s): it stays off", static_cast<unsigned>(slot.index + 1), error.c_str());
    std::lock_guard<std::mutex> guard(slot.lock);
    slot.status.state = "error";
    slot.status.error = error;
    vTaskDelete(nullptr);
    return;
  }
  // from here on what this task makes (the readings, their JSON) goes to the external memory; the port above, which its interrupts read, stays where it is
  memory::keep_data_in_psram();
  // on the heap: its raw log and its readings would eat the port task's small stack
  const std::unique_ptr<solar::Poller> poller_owner = std::make_unique<solar::Poller>(kind, slot.node_id, cfg.name, config::effective_poll_s(cfg), cfg.modules, cfg.dialect, cfg.cells_per_cycle);
  solar::Poller& poller = *poller_owner;
  poller.set_optional(cfg.pv2, cfg.parallel);
  poller.set_calibration(cfg.current_factor, cfg.power_factor);
  poller.set_identity(true);
  poller.set_extended(true);
  poller.set_keep_replies(cfg.keep_replies);
  poller.set_absent_after(cfg.absent_after_min);
  poller.set_grid_idle_w(cfg.grid_idle_w);
  poller.set_bus(cfg.addresses, cfg.rs485_profile);
  poller.set_label(cfg.maker, cfg.model);
  poller.set_chemistry(cfg.chemistry, cfg.nominal_v, cfg.limits);
  poller.set_console_port(static_cast<int>(slot.index + 1));   // told only while it reads a Pylontech console (core/poller.hpp)
  poller.set_capture(capture_sink(slot.index + 1));
  std::uint8_t buffer[256];
  std::uint64_t last_fill_ms = 0, last_raw_total = 0;
  std::unique_ptr<probe::Probe> prober;
  // a probe sweeps speeds and polarities of a serial line: an USB port has none, so it is never offered to one
  { std::lock_guard<std::mutex> guard(slot.lock); slot.open = !usb; }
  bool usb_was_there = false;
  // an older console that starts at 1200 baud is woken when it stays silent, behind the port's switch (core/console_wake.hpp)
  std::unique_ptr<solar::ConsoleWake> wake;
  if (cfg.wake_1200 && !usb && kind == config::Kind::kPylontech && !config::pylontech_on_rs485(cfg.dialect)) wake = std::make_unique<solar::ConsoleWake>();
  const int beat_id = nodeguard::watch_task(("port" + std::to_string(slot.index + 1)).c_str());   // the guard looks for a task that stays silent (core/task_beat.hpp)
  for (;;) {
    nodeguard::beat(beat_id);
    if (wake && !prober) {
      const std::uint64_t at = uptime_ms();
      if (wake->due(poller.stats().timeouts, poller.stats().readings, at)) { poller.abort(at); wake->start(at); ESP_LOGI(kTag, "port %u: waking the console at 1200 baud", static_cast<unsigned>(slot.index + 1)); }
      if (wake->active()) {
        const bool inverted = options.invert && !port->soft();
        switch (wake->step(at)) {
          case solar::ConsoleWake::Action::kSetSlow: port->discard(); port->set_line(solar::ConsoleWake::kSlowBaud, inverted); break;
          case solar::ConsoleWake::Action::kSendWake: port->write(solar::ConsoleWake::wake_frame().data(), solar::ConsoleWake::wake_frame().size()); break;
          case solar::ConsoleWake::Action::kSetFast: port->set_line(options.baud, inverted); port->discard(); break;
          case solar::ConsoleWake::Action::kSendNewline: port->write(solar::ConsoleWake::newline().data(), solar::ConsoleWake::newline().size()); break;
          case solar::ConsoleWake::Action::kDone: port->discard(); ESP_LOGI(kTag, "port %u: the console woke", static_cast<unsigned>(slot.index + 1)); break;
          case solar::ConsoleWake::Action::kGaveUp: port->discard(); ESP_LOGW(kTag, "port %u: the console did not wake", static_cast<unsigned>(slot.index + 1)); break;
          case solar::ConsoleWake::Action::kNone: break;
        }
        const std::size_t heard = port->read(buffer, sizeof buffer, 40);
        wake->heard(heard);
        summary_tick(uptime_ms());
        continue;
      }
    }
    if (slot.probe_requested.exchange(false)) {
      poller.abort(uptime_ms());
      prober = probe_begin(slot, port->soft(), cfg.tx >= 0);
    }
    if (prober) {
      if (probe_step(slot, *prober, PortProbeLine{*port})) {
        prober.reset();
        // the port goes back to its own settings
        port->set_format(false, false);
        port->set_line(options.baud, options.invert && !port->soft());
        port->discard();
      }
      summary_tick(uptime_ms());
      vTaskDelay(1);
      continue;
    }
    if (slot.forget_requested.exchange(false)) poller.forget_absent(uptime_ms());
    if (slot.settings_requested.load() || slot.console_requested.load() || slot.history_requested.load() || slot.battery_requested.load()) {
      poller.abort(uptime_ms());
      solar::settle_line([&] { return port->read(buffer, sizeof buffer, 150); }, [&] { port->discard(); });
    }
    if (slot.settings_requested.exchange(false)) run_bms_settings(slot, *port);
    if (slot.console_requested.exchange(false)) run_console(slot, *port);
    if (slot.history_requested.exchange(false)) { run_history(slot, *port, history_items(poller), [beat_id] { nodeguard::beat(beat_id); }); }
    if (slot.battery_requested.exchange(false)) run_battery(slot, *port);
    const std::uint64_t now = uptime_ms();
    const std::vector<std::uint8_t> request = poller.next_tx(now);
    if (usb) {
      const bool there = usbhost::connected();
      if (there != usb_was_there) { poller.abort(now); usb_was_there = there; }   // plugged or unplugged: the exchange under way is dropped
    }
    if (!request.empty() && !port->write(request.data(), request.size()) && !usb) ESP_LOGW(kTag, "port %u: the request could not be sent", static_cast<unsigned>(slot.index + 1));
    const std::size_t n = port->read(buffer, sizeof buffer, 40);
    if (n > 0) poller.on_rx(buffer, n, uptime_ms());
    std::string topic, payload;
    // The message carries the node's wall clock; while the clock is not set it carries the time since the node started, and the server stamps it with the time it receives it.
    const bool ready = poller.take_message(mqtt_link::clock_is_set() ? mqtt_link::wall_clock_ms() : uptime_ms(), topic, payload);
    if (ready && g_publish) g_publish(topic, payload);
    if (ready) { summary_note(poller, slot.index, uptime_ms()); note_absence(slot, poller); }
    summary_tick(uptime_ms());
    const std::uint64_t after = uptime_ms();
    if (ready || after - last_fill_ms >= 1000) {
      last_fill_ms = after;
      service_note(poller, slot.index, after);
      fill(slot, poller, port->overruns(), port->framing_errors(), ready ? std::move(payload) : std::string());
      if (usb) {
        const std::string id = usbhost::device_id();
        const bool there = usbhost::connected();
        const char* waiting_for = usbhost::waiting_error();
        std::lock_guard<std::mutex> guard(slot.lock);
        slot.status.detail = id.empty() ? std::string() : "USB " + id;
        if (!there) { slot.status.state = "waiting"; slot.status.error = waiting_for; }
      }
      if (after < slot.raw_wanted_until_ms.load() && (usb || poller.raw().total() != last_raw_total)) {
        last_raw_total = poller.raw().total();
        const std::string dump = (usb ? usbhost::diagnosis() : std::string()) + poller.diagnosis() + poller.raw().dump();
        std::lock_guard<std::mutex> guard(slot.lock);
        slot.raw = dump;
      }
    }
  }
}
// ---- the mux profile: one task per group of ports that share a UART ----------------------------------------------------------------------------------

struct GroupJob {
  std::size_t group = 0;
  config::MuxGroup pins;
  std::vector<std::size_t> ports;   // the enabled ports of the group, by index
};
std::array<GroupJob, config::kMuxGroups> g_groups;

void group_task(void* argument) {
  GroupJob& job = *static_cast<GroupJob*>(argument);
  const config::MuxGroup& pins = job.pins;
  int first_baud = 9600;
  if (!job.ports.empty()) first_baud = config::effective_baud(g_slots[job.ports.front()].config);
  std::string error;
  std::unique_ptr<solar::MuxLine> line = muxboard::open_group(job.group, pins, first_baud, error);
  if (!line) {
    ESP_LOGE(kTag, "group %c could not be opened (%s): its ports stay off", static_cast<char>('A' + job.group), error.c_str());
    for (std::size_t index : job.ports) { std::lock_guard<std::mutex> guard(g_slots[index].lock); g_slots[index].status.state = "error"; g_slots[index].status.error = error; }
    vTaskDelete(nullptr);
    return;
  }
  memory::keep_data_in_psram();   // as in port_task: after the line is open
  // on the heap: every port's raw log and readings would eat the task's small stack
  std::vector<solar::MuxMember> members;
  for (std::size_t index : job.ports) {
    Slot& slot = g_slots[index];
    const config::PortConfig& cfg = slot.config;
    config::Kind kind = config::Kind::kVoltronic;
    config::kind_from_text(cfg.kind, kind);
    solar::MuxMember member;
    member.port = index;
    member.channel = static_cast<std::size_t>(slot.status.channel);
    member.baud = config::effective_baud(cfg);
    member.invert = cfg.invert;
    member.poller = std::make_unique<solar::Poller>(kind, slot.node_id, cfg.name, config::effective_poll_s(cfg), cfg.modules, cfg.dialect, cfg.cells_per_cycle);
    member.poller->set_optional(cfg.pv2, cfg.parallel);
    member.poller->set_calibration(cfg.current_factor, cfg.power_factor);
    member.poller->set_identity(true);
    member.poller->set_extended(true);
    member.poller->set_keep_replies(cfg.keep_replies);
    member.poller->set_absent_after(cfg.absent_after_min);
    member.poller->set_grid_idle_w(cfg.grid_idle_w);
    member.poller->set_bus(cfg.addresses, cfg.rs485_profile);
    member.poller->set_label(cfg.maker, cfg.model);
    member.poller->set_chemistry(cfg.chemistry, cfg.nominal_v, cfg.limits);
    member.poller->set_console_port(static_cast<int>(index + 1));   // the port of this channel: a battery command for these modules goes to it
    member.poller->set_capture(capture_sink(index + 1));
    members.push_back(std::move(member));
  }
  // an older console that starts at 1200 baud is woken between two turns, on its channel, when it stays silent (the port's switch; core/console_wake.hpp)
  std::vector<std::unique_ptr<solar::ConsoleWake>> wakes(job.ports.size());
  for (std::size_t k = 0; k < job.ports.size(); ++k) {
    const config::PortConfig& cfg = g_slots[job.ports[k]].config;
    if (cfg.wake_1200 && cfg.kind == "pylontech" && !config::pylontech_on_rs485(cfg.dialect)) wakes[k] = std::make_unique<solar::ConsoleWake>();
  }
  const std::unique_ptr<solar::MuxGroup> group = std::make_unique<solar::MuxGroup>(std::move(members));
  solar::MuxClock clock;
  clock.uptime_ms = uptime_ms;
  clock.wall_clock_is_set = [] { return mqtt_link::clock_is_set(); };
  clock.wall_clock_ms = [] { return mqtt_link::wall_clock_ms(); };
  std::vector<std::uint64_t> last_fill(job.ports.size(), 0), last_raw_total(job.ports.size(), 0);
  std::uint32_t reported_failures = 0;
  std::unique_ptr<probe::Probe> prober;
  std::size_t probed = 0;   // the member whose port is being probed
  for (std::size_t index : job.ports) { std::lock_guard<std::mutex> guard(g_slots[index].lock); g_slots[index].open = true; }
  const int beat_id = nodeguard::watch_task((std::string("mux-") + static_cast<char>('A' + job.group)).c_str());   // the guard looks for a task that stays silent (core/task_beat.hpp)
  for (;;) {
    nodeguard::beat(beat_id);
    for (std::size_t k = 0; k < job.ports.size(); ++k) {
      Slot& slot = g_slots[job.ports[k]];
      if (!slot.probe_requested.exchange(false)) continue;
      probed = k;
      group->set_paused(k, true);   // the others of the group go on taking their turns between two steps of the probe
      prober = probe_begin(slot, false, pins.tx >= 0);
    }
    for (std::size_t k = 0; k < job.ports.size(); ++k) if (g_slots[job.ports[k]].forget_requested.exchange(false)) group->poller(k).forget_absent(uptime_ms());
    if (prober && (!group->has_line() || g_probe_cancel.load())) {
      Slot& slot = g_slots[job.ports[probed]];
      const bool free_line = !group->has_line();
      if (free_line) {
        group->poller(probed).abort(uptime_ms());
        line->select(group->members()[probed].channel);
      } else {
        prober->stop();   // stopped while another port has the line: nothing is sent
      }
      const bool over = probe_step(slot, *prober, MuxProbeLine{*line});
      if (free_line) { line->set_format(false, false); group->invalidate_line(); }
      if (over) { prober.reset(); group->set_paused(probed, false); }
    }
    // the reading of an ANT-BMS's settings asked in the panel is done between two turns, on that port's channel
    if (!group->has_line()) {
      for (std::size_t k = 0; k < job.ports.size(); ++k) {
        Slot& slot = g_slots[job.ports[k]];
        if (!slot.settings_requested.exchange(false)) continue;
        const solar::MuxMember& m = group->members()[k];
        line->select(m.channel);
        line->configure(m.baud, m.invert);
        line->discard();
        run_bms_settings(slot, *line);
        group->invalidate_line();
      }
      for (std::size_t k = 0; k < job.ports.size(); ++k) {
        Slot& slot = g_slots[job.ports[k]];
        if (!slot.console_requested.exchange(false)) continue;
        const solar::MuxMember& m = group->members()[k];
        line->select(m.channel);
        line->configure(m.baud, m.invert);
        line->discard();
        run_console(slot, *line);
        group->invalidate_line();
      }
      for (std::size_t k = 0; k < job.ports.size(); ++k) {
        Slot& slot = g_slots[job.ports[k]];
        if (!slot.history_requested.exchange(false)) continue;
        const solar::MuxMember& m = group->members()[k];
        line->select(m.channel);
        line->configure(m.baud, m.invert);
        line->discard();
        run_history(slot, *line, history_items(group->poller(k)), [beat_id] { nodeguard::beat(beat_id); });
        group->invalidate_line();
      }
      for (std::size_t k = 0; k < job.ports.size(); ++k) {
        Slot& slot = g_slots[job.ports[k]];
        if (!slot.battery_requested.exchange(false)) continue;
        const solar::MuxMember& m = group->members()[k];
        line->select(m.channel);
        line->configure(m.baud, m.invert);
        line->discard();
        run_battery(slot, *line);
        group->invalidate_line();
      }
      for (std::size_t k = 0; k < job.ports.size(); ++k) {
        if (!wakes[k] || (prober && probed == k)) continue;
        solar::Poller& poller = group->poller(k);
        const std::uint64_t at = uptime_ms();
        if (!wakes[k]->due(poller.stats().timeouts, poller.stats().readings, at)) continue;
        const solar::MuxMember& m = group->members()[k];
        poller.abort(at);
        line->select(m.channel);
        ESP_LOGI(kTag, "port %u: waking the console at 1200 baud", static_cast<unsigned>(job.ports[k] + 1));
        const bool woke = solar::run_wake(*wakes[k], *line, [&](int baud) { line->configure(baud, m.invert); }, m.baud, [] { return uptime_ms(); });
        ESP_LOGI(kTag, "port %u: the console %s", static_cast<unsigned>(job.ports[k] + 1), woke ? "woke" : "did not wake");
        group->invalidate_line();
        nodeguard::beat(beat_id);
      }
    }
    solar::MuxTurn turn = group->step(*line, clock, 20);
    if (group->write_failures() != reported_failures) { reported_failures = group->write_failures(); ESP_LOGW(kTag, "group %c: a request could not be sent", static_cast<char>('A' + job.group)); }
    if (turn.reading && g_publish) g_publish(turn.topic, turn.payload);
    if (turn.reading) { leds::good(turn.port); statusled_hw::port_result(turn.port, true); note_absence(g_slots[turn.port], *group->members()[turn.member].poller); }
    if (turn.ended && turn.failed) { leds::bad(turn.port); statusled_hw::port_result(turn.port, false); }
    if (turn.reading && turn.active) summary_note(*group->members()[turn.member].poller, turn.port, uptime_ms());
    summary_tick(uptime_ms());
    if (!turn.active) continue;
    Slot& slot = g_slots[turn.port];
    service_note(*group->members()[turn.member].poller, turn.port, uptime_ms());
    const solar::Poller& poller = *group->members()[turn.member].poller;
    const std::uint64_t after = uptime_ms();
    if (turn.reading || turn.ended || after - last_fill[turn.member] >= 1000) {
      last_fill[turn.member] = after;
      fill(slot, poller, 0, 0, turn.reading ? std::move(turn.payload) : std::string());
      if (after < slot.raw_wanted_until_ms.load() && poller.raw().total() != last_raw_total[turn.member]) {
        last_raw_total[turn.member] = poller.raw().total();
        const std::string dump = poller.diagnosis() + poller.raw().dump();
        std::lock_guard<std::mutex> guard(slot.lock);
        slot.raw = dump;
      }
    }
  }
}
}  // namespace

// The mux profile: the eight ports of the base board, their groups and the LEDs.
static void start_mux(const config::Settings& settings) {
  for (std::size_t g = 0; g < config::kMuxGroups; ++g) { g_groups[g].group = g; g_groups[g].pins = settings.mux[g]; g_groups[g].ports.clear(); }
  for (std::size_t i = 0; i < config::kSlotCount; ++i) {
    Slot& slot = g_slots[i];
    const config::PortConfig& cfg = settings.ports[i];
    slot.index = i;
    slot.node_id = settings.node_id;
    slot.config = cfg;
    PortStatus& s = slot.status;
    s.number = static_cast<int>(i + 1);
    config::MuxSlot where;
    const bool in_profile = i < config::kPortCount && config::mux_slot_of(settings.mux, i, where);   // port 11 (the USB inverter) is on no multiplexer
    const bool usb = config::on_usb(g_usb, i);
    const bool module = i == config::kRs485Slot && board::kHasRs485Module;   // port 12, the board's RS-485 transceiver: no multiplexer, its own emulated line on fixed pins
    s.usb = usb;
    s.enabled = cfg.enabled && (in_profile || usb || module);
    s.soft = module;
    s.kind = cfg.kind; s.name = cfg.name;
    s.rs485_frames = cfg.kind == "pylontech" && config::pylontech_on_rs485(cfg.dialect);
    s.baud = config::effective_baud(cfg);
    s.invert = cfg.invert;
    s.poll_s = config::effective_poll_s(cfg);
    if (in_profile) { s.group = static_cast<int>(where.group); s.channel = static_cast<int>(where.channel); s.rx = settings.mux[where.group].rx; s.tx = settings.mux[where.group].tx; }
    s.state = s.enabled ? "starting" : "disabled";
    if (usb) { s.group = -1; s.rx = -1; s.tx = -1; if (s.enabled) xTaskCreate(port_task, "port-usb", 6144, &slot, 5, nullptr); continue; }
    if (module) { s.group = -1; s.rx = cfg.rx; s.tx = cfg.tx; s.de = cfg.de; if (s.enabled) xTaskCreate(port_task, "port12", 6144, &slot, 5, nullptr); continue; }
    if (s.enabled) g_groups[where.group].ports.push_back(i);
  }
  leds::start(settings.leds, settings);
  if (statusled_hw::start(settings.status_led)) statusled_hw::ports_enabled(settings);
  for (std::size_t g = 0; g < config::kMuxGroups; ++g) {
    if (g_groups[g].ports.empty()) continue;
    xTaskCreate(group_task, (std::string("mux-") + static_cast<char>('A' + g)).c_str(), 8192, &g_groups[g], 5, nullptr);
  }
}

void start(const config::Settings& settings, Publish publish) {
  g_publish = std::move(publish);
  g_usb = settings.usb;
  if (board::kHasEthernet) g_usb.enabled = false;
  kept_before_restart();
  {
    std::lock_guard<std::mutex> guard(g_summary_lock);
    g_summary.configure(settings.summary);
    for (std::size_t i = 0; i < config::kSlotCount; ++i) {
      g_summary.set_port_limits(i, config::alert_limits(settings, i));   // each port's chemistry
      if (i < settings.ports.size()) g_summary.set_port_poll(i, settings.ports[i].poll_s);
    }
    g_summary_node = settings.node_id;
  }
  g_summary_wanted.store(settings.summary.publish || settings.summary.alerts);
  g_can_led.store(settings.can.enabled ? settings.can.led : 0);
  set_capture(settings.capture_enabled, settings.capture_frames);
  if (config::profile_is_mux(settings.profile)) { start_mux(settings); return; }
  for (std::size_t i = 0; i < config::kSlotCount; ++i) {
    Slot& slot = g_slots[i];
    const config::PortConfig& cfg = settings.ports[i];
    slot.index = i;
    slot.node_id = settings.node_id;
    slot.config = cfg;
    PortStatus& s = slot.status;
    s.number = static_cast<int>(i + 1);
    const bool usb_inverter = config::on_usb(g_usb, i);
    const bool enabled = cfg.enabled && (i != config::kUsbSlot || usb_inverter) && (i != config::kRs485Slot || board::kHasRs485Module);   // port 11 runs only as the USB inverter (never on the Ethernet board), port 12 only where the board has its RS-485 transceiver
    s.enabled = enabled;
    s.soft = config::is_soft_port(i);
    s.kind = cfg.kind; s.name = cfg.name;
    s.rs485_frames = cfg.kind == "pylontech" && config::pylontech_on_rs485(cfg.dialect);
    s.baud = config::effective_baud(cfg);
    s.rx = cfg.rx; s.tx = cfg.tx; s.de = cfg.de; s.poll_s = config::effective_poll_s(cfg);
    s.invert = cfg.invert;
    s.usb = usb_inverter;
    if (s.usb) { s.soft = false; s.rx = s.tx = s.de = -1; }
    s.state = enabled ? "starting" : "disabled";
    if (!enabled) continue;
    xTaskCreate(port_task, ("port" + std::to_string(i + 1)).c_str(), 6144, &slot, 5, nullptr);
  }
}

std::string start_bms_settings(std::size_t index) {
  if (index >= config::kSlotCount) return "no_port";
  Slot& slot = g_slots[index];
  std::lock_guard<std::mutex> guard(slot.lock);
  if (!slot.status.enabled || slot.status.kind != "ant") return "not_ant";
  if (slot.settings.state == "running" || g_probe_port.load() == static_cast<int>(index)) return "busy";
  if (!slot.ant_new_protocol) return slot.status.detail.empty() ? "protocol_unknown" : "old_protocol";
  slot.settings = BmsSettingsStatus();
  slot.settings.state = "running";
  slot.settings.total = solar::ant::SettingsReader::total();
  slot.settings_requested = true;
  return "";
}

std::string start_probe(std::size_t index, bool fast, bool extended, bool line_test) {
  if (index >= config::kSlotCount) return "no_port";
  const memory::ExternalScope in_psram;
  // the record of a probe is a few hundred kilobytes: only with external memory to spare
  if (memory::snapshot().psram_free < 1024u * 1024u) return "no_memory";
  Slot& slot = g_slots[index];
  std::lock_guard<std::mutex> guard(slot.lock);
  if (!slot.status.enabled || !slot.open) return "port_off";
  if (slot.console.state == "running" || slot.settings.state == "running" || slot.battery_running) return "busy";
  // the line test holds a level on a line: only an emulated port with a TX pin (port 12 and the other emulated ports; core/line_test.hpp). The probe's own check refuses it again.
  if (line_test && !solar::linetest::allowed(slot.status.soft, slot.config.tx >= 0)) return slot.status.soft ? "no_tx" : "line_not_available";
  int nobody = -1;
  if (!g_probe_port.compare_exchange_strong(nobody, static_cast<int>(index))) return "busy";
  {
    std::lock_guard<std::mutex> shared(g_probe.lock);
    g_probe.port = static_cast<int>(index);
    g_probe.fast = fast;
    g_probe.extended = extended && !line_test;   // the line test sends no question: the extended level has nothing to add to it
    g_probe.line_test = line_test;
    g_probe.progress = probe::Progress();
    g_probe.log.reset();
    g_probe.started_ms = uptime_ms();
    g_probe.ended_ms = 0;
  }
  g_probe_cancel = false;
  slot.probe_requested = true;
  return "";
}

bool stop_probe() {
  if (g_probe_port.load() < 0) return false;
  g_probe_cancel = true;
  return true;
}

ProbeStatus probe_status() {
  ProbeStatus out;
  std::lock_guard<std::mutex> guard(g_probe.lock);
  out.previous = kept_before_restart();
  if (g_probe.port < 0) return out;
  out.port = g_probe.port + 1;
  out.fast = g_probe.fast;
  out.extended = g_probe.extended;
  out.line_test = g_probe.line_test;
  out.progress = g_probe.progress;
  out.elapsed_ms = (g_probe.ended_ms != 0 ? g_probe.ended_ms : uptime_ms()) - g_probe.started_ms;
  if (g_probe.log) { out.log_size = g_probe.log->size(); out.truncated = g_probe.log->truncated(); }
  return out;
}

std::size_t probe_log_read(std::size_t from, char* out, std::size_t capacity) {
  std::lock_guard<std::mutex> guard(g_probe.lock);
  return g_probe.log ? g_probe.log->read(from, out, capacity) : 0;
}

std::string start_console(std::size_t index, const std::string& command) {
  if (index >= config::kSlotCount) return "no_port";
  Slot& slot = g_slots[index];
  std::lock_guard<std::mutex> guard(slot.lock);
  if (!slot.status.enabled || slot.status.kind != "pylontech" || slot.status.rs485_frames) return "not_pylontech";
  std::string canonical;
  if (!solar::console::allowed(command, canonical)) return "not_allowed";
  if (slot.console.state == "running" || g_probe_port.load() == static_cast<int>(index)) return "busy";
  slot.console = ConsoleStatus();
  slot.console.state = "running";
  slot.console.command = canonical;
  slot.console_requested = true;
  return "";
}

std::string start_history(std::size_t index, const solar::history::Request& request, const solar::history::Limits& limits) {
  if (index >= config::kSlotCount) return "no_port";
  Slot& slot = g_slots[index];
  std::lock_guard<std::mutex> guard(slot.lock);
  if (!slot.status.enabled) return "no_port";
  if (slot.status.kind != "pylontech" || slot.status.rs485_frames) return "not_pylontech";
  if (slot.history_running || slot.console.state == "running" || slot.battery_running || g_probe_port.load() == static_cast<int>(index)) return "busy";
  slot.history_request = request;
  slot.history_limits = limits;
  slot.history_running = true;
  slot.history_requested = true;
  return "";
}

std::string forget_absent_modules(std::size_t index) {
  if (index >= config::kSlotCount) return "no_port";
  Slot& slot = g_slots[index];
  std::lock_guard<std::mutex> guard(slot.lock);
  if (!slot.status.enabled || slot.status.kind != "pylontech" || slot.status.rs485_frames) return "not_pylontech";
  slot.forget_requested = true;
  return "";
}

ConsoleStatus console_status(std::size_t index) {
  if (index >= config::kSlotCount) return {};
  Slot& slot = g_slots[index];
  std::lock_guard<std::mutex> guard(slot.lock);
  return slot.console;
}

BmsSettingsStatus bms_settings(std::size_t index) {
  if (index >= config::kSlotCount) return {};
  Slot& slot = g_slots[index];
  std::lock_guard<std::mutex> guard(slot.lock);
  return slot.settings;
}

PortStatus status(std::size_t index) {
  if (index >= config::kSlotCount) return {};
  Slot& slot = g_slots[index];
  std::lock_guard<std::mutex> guard(slot.lock);
  return slot.status;
}

BatteryPortFacts battery_port_facts(std::size_t index) {
  BatteryPortFacts facts;
  if (index >= config::kSlotCount) return facts;
  Slot& slot = g_slots[index];
  std::lock_guard<std::mutex> guard(slot.lock);
  facts = slot.facts;
  facts.chemistry = slot.config.chemistry;
  facts.cells = slot.config.cells;
  facts.pylontech = slot.status.enabled && slot.status.kind == "pylontech" && !slot.status.rs485_frames;
  return facts;
}

std::string start_battery_job(std::size_t index, std::shared_ptr<BatteryJob> job) {
  if (index >= config::kSlotCount) return "no_port";
  if (!job) return "no_port";
  Slot& slot = g_slots[index];
  if (service_mode::blocked(slot.config.name)) return "busy";   // the batteries of a group in a service session are not written to
  std::lock_guard<std::mutex> guard(slot.lock);
  if (!slot.status.enabled || slot.status.kind != "pylontech" || slot.status.rs485_frames) return "not_pylontech";
  if (slot.battery_running || slot.battery_job || g_probe_port.load() == static_cast<int>(index)) return "busy";
  slot.battery_job = std::move(job);
  slot.battery_running = true;
  slot.battery_requested = true;
  return "";
}

bool cancel_battery_job(std::size_t index) {
  if (index >= config::kSlotCount) return false;
  Slot& slot = g_slots[index];
  std::lock_guard<std::mutex> guard(slot.lock);
  if (!slot.battery_job || slot.battery_job->committed.load()) return false;
  slot.battery_job->cancel = true;
  return true;
}

// The battery on CAN as one more battery of the summary and of its alerts, and on the port LED the owner gave it. Called by the CAN task at every publishing turn.
void note_can(const std::string& device, const solar::pylontech::Module* module, bool fell_silent) {
  const int led = g_can_led.load();
  if (led > 0) {
    if (module != nullptr) leds::good(static_cast<std::size_t>(led - 1));
    else if (fell_silent) leds::bad(static_cast<std::size_t>(led - 1));
  }
  if (module != nullptr && g_summary_wanted.load()) {
    std::lock_guard<std::mutex> guard(g_summary_lock);
    g_summary.note_battery(solar::SystemSummary::kCanSlot, device, {*module}, uptime_ms());
  }
  summary_tick(uptime_ms());
}

std::string equipment_replies(std::size_t index) {
  if (index >= config::kSlotCount) return "";
  Slot& slot = g_slots[index];
  std::lock_guard<std::mutex> guard(slot.lock);
  return slot.replies;
}

void set_capture(bool enabled, int frames) {
  std::lock_guard<std::mutex> guard(g_capture_lock);
  g_capture.configure(enabled, frames);
  g_capture_on.store(g_capture.enabled());
}

std::string capture_text() { std::lock_guard<std::mutex> guard(g_capture_lock); return g_capture.text(); }

void capture_clear() { std::lock_guard<std::mutex> guard(g_capture_lock); g_capture.clear(); }

std::string capture_json() {
  json::Writer w;
  std::lock_guard<std::mutex> guard(g_capture_lock);
  w.begin_object().field("enabled", g_capture.enabled()).field("capacity", static_cast<long long>(g_capture.capacity())).field("stored", static_cast<long long>(g_capture.size()))
      .field("dropped", static_cast<long long>(g_capture.dropped())).field("refused", static_cast<long long>(g_capture.refused())).end_object();
  return w.str();
}

std::string raw_dump(std::size_t index) {
  if (index >= config::kSlotCount) return "";
  Slot& slot = g_slots[index];
  // The dump (128 lines of hexadecimal) is made by the port's task only for a while after somebody asks for it: nobody is looking most of the time, and it was built every second.
  // The first answer can be an older dump; the panel asks again every few seconds.
  slot.raw_wanted_until_ms.store(uptime_ms() + 15000);
  std::lock_guard<std::mutex> guard(slot.lock);
  return slot.raw;
}

std::shared_ptr<const std::string> reading(std::size_t index) {
  if (index >= config::kSlotCount) return nullptr;
  Slot& slot = g_slots[index];
  std::lock_guard<std::mutex> guard(slot.lock);
  return slot.reading;
}

}  // namespace armor::manager
