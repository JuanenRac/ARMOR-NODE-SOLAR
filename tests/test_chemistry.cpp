// ARMOR-NODE-SOLAR - host tests: the chemistry, nominal voltage and limits of each battery port, the move from the node-wide limits, the alerts that follow them, and the
// addresses and the profile of a Pylontech RS485 port.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdio>
#include <string>
#include <vector>

#include "../core/solar_config.hpp"
#include "../core/solar_system.hpp"

static int failures = 0;
static int checks = 0;
#define CHECK(condition)                                                              \
  do {                                                                                \
    ++checks;                                                                         \
    if (!(condition)) {                                                               \
      ++failures;                                                                     \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #condition);                \
    }                                                                                 \
  } while (0)

using namespace armor;
using namespace armor::solar;

static bool refused(const config::Problems& found, const std::string& path) {
  for (const auto& p : found) if (p.path == path) return true;
  return false;
}
static config::Settings base_settings() {
  config::Settings base = config::default_settings("a1b2c3");
  base.sta.enabled = true;
  base.sta.ssid = "casa";
  base.sta.password = "una-clave-larga";
  return base;
}
// one module whose cells are all at `cell_v`
static std::vector<pylontech::Module> pack(int cells, double cell_v, double temp_c = 25.0) {
  pylontech::Module m;
  m.number = 1;
  m.present = true;
  m.voltage_v = cells * cell_v;
  m.current_a = 0;
  m.temperature_c = temp_c;
  m.temperature_low_c = temp_c;
  m.temperature_high_c = temp_c;
  m.cell_low_v = cell_v;
  m.cell_high_v = cell_v;
  m.soc_percent = 60;
  for (int i = 0; i < cells; ++i) m.cells_v.push_back(cell_v);
  return {m};
}
static bool has_alert(const std::vector<Alert>& alerts, const std::string& code) {
  for (const Alert& a : alerts) if (a.code == code) return true;
  return false;
}

static void test_chemistry_table() {
  // lithium iron phosphate is what every port had: the node-wide limits of before
  CHECK(config::chemistry_limits("lfp") == config::CellLimits{});
  CHECK(config::chemistry_limits("unknown") == config::CellLimits{});
  const config::CellLimits lto = config::chemistry_limits("lto"), ion = config::chemistry_limits("li-ion");
  CHECK(lto.low_alarm_mv == 1800 && lto.high_alarm_mv == 2800 && lto.temp_low_c == -30);
  CHECK(ion.low_alarm_mv == 3000 && ion.high_warn_mv == 4150 && ion.high_alarm_mv == 4200);
  // the cells in series of each nominal voltage
  CHECK(config::default_cells("lfp", 48) == 16 && config::default_cells("lfp", 24) == 8 && config::default_cells("lfp", 12) == 4 && config::default_cells("lfp", 0) == 0);
  CHECK(config::default_cells("lto", 48) == 21 && config::default_cells("li-ion", 48) == 14 && config::default_cells("li-ion", 24) == 7);
}

static void test_defaults_and_round_trip() {
  const config::Settings base = base_settings();
  for (const config::PortConfig& port : base.ports) CHECK(port.chemistry == "lfp" && port.nominal_v == 0 && port.cells == 0 && port.limits == config::CellLimits{} && port.addresses.empty() && port.rs485_profile == "pylontech" && !port.wake_1200);
  config::Settings edited;
  config::Problems problems;
  CHECK(config::load("{\"ports\":[{\"chemistry\":\"lto\",\"nominal_v\":48,\"cells\":21},{},{\"chemistry\":\"li-ion\",\"nominal_v\":48,\"cell_limits\":{\"high_alarm_mv\":4180}}]}", base, edited, problems));
  // another chemistry with no limits of its own takes that chemistry's; limits given are kept, the others stay as they were
  CHECK(edited.ports[0].chemistry == "lto" && edited.ports[0].nominal_v == 48 && edited.ports[0].cells == 21 && edited.ports[0].limits == config::chemistry_limits("lto"));
  CHECK(edited.ports[1].chemistry == "lfp" && edited.ports[1].limits == config::CellLimits{});
  CHECK(edited.ports[2].chemistry == "li-ion" && edited.ports[2].limits.high_alarm_mv == 4180 && edited.ports[2].limits.low_alarm_mv == 2800);
  // stored and read again: the same
  const std::string stored = config::to_json(edited, true);
  config::Settings again;
  problems.clear();
  CHECK(config::load(stored, base, again, problems));
  for (std::size_t i = 0; i < again.ports.size(); ++i) CHECK(again.ports[i].chemistry == edited.ports[i].chemistry && again.ports[i].limits == edited.ports[i].limits && again.ports[i].nominal_v == edited.ports[i].nominal_v);
  // the switch that keeps what the equipment says of its model is off in every port, is read, is stored and read again, and refuses what is not a boolean
  for (const config::PortConfig& port : base.ports) CHECK(!port.keep_replies);
  config::Settings kept;
  problems.clear();
  CHECK(config::load("{\"ports\":[{\"keep_replies\":true},{}]}", base, kept, problems) && kept.ports[0].keep_replies && !kept.ports[1].keep_replies);
  CHECK(config::to_json(kept, true).find("\"keep_replies\":true") != std::string::npos && config::to_json(edited, true).find("\"keep_replies\":true") == std::string::npos);
  config::Settings kept_again;
  problems.clear();
  CHECK(config::load(config::to_json(kept, true), base, kept_again, problems) && kept_again.ports[0].keep_replies);
  config::Settings refused;
  problems.clear();
  CHECK(!config::load("{\"ports\":[{\"keep_replies\":\"yes\"}]}", base, refused, problems));
  // what the panel is sent (no secrets) and what it puts back fits the panel's body limit with room to spare
  CHECK(config::to_json(edited, false).size() < 10 * 1024);
}

static void test_migration_from_node_wide_limits() {
  const config::Settings base = base_settings();
  // a settings file from before: the node-wide limits and ports with none of their own. Every lithium iron phosphate port takes them, so nothing changes for it.
  config::Settings edited;
  config::Problems problems;
  CHECK(config::load("{\"ports\":[{\"enabled\":false},{\"enabled\":false}],\"cell_limits\":{\"high_warn_mv\":3500,\"high_alarm_mv\":3600,\"delta_warn_mv\":40}}", base, edited, problems));
  CHECK(edited.cell_limits.high_alarm_mv == 3600);
  for (const config::PortConfig& port : edited.ports) CHECK(port.limits == edited.cell_limits);
  // a document that carries limits for a port is the new form: the node-wide ones are not copied over them
  config::Settings mixed;
  problems.clear();
  CHECK(config::load("{\"ports\":[{\"cell_limits\":{\"high_alarm_mv\":3640}}],\"cell_limits\":{\"high_alarm_mv\":3600,\"high_warn_mv\":3500}}", base, mixed, problems));
  CHECK(mixed.ports[0].limits.high_alarm_mv == 3640 && mixed.ports[1].limits == config::CellLimits{});
  // a lithium titanate port is not given the limits of lithium iron phosphate by the move
  config::Settings lto_first;
  problems.clear();
  CHECK(config::load("{\"ports\":[{\"chemistry\":\"lto\"}]}", base, lto_first, problems));
  const std::string stored = config::to_json(lto_first, true);
  config::Settings later;
  problems.clear();
  CHECK(config::load(stored, base, later, problems) && later.ports[0].limits == config::chemistry_limits("lto"));
}

static void test_refusals() {
  const config::Settings base = base_settings();
  config::Settings edited;
  config::Problems problems;
  CHECK(!config::load("{\"ports\":[{\"chemistry\":\"nmc\"}]}", base, edited, problems) && refused(problems, "ports.0.chemistry"));
  problems.clear();
  CHECK(!config::load("{\"ports\":[{\"nominal_v\":36}]}", base, edited, problems) && refused(problems, "ports.0.nominal_v"));
  problems.clear();
  CHECK(!config::load("{\"ports\":[{\"cells\":40}]}", base, edited, problems) && refused(problems, "ports.0.cells"));
  problems.clear();
  CHECK(!config::load("{\"ports\":[{\"cell_limits\":{\"low_alarm_mv\":3100}}]}", base, edited, problems) && refused(problems, "ports.0.cell_limits.low_alarm_mv"));
  problems.clear();
  CHECK(!config::load("{\"ports\":[{\"cell_limits\":{\"high_alarm_mv\":1200}}]}", base, edited, problems) && refused(problems, "ports.0.cell_limits.high_alarm_mv"));
  problems.clear();
  CHECK(!config::load("{\"ports\":[{\"rs485_profile\":\"seplos\"}]}", base, edited, problems) && refused(problems, "ports.0.rs485_profile"));
  problems.clear();
  CHECK(!config::load("{\"ports\":[{\"addresses\":\"0\"}]}", base, edited, problems) && refused(problems, "ports.0.addresses"));
  problems.clear();
  // the wake of an older console is only for a Pylontech console port
  CHECK(!config::load("{\"ports\":[{\"kind\":\"voltronic\",\"wake_1200\":true}]}", base, edited, problems) && refused(problems, "ports.0.wake_1200"));
  problems.clear();
  CHECK(!config::load("{\"ports\":[{\"kind\":\"pylontech\",\"dialect\":\"rs485\",\"wake_1200\":true}]}", base, edited, problems) && refused(problems, "ports.0.wake_1200"));
  problems.clear();
  CHECK(config::load("{\"ports\":[{\"kind\":\"pylontech\",\"wake_1200\":true}]}", base, edited, problems) && edited.ports[0].wake_1200);
}

static void test_addresses() {
  std::vector<int> a;
  CHECK(config::parse_addresses("", a) && a == std::vector<int>{2});   // the master, as always
  CHECK(config::parse_addresses("1", a) && a == std::vector<int>{1});
  CHECK(config::parse_addresses("1,3,16", a) && a == (std::vector<int>{1, 3, 16}));
  CHECK(config::parse_addresses("2-5, 9", a) && a == (std::vector<int>{2, 3, 4, 5, 9}));
  CHECK(config::parse_addresses("1-16", a) && a.size() == 16);
  CHECK(!config::parse_addresses("0", a) && a.empty());
  CHECK(!config::parse_addresses("17", a));
  CHECK(!config::parse_addresses("3-2", a));
  CHECK(!config::parse_addresses("2,2", a));
  CHECK(!config::parse_addresses("2,", a));
  CHECK(!config::parse_addresses("a", a));
  CHECK(!config::parse_addresses("1-16,1", a));
}

static void test_alerts_follow_the_port() {
  config::Settings s = base_settings();
  s.summary.alerts = true;
  s.ports[0].chemistry = "lto";
  s.ports[0].limits = config::chemistry_limits("lto");
  s.ports[1].chemistry = "li-ion";
  s.ports[1].limits = config::chemistry_limits("li-ion");
  // port 2 stays lithium iron phosphate: the node-wide alert limits of before
  SystemSummary summary;
  summary.configure(s.summary);
  for (std::size_t i = 0; i < config::kSlotCount; ++i) summary.set_port_limits(i, config::alert_limits(s, i));
  CHECK(config::alert_limits(s, 2).cell_over_mv == s.summary.cell_over_mv && config::alert_limits(s, 0).cell_over_mv == 2800 && config::alert_limits(s, 1).temperature_high_c == 45);
  // a lithium titanate pack of 21 cells at 2.3 V, a lithium-ion pack of 14 cells at 4.1 V: no alert (both were alerts with a single lithium iron phosphate setting below 2.8 V or above 3.65 V)
  summary.note_battery(0, "lto-pack", pack(21, 2.3, -10.0), 1000);
  summary.note_battery(1, "ion-pack", pack(14, 4.1), 1000);
  summary.note_battery(2, "lfp-pack", pack(16, 3.34), 1000);
  CHECK(summary.evaluate(1000).empty());
  // the same lithium-ion pack overcharged, and the lithium iron phosphate one at its old limit: both raise it
  summary.note_battery(1, "ion-pack", pack(14, 4.21), 2000);
  summary.note_battery(2, "lfp-pack", pack(16, 3.65), 2000);
  const std::vector<Alert> a = summary.evaluate(2000);
  CHECK(a.size() == 2 && has_alert(a, "cell_over_voltage"));
  // the lithium titanate pack at -10 degrees has no low temperature alert (its limit is -30), a lithium iron phosphate one does
  summary.note_battery(2, "lfp-pack", pack(16, 3.34, -10.0), 3000);
  summary.note_battery(1, "ion-pack", pack(14, 4.0), 3000);
  const std::vector<Alert> cold = summary.evaluate(3000);
  CHECK(cold.size() == 1 && cold[0].code == "temperature_low" && cold[0].device == "lfp-pack");
  // a lithium titanate pack overcharged
  summary.note_battery(0, "lto-pack", pack(21, 2.85), 4000);
  CHECK(has_alert(summary.evaluate(4000), "cell_over_voltage"));
}

int main() {
  test_chemistry_table();
  test_defaults_and_round_trip();
  test_migration_from_node_wide_limits();
  test_refusals();
  test_addresses();
  test_alerts_follow_the_port();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
