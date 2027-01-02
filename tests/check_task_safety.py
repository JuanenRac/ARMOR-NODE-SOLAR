#!/usr/bin/env python3
# ARMOR-NODE-SOLAR - guard against the stack overflows that only show on a board: reads main/*.cpp (nothing is compiled; the ESP-IDF headers are not needed) and fails when
#   1. a FreeRTOS task is created with a stack below the minimum, or below the one its job needs (the table of tasks is printed with --table);
#   2. a function a task can reach (the call graph is followed by name, so it may over-reach) keeps a whole config::Settings, or a buffer of more than 1 KB, on its stack;
#   3. the HTTP client that fetches the release from GitHub has a header buffer below what GitHub's redirects need (about 5.2 KB), or sets a size that is not header_buffer().
# A copy that is needed and safe is allowed with a comment `// task-stack-ok: <reason>` on its line or the line before.
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MIN_STACK = 3072                       # no task of the node has less
BUFFER_LIMIT = 1024                    # a local array above this goes to the heap
# What a task needs at least, by its name. Every number is the size it has now or more: shrinking one has to be a decision, not an accident.
NEEDS = {
    "telemetry": (6144, "builds and publishes the whole telemetry JSON and the settings"),
    "heartbeat": (4096, "builds the node info JSON"),
    "mqtt-link": (6144, "TLS and the MQTT client"),
    "mqtt-out": (4096, "queue to the broker"),
    "mqtt-pace": (4096, "hands the readings of the ports to the broker link one at a time"),
    "github-check": (12288, "TLS and the release JSON"),
    "github-ota": (12288, "TLS, the download and the signature check"),
    "slot-copy": (6144, "copies a firmware slot"),
    "ble-worker": (16384, "NimBLE requests that apply a whole settings document"),
    "radar": (6144, "parses the sensor frames"),
}
SAFE = ("task-stack-ok:",)
KEYWORDS = {"if", "for", "while", "switch", "catch", "return", "sizeof", "else", "do", "static_cast", "reinterpret_cast", "const_cast", "dynamic_cast", "decltype", "alignof", "defined"}


def strip(text: str) -> str:
    """Comments and string contents out (lengths kept for line numbers), except the task-stack-ok marks."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            segment = text[i:j]
            out.append(segment if any(mark in segment for mark in SAFE) else " " * len(segment))
            i = j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        elif c == '"' or c == "'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            keep = text[i:j + 1] if c == '"' else " " * (j + 1 - i)
            out.append(keep)
            i = j + 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


def match_brace(text: str, start: int) -> int:
    depth = 0
    for i in range(start, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return i
    return len(text) - 1


DEFINITION = re.compile(r"(?<![.>\w:])((?:[A-Za-z_]\w*::)*[A-Za-z_]\w*)\s*\(([^;{}()]*(?:\([^()]*\)[^;{}()]*)*)\)\s*(?:const\s*)?(?:noexcept\s*)?(?:->\s*[\w:<>\s*&]+)?\{")


def functions(text: str) -> list[tuple[str, int, int]]:
    """(name, body start, body end) for every function definition found."""
    found = []
    for m in DEFINITION.finditer(text):
        name = m.group(1).split("::")[-1]
        if name in KEYWORDS:
            continue
        start = m.end() - 1
        found.append((name, start, match_brace(text, start)))
    return found


# The name is a literal, or one put together at start-up from a literal (`("port" + std::to_string(i + 1)).c_str()`): the literal part then names the task.
TASK_CALL = re.compile(r"\b(xTaskCreate\w*|start_task)\s*\(\s*(?:&)?(?:[\w:]+::)?(\w+)\s*,\s*(?:\"([^\"]+)\"|[^;{}\"]*\"([^\"]+)\"[^;{}]*?\.c_str\(\))\s*,\s*([^,]+),")
CONSTANT = re.compile(r"constexpr\s+(?:unsigned|int|std::size_t|size_t|std::uint32_t|uint32_t)\s+(\w+)\s*=\s*([\d' *<]+);")


def value_of(expression: str, constants: dict[str, int]) -> int | None:
    expression = expression.strip().replace("'", "")
    if expression in constants:
        return constants[expression]
    if re.fullmatch(r"[\d\s*+<]+", expression):
        try:
            return int(eval(expression, {"__builtins__": {}}, {}))   # digits, spaces, * + << only
        except Exception:   # noqa: BLE001
            return None
    return None


def load(root: Path) -> dict[Path, str]:
    return {p: strip(p.read_text(encoding="utf-8", errors="replace")) for p in sorted((root / "main").glob("*.cpp"))}


def line_of(text: str, index: int) -> int:
    return text.count("\n", 0, index) + 1


SETTINGS_BYTES = 1100                  # sizeof(config::Settings) on the board (about 1.36 KB on a 64-bit host)
NAMESPACE = re.compile(r"namespace\s+(?:armor::)?(\w+)(?:::(\w+))?\s*\{")


def namespace_of(text: str) -> str:
    for m in NAMESPACE.finditer(text):
        last = m.group(2) or m.group(1)
        if last != "armor":
            return last
    return ""


def analyse(root: Path) -> tuple[list[tuple[str, int, str, str]], list[str]]:
    """(tasks: [(name, stack, function, file)], problems)."""
    sources = load(root)
    problems: list[str] = []
    tasks: list[tuple[str, int, str, str]] = []
    spaces = {path: namespace_of(text) for path, text in sources.items()}
    by_space: dict[str, list[Path]] = {}
    for path, space in spaces.items():
        by_space.setdefault(space or path.stem, []).append(path)
    bodies: dict[tuple[Path, str], list[tuple[int, int]]] = {}
    constants: dict[str, int] = {}
    headers = [strip(path.read_text(encoding="utf-8", errors="replace")) for folder in ("core", "main", "main/core") for path in sorted((root / folder).glob("*.hpp"))]
    for text in headers + list(sources.values()):
        for m in CONSTANT.finditer(text):
            try:
                constants[m.group(1)] = int(eval(m.group(2).replace("'", ""), {"__builtins__": {}}, {}))
            except Exception:   # noqa: BLE001
                pass
    for path, text in sources.items():
        for name, a, b in functions(text):
            bodies.setdefault((path, name), []).append((a, b))
    for path, text in sources.items():
        for m in TASK_CALL.finditer(text):
            function, name, size_text = m.group(2), m.group(3) or m.group(4) + "*", m.group(5)
            size = value_of(size_text, constants)
            where = f"{path.name}:{line_of(text, m.start())}"
            if size is None:
                problems.append(f"{where}: the stack of task '{name}' is not a number ({size_text.strip()!r}): write it as a literal so it can be checked")
                continue
            tasks.append((name, size, function, path.name))
            need, why = NEEDS.get(name, (MIN_STACK, "default minimum"))
            if size < max(need, MIN_STACK):
                problems.append(f"{where}: task '{name}' has a {size}-byte stack, below the {max(need, MIN_STACK)} it needs ({why})")
        # httpd serves the panel from its own task: its stack is set in the server configuration
        for m in re.finditer(r"stack_size\s*=\s*(\d+)", text):
            if int(m.group(1)) < MIN_STACK:
                problems.append(f"{path.name}:{line_of(text, m.start())}: a stack of {m.group(1)} bytes is below {MIN_STACK}")
    paths_by_name = {path.name: path for path in sources}
    for name, size, function, filename in tasks:
        start = (paths_by_name[filename], function)
        seen: set[tuple[Path, str]] = set()
        todo = [start]
        while todo:
            current = todo.pop()
            if current in seen or current not in bodies:
                continue
            seen.add(current)
            path, _ = current
            for a, b in bodies[current]:
                body = sources[path][a:b]
                for call in re.finditer(r"(?<![.>\w])((?:[A-Za-z_]\w*::)*)([A-Za-z_]\w*)\s*\(", body):
                    callee, qualifier = call.group(2), call.group(1)
                    if callee in KEYWORDS:
                        continue
                    if qualifier:
                        for other in by_space.get(qualifier.rstrip(":").split("::")[-1], []):
                            todo.append((other, callee))
                    else:
                        todo.append((path, callee))
        contributions: list[tuple[int, str]] = []
        for path, reached in sorted(seen, key=lambda item: (item[0].name, item[1])):
            text = sources[path]
            for a, b in bodies[(path, reached)]:
                body = text[a:b]
                signature = text[max(0, text.rfind(reached + "(", 0, a)):a]
                for m in re.finditer(r"[(,]\s*(?:const\s+)?config::Settings\s+\w+\s*(?=[,)])", signature):
                    number = line_of(text, a)
                    context = chr(10).join(text.split(chr(10))[max(0, number - 3):number])
                    if not any(mark in context for mark in SAFE):
                        contributions.append((SETTINGS_BYTES, f"{path.name}:{number} {reached}() takes a config::Settings by value"))
                for pattern, kind in ((r"\bconfig::Settings\s+\w+\s*(?:=|;|\{|\()", "settings"),
                                      (r"\b(?:char|uint8_t|unsigned char|int16_t|int32_t|float)\s+\w+\s*\[\s*([\w' *+<]+?)\s*\]", "array"),
                                      (r"\bstd::array<\s*(?:std::)?(?:char|uint8_t|unsigned char|int16_t|int32_t|float)\s*,\s*([\w' *+<]+?)\s*>", "array")):
                    for m in re.finditer(pattern, body):
                        if kind == "array":
                            elements = value_of(m.group(1), constants)
                            if elements is None:
                                continue   # not a number this check can read
                            weight = elements * (1 if re.search(r"(?:char|uint8_t)\b", m.group(0).split(m.group(1))[0]) else 4)
                            if weight <= BUFFER_LIMIT:
                                continue
                        else:
                            weight = SETTINGS_BYTES
                        number = line_of(text, a + m.start())
                        context = chr(10).join(text.split(chr(10))[max(0, number - 2):number])
                        if any(mark in context for mark in SAFE):
                            continue
                        contributions.append((weight, f"{path.name}:{number} {reached}() {'a config::Settings copy' if kind == 'settings' else 'a ' + str(weight) + '-byte array'}"))
        total = sum(weight for weight, _ in contributions)
        if contributions and total * 2 > size:
            problems.append(f"task '{name}' ({size} bytes) can reach {total} bytes of big locals, more than half its stack: " + "; ".join(text for _, text in contributions)
                            + ". Put them on the heap (std::unique_ptr / new (std::nothrow)) or mark each `// task-stack-ok: <reason>`")
    problems += http_buffer_problems(root, sources)
    problems += scan_guard_problems(sources)
    problems += adc_lock_problems(sources)
    problems += password_hash_problems(sources)
    seen_problems: list[str] = []
    for p in problems:
        if p not in seen_problems:
            seen_problems.append(p)
    return tasks, seen_problems


def found_configs(text):
    return list(re.finditer(r"\bbuffer_size\s*=\s*[^;]+;", text))


HEADER_BUFFER_MIN = 6144               # the redirect of a GitHub download carries about 5.2 KB of headers


def password_hash_problems(sources: dict[Path, str]) -> list[str]:
    """The hash of a password (PBKDF2, about a third of a second) must never be computed while the lock of the store is held: a node with a screen reads the settings through that lock every
    half second, so a sign-in that held it froze the picture and the touch for as long as it lasted (and a loop of sign-ins froze them for good). `user_verify` copies the users under the
    lock, lets it go (the scope of the guard closes) and only then verifies. This reads the text of the function: the call to `verify(` must come after the closing brace of the block of the lock."""
    problems: list[str] = []
    for path, text in sources.items():
        match = re.search(r"\bbool\s+user_verify\s*\(", text)
        if match is None:
            continue
        open_brace = text.find("{", match.end())
        if open_brace < 0:
            continue
        end = match_brace(text, open_brace)
        body = text[open_brace:end]
        call = re.search(r"\.\s*verify\s*\(|\bhash_password\s*\(", body)
        if call is None:
            problems.append(f"{path.name}: user_verify does not verify anything (the check cannot tell where the hash is computed)")
            continue
        guard = re.search(r"lock_guard<std::mutex>\s+\w+\s*\(\s*g_lock\s*\)", body)
        if guard is None:
            continue   # no lock at all in this function: nothing is held
        block_open = body.rfind("{", 0, guard.start())
        block_close = match_brace(body, block_open) if block_open >= 0 else len(body)
        if call.start() < block_close:
            problems.append(f"{path.name}:{line_of(text, open_brace + call.start())}: the hash of the password is computed while the lock of the store is held: copy the users under the lock and verify after it is let go")
    return problems


def adc_lock_problems(sources: dict[Path, str]) -> list[str]:
    """The converter is shared: the random source of the chip (bootloader_random_enable) reconfigures it and is not safe while another part reads it, so every file of the node that reads the converter
    takes adc_lock() and the entropy code takes it before it switches the noise source on."""
    problems: list[str] = []
    for path, text in sources.items():
        reads = re.search(r"\badc_(?:oneshot_read|continuous_read|continuous_start)\s*\(", text)
        if reads and not re.search(r"\badc_lock\s*\(\s*\)", text):
            problems.append(f"{path.name}:{line_of(text, reads.start())}: the converter is read without taking adc_lock() (the noise source of the random generator reconfigures it)")
        enable = re.search(r"\bbootloader_random_enable\s*\(", text)
        if enable:
            lock = re.search(r"lock_guard<std::mutex>\s+\w+\s*\(\s*adc_lock\s*\(\s*\)\s*\)", text)
            if lock is None or lock.start() > enable.start():
                problems.append(f"{path.name}:{line_of(text, enable.start())}: bootloader_random_enable() is not preceded by the lock of the converter")
    return problems


def scan_guard_problems(sources: dict[Path, str]) -> list[str]:
    """The search of Wi-Fi networks of the access point mode starts the station only to look around: the start event must not call esp_wifi_connect() while the search is on (a station that is
    "connecting" refuses the search and the node would try to join a network it has no settings for), and the flag that says so is raised by the search and lowered when it ends."""
    problems: list[str] = []
    for path, text in sources.items():
        if path.name != "network.cpp" or "g_scan_switched_mode" not in text:
            continue
        start = re.search(r"case WIFI_EVENT_STA_START:(.*?)break;", text, re.S)
        if start is None or not re.search(r"if\s*\(\s*!\s*g_scan_switched_mode\s*\)\s*esp_wifi_connect\(\)", start.group(1)):
            problems.append(f"{path.name}: the station-start event must not connect while the search of networks has switched the mode (g_scan_switched_mode)")
        if not re.search(r"g_scan_switched_mode\s*=\s*true", text) or not re.search(r"g_scan_switched_mode\s*=\s*false", text):
            problems.append(f"{path.name}: g_scan_switched_mode is never raised or never lowered")
    return problems


def http_buffer_problems(root: Path, sources: dict[Path, str]) -> list[str]:
    problems = []
    updater = [(p, t) for p, t in sources.items() if p.name == "github_update.cpp"]
    for path, text in updater:
        found = list(re.finditer(r"\bbuffer_size\s*=\s*([^;]+);", text))
        if not found:
            problems.append(f"{path.name}: no HTTP client sets buffer_size: GitHub's redirect headers (about 5.2 KB) do not fit the 4 KB default")
        for m in found:
            expression = m.group(1).strip()
            number = re.fullmatch(r"\d+", expression)
            if "header_buffer()" not in expression and not (number and int(expression) >= HEADER_BUFFER_MIN):
                problems.append(f"{path.name}:{line_of(text, m.start())}: buffer_size = {expression} is not header_buffer() nor a number of {HEADER_BUFFER_MIN} or more")
    for path, text in updater:
        # the REQUEST buffer too: after GitHub's redirect the request line carries an address of about a thousand characters, and the client's default of 512 bytes says "Out of buffer"
        tx = list(re.finditer(r"\bbuffer_size_tx\s*=\s*([^;]+);", text))
        if len(tx) < len(found_configs(text)):
            problems.append(f"{path.name}: an HTTP client does not set buffer_size_tx (the default 512 bytes cannot hold GitHub's redirect address)")
        for m in tx:
            expression = m.group(1).strip()
            number = re.fullmatch(r"\d+", expression)
            if "kRequestBuffer" not in expression and not (number and int(expression) >= 2048):
                problems.append(f"{path.name}:{line_of(text, m.start())}: buffer_size_tx = {expression} is not release::kRequestBuffer nor a number of 2048 or more")
    release = next((path for path in (root / "main" / "core" / "release_assets.hpp", root / "core" / "release_assets.hpp") if path.is_file()), None)
    if release is None and any(re.search(r'#include\s+"[^"]*release_assets\.hpp"', path.read_text(encoding="utf-8", errors="replace")) for path, _ in updater):
        problems.append("release_assets.hpp: the updater includes it and it is neither in core/ nor in main/core/")
    if updater and release is not None:
        text = release.read_text(encoding="utf-8")
        for name in ("kHeaderBufferInternal", "kHeaderBufferExternal"):
            m = re.search(rf"{name}\s*=\s*(\d+)", text)
            if not m or int(m.group(1)) < HEADER_BUFFER_MIN:
                problems.append(f"release_assets.hpp: {name} is below {HEADER_BUFFER_MIN} bytes: a GitHub redirect would not fit")
    return problems


PANEL_FILES = ("web_server.cpp", "api_shared.cpp")   # what the task of the web server runs


def panel_copies(root: Path) -> list[str]:
    """A whole Settings on the stack of the panel's task: a local copy, or the temporary of `store::settings().member`. Only `new config::Settings(store::settings())` builds it on the heap."""
    found: list[str] = []
    for name in PANEL_FILES:
        path = root / "main" / name
        if not path.is_file():
            continue
        for number, line in enumerate(strip(path.read_text(encoding="utf-8", errors="replace")).split("\n"), 1):
            if "store::settings()" in line.replace("config::Settings(store::settings())", "") and not any(mark in line for mark in SAFE):
                found.append(f"{name}:{number}: a whole config::Settings on the stack of the web server task")
    return found


def main(argv: list[str]) -> int:
    root = Path(argv[1]).resolve() if len(argv) > 1 and not argv[1].startswith("--") else ROOT
    tasks, problems = analyse(root)
    problems += panel_copies(root)
    if "--table" in argv:
        for name, size, function, filename in sorted(tasks, key=lambda t: (-t[1], t[0])):
            print(f"{size:6d}  {name:<14} {function:<24} {filename}")
    for line in problems:
        print("TASK_SAFETY=FAIL " + line)
    if not tasks:
        print("TASK_SAFETY=FAIL no task found: the scan is broken")
        return 1
    if problems:
        return 1
    print(f"TASK_SAFETY=PASS {len(tasks)} tasks")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
