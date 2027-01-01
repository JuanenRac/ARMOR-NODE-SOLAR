#!/usr/bin/env python3
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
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
    if ".side-foot { display: grid" not in (ROOT / "panel" / "readings.css").read_text(encoding="utf-8"):
        problems.append("readings.css does not bring back the language and sign-out controls on narrow screens")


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


def check_serial_menus(table, problems):
    """The ports of the node are four menus: Serial ports (RS-232), USB, RS-485 and CAN, each with its tip, its text and its help; the USB card is only on the USB page, the CAN card only on the CAN page, the board profile only on the Configuration page and the RS-485 page is without the mux board's ports."""
    app = (ROOT / "panel" / "app.js").read_text(encoding="utf-8")

    def body(name):
        start = app.find(f"function {name}(")
        return app[start:app.find("\n}", start)] if start >= 0 else ""

    for page, label in (("ports", "navPorts"), ("usb", "navUsb"), ("rs485", "navRs485"), ("can", "navCan")):
        if f'{{ id: "{page}",' not in app or f'label: "{label}"' not in app or f'case "{page}": content = ' not in app:
            problems.append(f"the menu or the router does not offer the page {page}")
        for key in (label, "tip_" + label):
            if key not in table:
                problems.append(f"the panel has no text {key}")
    pages = {name: body(name) for name in ("portsPage", "rs485Page", "usbPage", "canPage", "setupPage")}
    for name, home in (("captureCard(", "portsPage"), ("canCard(", "canPage"), ("boardCard(", "setupPage")):
        elsewhere = [page for page, text in pages.items() if page != home and name in text]
        if name not in pages[home] or elsewhere:
            problems.append(f"{name[:-1]} belongs to {home} only (found in {', '.join(elsewhere) or 'no page'})")
    if "usbCard(" not in pages["usbPage"] or "usbCard(" in pages["portsPage"] or "usbCard(" in pages["rs485Page"] or "portCard(USB_PORT)" not in pages["usbPage"] or "portCard(USB_PORT)" in pages["portsPage"]:
        problems.append("the USB card and the USB inverter's port belong to the USB page only")
    if 'portCardsFor("rs232")' not in pages["portsPage"] or 'portCardsFor("rs485")' not in pages["rs485Page"] or "rs485MuxNote" not in pages["rs485Page"]:
        problems.append("the RS-232 and RS-485 pages do not each list their own ports (and the RS-485 page the note about the mux board)")
    for key in ("canModuleHint", "canUnavailable", "rs485ModuleHint", "navHelpTab_can", "help_can_title", "help_can_text"):
        if key not in table:
            problems.append(f"the panel has no text {key}")
    if '"can"' not in app[app.find("const HELP_TOPICS"):app.find("\n", app.find("const HELP_TOPICS"))]:
        problems.append("the help has no CAN topic")
    for language, text in enumerate(table.get("help_can_text", [])):
        for word in ("TJA1057", "GPIO 12", "GPIO 14", "TWAI"):
            if word not in text:
                problems.append(f"help_can_text: the text {language} does not mention {word}")
    for language, text in enumerate(table.get("rs485ModuleHint", [])):
        for word in ("SP3485", "GPIO 9", "GPIO 10", "GPIO 11"):
            if word not in text:
                problems.append(f"rs485ModuleHint: the text {language} does not mention {word}")
    if 'onclick: () => go("setup")' not in pages["rs485Page"]:
        problems.append("the RS-485 page has no link to the Configuration page for the mux board's note")
    for key in ("portsRs232Intro", "rs485Intro", "rs485MuxNote", "usbUnavailable", "navHelpTab_rs485", "help_rs485_title", "help_rs485_text"):
        if key not in table:
            problems.append(f"the panel has no text {key}")
    if '"rs485"' not in app[app.find("const HELP_TOPICS"):app.find("\n", app.find("const HELP_TOPICS"))]:
        problems.append("the help has no RS-485 topic")
    for key in ("help_ports_text", "help_usb_text", "noPorts"):
        for language, text in enumerate(table.get(key, [])):
            if "Ports page" in text and language == 0:
                problems.append(f"{key} still sends the person to the Ports page")
    for language, text in enumerate(table.get("help_rs485_text", [])):
        for word in ("DE", "MAX485", "9600"):
            if word not in text:
                problems.append(f"help_rs485_text: the text {language} does not mention {word}")
    for language, text in enumerate(table.get("help_ports_text", [])):
        if "RS-232" not in text or "RS-485" not in text:
            problems.append(f"help_ports_text: the text {language} does not say which ports it is for")


def check_brands_and_profile(table, problems):
    """The Dyness B4850 / Turbo Energy brand (RS485, the dyness answers, address 2) is in the list and is read back from its three values; the board profile stays direct or mux."""
    app = (ROOT / "panel" / "app.js").read_text(encoding="utf-8")
    if '["Dyness B4850 / Turbo Energy (RS485)", "pylontech", "rs485", "dyness", "2"]' not in app:
        problems.append("the list of brands has no Dyness B4850 / Turbo Energy (RS485) with the dyness answers and address 2")
    # the same battery with its switches set to the Growatt SPF mode: its own dialect (read only, 9600 baud), in the brand list and in the RS-485 profiles
    for needle in ('["Dyness B4850 / Turbo Energy (RS485, Growatt mode)", "pylontech", "growatt-bms", "", "1"]', '["Dyness / Turbo Energy", "B4850 / Lithium Series 2.4 kWh", "Dyness (RS485, Growatt mode)", "pylontech", "growatt-bms", "", "1", 9600]'):
        if needle not in app:
            problems.append(f"the Growatt mode of the Dyness / Turbo Energy battery is missing: {needle[:60]}")
    for key in ("dialectPyGrowatt", "addressesHintGrowatt"):
        if key not in table:
            problems.append(f"the panel has no text {key}")
    if '(b[3] || "pylontech") === (cfg.rs485_profile || "pylontech")' not in app:
        problems.append("a brand of an RS485 battery is not read back with its rs485_profile")
    # a Dyness does not say its maker or model: both the brand list and the RS-485 profile must write them in the port (the model is kept to 24 characters)
    if app.count("nameDyness(base, cfg);") != 3 or 'DYNESS_MAKER = "Dyness / Turbo Energy", DYNESS_MODEL = "B4850 / Series 2.4 kWh"' not in app:
        problems.append("the Dyness brand or its RS-485 profile does not write the maker and the model of the port")
    for needle in ('["Dyness / Turbo Energy", "B4850 / Lithium Series 2.4 kWh", "Dyness (RS485)", "pylontech", "rs485", "dyness", "2", 9600]', "const CAN_PROFILES = [", "function profileCascade(", "rs485ProfilePorts().length ? rs485ProfileCard() : null", "const RS485_PORT = 11", "canProfileCard(), canCard()", 'setValue("can.maker", r[0]); setValue("can.model", r[1])'):
        if needle not in app:
            problems.append(f"the maker, model and protocol profiles of the RS-485 and CAN pages are incomplete: {needle[:50]} is missing")
    for key in ("rs485ProfileTitle", "rs485ProfileIntro", "rs485ProfileHint", "canProfileTitle", "canProfileIntro", "canProfileHint", "profMaker", "profModel", "profProtocol", "profPort", "profChoose", "portModule", "moduleFixedPins", "rs485EthNote"):
        if key not in table:
            problems.append(f"the panel has no text {key}")
    if '["direct", t("profileDirect")], ["mux", t("profileMux")]' not in app:
        problems.append("the board profile is not offered as direct or mux")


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


def check_probe_silence(table, problems):
    """Total silence cannot show swapped A and B: the verdict of the probe names the swap first, then the other five checks in order, in the eight languages."""
    swaps = ["swap A and B", "intercambia A y B", "A und B vertauschen", "inversez A et B", "scambia A e B", "A と B を入れ替える", "对调 A 和 B", "troque A e B"]
    texts = table.get("probeSilent", [])
    for language, swap in enumerate(swaps):
        if language >= len(texts):
            break
        text = texts[language]
        if swap.lower() not in text.lower() or "A/B" not in text:
            problems.append(f"probeSilent: the text {language} does not tell to swap A and B")
        marks = [text.find(f"({n})") for n in range(1, 7)]
        if -1 in marks or marks != sorted(marks):
            problems.append(f"probeSilent: the text {language} does not list the six checks (1) to (6) in order")
        elif text.find(swap) > marks[1]:
            problems.append(f"probeSilent: the text {language} does not put the swap of A and B first")
        for word in ("RJ45", "485A", "485B", "拨码开关" if language == 6 else "DIP", "RS-485", "CAN"):
            if word not in text:
                problems.append(f"probeSilent: the text {language} does not mention {word}")


def check_probe_runs(table, problems):
    """Bytes that are runs of ones and zeros say it is another speed (4800 or 2400) or line noise, in the eight languages."""
    texts = table.get("probeRuns", [])
    if not texts:
        problems.append("probeRuns is missing")
    for language, text in enumerate(texts):
        for word in ("4800", "2400", "{0}", "A"):
            if word not in text:
                problems.append(f"probeRuns: the text {language} does not mention {word}")
    source = (ROOT / "panel" / "app.js").read_text(encoding="utf-8")
    if '"probeRuns"' not in source:
        problems.append("the panel never shows probeRuns")


def check_probe_noise(table, problems):
    """Bytes with nobody transmitting: the verdict lists the six checks in order, ground first, in the eight languages."""
    texts = table.get("probeNoise", [])
    if not texts:
        problems.append("probeNoise is missing")
    for language, text in enumerate(texts):
        marks = [text.find(f"({n})") for n in range(1, 7)]
        if -1 in marks or marks != sorted(marks):
            problems.append(f"probeNoise: the text {language} does not list the six checks (1) to (6) in order")
        for word in ("GND", "RJ45", "A/B", "RS-485", "CAN", "{0}", "拨码开关" if language == 6 else "DIP"):
            if word not in text:
                problems.append(f"probeNoise: the text {language} does not mention {word}")
    source = (ROOT / "panel" / "app.js").read_text(encoding="utf-8")
    if '"probeNoise"' not in source:
        problems.append("the panel never shows probeNoise")


def check_probe_extended(table, problems):
    """The extended level of the probe is offered with the makers it adds, in the eight languages, and the page sends the level to the node."""
    texts = table.get("probeExtended", [])
    if not texts:
        problems.append("probeExtended is missing")
    for language, text in enumerate(texts):
        for word in ("Growatt", "Solis", "Deye", "Sofar", "GoodWe", "EPEVER", "Renogy", "Victron", "PACE", "Seplos", "Daly", "JBD"):
            if word not in text:
                problems.append(f"probeExtended: the text {language} does not name {word}")
    source = (ROOT / "panel" / "app.js").read_text(encoding="utf-8")
    if '"probeExtended"' not in source or 'p.extended ? "extended" : ""' not in source:
        problems.append("the panel does not offer the extended probe or does not send its level")


def check_line_test(table, problems):
    """The line test for a multimeter (off unless ticked, only for the emulated ports): its texts are in the eight languages, they say what to measure (the voltages, A and B, the SP3485, the RJ45)
    and that nothing is sent, and the page offers it only for an emulated port and sends the level "line" only then."""
    for key in ("lineTest", "lineTestHowOwn", "lineTestHowOther", "e_line_not_available"):
        if key not in table:
            problems.append(f"{key} is missing")
    for language, text in enumerate(table.get("lineTestHowOwn", [])):
        for word in ("SP3485", "RJ45", "+1.5" if language in (0, 5, 6) else "+1,5", "-1.5" if language in (0, 5, 6) else "-1,5", "A", "B"):
            if word not in text:
                problems.append(f"lineTestHowOwn: the text {language} does not mention {word}")
    for language, text in enumerate(table.get("lineTestHowOther", [])):
        for word in ("TX", "GND", "+3.3" if language in (0, 5, 6) else "+3,3"):
            if word not in text:
                problems.append(f"lineTestHowOther: the text {language} does not mention {word}")
    for language, text in enumerate(table.get("lineTest", [])):
        if "15" not in text:
            problems.append(f"lineTest: the text {language} does not say how long each level is held")
    source = (ROOT / "panel" / "app.js").read_text(encoding="utf-8")
    if "probe-line" not in source or 'p.line && soft ? "line"' not in source or "line: false" not in source:
        problems.append("the panel does not offer the line test only for an emulated port, off by default, or does not send its level")
    if 'soft ? el("label", { class: "check probe-line" }' not in source:
        problems.append("the line test is not tied to an emulated port in the page")


def check_kept_replies(table, problems):
    """The switch that keeps what the equipment answers about its model: a checkbox on the ports that keep something (a Pylontech console and an SMG II), with its texts in the eight
    languages saying that it is off by default and that nothing is asked of the equipment for it."""
    for key in ("keepRepliesLabel", "keepRepliesHint"):
        if key not in table:
            problems.append(f"{key} is missing")
    for language, text in enumerate(table.get("keepRepliesHint", [])):
        for word in ("pwrsys", "SMG II"):
            if word not in text:
                problems.append(f"keepRepliesHint: the text {language} does not mention {word}")
    source = (ROOT / "panel" / "app.js").read_text(encoding="utf-8")
    if 'base + "keep_replies", { type: "checkbox" }' not in source:
        problems.append("the panel does not offer the switch keep_replies")


def main():
    text =(ROOT / "panel" / "text.js").read_text(encoding="utf-8")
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
    check_serial_menus(table, problems)
    check_brands_and_profile(table, problems)
    check_address_card(table, problems)
    check_backup_switch(table, problems)
    check_probe_silence(table, problems)
    check_probe_runs(table, problems)
    check_probe_extended(table, problems)
    check_probe_noise(table, problems)
    check_line_test(table, problems)
    check_kept_replies(table, problems)
    if problems:
        print("PANEL_TEXT=FAIL")
        for problem in problems:
            print("  " + problem)
        return 1
    print(f"PANEL_TEXT=PASS {len(table)} rows in {LANGUAGES} languages, {len(codes)} error codes with a text")
    return 0


if __name__ == "__main__":
    sys.exit(main())
