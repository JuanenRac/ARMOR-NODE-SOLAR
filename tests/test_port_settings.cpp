// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// The server's change of the settings of a battery port: off by default, only a battery port, values checked, nothing else touched.
#include <cassert>
#include <cstdio>
#include <string>

#include "../core/port_settings.hpp"

using namespace armor;

static std::string order(const std::string& more, const std::string& device = "battery-1") {
  return "{\"kind\":\"solar_port_settings_command\",\"node_id\":\"solar-1\",\"timestamp_ms\":1,\"command_id\":\"a1a1a1a112345678\",\"device\":\"" + device + "\"" + more + "}";
}

int main() {
  config::Settings s;
  s.node_id = "solar-1";
  s.ports[0].enabled = true; s.ports[0].kind = "pylontech"; s.ports[0].name = "battery-1"; s.ports[0].cells = 15;
  s.ports[1].enabled = true; s.ports[1].kind = "voltronic"; s.ports[1].name = "inverter-1";
  portsettings::Order o;
  const std::string lto = ",\"chemistry\":\"lto\",\"nominal_v\":24";
  assert(!s.remote_port_settings);
  assert(!s.remote_service);
  assert(std::string(portsettings::apply(order(lto), s, false, o)) == "disabled" && s.ports[0].chemistry == "lfp");
  s.remote_port_settings = true;
  assert(std::string(portsettings::apply(order(lto), s, true, o)) == "busy");
  assert(std::string(portsettings::apply(order(lto, "inverter-1"), s, false, o)) == "unknown_port");
  assert(std::string(portsettings::apply(order(",\"chemistry\":\"nimh\",\"nominal_v\":24"), s, false, o)) == "invalid");
  assert(std::string(portsettings::apply(order(",\"chemistry\":\"lto\",\"nominal_v\":36"), s, false, o)) == "invalid");
  assert(std::string(portsettings::apply(order(lto + ",\"cell_limits\":{\"low_alarm_mv\":2000,\"low_warn_mv\":1900,\"high_warn_mv\":2700,\"high_alarm_mv\":2800}"), s, false, o)) == "invalid");
  assert(std::string(portsettings::apply(order(lto + ",\"cell_limits\":{\"low_alarm_mv\":2000}"), s, false, o)) == "invalid");
  assert(s.ports[0].chemistry == "lfp" && s.ports[0].cells == 15);
  assert(portsettings::apply("{\"kind\":\"other\"}", s, false, o) == nullptr);
  assert(std::string(portsettings::apply(order(lto), s, false, o)) == "none");
  assert(s.ports[0].chemistry == "lto" && s.ports[0].nominal_v == 24 && s.ports[0].cells == 0);
  assert(s.ports[0].limits == config::chemistry_limits("lto"));
  assert(std::string(portsettings::apply(order(lto + ",\"cell_limits\":{\"low_alarm_mv\":1850,\"low_warn_mv\":2050,\"high_warn_mv\":2650,\"high_alarm_mv\":2750}"), s, false, o)) == "none");
  assert(s.ports[0].limits.low_alarm_mv == 1850 && s.ports[0].limits.high_alarm_mv == 2750);
  assert(portsettings::result_json("solar-1", 5, o, "none").find("\"restart_needed\":true") != std::string::npos);
  std::puts("port settings ok");
  return 0;
}
