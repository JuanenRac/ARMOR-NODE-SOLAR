#!/usr/bin/env python3
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
"""Check, in the text of the sources, the two locks of the listening diagnostics: the line test for a multimeter and the CAN input of a battery.

Usage:  python tests/check_line_and_can_locks.py

The line test (core/line_test.hpp, run by core/port_probe.hpp) holds the TX line of an emulated port at a level and sends nothing: its step never writes a byte, only an emulated port can hold a
level, it is asked for only with the level "line" and it is refused for any other port. The CAN input (main/can_link.cpp, core/can_battery.hpp) only listens: the controller is started in
listen-only mode when the settings say so, and the one place that transmits is the gate (core/can_transmit.hpp), which is called only with the keepalive. No build needed.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def read(path: str) -> str:
    return (ROOT / path).read_text(encoding="utf-8")


def function_body(text: str, header: str) -> str:
    """The text of the function whose first line contains `header`, up to its closing brace at the same indentation."""
    start = text.find(header)
    if start < 0:
        return ""
    line_start = text.rfind("\n", 0, start) + 1
    indent = text[line_start:start]
    indent = indent[: len(indent) - len(indent.lstrip())]
    end = text.find("\n" + indent + "}", start)
    return text[start:end] if end > 0 else text[start:]


def main() -> int:
    problems: list[str] = []
    probe = read("core/port_probe.hpp")
    line_test = read("core/line_test.hpp")
    ports = read("main/uart_ports.cpp")
    ports_h = read("main/uart_ports.hpp")
    manager = read("main/solar_manager.cpp")
    web = read("main/web_server.cpp")
    can_link = read("main/can_link.cpp")

    # --- the line test sends nothing
    step = function_body(probe, "std::string line_step(")
    if not step:
        problems.append("line_step was not found in core/port_probe.hpp")
    elif re.search(r"\.write\s*\(", step) or "build(" in step or "read_only" in step:
        problems.append("line_step writes or builds a frame: the line test must send nothing")
    if "hold_fn(hold)" not in step:
        problems.append("line_step does not hold the line through its hold hook")
    tick = function_body(probe, "std::string line_tick(")
    if "if (finished()) hold_fn(linetest::Hold::kNone);" not in tick or "write" in tick:
        problems.append("the line test does not let the line go whenever it ends, or line_tick writes")
    if "linetest::allowed(setup_.emulated, setup_.can_transmit)" not in probe:
        problems.append("the plan of the line test does not check that the port is emulated and has a TX pin")
    if "return emulated && can_transmit;" not in line_test:
        problems.append("linetest::allowed is not 'an emulated port with a TX pin'")
    # --- only the emulated port can hold a level
    if not re.search(r"virtual bool hold\(solar::linetest::Hold \w+\) \{[^}]*return false;", ports_h):
        problems.append("the port interface does not answer false to a hold by default")
    soft = ports.find("class SoftPort")
    hard = ports.find("class HardwarePort")
    hold_at = ports.find("bool hold(solar::linetest::Hold")
    if hold_at < 0 or hold_at < soft or (hard >= 0 and soft > hard and hold_at < soft):
        problems.append("the hold is not in the emulated port")
    if hard >= 0 and soft > hard and hard < hold_at < soft:
        problems.append("a hardware UART holds a level")
    hold_body = function_body(ports, "bool hold(solar::linetest::Hold")
    if "gptimer" in hold_body or "uart_write" in hold_body or "message_bits" in hold_body:
        problems.append("the hold of the emulated port builds or sends a frame")
    # --- the level is asked for by name, only the line test, and the node refuses it where it cannot
    if 'level == "line"' not in web:
        problems.append("the line test is not asked for with the level \"line\"")
    start = function_body(manager, "std::string start_probe(")
    if "solar::linetest::allowed(slot.status.soft, slot.config.tx >= 0)" not in start or "line_not_available" not in start:
        problems.append("start_probe does not refuse the line test for a port that is not emulated")
    # --- the port probe is serial only: it has no way to the CAN bus, and its `can_transmit` default (the TX pin of a port) is always overwritten by the node
    if re.search(r"#include\s+\"[^\"]*(can_transmit|can_battery|can_link)|twai_|TxGate", probe):
        problems.append("core/port_probe.hpp reaches the CAN bus: the probe must stay serial only")
    if len(re.findall(r"probe::Setup\s+\w+\s*;", manager)) != 1 or len(re.findall(r"setup\.can_transmit\s*=\s*has_tx\s*;", manager)) != 1:
        problems.append("the node builds a probe Setup that does not set can_transmit from the pins of the port")
    # --- the CAN input only listens
    if "TWAI_MODE_LISTEN_ONLY" not in can_link or "g_settings.listen_only ? TWAI_MODE_LISTEN_ONLY : TWAI_MODE_NORMAL" not in can_link:
        problems.append("the CAN controller is not started in listen-only mode when the settings say so")
    if len(re.findall(r"twai_transmit\s*\(", can_link)) != 1:
        problems.append("main/can_link.cpp transmits in more than one place")
    gate = function_body(can_link, "void send_through_gate(")
    if "twai_transmit(" not in gate or "g_gate.send(" not in gate:
        problems.append("the only transmit of the CAN link is not inside the gate")
    calls = re.findall(r"send_through_gate\s*\(([^;]*)\);", can_link.replace("void send_through_gate(const solar::can::Frame& frame, std::uint64_t now_ms)", ""))
    if not calls or any("keepalive()" not in call for call in calls):
        problems.append("something other than the keepalive is handed to the gate")
    if "g_settings.keepalive && !g_settings.listen_only" not in can_link:
        problems.append("the keepalive is sent while listening only")
    for problem in problems:
        print("FAIL", problem)
    print("line test and CAN locks:", "FAILED" if problems else "ok")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
