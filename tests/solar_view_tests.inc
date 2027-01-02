// ARMOR-NODE-SOLAR - host tests of the figures of the view of the system and of the labelled temperatures, included by test_solar.cpp.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
// The grid power, grid and output currents and the three panel inputs of PI00 and PI17, the values a Growatt or a charge controller does not have, the temperature of every group of
// cells of a Pylontech module, the hardware the shared rules tell from a model and a serial number, and what a battery on CAN allows. Simulator and hand-written replies only.
#include "../core/armor_wire.hpp"
#include "../core/can_battery.hpp"
#include "../core/pylontech_hardware.hpp"

static bool view_contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
static bool view_valid_battery(const std::string& payload) { armor::json::Value doc; return armor::json::parse(payload, doc) && armor::wire::validate_solar_battery(doc); }
static bool view_valid_inverter(const std::string& payload) { armor::json::Value doc; return armor::json::parse(payload, doc) && armor::wire::validate_solar_inverter(doc); }

static void test_view_cell_temperature_groups() {
  std::vector<double> cells;
  pylontech::BatExtras extras;
  CHECK(pylontech::parse_bat(kUs2000Bat, cells, nullptr, nullptr, nullptr, &extras) == 15);
  CHECK(extras.temperatures_c.size() == 15 && extras.coulomb.size() == 15 && extras.coulomb[0] == 60 && extras.coulomb[6] == 52);
  std::vector<pylontech::TempSensor> groups = pylontech::cell_temperature_groups(extras.temperatures_c, extras.temperature_states);
  CHECK(groups.size() == 1 && groups[0].label == "1-15" && groups[0].c == 36.0 && groups[0].state == "Normal");   // an old US2000 prints one sensor for every cell
  std::string three = "Battery  Volt  Curr  Tempr  Base State  Volt. State  Curr. State  Temp. State  Coulomb\n";
  for (int i = 0; i < 15; ++i) {
    const int milli = i < 5 ? 22000 : i < 10 ? 23000 : 24500;
    three += std::to_string(i) + " 3300 0 " + std::to_string(milli) + " Idle Normal Normal " + (i == 12 ? "High" : "Normal") + " 80% 40000 mAH\n";
  }
  CHECK(pylontech::parse_bat(three, cells, nullptr, nullptr, nullptr, &extras) == 15);
  groups = pylontech::cell_temperature_groups(extras.temperatures_c, extras.temperature_states);
  CHECK(groups.size() == 3 && groups[0].label == "1-5" && groups[1].label == "6-10" && groups[2].label == "11-15");
  CHECK(groups[0].c == 22.0 && groups[2].c == 24.5 && groups[2].state == "High" && groups[1].state == "Normal");
  // a table whose readings change from cell to cell is put in groups of five with the highest of each
  std::vector<double> ramp;
  for (int i = 0; i < 16; ++i) ramp.push_back(20.0 + i);
  groups = pylontech::cell_temperature_groups(ramp, {});
  CHECK(groups.size() == 4 && groups[0].label == "1-5" && groups[0].c == 24.0 && groups[3].label == "16" && groups[3].c == 35.0);
  // a table without the temperature column has no groups (never made up)
  CHECK(pylontech::parse_bat("0 3300 0\n1 3301 0\n2 3302 0\n", cells, nullptr, nullptr, nullptr, &extras) == 3 && extras.temperatures_c.empty() && extras.coulomb.empty());
}

static void test_view_module_message() {
  std::vector<pylontech::Module> modules(2);
  modules[0].number = 1; modules[0].present = true; modules[0].model = "US2000B"; modules[0].voltage_v = 49.8; modules[0].temperature_c = 24; modules[0].soc_percent = 80;
  modules[0].console_temperatures = true; modules[0].has_temperature_range = true; modules[0].temperature_low_c = 21; modules[0].temperature_high_c = 23; modules[0].temperature_state = "Normal";
  modules[0].has_mos_temperature = true; modules[0].mos_temperature_c = 27; modules[0].mosfet_temperature_state = "Normal";
  pylontech::TempSensor g; g.label = "1-5"; g.c = 21; modules[0].cell_groups.push_back(g); g.label = "6-10"; g.c = 22; modules[0].cell_groups.push_back(g); g.label = "11-15"; g.c = 23; modules[0].cell_groups.push_back(g);
  modules[0].cells_coulomb = {80, 81, 79};
  modules[1].number = 2; modules[1].present = true; modules[1].model = "US3000C"; modules[1].voltage_v = 49.8; modules[1].temperature_c = 25;
  modules[1].plate.chip = "newer"; modules[1].plate.serial = "K21TESTC3000001";
  const std::vector<pylontech::TempSensor> sensors = pylontech::sensors_of(modules[0]);
  CHECK(sensors.size() == 5 && std::string(sensors[0].kind) == "bms" && std::string(sensors[1].kind) == "cells" && std::string(sensors[4].kind) == "mos");
  const std::string json = battery_json("solar-1", "pack-1", 1000, modules);
  CHECK(view_contains(json, "\"temperature_sensors\":[{\"kind\":\"bms\",\"c\":24.0"));
  CHECK(view_contains(json, "{\"kind\":\"cells\",\"label\":\"6-10\",\"c\":22.0"));
  CHECK(view_contains(json, "\"temperature_low_c\":21.0") && view_contains(json, "\"temperature_high_c\":23.0"));
  CHECK(view_contains(json, "\"cells_coulomb_percent\":[80,81,79]"));
  CHECK(view_contains(json, "\"hardware\":{\"source\":\"deduced_serial\",\"year\":2021,\"plant\":\"K\",\"revision\":\"C3\",\"board\":\"MMCB_US04_V21R02\",\"cells_series\":15,\"family\":\"us_c\",\"part\":\"N32G455VEL7\"}"));
  CHECK(view_contains(json, "\"mix_notes\":[\"master_older\"]"));   // a US2000B is the master of a US3000C
  CHECK(view_valid_battery(json));
}

static void test_view_hardware_rules() {
  hardware::Hardware h = hardware::identify("UP2500", "");
  CHECK(h.known && h.family == "up2500" && h.cells_series == 8 && h.voltage_v == 24.0 && h.year == 0 && !h.deduced);
  h = hardware::identify("us2000b plus", "");
  CHECK(h.known && h.family == "us_old");
  h = hardware::identify("US5000D", "P25ABCDD1234567");
  CHECK(h.known && h.year == 2025 && h.plant == 'P' && h.revision == "D" && h.deduced);
  h = hardware::identify("US3000C", "PPTBH02400809154");   // the year digits are not where the rules look: nothing is told of the year
  CHECK(h.known && h.year == 0 && h.plant == 'P' && h.board == "MMCB_US04");
  CHECK(!hardware::identify("Turbo 2.4", "X21000000000").known);
  // a chip that changes with the board revision is not named while the serial number that holds the revision is unread
  CHECK(hardware::identify("US3000C", "").part.empty() && hardware::identify("US3000C", "PPTBH02400809154").part == "STM32F107");
  CHECK(hardware::identify("US2000B", "").part == "TM4C123BH6PZI7");
  std::vector<hardware::Hardware> mix = {hardware::identify("UP2500", ""), hardware::identify("US2000C", "")};
  std::vector<std::string> notes = hardware::mix_notes(mix);
  CHECK(notes.size() == 3 && notes[0] == "cells_mismatch" && notes[1] == "master_older" && notes[2] == "voltage_mismatch");
  mix = {hardware::identify("UP5000", ""), hardware::identify("US5000", "")};
  notes = hardware::mix_notes(mix);
  CHECK(notes.size() == 1 && notes[0] == "family_mismatch");
  mix = {hardware::identify("US5000D", ""), hardware::identify("US2000C", ""), hardware::identify("unknown", "")};
  CHECK(hardware::mix_notes(mix).empty());   // the newest as the master, and an unknown model is left out
  // the chip rules of the node and the shared table say the same of every model the table names
  for (const hardware::Model& model : hardware::kModels) CHECK(battery::tm4c123_model(model.name) == (std::string(model.chip) == "tm4c123"));
  CHECK(hardware::identify("US3000", "").chip == "tm4c123" && hardware::identify("US3000C", "").chip.empty());
  h = hardware::identify("US5000", "P22TESTC20000001");
  CHECK(h.revision == "C2" && h.board == "MMCB_U150_V10R03" && h.part == "STM32F107VCT6" && h.year == 2022);   // the owner's US5000
  CHECK(hardware::identify("US5000", "P22TESTC50000001").part.empty());   // C5 is not confirmed
}

static void test_view_inverter_figures() {
  voltronic::Status s;
  CHECK(voltronic::parse_qpigs_pi00("231.0 001200 50.0 0005.0 230.0 000690 50.0 003.0 023 380.0 379.0 052.4 000.0 064 00400 00250 00000 210.0 190.0 000.0 041.0 0000101010", s));
  CHECK(s.has_grid_w && s.grid_w == 1200 && s.grid_a == 5.0 && s.out_a == 3.0 && s.three_inputs && s.pv_a_calculated && s.not_reported.empty());
  std::string json = inverter_json("solar-1", "pi00", 1000, 'L', s, {});
  CHECK(view_contains(json, "\"grid_a\":5.0") && view_contains(json, "\"grid_w\":1200") && view_contains(json, "\"out_a\":3.0"));
  CHECK(view_contains(json, "\"pv_v\":210.0") && view_contains(json, "\"pv2_v\":190.0") && view_contains(json, "\"pv2_w\":250") && !view_contains(json, "pv3_"));
  CHECK(view_contains(json, "\"pv_a_source\":\"calculated\"") && view_valid_inverter(json));
  // the grid power with the sign digit 1 is fed into the grid
  CHECK(voltronic::parse_qpigs_pi00("231.0 100800 50.0 1003.5 230.0 000690 50.0 003.0 023 380.0 379.0 052.4 000.0 064 00400 00000 00000 210.0 000.0 000.0 041.0 0000101010", s));
  CHECK(s.grid_w == -800 && s.grid_a == 3.5 && !s.three_inputs);
  // what a model marks with dashes is named as not reported
  CHECK(voltronic::parse_qpigs_pi00("---.- 000000 ---.- 0000.0 230.0 000690 50.0 003.0 023 380.0 379.0 052.4 000.0 064 00400 00000 00000 210.0 000.0 000.0 041.0 0000101010", s));
  json = inverter_json("solar-1", "pi16", 1000, 'B', s, {});
  CHECK(view_contains(json, "\"not_reported\":[\"grid_v\",\"grid_hz\"]") && view_valid_inverter(json));
  // PI17 says the real current of the panels, of the grid and of the output, and the grid power with the line direction
  voltronic::Status p;
  CHECK(voltronic::pi17::parse_gs("3200,2900,0050,0040,0528,076,-00125,2300,0000,0000,5000,0010,0000,0000,2301,0000,0000,5001,0035,0000,0000,038,045,025,0", p));
  CHECK(p.input_a[0] == 5.0 && p.input_a[1] == 4.0 && p.grid_a == 1.0 && p.out_a == 3.5 && !p.pv_a_calculated && p.pv_a == 5.0);
  CHECK(voltronic::pi17::parse_ps("00900,00300,00150,00000,00000,00000,00450,00800,00000,00000,00800,00850,00000,00000,00850,016,1,1,1,2,2,2", p));
  CHECK(p.has_grid_w && p.grid_w == -450 && p.has_battery_w && p.battery_w == -150);
  // a charge controller has no AC side: named, not shown as 0
  voltronic::Status c;
  CHECK(voltronic::parse_qpigs_pi34("100.0 52.0 10.0 05.0 05.0 0520 030 00.0 00.0 000 01000000", c));
  json = inverter_json("solar-1", "mppt", 1000, 'L', c, {});
  CHECK(view_contains(json, "\"not_reported\":[\"grid_v\",\"grid_hz\",\"out_v\",\"out_hz\",\"out_va\",\"out_w\",\"load_percent\",\"battery_percent\"]") && view_valid_inverter(json));
}

static void test_view_can_requests() {
  can::Battery b;
  can::Frame f;
  f.id = can::kLimits; f.length = 8;
  f.data = {0x14, 0x02, 0xF4, 0x01, 0xF4, 0x01, 0xD6, 0x01};   // 53.2 V, 50.0 A, 50.0 A, 47.0 V
  b.on_frame(f, 100);
  f = can::Frame(); f.id = can::kRequests; f.length = 2; f.data[0] = 0xC0;   // charge and discharge allowed
  b.on_frame(f, 110);
  f = can::Frame(); f.id = can::kMeasures; f.length = 6; f.data = {0x74, 0x13, 0x0A, 0x00, 0xE6, 0x00};
  b.on_frame(f, 120);
  pylontech::SystemSheet system;
  CHECK(b.system(200, system) && system.charge_voltage_v > 53.1 && system.charge_voltage_v < 53.3 && system.discharge_voltage_v > 46.9 && system.discharge_voltage_v < 47.1);
  CHECK(system.charge_allowed == 1 && system.discharge_allowed == 1 && system.force_charge == 0 && system.charge_current_a == 50.0);
  pylontech::Module m;
  CHECK(b.module(200, m));
  const std::string json = battery_json("solar-1", "can-1", 1000, {m}, 1, &system);
  CHECK(view_contains(json, "\"charge_allowed\":true") && view_contains(json, "\"discharge_voltage_v\":47.00") && view_valid_battery(json));
  CHECK(!b.system(200000, system));   // nothing heard lately
}

static void test_solar_view() {
  test_view_cell_temperature_groups();
  test_view_module_message();
  test_view_hardware_rules();
  test_view_inverter_figures();
  test_view_can_requests();
}
