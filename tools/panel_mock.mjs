#!/usr/bin/env node
// =============================================================================
// ARMOR-NODE-SOLAR - tools/panel_mock.mjs
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
/**
 * ARMOR-NODE-SOLAR - a stand-in for a solar node, to work on the web panel without a board.
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
 *
 *   node tools/panel_mock.mjs [port]          (default 8090)     open http://127.0.0.1:8090/
 *   node tools/panel_mock.mjs --readings FILE   answers /api/v1/readings with the messages of FILE (a JSON array as the node's own answer) and takes its ports from them
 *
 * It serves the panel from panel/ (text.js is joined in front of app.js, as tools/pack_panel.py does) and answers /api/v1 like the firmware
 * does, from memory: a fresh mock is in set-up (code TESTCODE); `--user admin:adminpass123` starts it with an administrator. It is a development
 * tool: it checks far less than the firmware, and its numbers are made up.
 */
import { createServer } from "node:http";
import { readFileSync } from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const panel = path.join(here, "..", "panel");
const port = Number(process.argv.find(a => /^\d+$/.test(a)) ?? 8090);
// --board s3-eth: the mock plays the Waveshare ESP32-S3-ETH (a cable, the W5500 pins reserved); the default is the s3-wifi board
const board = process.argv.includes("--board") ? process.argv[process.argv.indexOf("--board") + 1] : "s3-wifi";
const wired = board === "s3-eth";
// --plain: the battery page is told it is not over HTTPS (the mock itself is plain HTTP, so by default it plays the HTTPS panel); --battery-off: the writes are not turned on
const plain = process.argv.includes("--plain"), writesOff = process.argv.includes("--battery-off");
const battery = { image: null, operation: null, campaign: null, record: [] };
const seeded = process.argv.includes("--user") ? process.argv[process.argv.indexOf("--user") + 1] : "";
const recorded = process.argv.includes("--readings") ? JSON.parse(readFileSync(process.argv[process.argv.indexOf("--readings") + 1], "utf8")) : null;
// The pages and files the FIRMWARE serves (the list main/web_server.cpp registers): the stand-in answers 404 for any other, as a node does, so a file that was never registered shows here too.
const registered = new Set(((/for \(const char\* path : \{([^}]*)\}\)/.exec(readFileSync(path.join(here, "..", "main", "web_server.cpp"), "utf8")) ?? [])[1] ?? "").match(/"[^"]+"/g)?.map(x => x.slice(1, -1)) ?? []);
const CSP = "default-src 'self'; img-src 'self' data:; style-src 'self'; script-src 'self'; frame-ancestors 'none'";

const users = new Map();
if (seeded) { const [name, password] = seeded.split(":"); users.set(name, { password, role: "admin" }); }
const sessions = new Map();
const started = Date.now();
let rebootAt = 0;
let logText = "I (1200) armor-node: A.R.M.O.R. node armor-a1b2c3, firmware 0.2.3\nI (1500) armor-net: link up\nI (2600) armor-net: address 192.168.0.181, gateway 192.168.0.1, netmask 255.255.255.0 (wire)\nW (9000) armor-radar: radar 2: no data (RX not connected, no power or the wrong pin) (0 bytes, 0 frames, 0 bad)\n";

const config = {
  cell_limits: { low_alarm_mv: 2800, low_warn_mv: 3000, high_warn_mv: 3550, high_alarm_mv: 3650, delta_warn_mv: 50, delta_bad_mv: 100, temp_low_c: 0, temp_high_c: 50 },
  v: 1, node: { id: "solar-a1b2c3", name: "Solar house", hostname: "" },
  uplink: wired ? "ethernet" : "wifi", ip: { dhcp: true, address: "", netmask: "255.255.255.0", gateway: "", dns1: "", dns2: "" },
  ap: { enabled: true, ssid: "ARMOR-NODE-SOLAR-A1B2C3", security: "wpa2", password_set: true, channel: 0, hidden: false, max_clients: 8, tx_power_dbm: 15, bandwidth_mhz: 20, country: "ES" },
  sta: { enabled: true, ssid: "HomeRouter", password_set: true, backup: [] },
  mqtt: { enabled: true, uri: "mqtt://192.168.0.180:18883", username: "solar-node-solar-a1b2c3", password_set: true, heartbeat_s: 10, ntp: "pool.ntp.org", backup: [] },
  ports: [
    { enabled: true, kind: "voltronic", name: "axpert-1", baud: 0, rx: 16, tx: 15, de: -1, poll_s: 0, modules: 0, dialect: "auto" },
    { enabled: true, kind: "pylontech", name: "us3000-1", baud: 0, rx: 18, tx: 17, de: 8, poll_s: 0, modules: 0, dialect: "auto" },
    { enabled: false, kind: "raw", name: "port3", baud: 0, rx: 4, tx: 5, de: 6, poll_s: 0, modules: 0, dialect: "auto" },
    { enabled: true, kind: "voltronic", name: "axpert-2", baud: 2400, rx: 9, tx: 10, de: -1, poll_s: 0, modules: 0, dialect: "auto" },
    { enabled: true, kind: "raw", name: "monitor-5", baud: 9600, rx: 11, tx: -1, de: -1, poll_s: 0, modules: 0, dialect: "auto" },
    { enabled: true, kind: "ant", name: "ant-6", baud: 0, rx: 13, tx: 14, de: -1, poll_s: 0, modules: 0, dialect: "auto" },
    { enabled: false, kind: "voltronic", name: "port7", baud: 0, rx: 21, tx: 47, de: -1, poll_s: 0, modules: 0, dialect: "auto" },
    { enabled: false, kind: "voltronic", name: "port8", baud: 0, rx: 38, tx: 39, de: -1, poll_s: 0, modules: 0, dialect: "auto" },
    { enabled: false, kind: "voltronic", name: "port9", baud: 0, rx: 40, tx: 41, de: -1, poll_s: 0, modules: 0, dialect: "auto" },
    { enabled: false, kind: "voltronic", name: "port10", baud: 0, rx: 42, tx: 1, de: -1, poll_s: 0, modules: 0, dialect: "auto" },
    { enabled: false, kind: "voltronic", name: "inverter-usb", baud: 9600, rx: -1, tx: -1, de: -1, poll_s: 0, modules: 0, dialect: "auto" },
    { enabled: false, kind: "voltronic", name: "rs485", baud: 0, rx: 10, tx: 9, de: 11, poll_s: 0, modules: 0, dialect: "auto" },   // port 12: the board's own RS-485
  ],
  profile: process.argv.includes("--mux") ? "mux" : "direct",
  mux: [{ tx: 15, rx: 16, s0: 17, s1: 18, channels: 4 }, { tx: 1, rx: 2, s0: 38, s1: 46, channels: 4 }, { tx: 40, rx: 41, s0: 42, s1: -1, channels: 2 }],
  leds: { data: 21, clock: 39, latch: 47, led9: 3, led10: 45 },
  time: { ntp_enabled: true, ntp: "pool.ntp.org", zone: "CET-1CEST,M3.5.0,M10.5.0/3" },
  system: { auto_restart_hours: 0, login_limit_per_minute: 30, web_recovery: false, web_recovery_after_s: 300, gateway_rescue: true, gateway_rescue_after_s: 300 },
  security: { seal_secrets: false, ota_check_board: true, ota_require_board_mark: true, ota_require_sig: false },
  capture: { enabled: false, frames: 48 },
  wifi_watch: { enabled: false, weak_dbm: -75, weak_minutes: 5 },
  can: { enabled: false, name: "battery-can", tx: 12, rx: 13, silent: 14, bitrate: 500000, listen_only: true, keepalive: false, transmit: false, transmit_min_ms: 1000, poll_s: 10, led: 0, maker: "", model: "" },
  usb_host: { enabled: false, vid: "", pid: "", quiet_log: true, storm_after_s: 30, calm_s: 15, retry_pause_ms: 1000 },
  web: { mode: "both" },
  ble: { mode: "setup" },
  ui: { language: "en" },
  firmware_store: { check: false, url: "", token_set: false },
};

const catalog = [];
for (let gpio = 0; gpio <= 48; ++gpio) {
  if (gpio >= 22 && gpio <= 25) continue;
  let use = "free", reason = "", note = "", header = true;
  if (gpio >= 26 && gpio <= 32) { use = "reserved"; reason = "flash"; header = false; }
  else if (wired && gpio >= 9 && gpio <= 14) { use = "reserved"; reason = "ethernet"; header = false; }
  else if (wired && gpio === 8) { use = "reserved"; reason = "camera"; header = false; }
  else if (wired && gpio >= 4 && gpio <= 7) { use = "caution"; note = "sdcard"; }
  else if (gpio >= 33 && gpio <= 37) { use = "reserved"; reason = "psram"; header = gpio >= 35; }
  else if (gpio === 19 || gpio === 20) { use = "reserved"; reason = "usb"; }
  else if (gpio === 0) { use = "caution"; note = "boot"; }
  else if ([3, 45, 46].includes(gpio)) { use = "caution"; note = "strapping"; }
  else if (gpio === 43 || gpio === 44) { use = "caution"; note = "usb_serial"; }
  else if (gpio === 48) { use = "caution"; note = "led"; }
  catalog.push({ gpio, use, reason, note, on_header: header });
}
const cells = (base, salt) => Array.from({ length: 15 }, (_, i) => Number((base + ((i * 7 + salt) % 5) * 0.0015 + (i === 9 ? 0.02 : 0)).toFixed(3)));
if (recorded) config.ports.forEach((p, i) => Object.assign(p, recorded[i] ? { enabled: true, kind: recorded[i].kind === "inverter" ? "voltronic" : "pylontech", name: recorded[i].device, modules: 0 } : { enabled: false }));
const readings = () => recorded ?? [
  { kind: "inverter", node_id: config.node.id, device: "axpert-1", timestamp_ms: Date.now(), mode: "line", grid_v: 231.4, grid_hz: 50, out_v: 230, out_hz: 50, out_va: 1450, out_w: 1180, load_percent: 24, battery_v: 52.4, battery_a: 14, battery_percent: 81, pv_v: 180, pv_a: 10.9, pv_w: 1960, heatsink_c: 41, ac_charging: false, pv_charging: true, load_on: true, warnings: [] },
  { kind: "battery", node_id: config.node.id, device: "us3000-1", timestamp_ms: Date.now(), modules: 2, model: "US3000C", state: "charging", voltage_v: 51.3, current_a: 19.2, temperature_min_c: 21, temperature_max_c: 23, cell_min_v: 3.399, cell_max_v: 3.444, soc_percent: 79, alarm: false, capacity_ah: 116.9, full_capacity_ah: 148, energy_kwh: 6, cycles: 181,
    stack: [{ n: 1, present: true, voltage_v: 51.3, current_a: 9.6, temperature_c: 22, soc_percent: 79, state: "Charge", capacity_ah: 58.5, full_capacity_ah: 74, cycles: 181, cells_v: cells(3.4, 1) }, { n: 2, present: true, voltage_v: 51.3, current_a: 9.6, temperature_c: 22.5, soc_percent: 79, state: "Charge", capacity_ah: 58.4, full_capacity_ah: 74, cycles: 180, cells_v: cells(3.402, 2).map((v, i) => (i === 6 ? 2.96 : v)) }, { n: 3, present: false }] },
  { kind: "battery", node_id: config.node.id, device: "ant-6", timestamp_ms: Date.now(), modules: 1, model: "ANT-BMS", state: "idle", voltage_v: 52.84, current_a: 0.3, temperature_min_c: 1, temperature_max_c: 7, cell_min_v: 3.3, cell_max_v: 3.305, soc_percent: 91, alarm: false, capacity_ah: 252.6, full_capacity_ah: 280, energy_kwh: 13.35, cycles: 17,
    stack: [{ n: 1, present: true, voltage_v: 52.84, current_a: 0.3, temperature_c: 3, soc_percent: 91, state: "Idle", capacity_ah: 252.6, full_capacity_ah: 280, cycles: 17, cells_v: cells(3.3, 3).slice(0, 16), temperatures_c: [1, 2, 2, 7] }] },
];
const muxSlot = i => { let first = 0; for (let g = 0; g < 3; ++g) { const size = config.mux[g].channels; if (i < first + size) return { group: g, channel: i - first }; first += size; } return null; };
const ports = () => config.ports.map((p, i) => {
  const slot = config.profile === "mux" ? muxSlot(i) : null;
  const state = !p.enabled ? "disabled" : i === 3 ? "silent" : i === 4 ? "listening" : "reporting";
  const on = p.enabled && state !== "silent";
  return { port: i + 1, enabled: p.enabled && (config.profile !== "mux" || !!slot || i >= 10), soft: (config.profile !== "mux" && i >= 3 && i < 10) || i === 11, ...(i === 10 ? { usb: true } : {}), invert: !!p.invert, ...(slot ? { group: "ABC"[slot.group], channel: slot.channel + 1 } : {}), kind: p.kind, name: p.name, baud: p.baud || (p.kind === "pylontech" ? 115200 : p.kind === "ant" ? 19200 : p.kind === "raw" ? 9600 : 2400), rx: p.rx, tx: p.tx, de: p.de, poll_s: 5, state, error: i === 3 ? "timeout" : "",
    bytes_rx: on ? 48000 + Math.floor((Date.now() - started) / 100) : 0, bytes_tx: p.enabled && p.kind !== "raw" ? 900 : 0, replies_ok: on && p.kind !== "raw" ? 410 : 0, replies_bad: 1, timeouts: i === 3 ? 42 : 2, readings: on && p.kind !== "raw" ? 1 + Math.floor((Date.now() - started) / 5000) : 0, overruns: 0, framing_errors: 0, ...(p.kind === "ant" && on ? { detail: "new charge=1 discharge=1 balancer=0 cells=16" } : {}) };
});
let antRead = null;
let consoleAsked = null;
let probing = null;
const antSettings = { model: "16ZM", version: "16ZMUB00-211026A", asked: 57, answered: 57, missing: 0, settings: [["CellOvervoltageProtection", 3.65, "V"], ["CellOvervoltageRecovery", 3.6, "V"], ["PackOvervoltageProtection", 58.4, "V"], ["CellUndervoltageProtection", 2.5, "V"], ["CellUndervoltageRecovery", 2.8, "V"], ["CellVoltageDifferenceProtection", 0.5, "V"], ["ChargeOvercurrentProtection", 150, "A"], ["DischargeOvercurrentProtection", 200, "A"], ["ShortCircuitProtection", 800, "A"], ["SOCLowLevel1Warning", 20, "%"], ["CellBalancingStartVoltage", 3.4, "V"], ["CellNumber", 16, "S"], ["NominalCapacity", 280, "Ah"], ["RemainingCapacity", 252.6, "Ah"], ["TotalCycleCapacity", 4862.65, "Ah"]].map(([name, value, unit], i) => ({ address: i * 2, name, value, unit })) };
const rawText = "48 65 6C 6C 6F 2C 20 69 6E 76 65 72 74 65 72 0D  |Hello, inverter.|\n0A                                               |.|\n";

// The battery page: a pretend battery that arms, executes and ends by itself. Nothing is checked as the firmware checks it.
const mockSerial = n => "PPTBH0111110000" + n;
function batteryState(portNumber) {
  if (writesOff) return { enabled: false, password: false, https: true, port: portNumber };
  const o = battery.operation;
  if (o && o.stage === "running" && Date.now() > o.until) {
    o.stage = "final";
    o.reply = { ...o.reply, stage: "final", outcome: "ok", code: "", before: "## info\nsample", after: "## info\nsample", transcript: "> info\n< sample" };
    const c = battery.campaign;
    if (o.campaign && c) { c.modules[c.current].status = "done"; if (++c.current >= c.modules.length) c.state = "return_cable"; }
  }
  return { enabled: true, password: true, https: true, port: portNumber, facts: { pylontech: config.ports[portNumber - 1]?.kind === "pylontech", present: true, slave: false, current_ma: 0, alarm: false },
    image: battery.image, operation: o, campaign: battery.campaign };
}
function batteryArm(op, serial, campaign) {
  battery.operation = { stage: "armed", op, user: "admin", mine: true, campaign, left_s: 110,
    reply: { stage: "armed", refusal: "none", risk: op === "firmware_update" ? "irreversible" : "low", atomic: op === "firmware_update", summary: "sample: " + op, battery: { model: "US3000C", serial, soft_version: "V3.0" }, snapshot_before: "## info\nsample" } };
}
function batteryPost(response, route, body) {
  const refuse = (code, error) => json(response, code, { error });
  if (plain) return refuse(403, "https_required");
  if (writesOff) return refuse(403, "battery_write_disabled");
  if (route === "battery/image") { battery.image = { board: "US2000C", version: "3.1", size: 131072 }; return json(response, 200, { ok: true }); }
  const step = route === "battery/campaign" ? body.action : route.slice(8);
  if (step !== "cancel" && body.password !== "adminpass123") return refuse(403, "wrong_password");
  battery.record.push({ at: Math.floor(Date.now() / 1000), user: "admin", port: body.port, event: step, op: body.op ?? "", detail: "", serial: body.serial ?? "" });
  const c = battery.campaign;
  if (route === "battery/arm") batteryArm(body.op, body.serial, false);
  else if (route === "battery/execute" || step === "execute") {
    if (!battery.operation || battery.operation.stage !== "armed") return refuse(409, "not_armed");
    battery.operation.stage = "running"; battery.operation.until = Date.now() + 1500; battery.operation.reply = { steps_done: 1, steps_total: 4, battery: battery.operation.reply.battery };
    if (battery.operation.campaign) c.modules[c.current].status = "updating";
  } else if (route === "battery/cancel") battery.operation = null;
  else if (step === "create") {
    if (!battery.image) return refuse(409, "image_missing");
    battery.campaign = { state: "active", port: body.port, current: 0, stop_reason: "", image: battery.image,
      modules: [1, 2].map(n => ({ n, serial: mockSerial(n), model: "US3000C", board: "", chip: "older", status: "pending", code: "" })) };
  } else if (step === "check") { c.modules[c.current].status = "ready"; batteryArm("firmware_update", c.modules[c.current].serial, true); }
  else if (step === "finish") c.state = "done";
  else if (step === "retry") { c.state = "active"; c.modules[c.current].status = "pending"; }
  else if (step === "cancel") c.state = "cancelled";
  return json(response, 202, { ok: true });
}

const json = (response, code, body, headers = {}) => { response.writeHead(code, { "Content-Type": "application/json", "Cache-Control": "no-store", ...headers }); response.end(JSON.stringify(body)); };
const bodyOf = request => new Promise(resolve => { const chunks = []; request.on("data", c => chunks.push(c)); request.on("end", () => resolve(Buffer.concat(chunks))); });
const tokenOf = request => /armor_session=([0-9a-f]+)/.exec(request.headers.cookie ?? "")?.[1] ?? "";

function status() {
  return {
    node_id: config.node.id, name: config.node.name, version: "0.0.3", uptime_s: Math.floor((Date.now() - started) / 1000) + 5400, reset_reason: "power_on", heap_free: 182000, heap_min: 151000, psram_free: 7400000, heap_internal_free: 118000, heap_internal_min: 96000, heap_internal_largest: 61440, partition: "ota_0",
    network: { board, ethernet_available: wired, ethernet_ok: true, layout: wired ? "ethernet+ap" : "wifi-station+ap", link_up: true, has_ip: true, ip: "192.168.0.181", netmask: "255.255.255.0", gateway: "192.168.0.1", dns: "192.168.0.1", mac: "34:85:18:a1:b2:c3",
      ap_active: config.ap.enabled, ap_setup: users.size === 0, ap_ssid: users.size === 0 ? "ARMOR-SETUP-A1B2C3" : config.ap.ssid, ap_channel: 6, ap_clients: 1, sta_connected: true, sta_ssid: config.sta.ssid, sta_rssi: -52, sta_bssid: "02:00:00:00:00:01", sta_channel: 6, sta_roams: 0, sta_last_reason: 0, sta_rssi_joined: -50, sta_connected_s: 3600, sta_bandwidth_mhz: 20, radio_mode: "apsta", radio_tx_dbm: 20, sta_radio_restarts: 0, sta_weak_action: "", sta_weak_before_dbm: 0, sta_weak_after_dbm: 0 },
    mqtt: { enabled: config.mqtt.enabled, connected: true, clock_set: true, published: 400 + Math.floor((Date.now() - started) / 5000), dropped: 0 },
    web: { mode: config.web.mode, https: config.web.mode !== "http", cert_sha256: "a3f1c07d9e2b4c58a7106f3de9b2c4815d6e7f80a1b2c3d4e5f60718293a4b5c" },
    ports: ports(),
  };
}

const problems = doc => {
  const list = [];
  if (doc.ap?.enabled && !String(doc.ap.ssid ?? "").trim()) list.push({ path: "ap.ssid", code: "required" });
  if (doc.ap?.enabled && doc.ap.security !== "open" && doc.ap.password !== undefined && doc.ap.password.length > 0 && doc.ap.password.length < 8) list.push({ path: "ap.password", code: "invalid_key" });
  if (doc.mqtt?.enabled && !/^mqtts?:\/\/.+/.test(doc.mqtt.uri ?? "")) list.push({ path: "mqtt.uri", code: "invalid" });
  if (doc.profile && !["direct", "mux"].includes(doc.profile)) list.push({ path: "profile", code: "invalid" });
  const mux = (doc.profile ?? config.profile) === "mux";
  if (mux) (doc.ports ?? []).forEach((p, i) => { if (p.enabled && !muxSlot(i)) list.push({ path: `ports.${i}.enabled`, code: "not_in_profile" }); });
  (doc.ports ?? []).forEach((p, i) => { if (!mux && i >= 3 && p.enabled && p.baud > 19200) list.push({ path: `ports.${i}.baud`, code: "too_fast_for_emulated" }); });
  return list;
};

const server = createServer(async (request, response) => {
  const url = new URL(request.url, "http://x");
  if (request.method === "GET" && registered.has(url.pathname)) {
    const [file, type] = url.pathname === "/" ? ["index.html", "text/html"] : [url.pathname.slice(1), url.pathname.endsWith(".css") ? "text/css" : "text/javascript"];
    const body = file === "app.js" ? readFileSync(path.join(panel, "text.js"), "utf8") + "\n" + readFileSync(path.join(panel, "app.js"), "utf8") : readFileSync(path.join(panel, file));
    response.writeHead(200, { "Content-Type": type, "Content-Security-Policy": CSP, "X-Content-Type-Options": "nosniff" });
    return response.end(body);
  }
  if (!url.pathname.startsWith("/api/v1/")) return json(response, 404, { error: "not_found" });

  const route = url.pathname.slice(8), method = request.method;
  const raw = await bodyOf(request);
  let body = {};
  if (raw.length && !url.pathname.endsWith("/ota") && !url.pathname.endsWith("/battery/image")) { try { body = JSON.parse(raw.toString("utf8")); } catch { return json(response, 400, { error: "not_json" }); } }
  const session = sessions.get(tokenOf(request));
  const setup = users.size === 0;

  if (method === "GET" && route === "session") return json(response, 200, { setup, authenticated: !!session, user: session?.user ?? "", role: session?.role ?? "", node_id: config.node.id, language: config.ui.language, version: "0.2.3", setup_ssid: setup ? "ARMOR-SETUP-A1B2C3" : "", mac: "34:85:18:a1:b2:c3", board, ethernet: wired });
  if (method === "POST" && route === "setup") {
    if (!setup) return json(response, 403, { error: "forbidden" });
    if (body.code !== "TESTCODE") return json(response, 403, { error: "wrong_code" });
    if (!/^[a-z0-9_.-]{3,32}$/.test(body.user ?? "")) return json(response, 422, { error: "invalid_name" });
    if ((body.password ?? "").length < 8) return json(response, 422, { error: "weak_password" });
    users.set(body.user, { password: body.password, role: "admin" });
    return json(response, 200, { ok: true, restart_required: true });
  }
  if (method === "POST" && route === "login") {
    const user = users.get(body.user);
    if (!user || user.password !== body.password) return json(response, 401, { error: "wrong_credentials" });
    const token = [...Array(48)].map(() => "0123456789abcdef"[Math.floor(Math.random() * 16)]).join("");
    sessions.set(token, { user: body.user, role: user.role });
    return json(response, 200, { ok: true, restart_required: false }, { "Set-Cookie": `armor_session=${token}; Path=/; HttpOnly; SameSite=Strict` });
  }
  if (method === "POST" && route === "logout") { sessions.delete(tokenOf(request)); return json(response, 200, { ok: true }); }
  if (setup) return json(response, 403, { error: "setup_required" });
  if (!session) return json(response, 401, { error: "unauthorized" });
  if (method !== "GET" && request.headers["x-requested-with"] !== "armor") return json(response, 403, { error: "forbidden" });
  const admin = session.role === "admin";
  const needAdmin = () => { if (!admin) { json(response, 403, { error: "forbidden" }); return false; } return true; };

  if (method === "GET" && route === "status") return json(response, 200, status());
  if (method === "GET" && route === "battery/maintenance") { if (!needAdmin()) return; return json(response, 200, plain ? { https: false, enabled: !writesOff, password: !writesOff } : batteryState(Number(url.searchParams.get("port")) || 1)); }
  if (method === "GET" && route === "battery/audit") { if (!needAdmin()) return; return json(response, 200, battery.record); }
  // the orders ("battery/arm", "battery/execute", "battery/cancel", "battery/campaign") and the upload of an image ("battery/image")
  if (method === "POST" && route.startsWith("battery/")) { if (!needAdmin()) return; return batteryPost(response, route, body); }
  if (method === "GET" && route === "wifi/scan") { if (!needAdmin()) return; return json(response, 200, { networks: [{ ssid: "HomeRouter", rssi: -48, channel: 6, security: "wpa2" }, { ssid: "Neighbour", rssi: -71, channel: 11, security: "wpa2wpa3" }, { ssid: "CafeOpen", rssi: -80, channel: 1, security: "open" }] }); }
  if (method === "GET" && route === "config") return json(response, 200, { config, channel_auto: 6, firmware: "0.2.3" });
  if (method === "PUT" && route === "config") {
    if (!needAdmin()) return;
    const list = problems(body);
    if (list.length) return json(response, 422, { error: "invalid", problems: list });
    for (const key of Object.keys(body)) {
      const value = body[key];
      if (value && typeof value === "object" && !Array.isArray(value) && config[key] && typeof config[key] === "object") Object.assign(config[key], value);
      else config[key] = value;
    }
    config.ports[10].enabled = !!config.usb_host.enabled;   // port 11 is on exactly when the USB inverter is
    for (const section of [config.ap, config.sta, config.mqtt]) if (typeof section.password === "string" && section.password) { section.password_set = true; delete section.password; } else delete section.password;
    return json(response, 200, { ok: true, restart_required: true });
  }
  if (method === "GET" && route === "ports") return json(response, 200, { ports: ports(), catalog });
  if (method === "GET" && route === "readings") {
    const number = Number(url.searchParams.get("port"));
    if (!number) return json(response, 200, readings());
    return json(response, 200, readings().find(r => r.device === config.ports[number - 1]?.name) ?? {});
  }
  if (route === "ports/console") {
    const number = Number(url.searchParams.get("port"));
    if (method === "POST") {
      if (!needAdmin()) return;
      const port = config.ports[number - 1];
      const command = String(body.command ?? "").trim().toLowerCase().replace(/\s+/g, " ");
      if (!port || !port.enabled || port.kind !== "pylontech") return json(response, 422, { error: "not_pylontech" });
      if (!/^(help|pwr|pwrsys|(bat|info|stat|soh|data) ([1-9]|1[0-6]))$/.test(command)) return json(response, 422, { error: "not_allowed" });
      if (consoleAsked?.busyUntil > Date.now()) return json(response, 409, { error: "busy" });
      consoleAsked = { port: number, command, at: Date.now(), busyUntil: Date.now() + 900 };
      return json(response, 202, { ok: true });
    }
    if (!consoleAsked || consoleAsked.port !== number) return json(response, 200, { port: number, state: "idle", command: "", error: "", text: "", truncated: false });
    if (Date.now() < consoleAsked.busyUntil) return json(response, 200, { port: number, state: "running", command: consoleAsked.command, error: "", text: "", truncated: false });
    return json(response, 200, { port: number, state: "done", command: consoleAsked.command, error: "", text: "@\r\nSystem Volt   : 51234 mV\r\nSystem Curr   : -3000 mA\r\nCommand completed successfully\r\n$$\r\npylon>", truncated: false });
  }
  if (method === "POST" && route === "ports/forget_absent") {
    if (!needAdmin()) return;
    const port = config.ports[Number(url.searchParams.get("port")) - 1];
    if (!port || !port.enabled || port.kind !== "pylontech") return json(response, 422, { error: "not_pylontech" });
    return json(response, 202, { ok: true });
  }
  if (route === "ports/ant-settings") {
    const number = Number(url.searchParams.get("port"));
    if (method === "POST") { antRead = { port: number, at: Date.now() }; return json(response, 202, { ok: true }); }
    const steps = antRead && antRead.port === number ? Math.min(57, Math.floor((Date.now() - antRead.at) / 300)) : 0;
    if (!antRead || antRead.port !== number) return json(response, 200, { port: number, state: "idle", error: "", step: 0, total: 0 });
    if (steps < 57) return json(response, 200, { port: number, state: "running", error: "", step: steps, total: 57 });
    return json(response, 200, { port: number, state: "done", error: "", step: 57, total: 57, result: antSettings });
  }
  if (route === "ports/probe" || route === "ports/probe/log") {
    if (!needAdmin()) return;
    // a probe that takes a few seconds and finds an answer at 2400 baud, so that the page has something to show
    const total = 190, running = probing && !probing.stopped && Date.now() - probing.at < 6000;
    const step = !probing ? 0 : probing.stopped ?? Math.min(total, Math.floor((Date.now() - probing.at) / 6000 * total));
    if (method === "POST") {
      if (body.action === "stop") {
        if (!running) return json(response, 409, { error: "not_running" });
        probing.stopped = step;
        return json(response, 202, { ok: true });
      }
      const number = Number(url.searchParams.get("port"));
      if (body.action !== "start") return json(response, 422, { error: "invalid" });
      if (!config.ports[number - 1]?.enabled) return json(response, 422, { error: "port_off" });
      if (running) return json(response, 409, { error: "busy" });
      probing = { port: number, at: Date.now(), extended: body.level === "extended" };
      return json(response, 202, { ok: true });
    }
    const text = !probing ? "" : `A.R.M.O.R. solar node - serial port probe\nport ${probing.port} (sample data)\n\n` + Array.from({ length: Math.min(step, 12) }, (_, i) => `#${i + 1} +${i}.000s  2400 8N1 normal  Voltronic QPI with CRC (PI30)\n    sent 6 bytes:\n      51 50 49 BE AC 0D  |QPI...|\n    received: nothing\n`).join("");
    if (route === "ports/probe/log") { response.writeHead(200, { "Content-Type": "text/plain" }); return response.end(text.slice(Number(url.searchParams.get("from") || 0))); }
    if (!probing) return json(response, 200, { port: 0, state: "idle", previous: "" });
    const state = probing.stopped !== undefined ? "stopped" : running ? "running" : "done", answered = step > 100;
    return json(response, 200, { port: probing.port, state, previous: "", step, total, combinations: Math.min(5, 1 + Math.floor(step / 37)), sent: Math.max(0, step - 5), rx_bytes: answered ? 7 : 0, framing_errors: 0, answers: answered ? 1 : 0, unknown: 0, echoes: 0, verdict: answered ? "answered" : "silent", baud: 2400, format: "8N1", inverted: false, query: "Voltronic QPIGS with CRC (PI30)", fast: false, extended: probing.extended === true, elapsed_s: Math.floor((Date.now() - probing.at) / 1000), log_size: text.length, truncated: false, found: answered ? [{ query: "Voltronic QPI with CRC (PI30)", protocol: "Voltronic", baud: 2400, format: "8N1", inverted: false }] : [] });
  }
  if (method === "GET" && route === "ports/raw") return json(response, 200, { port: Number(url.searchParams.get("port")), text: rawText });
  if (method === "GET" && route === "can") return json(response, 200, { state: "off", reading: null, frames_total: 0, not_listed: 0, ids: [] });
  if (method === "GET" && route === "capture") { if (!needAdmin()) return; return json(response, 200, { enabled: config.capture.enabled, capacity: config.capture.enabled ? config.capture.frames : 0, stored: 0, dropped: 0, refused: 0 }); }
  if (method === "GET" && route === "capture/frames") { if (!needAdmin()) return; response.writeHead(200, { "Content-Type": "text/plain" }); return response.end(""); }
  if (method === "POST" && route === "capture/clear") { if (!needAdmin()) return; return json(response, 200, { ok: true }); }
  if (method === "GET" && route === "users") { if (!needAdmin()) return; return json(response, 200, [...users].map(([name, u]) => ({ name, role: u.role }))); }
  if (method === "POST" && route === "users") {
    if (!needAdmin()) return;
    if (!/^[a-z0-9_.-]{3,32}$/.test(body.name ?? "")) return json(response, 422, { error: "invalid_name" });
    if ((body.password ?? "").length < 8) return json(response, 422, { error: "weak_password" });
    if (users.has(body.name)) return json(response, 409, { error: "exists" });
    users.set(body.name, { password: body.password, role: body.role === "admin" ? "admin" : "viewer" });
    return json(response, 200, { ok: true, restart_required: false });
  }
  if (method === "PUT" && route.startsWith("users/")) {
    if (!needAdmin()) return;
    const user = users.get(route.slice(6));
    if (!user) return json(response, 404, { error: "not_found" });
    if (body.role) user.role = body.role;
    if (body.password) user.password = body.password;
    return json(response, 200, { ok: true, restart_required: false });
  }
  if (method === "DELETE" && route.startsWith("users/")) {
    if (!needAdmin()) return;
    const name = route.slice(6);
    if (users.get(name)?.role === "admin" && [...users.values()].filter(u => u.role === "admin").length === 1) return json(response, 409, { error: "last_admin" });
    users.delete(name);
    return json(response, users.has(name) ? 500 : 200, { ok: true, restart_required: false });
  }
  if (method === "PUT" && route === "account") {
    const user = users.get(session.user);
    if (user.password !== body.current) return json(response, 403, { error: "wrong_password" });
    if ((body.password ?? "").length < 8) return json(response, 422, { error: "weak_password" });
    user.password = body.password;
    return json(response, 200, { ok: true, restart_required: false });
  }
  if (method === "GET" && route === "log") return json(response, 200, { next: logText.length, text: logText.slice(Number(url.searchParams.get("from") ?? 0)) });
  // the routes of the family that the panel calls and a stand-in must know too (tests/check_routes.py compares what the panel calls with this file and with the firmware)
  if (method === "GET" && route === "ble-pin") { if (!needAdmin()) return; return json(response, 200, { pin: "123456" }); }
  if (method === "GET" && route === "equipment/copy") { if (!needAdmin()) return; return json(response, 200, { kind: "armor-solar-equipment-copy", schema: 1, node_id: "node", firmware: "0.0.0", ports: [], can: null }); }
  if (method === "GET" && route === "config/export") { if (!needAdmin()) return; return json(response, 200, { config }); }
  if (method === "GET" && route === "coredump/info") { if (!needAdmin()) return; return json(response, 200, { present: false }); }
  if (method === "POST" && route === "coredump/erase") { if (!needAdmin()) return; return json(response, 200, { ok: true }); }
  if (method === "POST" && route === "ota/copy") { if (!needAdmin()) return; return json(response, 200, { ok: true, started: true }); }
  if (method === "GET" && route === "ota/copy") { if (!needAdmin()) return; return json(response, 200, { state: "done", done: 1, total: 1, error: "", version: "0.0.3" }); }
  if (method === "POST" && route === "time") { if (!needAdmin()) return; return json(response, 200, { ok: true }); }
  if (method === "POST" && route === "store/check") { if (!needAdmin()) return; return json(response, 200, { ok: true, started: false }); }   // the question to the server's store of firmware packages (asked only on request)
  if (method === "GET" && route === "store/check") return json(response, 200, { asking: false, state: config.firmware_store.check ? "up_to_date" : "off" });
  if (method === "POST" && route === "ota/check") { if (!needAdmin()) return; return json(response, 200, { ok: true, started: true }); }   // the look for a release is started, then asked about
  if (method === "GET" && route === "ota/check") { if (!needAdmin()) return; return json(response, 200, { ok: true, current_version: "0.2.3", latest_version: "9.9.9", update_available: true }); }
  if (method === "POST" && route === "ota/install") { if (!needAdmin()) return; return json(response, 200, { ok: true, started: true }); }
  if (method === "GET" && route === "ota/progress") { if (!needAdmin()) return; return json(response, 200, { state: "downloading", got: 300000, total: 1200000 }); }
  if (method === "POST" && route === "ota/switch") { if (!needAdmin()) return; rebootAt = Date.now(); return json(response, 200, { ok: true, restart_required: true, slot: "ota_1", version: "0.0.0" }); }
  if (method === "POST" && route === "reboot") { if (!needAdmin()) return; rebootAt = Date.now(); return json(response, 200, { ok: true, restart_required: false }); }
  if (method === "POST" && route === "factory-reset") { if (!needAdmin()) return; if (body.confirm !== "RESET") return json(response, 422, { error: "confirm_required" }); users.clear(); return json(response, 200, { ok: true, restart_required: true }); }
  if (method === "POST" && route === "ota") { if (!needAdmin()) return; return json(response, 200, { ok: true, restart_required: true, version: "0.2.4", bytes: raw.length, sha256: "0".repeat(64) }); }
  return json(response, 404, { error: "not_found" });
});
server.listen(port, "127.0.0.1", () => console.log(`ARMOR node panel mock on http://127.0.0.1:${port}/ (${users.size ? "signed-in users: " + [...users.keys()].join(", ") : "set-up code TESTCODE"})`));
