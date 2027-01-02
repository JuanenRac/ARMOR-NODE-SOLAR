#!/usr/bin/env python3
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
"""Check the messages ARMOR-NODE-SOLAR's emit_samples prints against ARMOR-COMMON's published contract.

Usage:  emit_samples | python tests/check_samples.py

Each line is a topic and a JSON payload. The firmware's serialiser is hand-written C++; this is the proof that what it prints is what the shared contract
(schemas, topic rules, ranges) accepts.
"""
import json
import os
import sys
from pathlib import Path

COMMON = Path(__file__).resolve().parents[2] / "ARMOR-COMMON" / "src"
if COMMON.is_dir():
    sys.path.insert(0, str(COMMON))
    from armor_common import ContractError, validate_solar_message  # noqa: E402
    from armor_common.contracts import validate_solar_system  # noqa: E402
else:
    # Honest degradation, not a vendored copy of the contract: ARMOR-COMMON
    # only exists as a sibling checkout (see ARMOR-COMMON/scripts/armor-project.sh),
    # which a single-repo CI checkout never has. The firmware's own host
    # tests still run and still gate the build either way.
    ContractError = None
    validate_solar_message = None
    validate_solar_system = None


def main() -> int:
    if validate_solar_message is None:
        if os.environ.get("ARMOR_REQUIRE_SIBLINGS", "0") not in ("", "0"):
            print(f"SOLAR_MESSAGES=FAIL {COMMON} cannot be used and ARMOR_REQUIRE_SIBLINGS is set")
            return 1
        print(f"SOLAR_MESSAGES=SKIPPED no sibling {COMMON} checkout (this check only runs where ARMOR-COMMON is a sibling repo)")
        return 0
    checked = 0
    kinds = set()
    for line in sys.stdin.read().splitlines():
        topic, _, body = line.partition(" ")
        payload = json.loads(body)
        try:
            if topic.endswith("/system"):
                validate_solar_system(topic, payload)
            else:
                validate_solar_message(topic, payload)
        except ContractError as error:
            print(f"{topic} violates the contract: {error}\n  {body}", file=sys.stderr)
            return 1
        kinds.add(payload["kind"])
        checked += 1
    # The sample emitters print different sets: the serialiser one has the three kinds (the summary of the whole system included), the poller one prints what the
    # ports send (inverters and batteries) and the summary only when it is on, so "system" is optional here.
    if checked < 6 or not {"inverter", "battery"} <= kinds or not kinds <= {"inverter", "battery", "system"}:
        print(f"expected at least 6 messages of the inverter and battery kinds, got {checked} ({sorted(kinds)})", file=sys.stderr)
        return 1
    print(f"SOLAR_MESSAGES=PASS {checked} messages accepted by ARMOR-COMMON")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
