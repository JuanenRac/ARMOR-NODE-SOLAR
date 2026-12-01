#!/usr/bin/env python3
"""Check the panel's texts against the firmware: every row has the eight languages, and every error code the firmware can send has a text.

Usage:  python tests/check_panel_text.py

The panel shows `e_<code>` for an error the node answers with; a code without a row would reach the person as the bare code. The codes are read from the C++ (`send_error(r, N, "code")`
and the `error = "code"` of the updater), so a new code cannot be added without its eight translations.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LANGUAGES = 8


def rows(text):
    found = {}
    for match in re.finditer(r"^  ([A-Za-z0-9_]+): \[(.*)\],?$", text, re.M):
        body = match.group(2)
        strings = re.findall(r'"((?:[^"\\]|\\.)*)"', body)
        found[match.group(1)] = strings
    return found


def check_help_and_frames(table, problems):
    """The help names what the node does today (in every language), and the Summary puts its values in the green frames."""
    needed = {"help_users_text": ["429", "30"], "help_update_text": ["GitHub"], "help_network_text": ["SHA-256"], "help_setup_text": ["PIN"], "help_overview_text": ["NTP"]}
    if "help_server_text" in table:
        needed["help_server_text"] = ["SHA-256"]
    if "help_ports_text" in table:
        needed["help_ports_text"] = ["RJ45", "115200", "pwrsys"]
    for key, words in needed.items():
        for language, text in enumerate(table.get(key, [])):
            for word in words:
                if word not in text:
                    problems.append(f"{key}: the text {language} does not mention {word}")
    app = (ROOT / "panel" / "app.js").read_text(encoding="utf-8")
    for name in ("function overviewPage(", "function flashCard("):
        start = app.find(name)
        end = app.find("\n}", start)
        body = app[start:end]
        if start < 0 or "kvf(" not in body or re.search(r"(?<![\w])kv\(", body):
            problems.append(f"{name[9:-1]} must show its values with kvf( (the green frames)")
    if 'const kvf = rows => kv(rows, "kv framed");' not in app:
        problems.append("app.js has no kvf")
    css = (ROOT / "panel" / "style.css").read_text(encoding="utf-8")
    if ".kv.framed dd" not in css:
        problems.append("style.css has no .kv.framed rule")


def check_panel_features(table, problems):
    """The Broker page can load the certificate of the broker from a file (and refuses a key), and the System page has the node's limit on wrong passwords per minute, with their texts."""
    app = (ROOT / "panel" / "app.js").read_text(encoding="utf-8")
    if "function loadCaFile(" not in app or 'tip: "brokerCaUpload"' not in app or "PRIVATE KEY" not in app:
        problems.append("the Broker page cannot load the certificate from a file (loadCaFile, the button, and the refusal of a private key)")
    for key in ("brokerCaUpload", "tip_brokerCaUpload", "brokerCaLoaded", "brokerCaBad", "brokerCaKey", "brokerCaBig", "loginLimit", "tip_loginLimit", "loginLimitNote"):
        if key not in table:
            problems.append(f"the panel has no text {key}")
    if '"system.login_limit_per_minute"' not in app:
        problems.append("the System page does not offer system.login_limit_per_minute")
    if '"voiceUrl"' in app and "192.168.0.180:18090" not in app:
        problems.append("the voice page suggests an address other than the port 18090 where ARMOR-VOICE-AI listens")


def check_menu_split(table, problems):
    """The Network page holds only the network; the clock, Bluetooth, the restart, the security and the backup are on the Configuration page, which the menu and the help offer."""
    app = (ROOT / "panel" / "app.js").read_text(encoding="utf-8")
    bodies = {}
    for name in ("networkPage", "setupPage"):
        start = app.find(f"function {name}(")
        bodies[name] = app[start:app.find("\n}", start)] if start >= 0 else ""
    for card in ("clockTitle", "bleTitle", "systemTitle", "configBackupTitle"):
        if f't("{card}")' in bodies["networkPage"] or f't("{card}")' not in bodies["setupPage"]:
            problems.append(f"the card {card} belongs to the Configuration page, not to the Network page")
    if '{ id: "setup",' not in app or 'case "setup": content = setupPage();' not in app or '"network", "setup",' not in app:
        problems.append("the menu, the router or the help does not offer the Configuration page")
    for key, words in (("help_broker_text", "Network page"), ("e_no_password", "Network page")):
        if words in table.get(key, [""])[0]:
            problems.append(f"{key} still sends the person to the Network page for something on the Configuration page")


def check_address_card(table, problems):
    """DHCP or a fixed address (with mask, gateway and DNS) is offered on every board, one with only Wi-Fi included: on the Network page and on the first screen."""
    app = (ROOT / "panel" / "app.js").read_text(encoding="utf-8")

    def body(name):
        start = app.find(f"function {name}(")
        return app[start:app.find("\n}", start)] if start >= 0 else ""

    lines = [line.strip() for line in body("networkPage").splitlines()]
    at = next((i for i, line in enumerate(lines) if '"ip.dhcp"' in line), None)
    if at is None:
        problems.append("the Network page does not offer DHCP or a fixed address")
    else:
        opening = next((line for line in reversed(lines[:at]) if "card(" in line), "")
        fields = [f'"ip.{name}"' for name in ("address", "netmask", "gateway", "dns1", "dns2")]
        manual = any(line.startswith("!cfg.ip.dhcp ?") and all(field in line for field in fields) for line in lines)
        if not opening.startswith("card(") or not lines[at].startswith('field("dhcp"') or not manual:
            problems.append("the address settings of the Network page depend on the board having a cable")
    if "...setupAddress(form)" not in body("setupScreen") or 'id: "setup-dhcp"' not in body("setupAddress"):
        problems.append("the first screen does not offer DHCP or a fixed address")
    if 'in.get("ip")' not in (ROOT / "main" / "web_server.cpp").read_text(encoding="utf-8"):
        problems.append("the set-up request does not read the address of the first screen")
    for key in ("addressTitle", "setupIpHelp"):
        if key not in table:
            problems.append(f"the panel has no text {key}")


def check_backup_switch(table, problems):
    """Every saved backup network and broker has a switch of its own, and a new one starts switched on."""
    app = (ROOT / "panel" / "app.js").read_text(encoding="utf-8")
    for name, key, fresh in (("backupNetworks", "backupUse", 'ssid: "", password: "", enabled: true'), ("backupBrokers", "backupBrokerUse", 'username: "", password: "", enabled: true')):
        start = app.find(f"function {name}(")
        body = app[start:app.find("\n}", start)] if start >= 0 else ""
        if f'field("{key}", base + "enabled", {{ type: "checkbox" }})' not in body or fresh not in body:
            problems.append(f"{name}: no switch per saved entry")
        if key not in table or "tip_" + key not in table:
            problems.append(f"the panel has no text for {key}")


def main():
    text = (ROOT / "panel" / "text.js").read_text(encoding="utf-8")
    table = rows(text)
    problems = []
    for key, strings in table.items():
        if len(strings) != LANGUAGES:
            problems.append(f"{key}: {len(strings)} texts instead of {LANGUAGES}")
        elif any(not s.strip() for s in strings):
            problems.append(f"{key}: an empty text")
    codes = set()
    for name in ("web_server.cpp", "github_update.cpp", "api_shared.cpp", "ble_provision.cpp"):
        source = (ROOT / "main" / name).read_text(encoding="utf-8")
        codes |= set(re.findall(r'send_error\(r, \d+, "([a-z_0-9]+)"', source))
        codes |= set(re.findall(r'error = "([a-z_0-9]+)"', source))
    codes.discard("http_")   # http_<status> is told by one row, e_http
    for code in sorted(codes):
        if "e_" + code not in table:
            problems.append(f"the firmware answers \"{code}\" and the panel has no text e_{code}")
    if "e_http" not in table:
        problems.append("e_http is missing (the download's HTTP status)")
    check_help_and_frames(table, problems)
    check_panel_features(table, problems)
    check_menu_split(table, problems)
    check_address_card(table, problems)
    check_backup_switch(table, problems)
    if problems:
        print("PANEL_TEXT=FAIL")
        for problem in problems:
            print("  " + problem)
        return 1
    print(f"PANEL_TEXT=PASS {len(table)} rows in {LANGUAGES} languages, {len(codes)} error codes with a text")
    return 0


if __name__ == "__main__":
    sys.exit(main())
