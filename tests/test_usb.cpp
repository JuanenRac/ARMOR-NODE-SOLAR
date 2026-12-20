// ARMOR-NODE-SOLAR - host tests of the USB-HID line of an inverter (core/usb_hid_link.hpp) and of its setting.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// The adapter here is a double: it joins the output reports into the question and cuts its answer into reports of 8 bytes. No USB device was used.
#include <cstdio>
#include <string>
#include <vector>

#include "../core/poller.hpp"
#include "../core/solar_config.hpp"
#include "../core/usb_hid_link.hpp"

using namespace armor;

static int g_failures = 0;
#define CHECK(condition) do { if (!(condition)) { ++g_failures; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition); } } while (false)

using Bytes = std::vector<std::uint8_t>;

static usbhid::DeviceInfo cypress() {
  usbhid::DeviceInfo info;
  info.present = true;
  info.hid = true;
  info.vid = 0x0665;
  info.pid = 0x5161;
  info.interface_class = 3;
  return info;
}

// A frame of the protocol: '(' + text + CRC + CR.
static Bytes reply(const std::string& text) {
  Bytes frame{'('};
  frame.insert(frame.end(), text.begin(), text.end());
  const auto crc = solar::voltronic::wire_crc(frame.data(), frame.size());
  frame.push_back(crc[0]);
  frame.push_back(crc[1]);
  frame.push_back('\r');
  return frame;
}

// The adapter cuts an answer into reports of 8, the last filled with zeros.
static void deliver(usbhid::Link& link, const Bytes& frame) {
  for (std::size_t from = 0; from < frame.size(); from += 8) {
    std::uint8_t report[8] = {};
    for (std::size_t i = 0; i < 8 && from + i < frame.size(); ++i) report[i] = frame[from + i];
    link.on_report(report, 8);
  }
}

static Bytes take(usbhid::Link& link) {
  Bytes out(1024);
  out.resize(link.read(out.data(), out.size()));
  return out;
}

static void fragmentation() {
  usbhid::Link link;
  link.connected(cypress());
  Bytes question;
  CHECK(solar::voltronic::build_command("QPIGS2", question));   // 9 bytes: two reports
  std::vector<Bytes> sent;
  CHECK(link.transmit(question.data(), question.size(), [&sent](const std::uint8_t* r, std::size_t n) { sent.emplace_back(r, r + n); return true; }));
  CHECK(sent.size() == 2);
  CHECK(sent[0].size() == 8 && sent[1].size() == 8);
  CHECK(Bytes(sent[0].begin(), sent[0].end()) == Bytes(question.begin(), question.begin() + 8));
  CHECK(sent[1][0] == '\r');
  for (std::size_t i = 1; i < 8; ++i) CHECK(sent[1][i] == 0);
  CHECK(link.counters.reports_out == 2 && link.counters.bytes_out == 9);
  // a report that does not go stops the question
  int tries = 0;
  CHECK(!link.transmit(question.data(), question.size(), [&tries](const std::uint8_t*, std::size_t) { ++tries; return false; }));
  CHECK(tries == 1 && link.counters.send_failures == 1);
}

static void joining_and_crc() {
  usbhid::Link link;
  link.connected(cypress());
  const std::uint8_t idle[8] = {};
  link.on_report(idle, 8);
  CHECK(link.waiting() == 0);
  for (const char* text : {"B", "L", "PI30", "230.0 50.0 230.0 50.0 0300 0250 010 360 48.0 000 100 0031 00.0 000.0 00.00 00000"}) {
    const Bytes frame = reply(text);
    deliver(link, frame);
    link.on_report(idle, 8);
    const Bytes got = take(link);
    CHECK(got == frame);   // the filling after the CR is gone
    std::string read;
    CHECK(solar::voltronic::parse_reply(got.data(), got.size(), read) && read == text);
  }
  // a zero before the CR stays (a CRC byte may be zero)
  const std::uint8_t with_zero[8] = {'(', 'A', 0, 'B', '\r', 'x', 'y', 0};
  link.on_report(with_zero, 8);
  CHECK(take(link) == Bytes({'(', 'A', 0, 'B', '\r'}));
  // a damaged byte is still refused by the CRC
  Bytes damaged = reply("PI30");
  damaged[2] ^= 1;
  deliver(link, damaged);
  const Bytes got = take(link);
  std::string read;
  CHECK(!solar::voltronic::parse_reply(got.data(), got.size(), read));
  // read in small pieces, and the buffer never grows past its limit
  deliver(link, reply("PI30"));
  std::uint8_t three[3];
  CHECK(link.read(three, 3) == 3 && three[0] == '(');
  link.discard();
  const std::uint8_t full[8] = {'a', 'a', 'a', 'a', 'a', 'a', 'a', 'a'};
  for (int i = 0; i < 100; ++i) link.on_report(full, 8);
  CHECK(link.waiting() == usbhid::kBufferLimit);
  CHECK(link.counters.dropped == 800 - usbhid::kBufferLimit);
}

static void disconnection() {
  usbhid::Link link;
  std::uint8_t one[1] = {'Q'};
  const auto yes = [](const std::uint8_t*, std::size_t) { return true; };
  CHECK(!link.transmit(one, 1, yes));   // nothing plugged in
  CHECK(link.id_text().empty());
  link.connected(cypress());
  CHECK(link.ready() && link.id_text() == "0665:5161");
  const std::uint8_t half[8] = {'(', '2', '3', '0', '.', '0', ' ', '5'};
  link.on_report(half, 8);
  CHECK(link.waiting() == 8);
  link.disconnected();
  CHECK(!link.ready() && link.waiting() == 0 && link.counters.disconnects == 1);
  link.on_report(half, 8);   // a late report of the device that is gone
  CHECK(link.waiting() == 0);
  link.connected(cypress());
  CHECK(link.ready() && link.waiting() == 0 && link.counters.connects == 2);
  link.disconnected();
  usbhid::DeviceInfo serial;   // something that is not HID: seen, never used
  serial.present = true;
  serial.vid = 0x1a86;
  serial.pid = 0x7523;
  serial.interface_class = 0xFF;
  link.seen(serial);
  CHECK(link.counters.connects == 2);
  CHECK(!link.ready() && !link.transmit(one, 1, yes));
  CHECK(link.diagnosis().find("1a86:7523") != std::string::npos);
  CHECK(link.diagnosis().find("hid=no") != std::string::npos);
}

static void ids() {
  std::uint16_t id = 1;
  CHECK(usbhid::parse_id("", id) && id == 0);
  CHECK(usbhid::parse_id("0665", id) && id == 0x0665);
  CHECK(usbhid::parse_id("A1f0", id) && id == 0xA1F0);
  CHECK(!usbhid::parse_id("665", id));
  CHECK(!usbhid::parse_id("06g5", id));
  CHECK(usbhid::wanted(0, 0, 1, 2) && usbhid::wanted(1, 0, 1, 2) && !usbhid::wanted(1, 3, 1, 2) && !usbhid::wanted(2, 0, 1, 2));
}

// The poller over the line: the same questions as on a serial port, answered through reports; then silence (the time limit) and the device gone.
static void polling() {
  solar::Poller poller(config::Kind::kVoltronic, "solar-test", "inverter-usb", 5, 0, "pi30");
  usbhid::Link link;
  link.connected(cypress());
  std::uint64_t now = 1000;
  Bytes question;
  const auto send = [&question](const std::uint8_t* r, std::size_t n) { question.insert(question.end(), r, r + n); return true; };
  bool published = false;
  std::string topic, payload;
  for (int turn = 0; turn < 200 && !published; ++turn) {
    now += 100;
    const Bytes request = poller.next_tx(now);
    if (!request.empty()) {
      question.clear();
      CHECK(link.transmit(request.data(), request.size(), send));
      std::string text(question.begin(), question.end());
      if (text.rfind("QPIGS", 0) == 0) deliver(link, reply("230.0 50.0 230.0 50.0 0300 0250 010 360 52.40 012 081 0041 10.9 180.0 52.40 00000 00010110 00 00 01960 010"));
      else if (text.rfind("QMOD", 0) == 0) deliver(link, reply("L"));
      else if (text.rfind("QPIWS", 0) == 0) deliver(link, reply("00000000000000000000000000000000"));
      else deliver(link, reply("NAK"));
    }
    const Bytes got = take(link);
    if (!got.empty()) poller.on_rx(got.data(), got.size(), now);
    published = poller.take_message(now, topic, payload);
  }
  CHECK(published);
  CHECK(topic == "armor/solar/solar-test/inverter-usb/state");
  CHECK(payload.find("\"kind\":\"inverter\"") != std::string::npos);
  // unplugged: nothing answers, the poller counts time limits and no reading comes
  link.disconnected();
  const auto before = poller.stats().timeouts;
  for (int turn = 0; turn < 200; ++turn) {
    now += 100;
    const Bytes request = poller.next_tx(now);
    if (!request.empty()) CHECK(!link.transmit(request.data(), request.size(), send));
  }
  CHECK(poller.stats().timeouts > before);
}

static void setting() {
  config::Settings base = config::default_settings("a1b2c3");
  base.sta.enabled = true;   // a node that is in use has a way in
  base.sta.ssid = "bench";
  CHECK(!base.usb.enabled);   // off until the owner turns it on
  config::Settings out;
  config::Problems problems;
  // turning it on needs nothing else: port 11 comes with its own name, protocol and speed, and no pins
  CHECK(config::load(R"({"usb_host":{"enabled":true,"vid":"0665","pid":"5161"}})", base, out, problems));
  CHECK(out.usb.enabled && out.usb.vid == "0665" && out.usb.pid == "5161");
  const config::PortConfig& eleven = out.ports[config::kUsbSlot];
  CHECK(eleven.enabled && eleven.kind == "voltronic" && eleven.name == "inverter-usb" && eleven.baud == 9600 && eleven.rx == -1 && eleven.tx == -1 && eleven.de == -1);
  CHECK(config::on_usb(out.usb, config::kUsbSlot) && !config::on_usb(out.usb, 0) && !config::on_usb(out.usb, 9));
  config::Settings again;
  CHECK(config::load(config::to_json(out, true), base, again, problems));
  CHECK(again.usb.enabled && again.usb.vid == "0665" && again.ports[config::kUsbSlot].enabled && again.ports[config::kUsbSlot].name == "inverter-usb");
  // the settings of the inverter are those of any inverter port; the pins and the inversion a document names for port 11 are not read
  CHECK(config::load(R"({"ports":[],"usb_host":{"enabled":true}})", base, out, problems));
  std::string eleven_doc = R"({"usb_host":{"enabled":true},"ports":[)";
  for (int i = 0; i < 10; ++i) eleven_doc += R"({"enabled":false},)";
  eleven_doc += R"({"enabled":false,"kind":"voltronic","name":"roof-inverter","baud":2400,"poll_s":7,"dialect":"pi30","rx":5,"tx":6,"de":7,"invert":true,"pv2":true,"parallel":2}]})";
  CHECK(config::load(eleven_doc, base, out, problems));
  const config::PortConfig& set = out.ports[config::kUsbSlot];
  CHECK(set.enabled && set.name == "roof-inverter" && set.baud == 2400 && set.poll_s == 7 && set.dialect == "pi30" && set.pv2 && set.parallel == 2);
  CHECK(set.rx == -1 && set.tx == -1 && set.de == -1 && !set.invert);   // no pins, no inversion on the USB
  const auto refused = [&base](const char* document, const char* path) {
    config::Settings s;
    config::Problems p;
    if (config::load(document, base, s, p)) return false;
    for (const config::Problem& problem : p) if (problem.path == path) return true;
    return false;
  };
  CHECK(refused(R"({"usb_host":{"vid":"66"}})", "usb_host.vid"));
  CHECK(refused(R"({"usb_host":{"pid":"zzzz"}})", "usb_host.pid"));
  // port 11 only reads an inverter of the Voltronic family, with a name, at a speed a converter can keep
  CHECK(refused(R"({"usb_host":{"enabled":true},"ports":[{},{},{},{},{},{},{},{},{},{},{"kind":"pylontech"}]})", "ports.10.kind"));
  CHECK(refused(R"({"usb_host":{"enabled":true},"ports":[{},{},{},{},{},{},{},{},{},{},{"name":"Bad Name"}]})", "ports.10.name"));
  CHECK(refused(R"({"usb_host":{"enabled":true},"ports":[{},{},{},{},{},{},{},{},{},{},{"baud":300}]})", "ports.10.baud"));
  CHECK(refused(R"({"usb_host":{"enabled":true},"ports":[{},{},{},{},{},{},{},{},{},{},{"dialect":"nope"}]})", "ports.10.dialect"));
  CHECK(refused(R"({"usb_host":{"enabled":true},"ports":[{},{},{},{},{},{},{},{},{},{},{"poll_s":1}]})", "ports.10.poll_s"));
  // its name may not be the name of another port that is on
  CHECK(refused(R"({"usb_host":{"enabled":true},"ports":[{"enabled":true,"kind":"voltronic","name":"inverter-usb"}]})", "ports.10.name"));
  // port 11 is the inverter of the USB and port 12 the board's own RS-485: more than twelve ports are no document
  CHECK(refused(R"({"ports":[{},{},{},{},{},{},{},{},{},{},{},{},{}]})", "ports"));
  CHECK(refused(R"({"usb_host":{"port":12}})", "usb_host.port"));
}

// A node configured before port 11 existed named the serial port that carried the inverter in usb_host.port. Reading that document moves its settings to port 11 and frees that port.
static void migration() {
  config::Settings base = config::default_settings("a1b2c3");
  base.sta.enabled = true;
  base.sta.ssid = "bench";
  config::Settings out;
  config::Problems problems;
  const char* legacy = R"({"ports":[{"enabled":true,"kind":"pylontech","name":"battery-1","rx":16,"tx":15,"de":7},{"enabled":false},{"enabled":false},{"enabled":false},{"enabled":false},)"
                       R"({"enabled":false},{"enabled":false},{"enabled":false},{"enabled":false},{"enabled":true,"kind":"voltronic","name":"inverter-usb","baud":2400,"poll_s":9,"dialect":"pi30","rx":-1,"tx":-1,"de":-1,"pv2":true}],)"
                       R"("usb_host":{"enabled":true,"port":10,"vid":"0665","pid":"5161"}})";
  CHECK(config::load(legacy, base, out, problems));
  // port 11 has what port 10 had; port 10 is a free serial port again, with its own pins and name
  const config::PortConfig& moved = out.ports[config::kUsbSlot];
  CHECK(out.usb.enabled && out.usb.vid == "0665" && out.usb.pid == "5161");
  CHECK(moved.enabled && moved.kind == "voltronic" && moved.name == "inverter-usb" && moved.baud == 2400 && moved.poll_s == 9 && moved.dialect == "pi30" && moved.pv2);
  CHECK(moved.rx == -1 && moved.tx == -1 && moved.de == -1);
  const config::PortConfig& freed = out.ports[9];
  CHECK(!freed.enabled && freed.name == "port10" && freed.kind == "voltronic" && freed.baud == 0 && !freed.pv2 && freed.rx == board::kDefaultPins[9].rx && freed.tx == board::kDefaultPins[9].tx);
  CHECK(out.ports[0].enabled && out.ports[0].name == "battery-1" && out.ports[0].rx == 16);   // nothing else moves
  // what is written is the new form: no usb_host.port, eleven ports, and it reads back the same
  const std::string written = config::to_json(out, true);
  CHECK(written.find("\"usb_host\":{\"enabled\":true,\"vid\":\"0665\",\"pid\":\"5161\",\"quiet_log\":true,\"storm_after_s\":30,\"calm_s\":15,\"retry_pause_ms\":1000}") != std::string::npos);
  config::Settings back;
  CHECK(config::load(written, base, back, problems) && back.ports[config::kUsbSlot].name == "inverter-usb" && back.ports[config::kUsbSlot].poll_s == 9 && !back.ports[9].enabled);
  CHECK(config::to_json(back, true) == written);
  // the same with the inverter in another serial port, and a serial port in use in between: only the named one moves
  const char* middle = R"({"ports":[{"enabled":true,"kind":"ant","name":"ant-1","rx":16,"tx":15},{"enabled":true,"kind":"voltronic","name":"inverter-usb","dialect":"revo"}],"usb_host":{"enabled":true,"port":2}})";
  CHECK(config::load(middle, base, out, problems));
  CHECK(out.ports[config::kUsbSlot].enabled && out.ports[config::kUsbSlot].name == "inverter-usb" && out.ports[config::kUsbSlot].dialect == "revo");
  CHECK(!out.ports[1].enabled && out.ports[1].name == "port2" && out.ports[1].dialect == "auto" && out.ports[1].rx == board::kDefaultPins[1].rx);
  CHECK(out.ports[0].enabled && out.ports[0].kind == "ant");
  // a document that carries port 11 is the new form: the number is only checked and ignored, and port 10 is left alone
  std::string both = R"({"usb_host":{"enabled":true,"port":3},"ports":[)";
  for (int i = 0; i < 9; ++i) both += R"({"enabled":true,"kind":"voltronic","name":"inv-)" + std::to_string(i + 1) + R"("},)";
  both += R"({"enabled":true,"kind":"voltronic","name":"inv-10"},{"enabled":true,"kind":"voltronic","name":"usb-one"}]})";
  CHECK(config::load(both, base, out, problems));
  CHECK(out.ports[2].enabled && out.ports[2].name == "inv-3" && out.ports[config::kUsbSlot].name == "usb-one");
  // an old document that turns the USB inverter off frees nothing and moves nothing
  base.ports[3] = {true, "voltronic", "boiler", 0, 9, 10, -1, 0, 0};
  CHECK(config::load(R"({"usb_host":{"enabled":false,"port":4}})", base, out, problems));
  CHECK(!out.usb.enabled && !out.ports[config::kUsbSlot].enabled && out.ports[3].enabled && out.ports[3].name == "boiler" && out.ports[3].rx == 9);
  // an old document that names a port that is not an inverter that is on is refused as before, naming usb_host.port
  const auto refused = [&base](const char* document) {
    config::Settings s;
    config::Problems p;
    if (config::load(document, base, s, p)) return false;
    for (const config::Problem& problem : p) if (problem.path == "usb_host.port") return true;
    return false;
  };
  CHECK(refused(R"({"usb_host":{"enabled":true,"port":1}})"));   // port 1 is off
  CHECK(refused(R"({"ports":[{"enabled":true,"kind":"pylontech","name":"b"}],"usb_host":{"enabled":true,"port":1}})"));
  CHECK(refused(R"({"usb_host":{"enabled":true,"port":0}})"));
  CHECK(refused(R"({"usb_host":{"enabled":true,"port":"3"}})"));
  // a stored document of the old firmware is read the same way, and what else it holds is kept
  base.mqtt.password = "keep-me";
  CHECK(config::load(R"({"usb_host":{"enabled":true,"port":4}})", base, out, problems));
  CHECK(out.ports[config::kUsbSlot].name == "boiler" && out.mqtt.password == "keep-me" && !out.ports[3].enabled);
}

// The ten serial ports keep their pins, speeds and limits; port 11 takes none of them and claims no pin.
static void independence() {
  config::Settings s = config::default_settings("a1b2c3");
  s.sta.enabled = true;
  s.sta.ssid = "bench";
  CHECK(s.ports.size() == 12 && config::kPortCount == 10 && config::kSlotCount == 12 && config::kUsbSlot == 10 && board::kUsbSlot == 10 && config::kRs485Slot == 11 && board::kRs485Slot == 11);
  for (std::size_t i = 0; i < config::kPortCount; ++i) {
    CHECK(s.ports[i].rx == board::kDefaultPins[i].rx && s.ports[i].tx == board::kDefaultPins[i].tx && s.ports[i].de == board::kDefaultPins[i].de);
    CHECK(s.ports[i].name == "port" + std::to_string(i + 1) && !s.ports[i].enabled);
  }
  CHECK(config::is_soft_port(3) && config::is_soft_port(9) && !config::is_soft_port(2) && !config::is_soft_port(10));
  CHECK(config::validate(s).empty());
  // all ten serial ports on at once, as always, and the USB inverter on top of them: no name, pin or speed in common
  for (std::size_t i = 0; i < config::kPortCount; ++i) { s.ports[i].enabled = true; s.ports[i].kind = i % 2 ? "ant" : "voltronic"; s.ports[i].name = "device-" + std::to_string(i + 1); }
  s.usb.enabled = true;
  s.ports[config::kUsbSlot].enabled = true;
  CHECK(config::validate(s).empty());
  // the ten serial ports are written and read back exactly, with the eleventh after them
  config::Settings back;
  config::Problems problems;
  CHECK(config::load(config::to_json(s, true), config::default_settings("000000"), back, problems));
  for (std::size_t i = 0; i < config::kPortCount; ++i) CHECK(back.ports[i].name == s.ports[i].name && back.ports[i].rx == s.ports[i].rx && back.ports[i].tx == s.ports[i].tx && back.ports[i].de == s.ports[i].de && back.ports[i].enabled);
  CHECK(back.ports[config::kUsbSlot].enabled && back.ports[config::kUsbSlot].name == "inverter-usb");
  // the pins of the ten ports are checked as before, with the USB inverter on
  s.ports[1].rx = s.ports[0].rx;
  bool conflict = false;
  for (const config::Problem& p : config::validate(s)) conflict = conflict || (p.path == "ports.1.rx" && p.code == "conflict");
  CHECK(conflict);
  s.ports[1].rx = board::kDefaultPins[1].rx;
  // port 11 claims no pin: pins that were its own never clash with a serial port, and a pin named for it is refused rather than taken
  s.ports[config::kUsbSlot].rx = 16;
  bool pin_refused = false;
  for (const config::Problem& p : config::validate(s)) pin_refused = pin_refused || p.path == "ports.10.rx";
  CHECK(pin_refused);
  s.ports[config::kUsbSlot].rx = -1;
  // on and off follow usb_host.enabled alone
  s.ports[config::kUsbSlot].enabled = false;
  bool mismatch = false;
  for (const config::Problem& p : config::validate(s)) mismatch = mismatch || (p.path == "ports.10.enabled" && p.code == "invalid");
  CHECK(mismatch);
  s.usb.enabled = false;
  CHECK(config::validate(s).empty());
  s.ports[config::kUsbSlot].kind = "pylontech";   // nothing about port 11 is checked while the USB inverter is off
  s.ports[config::kUsbSlot].name = "";
  CHECK(config::validate(s).empty());
  // the multiplexer profile does not take it in: port 11 is outside the groups and still works
  config::Settings mux = config::default_settings("a1b2c3");
  mux.sta.enabled = true;
  mux.sta.ssid = "bench";
  mux.profile = "mux";
  mux.mux[0].channels = 4; mux.mux[1].channels = 4; mux.mux[2].channels = 4; mux.mux[2].s1 = 43;   // twelve places in the groups: more than the ten ports
  CHECK(config::load(R"({"usb_host":{"enabled":true}})", mux, back, problems));
  CHECK(back.ports[config::kUsbSlot].enabled);
}

// The edges of the line and of the setting: nothing to take, a device seen while one is taken, ports and identifiers out of place.
static void edges() {
  usbhid::Link link;
  link.disconnected();   // nothing was plugged in: not a disconnection
  CHECK(link.counters.disconnects == 0 && link.id_text().empty());
  CHECK(link.diagnosis().find("device=no") != std::string::npos && link.diagnosis().find("vid:pid=-") != std::string::npos);
  link.connected(cypress());
  usbhid::DeviceInfo other;
  other.present = true;
  other.vid = 1;
  link.seen(other);   // a device was taken: another one changes nothing
  CHECK(link.info().vid == 0x0665);
  link.on_report(nullptr, 8);
  const std::uint8_t byte[1] = {'('};
  link.on_report(byte, 0);
  CHECK(link.waiting() == 0 && link.counters.reports_in == 0);
  link.on_receive_error();
  CHECK(link.counters.receive_errors == 1);
  link.on_report(byte, 1);
  std::uint8_t none[1];
  CHECK(link.read(none, 0) == 0 && link.waiting() == 1);
  const auto yes = [](const std::uint8_t*, std::size_t) { return true; };
  CHECK(link.transmit(byte, 0, yes) && link.waiting() == 0);
  std::uint16_t id = 0;
  CHECK(!usbhid::parse_id("00G0", id) && !usbhid::parse_id("00:0", id) && !usbhid::parse_id("00~0", id) && !usbhid::parse_id("06655", id));
  CHECK(usbhid::wanted(0, 2, 1, 2) && !usbhid::wanted(0, 3, 1, 2));

  config::Settings base = config::default_settings("a1b2c3");
  base.sta.enabled = true;
  base.sta.ssid = "bench";
  config::Settings out;
  config::Problems problems;
  CHECK(config::load(R"({"usb_host":3})", base, out, problems));   // not a section: left as it was
  CHECK(!out.usb.enabled);
  CHECK(config::load(R"({"usb_host":{}})", base, out, problems) && !out.usb.enabled);
  CHECK(config::load(R"({"ports":[{"enabled":true,"kind":"voltronic","name":"inv"}],"usb_host":{"enabled":false,"port":1}})", base, out, problems));
  CHECK(!config::on_usb(out.usb, 0));
  const auto refused = [&base](const char* document) {
    config::Settings s;
    config::Problems p;
    return !config::load(document, base, s, p);
  };
  CHECK(refused(R"({"usb_host":{"enabled":true,"port":0}})"));
  CHECK(refused(R"({"usb_host":{"enabled":true,"port":2},"ports":[{"enabled":true,"kind":"voltronic","name":"inv"}]})"));
  CHECK(refused(R"({"usb_host":{"enabled":"yes"}})"));
}

void waiting_reasons() {
  usbhid::DeviceInfo nothing;
  CHECK(std::string(usbhid::waiting_reason(nothing, 0, 0, false)) == "usb_no_device");
  CHECK(std::string(usbhid::waiting_reason(nothing, 0x0665, 0x5161, true)) == "usb_unreadable");
  usbhid::DeviceInfo disk;
  disk.present = true;
  disk.vid = 0x1234;
  disk.pid = 0x5678;
  disk.interface_class = 0x08;
  CHECK(std::string(usbhid::waiting_reason(disk, 0, 0, false)) == "usb_not_hid");
  CHECK(std::string(usbhid::waiting_reason(disk, 0, 0, true)) == "usb_not_hid");   // it was looked at, so it is not unreadable
  usbhid::DeviceInfo other = disk;
  other.interface_class = 0x03;
  CHECK(std::string(usbhid::waiting_reason(other, 0x0665, 0x5161, false)) == "usb_other_id");
  CHECK(std::string(usbhid::waiting_reason(other, 0x1234, 0, false)) == "usb_hid_failed");
  CHECK(std::string(usbhid::waiting_reason(other, 0, 0, false)) == "usb_hid_failed");

  usbhid::Link link;
  CHECK(link.shown_text().empty());
  link.seen(disk);
  CHECK(link.shown_text() == "1234:5678 class 00/08");
  usbhid::DeviceInfo taken = other;
  taken.hid = true;
  link.connected(taken);
  CHECK(link.shown_text() == "1234:5678");   // a device that was taken is shown by its VID:PID alone
}

int main() {
  waiting_reasons();
  fragmentation();
  joining_and_crc();
  disconnection();
  ids();
  polling();
  setting();
  migration();
  independence();
  edges();
  std::printf(g_failures == 0 ? "usb: all checks passed\n" : "usb: %d checks failed\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
