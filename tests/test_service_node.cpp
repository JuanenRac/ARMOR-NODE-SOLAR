// ARMOR-NODE-SOLAR host tests - the service mode as the server sees it: a whole swap and a whole short stop walked with a simulated group, the refusals, a restart in the middle.
// With "--emit DIR" every message it wrote is left there, to be checked against ARMOR-COMMON's schemas or fed to the server.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

#include "service_check.hpp"
#include "service_node.hpp"

using namespace armor::solar;
using namespace armor::solar::service;
namespace json = armor::json;

namespace {
std::vector<std::pair<std::string, std::string>> g_said;   // topic suffix, message

GroupView group(const std::vector<std::string>& serials) {
  GroupView v;
  v.known = true;
  v.current_a = 0.0;
  int n = 0;
  for (const std::string& s : serials) v.seen.push_back(Seen{++n, s, 52000});
  return v;
}

std::string order(const std::string& command, const std::string& op, const std::string& more = "", const std::string& session = "00000000000000aa") {
  return "{\"kind\":\"solar_service_command\",\"node_id\":\"solar-1\",\"timestamp_ms\":5,\"command_id\":\"" + command + "\",\"session_id\":\"" + session +
         "\",\"device\":\"bank\",\"op\":\"" + op + "\",\"by\":\"ana\"" + more + "}";
}

std::string field(const std::string& message, const char* name) {
  json::Value d;
  if (!json::parse(message, d)) return "?";
  return d.string_or(name, "");
}

struct Sim {
  Node node;
  Context ctx{"solar-1", true, false};
  std::int64_t now = 1000;
  std::string send(const std::string& text) {
    const std::string r = node.handle(text, ctx, now, 1000000 + now);
    if (!r.empty()) g_said.emplace_back("result", r);
    return r;
  }
  std::string refusal(const std::string& text) { return field(send(text), "refusal"); }
  std::vector<std::string> tell(std::int64_t step = 1000) {
    now += step;
    std::vector<std::string> states = node.states("solar-1", now, 1000000 + now);
    for (const std::string& s : states) g_said.emplace_back("session", s);
    return states;
  }
  void read(const GroupView& v) { now += 1000; node.observe("solar-1", "bank", v, now); }
};
}  // namespace

int main(int argc, char** argv) {
  const std::string start = ",\"case\":\"swap\",\"battery\":{\"serial\":\"OLD3\"},\"position\":3,\"expected_minutes\":60,\"origin\":\"studio\"";
  {
    Sim sim;
    CHECK(sim.node.handle("not json", sim.ctx, 0, 0).empty() && sim.node.handle("{\"kind\":\"solar_service_command\",\"node_id\":\"other\"}", sim.ctx, 0, 0).empty());
    sim.ctx.enabled = false;
    CHECK(sim.refusal(order("0000000000000001", "start", start)) == "disabled");
    sim.ctx.enabled = true;
    CHECK(sim.refusal(order("0000000000000002", "start", start)) == "unknown_port");
    sim.node.known_port("bank");
    CHECK(sim.refusal(order("0000000000000003", "start", start)) == "not_ready");   // nothing read yet
    sim.read(group({"M1", "M2", "OLD3", "M4"}));
    sim.ctx.busy = true;
    CHECK(sim.refusal(order("0000000000000004", "start", start)) == "busy");
    sim.ctx.busy = false;
    CHECK(sim.refusal(order("0000000000000005", "step", ",\"to\":\"group_off\"")) == "no_session");
    CHECK(sim.refusal(order("0000000000000006", "start", start)) == "none");
    CHECK(sim.node.blocked("solar-1", "bank") && !sim.node.blocked("solar-1", "other"));
    CHECK(sim.send(order("0000000000000006", "start", start)).find("\"accepted\":true") != std::string::npos);   // repeated by the network: the same answer
    CHECK(sim.refusal(order("0000000000000007", "start", start, "00000000000000bb")) == "busy");
    CHECK(sim.send(order("0000000000000008", "start", start, "00000000000000bb")).find("\"busy_by\":\"ana\"") != std::string::npos);
    auto states = sim.tell();
    CHECK(states.size() == 1 && field(states[0], "phase") == "preparing" && field(states[0], "group_data") == "reading");
    CHECK(sim.tell().empty() && sim.tell(Node::kStateEveryMs).size() == 1);   // quiet until it changes, and told every minute
    CHECK(sim.refusal(order("0000000000000009", "step", ",\"to\":\"removed\"")) == "wrong_phase");
    CHECK(sim.refusal(order("000000000000000a", "close")) == "not_ready");
    CHECK(sim.refusal(order("000000000000000b", "step", ",\"to\":\"group_off\"")) == "none");
    states = sim.tell();
    CHECK(states.size() == 1 && field(states[0], "group_data") == "none");
    CHECK(sim.refusal(order("000000000000000c", "step", ",\"to\":\"removed\"")) == "none");

    // the node restarts in the middle: the session is the same one
    const std::string kept = sim.node.save(sim.now);
    Sim again;
    again.node.known_port("bank");
    CHECK(again.node.load(kept, 500));
    CHECK(again.node.blocked("solar-1", "bank"));
    again.now = 500;
    CHECK(again.refusal(order("000000000000000d", "step", ",\"to\":\"group_on\"")) == "none");
    again.read(group({"M1", "M2", "NEW9", "M4"}));
    again.read(group({"M1", "M2", "NEW9", "M4"}));
    states = again.tell();
    CHECK(states.size() == 1 && field(states[0], "phase") == "awaiting_answer" && field(states[0], "question") == "serial_new");
    CHECK(again.refusal(order("000000000000000e", "answer", ",\"answer\":\"new_battery\",\"serial\":\"NEW9\"")) == "invalid");   // not read from its label
    CHECK(again.refusal(order("000000000000000f", "answer", ",\"answer\":\"new_battery\",\"serial\":\"NEW9\",\"serial_source\":\"qr\"")) == "none");
    again.read(group({"M1", "M2", "NEW9", "M4"}));
    states = again.tell();
    CHECK(states.size() == 1 && field(states[0], "phase") == "closed" && field(states[0], "outcome") == "replaced");
    CHECK(!again.node.blocked("solar-1", "bank") && again.node.machine.sessions().empty() && again.tell().empty());
  }
  {
    // a short stop of the last battery, with more time asked, and one cancelled
    Sim sim;
    sim.node.known_port("bank");
    sim.read(group({"M1", "M2"}));
    CHECK(sim.refusal(order("1000000000000001", "start", ",\"case\":\"short\",\"battery\":{\"serial\":\"M2\"},\"position\":2,\"expected_minutes\":1")) == "none");
    CHECK(sim.refusal(order("1000000000000002", "step", ",\"to\":\"group_off\"")) == "none");
    sim.now += 120000;
    sim.node.machine.tick(sim.now);
    auto states = sim.tell();
    CHECK(states.size() == 1 && field(states[0], "question") == "overdue");
    CHECK(sim.refusal(order("1000000000000003", "extend", ",\"add_minutes\":30")) == "none");
    CHECK(sim.refusal(order("1000000000000004", "step", ",\"to\":\"removed\"")) == "none");
    CHECK(sim.refusal(order("1000000000000005", "step", ",\"to\":\"group_on\"")) == "none");
    sim.read(group({"M1", "M2"}));
    sim.read(group({"M1", "M2"}));
    states = sim.tell();
    CHECK(states.size() == 1 && field(states[0], "outcome") == "reinstated");
    CHECK(sim.refusal(order("1000000000000006", "start", ",\"case\":\"add\"", "00000000000000cc")) == "none");
    CHECK(sim.refusal(order("1000000000000007", "cancel", ",\"reason\":\"not today\"", "00000000000000cc")) == "none");
    states = sim.tell();
    CHECK(states.size() == 1 && field(states[0], "phase") == "cancelled");
  }
  {
    // a session that ends with the broker away is kept and told when it is back
    Sim sim;
    sim.node.known_port("bank");
    sim.read(group({"M1", "M2"}));
    CHECK(sim.refusal(order("2000000000000001", "start", ",\"case\":\"add\"")) == "none");
    sim.tell();
    CHECK(sim.refusal(order("2000000000000002", "cancel", ",\"reason\":\"no\"")) == "none");
    CHECK(sim.node.states("solar-1", sim.now + 1000, 1, false).empty() && sim.node.machine.sessions().size() == 1);
    CHECK(sim.node.take_unsaved() && !sim.node.take_unsaved());
    Sim again;
    again.node.known_port("bank");
    CHECK(again.node.load(sim.node.save(sim.now), 500));   // and across a restart
    const auto states = again.tell();
    CHECK(states.size() == 1 && field(states[0], "phase") == "cancelled" && again.node.machine.sessions().empty());
  }
  {
    // batteries that tell no serial: the ones that were there coming back close the session
    Sim sim;
    sim.node.known_port("bank");
    sim.read(group({"", "", ""}));
    CHECK(sim.refusal(order("3000000000000001", "start", ",\"case\":\"short\",\"position\":2")) == "none");
    CHECK(sim.refusal(order("3000000000000002", "step", ",\"to\":\"group_off\"")) == "none");
    CHECK(sim.refusal(order("3000000000000003", "step", ",\"to\":\"removed\"")) == "none");
    CHECK(sim.refusal(order("3000000000000004", "step", ",\"to\":\"group_on\"")) == "none");
    sim.read(group({"", "", ""}));
    sim.read(group({"", "", ""}));
    const auto states = sim.tell();
    CHECK(states.size() == 1 && field(states[0], "phase") == "closed" && field(states[0], "outcome") == "reinstated");
  }
  if (argc == 3 && std::string(argv[1]) == "--emit") {
    int n = 0;
    for (const auto& [kind, message] : g_said) std::ofstream(std::string(argv[2]) + "/" + std::to_string(1000 + n++) + "_" + kind + ".json") << message;
  }
  FINISH("test_service_node");
}
