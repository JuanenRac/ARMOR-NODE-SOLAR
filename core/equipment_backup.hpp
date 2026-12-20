// ARMOR-NODE-SOLAR - the copy of what the equipment said (its last readings and its answers about itself) that an administrator downloads from the node, port by port.
// It is built from the few fields named here and from nothing else: the settings of the node, with its passwords, keys and PINs, are not an input of any function of this file.
// The answers may hold serial numbers of the equipment. Nothing is restored from this copy: it is a record, for example before somebody updates an inverter or a battery.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <string>
#include <string_view>

#include "json.hpp"

namespace armor::solar::backup {

struct Port {
  int number = 0;
  std::string name, kind, dialect;
  int baud = 0;
  std::string state;
};

// The document is head(), then one port() per port separated by commas, then tail(). `created_ms`: the node's wall clock, 0 while it is not set.
inline std::string head(std::string_view node_id, std::string_view firmware, long long created_ms) {
  json::Writer w;
  w.begin_object().field("kind", "armor-solar-equipment-copy").field("schema", 1).field("node_id", node_id).field("firmware", firmware);
  if (created_ms > 0) w.key("created_ms").integer(created_ms);
  std::string out = w.str();   // the object is left open
  out += ",\"ports\":[";
  return out;
}

// `reading` and `replies` are JSON the node made itself (the message of the port, ReplyBook::json()); empty is written as null and [].
inline std::string port(const Port& p, std::string_view reading, std::string_view replies) {
  json::Writer w;
  w.begin_object().field("port", p.number).field("name", p.name).field("kind", p.kind).field("dialect", p.dialect).field("baud", p.baud).field("state", p.state);
  std::string out = w.str();
  out += ",\"reading\":";
  out += reading.empty() ? std::string_view("null") : reading;
  out += ",\"replies\":";
  out += replies.empty() ? std::string_view("[]") : replies;
  out += '}';
  return out;
}

// `can`: the CAN link's status, or empty when it is off.
inline std::string tail(std::string_view can) {
  std::string out = "],\"can\":";
  out += can.empty() ? std::string_view("null") : can;
  out += '}';
  return out;
}

}  // namespace armor::solar::backup
