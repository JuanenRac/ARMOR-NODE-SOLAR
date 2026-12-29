#!/usr/bin/env python3
# ARMOR-NODE-SOLAR - guard on the routes of the node's web server. Nothing is compiled: it reads main/web_server.cpp (the dispatch), panel/app.js and tools/panel_mock.mjs and fails when
#   1. a route that every node of the family serves (the session, the settings, the users, the log, the core dump, the updates, the clock...) is missing here: a copy of the shared code that
#      lost a route is how a node ended up without a page of its panel;
#   2. the panel calls a route the server does not answer (a button that would get a 404);
#   3. the stand-in node the panel is tried against (tools/panel_mock.mjs) does not know a route the panel calls, so a page could look right in the test and break on a node;
#   4. the panel asks for a file (a script, a style sheet, a picture named in panel/index.html or panel/app.js) that the server does not register: the browser gets a 404 and the page comes out
#      unstyled or dead, while a stand-in that serves the folder would never show it;
#   5. an answer is sent while the lock of the sessions is held (a slow browser then holds up every request that carries a session, on both servers), or the requests of the API are not
#      watched for one that does not end (main/req_watch.hpp).
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# What every node of the family serves, by method. A trailing * is a prefix (users/<name>).
FAMILY = {
    "GET": ["ble-pin", "config", "config/export", "coredump", "coredump/info", "log", "ota/check", "ota/copy", "ota/progress", "session", "status", "store/check", "users", "wifi/scan"],
    "POST": ["coredump/erase", "factory-reset", "login", "logout", "ota", "ota/check", "ota/copy", "ota/install", "ota/switch", "reboot", "setup", "store/check", "time", "users"],
    "PUT": ["account", "config", "users/*"],
    "DELETE": ["users/*"],
}


def dispatch(text: str) -> dict[str, set[str]]:
    """The routes api_handler answers, by method: exact ones, and prefixes with a trailing *."""
    start = text.find("esp_err_t api_handler(")
    if start < 0:
        return {}
    end = text.find("\n}\n", start)
    found: dict[str, set[str]] = {}
    method = ""
    for line in text[start:end].splitlines():
        block = re.search(r"method == HTTP_(GET|POST|PUT|DELETE)\)\s*\{", line)
        if block and "route ==" not in line.split("method", 1)[0]:
            method = block.group(1)
            found.setdefault(method, set())
            continue
        if not method:
            continue
        for route in re.findall(r'route == "([^"]+)"', line):
            if f"HTTP_{method} && route" not in line:
                found[method].add(route)
        for prefix in re.findall(r'route\.compare\(0, \d+, "([^"]+)"\)', line):
            found[method].add(prefix + "*")
    return found


def calls(app: str) -> set[tuple[str, str]]:
    """The routes the panel calls with a literal path (a prefix when the path goes on with a variable)."""
    out: set[tuple[str, str]] = set()
    for method, route, more in re.findall(r'api\("(GET|POST|PUT|DELETE)",\s*"([^"]+)"(\s*\+)?', app):
        route = route.split("?", 1)[0]
        out.add((method, route + "*" if more and route.endswith("/") else route))
    return out


def served(routes: dict[str, set[str]], method: str, route: str) -> bool:
    have = routes.get(method, set())
    if route in have:
        return True
    return any(item.endswith("*") and route.startswith(item[:-1]) for item in have)


ASSET = r'[A-Za-z0-9_./-]+\.(?:js|css|png|svg|ico|woff2?)'


def asked_files(index: str, app: str) -> set[str]:
    """The files the browser asks the node for: the ones index.html links and the ones the script adds (href: "x.css", src: "x.js"). Addresses of the API are not files."""
    found = re.findall(r'(?:href|src)="(' + ASSET + r')"', index) + re.findall(r'(?:href|src)\s*[:=]\s*"(' + ASSET + r')"', app)
    return {"/" + name.lstrip("/") for name in found if not name.lstrip("/").startswith("api/")}


def registered_files(server: str) -> set[str]:
    """The paths the server registers for its pages: the list of register_handlers and any handler registered on a path of its own."""
    found = set(re.findall(r'\.uri = "([^"*]+)";', server))
    for listed in re.findall(r"for \(const char\* path : \{([^}]*)\}\)", server):
        found.update(re.findall(r'"([^"]+)"', listed))
    return found


def file_problems(server: str, index: str, app: str) -> list[str]:
    have = registered_files(server)
    problems = [] if "/" in have else ["the server does not register the page /"]
    for path in sorted(asked_files(index, app)):
        if path not in have:
            problems.append(f"the panel asks for {path} and the server does not register it (404)")
        elif path != "/app.js" and f'uri == "{path}"' not in server:
            problems.append(f"{path} is registered and the page handler has no branch for it (it would answer with index.html)")
    return problems


def problems_of(server: str, app: str, mock: str) -> list[str]:
    problems: list[str] = []
    routes = dispatch(server)
    if not routes:
        return ["main/web_server.cpp has no api_handler"]
    for method, wanted in FAMILY.items():
        for route in wanted:
            if not served(routes, method, route):
                problems.append(f"{method} {route}: every node of the family serves it and this server does not")
    for method, route in sorted(calls(app)):
        if not served(routes, method, route):
            problems.append(f"the panel calls {method} {route} and the server has no such route")
        elif mock and f'"{route.rstrip("*")}' not in mock:
            problems.append(f"the stand-in node (tools/panel_mock.mjs) does not know {method} {route}, which the panel calls")
    return problems


def answers_under_lock(server: str) -> list[str]:
    """Every block that takes `g_lock` is read from the guard to the brace that closes it: nothing in it may send."""
    problems: list[str] = []
    code = re.sub(r"//[^\n]*", "", server)
    for guard in re.finditer(r"lock_guard<std::mutex>\s+\w+\s*\(\s*g_lock\s*\)", code):
        depth, at = 0, guard.end()
        while at < len(code):
            if code[at] == "{":
                depth += 1
            elif code[at] == "}":
                if depth == 0:
                    break
                depth -= 1
            at += 1
        held = code[guard.end():at]
        for call in sorted(set(re.findall(r"\b(send_\w+|answer_\w+|httpd_resp_send\w*)\s*\(", held))):
            line = code.count("\n", 0, guard.start()) + 1
            problems.append(f"main/web_server.cpp:{line}: {call}() is called while the lock of the sessions is held")
    return problems


def watch_problems(server: str) -> list[str]:
    if "api.handler = watched_api_handler;" in server and "reqwatch::run(r, is_tls(r), api_handler)" in server and "reqwatch::start();" in server:
        return []
    return ["main/web_server.cpp: the requests of /api/ are not watched (watched_api_handler, reqwatch::run and reqwatch::start)"]


def body_problems(server: str) -> list[str]:
    """What a request does with its body: the thread of a server is one, so no body may be read for ever or left to the server's own clean-up (core/body_guard.hpp)."""
    problems = []
    login = re.search(r"esp_err_t post_login\(httpd_req_t\* r\) \{.*?\n\}\n", server, re.S)
    if login is None or "bodyguard::kLoginBodyMax" not in login.group(0):
        problems.append("main/web_server.cpp: the body of the login is not limited to bodyguard::kLoginBodyMax")
    for handler in ("page_handler", "redirect_handler"):
        if not re.search(r"esp_err_t " + handler + r"\(httpd_req_t\* r\) \{ return finish_body\(r, ", server):
            problems.append(f"main/web_server.cpp: {handler} does not read away what is left of the body (finish_body)")
    if "return finish_body(r, result);" not in server and "finish_body(r, reqwatch::run(r, is_tls(r), api_handler))" not in server:
        problems.append("main/web_server.cpp: the requests of /api/ do not read away what is left of their body (finish_body)")
    if "bodyguard::upload_total_us(" not in server or "bodyguard::json_total_us(" not in server:
        problems.append("main/web_server.cpp: a body (the JSON ones, the firmware upload) has no total time limit (bodyguard::json_total_us, upload_total_us)")
    return problems


def import_problems(server: str) -> list[str]:
    """Loading a settings file replaces every protection: the handler asks for the same lock as a save that switches one off."""
    start = server.find("esp_err_t post_config_import(")
    body = server[start:server.find("\n}\n", start)] if start >= 0 else ""
    if start >= 0 and "sensitive_gate(r, who)" not in body:
        return ["main/web_server.cpp: post_config_import stores settings without sensitive_gate"]
    return []


def main() -> int:
    def read(relative: str) -> str:
        path = ROOT / relative
        return path.read_text(encoding="utf-8", errors="replace") if path.is_file() else ""

    server = read("main/web_server.cpp")
    # a node may keep the pages that write to batteries in a script of their own (panel/maintenance.js), whose orders go through bmOrder("..."), which posts them
    pages = read("panel/app.js") + re.sub(r'bmOrder\("', 'api("POST", "', read("panel/maintenance.js"))
    problems = problems_of(server, pages, read("tools/panel_mock.mjs")) + file_problems(server, read("panel/index.html"), read("panel/app.js"))
    problems += answers_under_lock(server) + watch_problems(server) + body_problems(server) + import_problems(server)
    if problems:
        print("ROUTES=FAIL")
        for problem in problems:
            print("  " + problem)
        return 1
    print("ROUTES=PASS the family's routes are all served, the panel calls only routes that exist, the stand-in node knows them, every file the panel asks for is registered, no answer is sent under the lock of the sessions and the requests are watched")
    return 0


if __name__ == "__main__":
    sys.exit(main())
