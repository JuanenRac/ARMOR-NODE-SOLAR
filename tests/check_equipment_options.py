#!/usr/bin/env python3
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
"""The equipment and protocol lists of the panel offer every value the firmware knows, once, under a titled group.

Usage:  python tests/check_equipment_options.py

The lists are arranged for a person (groups, brand order), so nothing but this test says that no value was lost in the arranging.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GROUPS = ["groupInverters", "groupBatteries", "groupOther"]


def main():
    config = (ROOT / "core" / "solar_config.hpp").read_text(encoding="utf-8")
    app = (ROOT / "panel" / "app.js").read_text(encoding="utf-8")
    text = (ROOT / "panel" / "text.js").read_text(encoding="utf-8")
    problems = []
    firmware = re.findall(r'\{Kind::k\w+, "(\w+)"', config)
    block = app[app.find("const KINDS = ["):app.find("const kindOf")]
    panel = re.findall(r'\["(\w+)", "kind_\w+", \d+\]', block)
    if sorted(panel) != sorted(firmware) or len(panel) != len(set(panel)):
        problems.append(f"the equipment list of the panel {sorted(panel)} is not the kinds of the firmware {sorted(firmware)}")
    grouped = []
    group_block = app[app.find("const KIND_GROUPS = ["):app.find("];", app.find("const KIND_GROUPS = ["))]
    for title, ids in re.findall(r'\["(\w+)", \[([^\]]*)\]\]', group_block):
        grouped += re.findall(r'"(\w+)"', ids)
        if title not in GROUPS:
            problems.append(f"unknown group {title}")
    if sorted(grouped) != sorted(firmware):
        problems.append(f"the groups hold {sorted(grouped)}, not every kind exactly once")
    for title in GROUPS:
        row = re.search(rf'^  {title}: \[(.*)\],$', text, re.M)
        if not row or len(re.findall(r'"(?:[^"\\]|\\.)*"', row.group(1))) != 8:
            problems.append(f"{title} needs its eight texts")
    for kind, enum in (("voltronic", "kVoltronic"), ("modbus", "kModbus"), ("vedirect", "kVedirect")):
        valid = re.search(rf"Kind::{enum}\) return among\(\{{([^}}]*)\}}\)", config)
        offered = re.search(rf'cfg\.kind === "{kind}" \? field\("dialectLabel".*?options: \[(.*?)\], hint:', app)
        if not valid or not offered:
            problems.append(f"the protocol list of {kind} was not found")
            continue
        want = re.findall(r'"([\w-]+)"', valid.group(1))
        have = re.findall(r'\["([\w-]+)",', offered.group(1))
        if sorted(have) != sorted(want) or have[0] != "auto":
            problems.append(f"the protocol list of {kind} {have} must start with auto and hold {want}")
    # the brand and model list: every entry is a kind and a protocol the firmware knows, and every protocol of an inverter has a brand to choose
    brands = re.findall(r'\["([^"]+)", "(\w+)", "([\w-]+)"\]', app[app.find("const BRANDS = ["):app.find("function brandPicker")])
    if not brands:
        problems.append("the brand list was not found")
    for kind, enum in (("voltronic", "kVoltronic"), ("modbus", "kModbus")):
        valid = re.search(rf"Kind::{enum}\) return among\(\{{([^}}]*)\}}\)", config)
        known = set(re.findall(r'"([\w-]+)"', valid.group(1))) if valid else set()
        offered = {dialect for _, k, dialect in brands if k == kind}
        for dialect in sorted(offered - known - {"auto"}):
            problems.append(f"the brand list offers {kind} with the protocol {dialect}, which the firmware does not know")
        for dialect in sorted(known - {"auto"} - offered):
            problems.append(f"the brand list has no brand for the {kind} protocol {dialect}")
    for name, kind, _ in brands:
        if kind not in firmware:
            problems.append(f"the brand {name} is of the kind {kind}, which the firmware does not know")
    if not any(name.startswith("Growatt") and (kind, dialect) == ("modbus", "growatt") for name, kind, dialect in brands):
        problems.append("the brand list has no Growatt")
    # whoever looks for a Dyness, a Turbo Energy or a Gobel finds it in the equipment list too, in every language
    row = re.search(r'^  kind_pylontech: \[(.*)\],$', text, re.M)
    texts = re.findall(r'"(?:[^"\\]|\\.)*"', row.group(1)) if row else []
    if len(texts) != 8:
        problems.append("kind_pylontech needs its eight texts")
    for word in ("Dyness", "Turbo Energy", "Gobel"):
        missing = [i for i, one in enumerate(texts) if word not in one]
        if missing:
            problems.append(f"kind_pylontech does not name {word} in the languages {missing}")
    # every brand sits under a maker group of the brand picker
    group_rows = re.findall(r'\["([^"]+)", /(\^[^/]+)/\]', app[app.find("const BRAND_GROUPS = ["):app.find("// A Dyness B4850")])
    if not group_rows:
        problems.append("the brand groups were not found")
    for name, _, _ in brands:
        if not any(re.match(pattern, name) for _, pattern in group_rows):
            problems.append(f"the brand {name} is in no maker group of the brand picker")
    if not any(title.startswith("Dyness") for title, _ in group_rows):
        problems.append("the brand picker has no Dyness group")
    for problem in problems:
        print("FAIL:", problem)
    print("equipment options: " + ("FAILED" if problems else "OK"))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
