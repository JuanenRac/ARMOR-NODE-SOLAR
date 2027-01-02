/* ARMOR-NODE-SOLAR node panel - the pages. Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
   text.js (the eight languages) is joined in front of this file when the panel is packed, so LANGS and L exist here.
   No framework and no inline style: the panel is served with a strict content-security policy. */
"use strict";

// ---- small tools ---------------------------------------------------------------------------------------------------------------------

const $app = document.getElementById("app");
let lang = 0;
const t = (key, ...args) => {
  const row = L[key];
  let text = row ? (row[lang] || row[0]) : key;
  args.forEach((a, i) => { text = text.split("{" + i + "}").join(a); });
  return text;
};

function el(tag, attrs, ...kids) {
  const node = document.createElement(tag);
  for (const [name, value] of Object.entries(attrs || {})) {
    if (value === undefined || value === null || value === false) continue;
    if (name === "tip") { const text = L["tip_" + value] ? t("tip_" + value) : ""; if (text) node.title = text; continue; }   // the hover hint, in the panel's language
    if (name === "class") node.className = value;
    else if (name.startsWith("on")) node.addEventListener(name.slice(2), value);
    else if (name in node && name !== "list") node[name] = value;
    else node.setAttribute(name, value === true ? "" : value);
  }
  const add = kid => {
    if (Array.isArray(kid)) kid.forEach(add);
    else if (kid !== null && kid !== undefined && kid !== false) node.append(kid instanceof Node ? kid : document.createTextNode(String(kid)));
  };
  kids.forEach(add);
  return node;
}

const S = {
  session: null, cfg: null, saved: "", channelAuto: 1, firmware: "", status: null, catalog: [], ports: [], readings: {}, open: {}, readingsDrawn: "", polling: false, users: [],
  page: "overview", problems: {}, message: null, restartNeeded: false, rawOpen: -1, raw: "", scan: { busy: false, list: null, error: "" }, log: { next: 0, text: "" }, busy: false, rebooting: false,
  store: { busy: false, error: "", notice: null },
  github: { busy: false, checked: false, available: false, latest: "", error: "", installing: false, state: "", pct: 0 },
};
const isAdmin = () => S.session && S.session.role === "admin";

// What a session alone may not do - a firmware, the download of the settings, switching a protection off - needs the password again (the node answers "password_required"). It is asked
// here, sent with that one request and not kept.
function askPassword() {
  return new Promise(resolve => {
    const input = el("input", { type: "password", autocomplete: "current-password" });
    const close = value => { over.remove(); resolve(value); };
    const over = el("div", { class: "confirm-over" }, el("form", { class: "card", onsubmit: e => { e.preventDefault(); close(input.value); } },
      el("p", {}, t("passwordAgain")), eyeRow(input),
      el("div", { class: "actions" }, el("button", { type: "submit", class: "b primary" }, t("passwordConfirm")), el("button", { type: "button", class: "b", onclick: () => close("") }, t("passwordCancel")))));
    document.body.appendChild(over);
    input.focus();
  });
}

async function api(method, path, body, password) {
  let response;
  try {
    response = await fetch("api/v1/" + path, {
      method, credentials: "same-origin",
      headers: Object.assign({ "X-Requested-With": "armor" }, body !== undefined ? { "Content-Type": "application/json" } : {}, password ? { "X-Armor-Password": encodeURIComponent(password) } : {}),
      body: body !== undefined ? JSON.stringify(body) : undefined,
    });
  } catch (error) { return { ok: false, status: 0, data: { error: "network" } }; }
  let data = {};
  try { data = await response.json(); } catch (error) { /* an empty answer */ }
  if (data.error === "password_required" && !password) {
    const typed = await askPassword();
    if (typed) return api(method, path, body, typed);
  }
  if (response.status === 401 && S.session && S.session.authenticated) { S.session.authenticated = false; start(); }
  return { ok: response.ok, status: response.status, data };
}

const errorText = code => (L["e_" + code] ? t("e_" + code) : /^http_\d{3}$/.test(String(code)) ? t("e_http") + " " + String(code).slice(5) : String(code || "?"));
const problemText = code => (L["p_" + code] ? t("p_" + code) : String(code));

function pickLanguage(preferred) {
  let code = "";
  try { code = localStorage.getItem("armor_lang") || ""; } catch (error) { /* storage may be blocked */ }
  if (!code) code = preferred || (navigator.language || "en").slice(0, 2);
  const index = LANGS.findIndex(l => l[0] === code);
  lang = index >= 0 ? index : 0;
  document.documentElement.lang = LANGS[lang][0];
}

// ---- the working copy of the settings -----------------------------------------------------------------------------------------------

const walk = (path, create) => {
  const parts = path.split(".");
  let obj = S.cfg;
  for (let i = 0; i < parts.length - 1; ++i) {
    const key = /^\d+$/.test(parts[i]) ? Number(parts[i]) : parts[i];
    if (obj[key] === undefined && create) obj[key] = {};
    obj = obj[key];
  }
  const last = parts[parts.length - 1];
  return [obj, /^\d+$/.test(last) ? Number(last) : last];
};
const getValue = path => { const [o, k] = walk(path); return o ? o[k] : undefined; };
function setValue(path, value) {
  const [o, k] = walk(path, true);
  o[k] = value;
  delete S.problems[path];
  refreshBar();
}
const isDirty = () => S.cfg && JSON.stringify(S.cfg) !== S.saved;

function field(labelKey, path, options = {}) {
  const current = getValue(path);
  const problem = S.problems[path];
  const disabled = !isAdmin() || options.disabled;
  let input;
  if (options.type === "checkbox") {
    input = el("input", { type: "checkbox", checked: !!current, disabled, onchange: e => { setValue(path, e.target.checked); if (options.after) options.after(e.target.checked); if (options.rerender) render(); } });
    return el("label", { class: "check", tip: labelKey }, input, t(labelKey), problem ? el("span", { class: "err" }, problemText(problem)) : null);
  }
  if (options.type === "select") {
    input = el("select", { disabled, onchange: e => { const v = e.target.value; setValue(path, options.number ? Number(v) : v); if (options.after) options.after(v); if (options.rerender) render(); } },
      options.groups ? options.groups.map(([title, list]) => el("optgroup", { label: title }, list.map(([value, text]) => el("option", { value: String(value), selected: String(current) === String(value) }, text))))
        : options.options.map(([value, text]) => el("option", { value: String(value), selected: String(current) === String(value) }, text)));
  } else if (options.type === "number") {
    input = el("input", { type: "number", min: options.min, max: options.max, step: options.step || 1, value: current === undefined ? "" : current, disabled,
      oninput: e => setValue(path, e.target.value === "" ? NaN : Number(e.target.value)) });
  } else if (options.type === "textarea") {
    input = el("textarea", { rows: options.rows || 6, maxLength: options.max, spellcheck: false, disabled, placeholder: options.placeholder || "", oninput: e => setValue(path, e.target.value) }, current === undefined ? "" : String(current));
  } else if (options.type === "password") {
    const stored = getValue(path.replace(/(password|token|pin|key)$/, "$1_set"));
    input = el("input", { type: "password", value: "", autocomplete: "new-password", disabled, placeholder: stored ? "••••••••" : "", oninput: e => setValue(path, e.target.value) });
  } else {
    input = el("input", { type: "text", value: current === undefined ? "" : current, disabled, maxLength: options.max, placeholder: options.placeholder || "", oninput: e => setValue(path, e.target.value) });
  }
  if (problem) input.classList.add("bad");
  return el("label", { class: "field", tip: labelKey }, el("span", {}, t(labelKey)), options.type === "password" ? eyeRow(input) : input, problem ? el("span", { class: "err" }, problemText(problem)) : null, options.hint ? el("span", { class: "hint" }, options.hint) : null);
}

// ---- the save bar --------------------------------------------------------------------------------------------------------------------

let barNode = null;
function refreshBar() {
  if (!barNode) return;
  const dirty = isDirty();
  const message = S.message || (dirty ? { kind: "warn", text: t("unsaved") } : S.restartNeeded ? { kind: "warn", text: t("savedRestart") } : null);
  barNode.replaceChildren(...[
    el("span", { class: "msg " + (message ? message.kind : "") }, message ? message.text : ""),
    S.restartNeeded && !dirty ? el("button", { class: "b danger", tip: "restart", onclick: () => reboot() }, t("restart")) : null,
    dirty ? el("button", { class: "b", tip: "discard", onclick: discard }, t("discard")) : null,
    dirty ? el("button", { class: "b primary", tip: "save", disabled: S.busy, onclick: () => save(false) }, t("save")) : null,
    dirty ? el("button", { class: "b danger", tip: "saveRestart", disabled: S.busy, onclick: () => save(true) }, t("saveRestart")) : null].filter(Boolean));
  barNode.hidden = !(message || dirty || S.restartNeeded);
}

// The panel's language also lives in the node's settings (ui.language, which the exported file shows): choosing it here saves it there at once, with
// no restart, instead of leaving the node on the language it was set up in. Only an admin can change settings.
async function persistLanguage() {
  if (!S.cfg || !S.session || !S.session.authenticated || !isAdmin()) return;
  const code = LANGS[lang][0];
  if (S.cfg.ui && S.cfg.ui.language === code) return;
  const r = await api("PUT", "config", { ui: { language: code } });
  if (!r.ok) return;
  S.cfg.ui.language = code;
  try { const saved = JSON.parse(S.saved); saved.ui = Object.assign({}, saved.ui, { language: code }); S.saved = JSON.stringify(saved); } catch (error) { /* the next save sorts it out */ }
  refreshBar();
}

function discard() { S.cfg = JSON.parse(S.saved); S.problems = {}; S.message = null; render(); }

// Exports the stored configuration (the passwords of its networks included) as a .json file: cloning the Wi-Fi, broker and the rest
// of a bench node onto a batch of identical ones, without retyping any of it by hand. The battery's secrets go only when the box is ticked.
async function exportConfig() {
  const r = await api("GET", S.exportBatterySecrets ? "config/export?battery_secrets=1" : "config/export");
  if (!r.ok) { S.message = { kind: "err", text: errorText(r.data.error) }; render(); return; }
  const blob = new Blob([JSON.stringify(r.data.config, null, 2)], { type: "application/json" });
  const url = URL.createObjectURL(blob);
  const a = el("a", { href: url, download: "armor-" + (r.data.config.node ? r.data.config.node.id : "node") + ".json" });
  document.body.appendChild(a); a.click(); a.remove();
  URL.revokeObjectURL(url);
}

// Loads a previously exported file on top of the form (not sent to the node yet): the usual Save/Save and restart bar applies it like
// any other edit. The node keeps its own identity - node.id is never overwritten by an import.
function importConfig(file) {
  const reader = new FileReader();
  reader.onload = () => {
    let parsed;
    try { parsed = JSON.parse(String(reader.result)); } catch (error) { S.message = { kind: "err", text: t("importBadFile") }; render(); return; }
    const keepId = S.cfg.node ? S.cfg.node.id : undefined;
    S.cfg = Object.assign({}, S.cfg, parsed, { node: Object.assign({}, S.cfg.node, parsed.node, { id: keepId }) });
    S.problems = {}; S.message = { kind: "warn", text: t("importLoaded") };
    render();
  };
  reader.onerror = () => { S.message = { kind: "err", text: t("importBadFile") }; render(); };
  reader.readAsText(file);
}

// Loads the broker's certificate (the authority of the installation, PEM) from a file into the box, not sent to the node yet: Save applies it like any other edit. A file that is not a
// certificate, that holds a private key, or that is longer than the node keeps is refused here, with the reason.
function loadCaFile(file) {
  const reader = new FileReader();
  reader.onload = () => {
    const text = String(reader.result).replace(/\r\n/g, "\n").trim();
    if (/PRIVATE KEY/.test(text)) { S.message = { kind: "err", text: t("brokerCaKey") }; render(); return; }
    if (!/-----BEGIN CERTIFICATE-----/.test(text) || !/-----END CERTIFICATE-----/.test(text)) { S.message = { kind: "err", text: t("brokerCaBad") }; render(); return; }
    if (text.length > 2048) { S.message = { kind: "err", text: t("brokerCaBig") }; render(); return; }
    setValue("mqtt.ca_pem", text);
    S.message = { kind: "warn", text: t("brokerCaLoaded") };
    render();
  };
  reader.onerror = () => { S.message = { kind: "err", text: t("brokerCaBad") }; render(); };
  reader.readAsText(file);
}

async function save(restartAfter) {
  S.busy = true; S.message = { kind: "warn", text: t("working") }; refreshBar();
  const sent = JSON.stringify(S.cfg);
  const r = await api("PUT", "config", S.cfg);
  S.busy = false;
  if (r.ok) {
    S.problems = {};
    const typed = JSON.stringify(S.cfg);
    await loadConfig();
    if (typed !== sent) S.cfg = JSON.parse(typed);   // changed while the node was saving: it stays, not saved yet
    S.restartNeeded = S.restartNeeded || !!r.data.restart_required;
    S.message = { kind: "ok", text: r.data.restart_required ? t("savedRestart") : t("saved") };
    if (restartAfter && S.restartNeeded) { reboot(); return; }
  } else if (r.status === 422 && r.data.problems) {
    S.problems = {};
    r.data.problems.forEach(p => { S.problems[p.path] = p.code; });
    S.message = { kind: "bad", text: t("e_invalid") };
  } else S.message = { kind: "bad", text: errorText(r.data.error) };
  render();
}

async function loadConfig() {
  const r = await api("GET", "config");
  S.cfgError = r.ok ? "" : String((r.data && r.data.error) || "network");
  if (!r.ok) return;
  S.cfg = r.data.config; S.saved = JSON.stringify(S.cfg); S.channelAuto = r.data.channel_auto; S.firmware = r.data.firmware;
}

// The PIN of Bluetooth pairing is asked of the node only when an administrator wants to read it, and is forgotten when it is hidden.
async function toggleBlePin() {
  if (S.blePin !== undefined && S.blePin !== null) { S.blePin = null; render(false); return; }
  const r = await api("GET", "ble-pin");
  S.blePin = r.ok && r.data ? (r.data.pin || "") : null;
  render(false);
}

async function reboot() {
  const answer = await api("POST", "reboot", {});
  if (!answer.ok) { S.message = { kind: "bad", text: errorText(answer.data && answer.data.error) }; render(); return; }
  S.rebooting = true; render();
  const wait = async () => {
    const r = await api("GET", "session");
    if (r.ok) location.reload(); else setTimeout(wait, 2000);
  };
  setTimeout(wait, 4000);
}

// ---- pages -----------------------------------------------------------------------------------------------------------------------------

const PAGES = [
  { id: "overview", icon: "◎", label: "navOverview", group: "navNode" },
  { id: "ports", icon: "⇋", label: "navPorts", group: "navSolar" },
  { id: "usb", icon: "⏏", label: "navUsb", group: "navSolar" },
  { id: "rs485", icon: "⇌", label: "navRs485", group: "navSolar" },
  { id: "can", icon: "⇆", label: "navCan", group: "navSolar" },
  { id: "readings", icon: "☀", label: "navReadings", group: "navSolar" },
  { id: "battery", icon: "▮", label: "navBattery", group: "navSolar", admin: true },
  { id: "network", icon: "⇄", label: "navNetwork", group: "navNetwork" },
  { id: "wifi", icon: "◌", label: "navWifi", group: "navNetwork" },
  { id: "broker", icon: "⌁", label: "navBroker", group: "navNetwork" },
  { id: "setup", icon: "⚙", label: "navSetup", group: "navSetup" },
  { id: "users", icon: "☺", label: "navUsers", group: "navSystem" },
  { id: "update", icon: "⟳", label: "navUpdate", group: "navSystem" },
  { id: "help", icon: "?", label: "navHelp", group: "navSystem" },
  { id: "about", icon: "ⓘ", label: "navAbout", group: "navSystem" },
];

const card = (title, ...kids) => el("section", { class: "card" }, title ? el("h2", {}, title) : null, ...kids);
const kv = (rows, cls) => el("dl", { class: cls || "kv" }, rows.filter(Boolean).flatMap(([k, v]) => [el("dt", {}, k), el("dd", {}, v)]));
const kvf = rows => kv(rows, "kv framed");
const note = (text, kind) => el("p", { class: "note " + (kind || "") }, text);

const fmtBytes = b => b >= 1048576 ? (Math.round(b / 104857.6) / 10) + " MB" : b >= 1024 ? Math.round(b / 1024) + " kB" : b + " B";
const utcLabel = minutes => "UTC" + (minutes < 0 ? "-" : "+") + String(Math.floor(Math.abs(minutes) / 60)).padStart(2, "0") + ":" + String(Math.abs(minutes) % 60).padStart(2, "0");

// Common zones as POSIX rules (summer time changes by itself); anything else can be typed in as its own rule.
const TIME_ZONES = [
  ["UTC0", "UTC"], ["WET0WEST,M3.5.0/1,M10.5.0", "Lisbon · London · Dublin"], ["CET-1CEST,M3.5.0,M10.5.0/3", "Madrid · Paris · Berlin · Rome (CET/CEST)"],
  ["EET-2EEST,M3.5.0/3,M10.5.0/4", "Athens · Helsinki · Kyiv (EET/EEST)"], ["MSK-3", "Moscow · Istanbul"], ["GMT0", "Reykjavik · Dakar"],
  ["<-03>3", "Buenos Aires · São Paulo"], ["EST5EDT,M3.2.0,M11.1.0", "New York · Toronto"], ["CST6CDT,M3.2.0,M11.1.0", "Chicago · Mexico City"],
  ["MST7MDT,M3.2.0,M11.1.0", "Denver"], ["PST8PDT,M3.2.0,M11.1.0", "Los Angeles · Vancouver"], ["<-05>5", "Bogotá · Lima"], ["<-04>4", "Caracas · La Paz"],
  ["GST-4", "Dubai"], ["IST-5:30", "India"], ["<+07>-7", "Bangkok · Jakarta"], ["CST-8", "Beijing · Singapore · Hong Kong"], ["JST-9", "Tokyo · Seoul"],
  ["AEST-10AEDT,M10.1.0,M4.1.0/3", "Sydney · Melbourne"], ["NZST-12NZDT,M9.5.0,M4.1.0/3", "Auckland"], ["<+02>-2", "Cairo · Johannesburg"],
];
const zoneName = rule => { const hit = TIME_ZONES.find(z => z[0] === rule); return hit ? hit[1] + " (" + rule + ")" : rule; };

function flashCard(flash) {
  const parts = flash.partitions || [];
  const rows = [[t("flashTotal"), fmtBytes(flash.total)], [t("flashAllocated"), fmtBytes(flash.allocated) + " (" + Math.round(flash.allocated * 100 / flash.total) + " %)"], [t("flashUnallocated"), fmtBytes(flash.total - flash.allocated)]];
  parts.forEach(p => {
    const label = p.label.toUpperCase();
    if (p.app) {
      const state = p.running ? " · " + t("slotRunning") : p.next_boot ? " · " + t("slotNextBoot") : "";
      rows.push([label, p.used ? fmtBytes(p.used) + " / " + fmtBytes(p.size) + " (" + Math.round(p.used * 100 / p.size) + " %) · " + fmtBytes(p.size - p.used) + " " + t("flashFree") + " · v" + p.version + state : t("slotEmpty") + " · " + fmtBytes(p.size)]);
    } else rows.push([label, fmtBytes(p.size)]);
  });
  return card(t("ovFlash"), kvf(rows));
}

function formatUptime(seconds) {
  const d = Math.floor(seconds / 86400), h = Math.floor(seconds % 86400 / 3600), m = Math.floor(seconds % 3600 / 60);
  return (d ? d + " d " : "") + (h || d ? h + " h " : "") + m + " min";
}
const reasonText = code => (L["reason" + code.charAt(0).toUpperCase() + code.slice(1)] ? t("reason" + code.charAt(0).toUpperCase() + code.slice(1)) : t("reasonOther"));

function psPill(state) {
  const ok = state === "reporting" || state === "listening", plain = state === "disabled" || state === "starting" || state === "waiting", warn = state === "silent" || state === "garbled" || state === "probing";
  return el("span", { class: "pill " + (ok ? "ok" : plain ? "" : warn ? "warn" : "bad") }, t("ps_" + state));
}
const portErrorText = s => (s.state === "error" && L["pe_" + s.error] ? t("pe_" + s.error) : s.error && L["le_" + s.error] ? t("le_" + s.error) : s.error || "");
// Why a port that hears bytes reads nothing, as the node says it (core/port_diag.hpp).
const CAUSES = ["flat", "echo", "noise", "text", "frames", "slave", "layout"];
const portLiveText = s => t("portCounters", s.bytes_rx, s.bytes_tx, s.replies_ok, s.replies_bad, s.timeouts, s.readings);

const BOARD_NAMES = { "s3-wifi": "ESP32-S3-WROOM-1 N16R8", "s3-eth": "Waveshare ESP32-S3-ETH" };

function overviewPage() {
  const s = S.status;
  if (!s) return el("p", { class: "muted" }, t("loading"));
  const n = s.network, m = s.mqtt;
  const layoutNote = n.ap_setup ? t("setupNetwork") : n.ap_active ? t("ownNetwork") : "";
  const active = s.ports.filter(p => p.enabled);
  return el("div", { class: "grid" },
    card(t("ovNode"), kvf([[t("nodeId"), s.node_id], [t("nodeName"), s.name], [t("firmware"), s.version + " (" + s.partition + ")"], [t("uptime"), formatUptime(s.uptime_s)],
      [t("resetReason"), reasonText(s.reset_reason)], [t("memory"), Math.round(s.heap_free / 1024) + " kB" + (s.psram_free ? " + " + Math.round(s.psram_free / 1048576 * 10) / 10 + " MB PSRAM" : "")],
      isNum(s.heap_internal_free) ? [t("memInternal"), t("memInternalValue", Math.round(s.heap_internal_free / 1024), Math.round(s.heap_internal_min / 1024), Math.round(s.heap_internal_largest / 1024))] : null, typeof s.chip_temperature_c === "number" ? [t("chipTemp"), s.chip_temperature_c.toFixed(1) + " °C"] : null])),
        s.time ? card(t("ovTime"), kvf([[t("localTime"), s.time.set ? s.time.local + " (" + utcLabel(s.time.utc_offset_min) + ")" : t("clockNotSet")],
          [t("timeSource"), !s.time.set ? "—" : s.time.synced ? t("timeFromNtp") : s.time.ntp ? t("timeNtpWaiting") : t("timeManual")], [t("timeZone"), zoneName(s.time.zone)]])) : null,
        s.flash ? flashCard(s.flash) : null,
        s.hardware ? card(t("ovHardware"), kvf([[t("chip"), s.hardware.chip.toUpperCase() + " rev " + s.hardware.chip_revision + " · " + s.hardware.cores + " " + t("cores")],
      [t("flash"), s.hardware.flash_mb + " MB"], [t("psram"), s.hardware.psram_mb ? s.hardware.psram_mb + " MB" : t("none")],
      s.hardware.cpu_mhz ? [t("cpuFreq"), s.hardware.cpu_mhz + " MHz"] : null,
      typeof s.hardware.wifi === "boolean" ? [t("radios"), [s.hardware.wifi ? "Wi-Fi" : null, s.hardware.ble ? "Bluetooth LE" : null].filter(Boolean).join(" · ") || t("none")] : null,
      typeof s.hardware.brownout_level === "number" ? [t("brownoutLevel"), String(s.hardware.brownout_level)] : null,
      typeof s.hardware.secure_boot === "boolean" ? [t("secureBoot"), s.hardware.secure_boot ? t("yes") : t("no")] : null,
      typeof s.hardware.flash_encryption === "boolean" ? [t("flashEncryption"), s.hardware.flash_encryption ? t("yes") : t("no")] : null,
      [t("appIdf"), s.hardware.app_idf], [t("bootloaderIdf"), s.hardware.bootloader_idf]])) : null,
    card(t("ovNetwork"), kvf([[t("board"), BOARD_NAMES[n.board] || n.board || "—"], [t("layout"), n.layout], [t("link"), n.link_up ? t("linkUp") : t("linkDown")], [t("address"), n.has_ip ? n.ip : "—"], [t("netmask"), n.netmask || "—"], [t("gateway"), n.gateway || "—"],
      [t("dns"), n.dns || "—"], [t("mac"), n.mac],
      n.ap_active ? [t("apActive"), "“" + n.ap_ssid + "” · " + t("channel") + " " + n.ap_channel + " · " + n.ap_clients + " " + t("apClients") + " · " + layoutNote] : null,
      n.sta_ssid ? [t("station"), n.sta_ssid + (n.sta_connected ? " · " + n.sta_rssi + " dBm" : " · " + t("notConnected"))] : null,
      n.sta_connected && n.sta_bssid ? [t("staAccessPoint"), n.sta_bssid + " · " + t("channel") + " " + n.sta_channel] : null,
      n.sta_ssid && isNum(n.sta_roams) ? [t("staRoams"), String(n.sta_roams)] : null,
      n.sta_ssid && n.sta_last_reason ? [t("staLastReason"), String(n.sta_last_reason)] : null,
      n.sta_connected && n.sta_rssi_joined ? [t("staJoined"), n.sta_rssi_joined + " dBm · " + formatUptime(n.sta_connected_s)] : null,
      n.sta_connected && n.sta_bandwidth_mhz ? [t("staRadio"), n.radio_mode + " · " + n.sta_bandwidth_mhz + " MHz · " + n.radio_tx_dbm + " dBm"] : null,
      n.sta_ssid && isNum(n.sta_radio_restarts) ? [t("staRadioRestarts"), String(n.sta_radio_restarts)] : null,
      n.sta_weak_action ? [t("staWeakLast"), t(n.sta_weak_action === "radio_restart" ? "weakRadio" : "weakReassociate") + " · " + n.sta_weak_before_dbm + " → " + (n.sta_weak_after_dbm || "—") + " dBm"] : null]),
      n.ap_active && n.sta_connected && !n.ap_setup ? note(t("apStaWarning")) : null,
      n.gateway_rescue ? note(t("gatewayRescueOpen", n.gateway_rescue_ssid)) : null),
    card(t("ovBroker"), kvf([[t("navBroker"), !m.enabled ? t("notConfigured") : m.connected ? t("connected") : t("notConnected")], [t("clock"), m.clock_set ? t("clockSet") : t("clockNotSet")], [t("messages"), m.published],
      m.dropped ? [t("mqDropped"), m.dropped] : null])),
    card(t("portsTitle"), active.length ? el("div", { class: "row" }, active.map(p => el("div", {}, el("h3", {}, t("portN", p.port) + " · " + p.name), psPill(p.state),
      el("p", { class: "muted" }, t("kind_" + p.kind).split(" (")[0] + " · " + p.baud + " · " + portLiveText(p))))) : el("p", { class: "muted" }, t("noPorts"))));
}

const hasEthernet = () => !!(S.session && S.session.ethernet);
// The RS-485 of the base board (the SP3485) is port 12, a place of its own after the USB inverter: fixed pins, emulated, in either board profile. The Ethernet board has none (GPIO 9 to 14 are the W5500's).
const RS485_PORT = 11;
const hasModule = () => !hasEthernet() && !!(S.cfg && S.cfg.ports && S.cfg.ports[RS485_PORT]);
const isWired = () => hasEthernet() && S.cfg.uplink === "ethernet";

function networkPage() {
  const cfg = S.cfg, wired = isWired();
  return el("div", { class: "grid wide" },
    // DHCP or a fixed address is for every board and either connection; only the choice of cable or Wi-Fi, and what speaks of the cable, depend on the board.
    card(t(wired ? "netTitle" : "addressTitle"),
      hasEthernet() ? field("uplink", "uplink", { type: "select", rerender: true, options: [["ethernet", t("uplinkEthernet")], ["wifi", t("uplinkWifi")]] }) : null,
      field("dhcp", "ip.dhcp", { type: "checkbox", rerender: true }),
      !cfg.ip.dhcp ? el("div", { class: "row" }, field("address", "ip.address"), field("netmask", "ip.netmask"), field("gateway", "ip.gateway"), field("dns1", "ip.dns1"), field("dns2", "ip.dns2")) : null,
      hasEthernet() && S.status && S.status.network && S.status.network.ethernet_ok === false ? note(t("ethernetMissing"), "bad") : null,
      !cfg.ip.dhcp ? [field("gatewayRescue", "system.gateway_rescue", { type: "checkbox" }), field("gatewayRescueAfter", "system.gateway_rescue_after_s", { type: "number", min: 120, max: 3600 }), note(t("gatewayRescueNote"), "info")] : null,
      note(t("ipApplyNote"), "info"),
      wired ? note(t("wiredNote"), "info") : null),
    card(t("nodeTitle"), field("hostname", "node.hostname", { hint: t("hostnameHint") }), field("nodeName", "node.name"), field("nodeId", "node.id"), note(t("netRestartNote"), "info")),
    card(t("webTitle"), field("webMode", "web.mode", { type: "select", options: [["both", t("webBoth")], ["https", t("webHttps")], ["http", t("webHttp")]] }),
      field("adminSources", "web.admin_sources", { hint: t("adminSourcesHint") }),
      S.status && S.status.web ? el("p", { class: "muted" }, t(S.status.web.https ? "webRunning" : "webNotRunning")) : null,
      S.status && S.status.web && S.status.web.cert_sha256 ? el("p", { class: "muted mono" }, t("webFingerprint") + ": " + S.status.web.cert_sha256) : null, note(t("webNote"), "info")));
}

// The RGB LED of the board as a status light: off until it is turned on, and what it shows is chosen here.
function ledCard() {
  const led = S.cfg.status_led;
  if (!led) return null;
  return card(t("ledTitle"), field("ledEnabled", "status_led.enabled", { type: "checkbox", rerender: true }),
    led.enabled ? el("div", { class: "row" },
      field("ledPurpose", "status_led.purpose", { type: "select", options: [["status", t("ledPurposeStatus")], ["alerts", t("ledPurposeAlerts")], ["network", t("ledPurposeNetwork")], ["ports", t("ledPurposePorts")]] }),
      field("ledBrightness", "status_led.brightness", { type: "number", min: 1, max: 100 }),
      field("ledPin", "status_led.pin", { type: "select", number: true, options: pinOptions(led.pin, false, "status_led.pin") })) : null,
    el("p", { class: "hint" }, t("ledHint")));
}

function setupPage() {
  const cfg = S.cfg;
  return el("div", { class: "grid wide" },
    boardCard(),
    ledCard(),
    card(t("clockTitle"),
      field("timeZone", "time.zone", { type: "select", options: TIME_ZONES.some(z => z[0] === S.cfg.time.zone) ? TIME_ZONES.map(z => z) : [[S.cfg.time.zone, S.cfg.time.zone]].concat(TIME_ZONES) }),
      field("ntpEnabled", "time.ntp_enabled", { type: "checkbox", rerender: true }),
      cfg.time.ntp_enabled ? field("ntp", "time.ntp") : el("div", { class: "actions" }, el("button", { class: "b", tip: "setTimeFromBrowser", disabled: !isAdmin(), onclick: setClockFromBrowser }, t("setTimeFromBrowser"))),
      S.status && S.status.time ? el("p", { class: "muted" }, t("localTime") + ": " + (S.status.time.set ? S.status.time.local : t("clockNotSet"))) : null,
      note(t("clockNote"), "info")),
    card(t("bleTitle"), field("bleMode", "ble.mode", { type: "select", options: [["setup", t("bleSetup")], ["always", t("bleAlways")], ["off", t("bleOff")]] }), note(t("bleNote"), "info"),
      field("blePasskeyMode", "ble.passkey_mode", { type: "select", rerender: true, options: [["derived", t("blePkDerived")], ["random_display", t("blePkRandom")], ["fixed", t("blePkFixed")]] }),
      (S.cfg.ble || {}).passkey_mode === "fixed" ? field("blePasskeyPin", "ble.passkey_pin", { type: "password" }) : null,
      isAdmin() ? el("div", { class: "actions" }, el("button", { class: "b", onclick: toggleBlePin }, S.blePin === undefined || S.blePin === null ? t("blePinShow") : t("blePinHide"))) : null,
      isAdmin() && S.blePin !== undefined && S.blePin !== null ? (S.blePin === "" ? note(t("blePinNone"), "info") : el("p", { class: "note info" }, t("blePinIs") + ": ", el("b", { class: "mono" }, S.blePin))) : null),
    card(t("systemTitle"), field("autoRestart", "system.auto_restart_hours", { type: "select", number: true,
      options: [[0, t("autoRestartNever")], [1, t("autoRestart1")], [2, t("autoRestart2")], [3, t("autoRestart3")], [4, t("autoRestart4")], [6, t("autoRestart6")], [12, t("autoRestart12")], [24, t("autoRestart24")], [48, t("autoRestart48")]] }),
      note(t("autoRestartNote"), "info"),
      field("loginLimit", "system.login_limit_per_minute", { type: "number", min: 0, max: 120 }), note(t("loginLimitNote"), "info"),
      field("webRecovery", "system.web_recovery", { type: "checkbox" }), field("webRecoveryAfter", "system.web_recovery_after_s", { type: "number", min: 60, max: 3600 }), note(t("webRecoveryNote"), "info"),
      S.status && S.status.web_recovery ? note(t("webRecoveryLast", S.status.web_recovery.silent_for_s), "info") : null,
      S.cfg.security && [S.cfg.security.sensitive_lock, S.cfg.security.ota_require_sig, S.cfg.security.seal_secrets, S.cfg.security.control_require_sig].includes(false) ? note(t("protectionsOff"), "warn") : null,
      field("sensitiveLock", "security.sensitive_lock", { type: "checkbox" }), note(t("sensitiveLockNote"), "info"),
      field("sealSecrets", "security.seal_secrets", { type: "checkbox" }), note(t("sealSecretsNote"), "info"),
      field("otaCheckBoard", "security.ota_check_board", { type: "checkbox" }),
      field("otaRequireMark", "security.ota_require_board_mark", { type: "checkbox" }), note(t("otaBoardNote"), "info"),
      field("otaRequireSig", "security.ota_require_sig", { type: "checkbox" }), note(t("otaSigNote"), "info"),
      field("remotePortSettings", "security.remote_port_settings", { type: "checkbox" }),
      field("remoteService", "security.remote_service", { type: "checkbox" }),
      field("controlRequireSig", "security.control_require_sig", { type: "checkbox" }), field("commandKey", "battery.command_key", { type: "password" }), field("batteryRequireSig", "battery.require_sig", { type: "checkbox" })),
    isAdmin() ? card(t("batteryTitle"), field("batteryWrite", "battery.write_enabled", { type: "checkbox" }),
      field("batteryPassword", "battery.service_password", { type: "password", hint: t("batteryPasswordHint") }),
      field("batteryExpertMode", "battery.expert_mode", { type: "select", options: [["strict", t("batteryExpertStrict")], ["off", t("batteryExpertOff")]] }), note(t("batteryNote"), "info")) : null,
    isAdmin() ? card(t("configBackupTitle"),
      el("label", { class: "check" }, el("input", { type: "checkbox", checked: !!S.exportBatterySecrets, onchange: e => { S.exportBatterySecrets = e.target.checked; } }), t("exportBatterySecrets")),
      el("div", { class: "row" },
        el("button", { class: "b", tip: "exportConfig", onclick: exportConfig }, t("exportConfig")),
        el("label", { class: "b", tip: "importConfig" }, t("importConfig"), el("input", { type: "file", accept: "application/json", hidden: true, onchange: e => { if (e.target.files[0]) importConfig(e.target.files[0]); e.target.value = ""; } }))),
      note(t("configBackupNote"), "info")) : null,
    isAdmin() ? card(t("equipmentCopyTitle"), el("div", { class: "actions" }, el("a", { class: "b equipment-copy", href: "api/v1/equipment/copy", download: "armor-equipment-copy.json" }, t("equipmentCopyButton"))),
      note(t("equipmentCopyNote"), "info")) : null);
}

async function scanNetworks() {
  S.scan = { busy: true, list: null, error: "" }; render();
  const r = await api("GET", "wifi/scan");
  S.scan = r.ok ? { busy: false, list: r.data.networks || [], error: "" } : { busy: false, list: null, error: errorText(r.data.error) };
  render();
}

function scanResults() {
  const scan = S.scan;
  if (scan.busy) return el("p", { class: "muted" }, t("scanning"));
  if (scan.error) return el("p", { class: "err" }, scan.error);
  if (!scan.list) return null;
  if (!scan.list.length) return el("p", { class: "muted" }, t("noNetworks"));
  return el("div", { class: "scroll" }, el("table", {}, el("thead", {}, el("tr", {}, el("th", {}, t("ssid")), el("th", {}, t("signal")), el("th", {}, t("wifiChannel")), el("th", {}, t("security")), el("th", {}))),
    el("tbody", {}, scan.list.map(n => el("tr", {}, el("td", {}, n.ssid), el("td", { class: "mono" }, n.rssi + " dBm"), el("td", {}, n.channel), el("td", {}, n.security),
      el("td", {}, el("button", { class: "b", disabled: !isAdmin(), onclick: () => { setValue("sta.enabled", true); setValue("sta.ssid", n.ssid); render(); } }, t("useNetwork"))))))));
}

function wifiPage() {
  const cfg = S.cfg, ap = cfg.ap;
  const channels = [[0, t("channelAuto")]].concat(Array.from({ length: 13 }, (_, i) => [i + 1, String(i + 1)]));
  return el("div", { class: "grid wide" },
    card(t("wifiAp"),
      field("apEnable", "ap.enabled", { type: "checkbox", rerender: true }),
      S.cfg.ap.enabled && S.cfg.sta.enabled ? note(t("apStaWarning")) : null,
      field("setupApPassword", "ap.setup_password", { type: "password" }),
      ap.enabled ? [
        el("div", { class: "row" }, field("ssid", "ap.ssid", { max: 32 }),
          field("security", "ap.security", { type: "select", rerender: true, options: [["wpa2", t("secWpa2")], ["wpa3", t("secWpa3")], ["wpa2wpa3", t("secWpa2Wpa3")], ["open", t("secOpen")]] })),
        ap.security !== "open" ? field("wifiPassword", "ap.password", { type: "password" }) : null,
        el("div", { class: "row" },
          field("wifiChannel", "ap.channel", { type: "select", number: true, options: channels, hint: ap.channel === 0 ? t("channelNow", S.channelAuto) : "" }),
          field("maxClients", "ap.max_clients", { type: "number", min: 1, max: 10 }), field("txPower", "ap.tx_power_dbm", { type: "number", min: 2, max: 20 }),
          field("bandwidth", "ap.bandwidth_mhz", { type: "select", number: true, options: [[20, t("bw20")], [40, t("bw40")]] }), field("country", "ap.country", { max: 2 })),
        field("hidden", "ap.hidden", { type: "checkbox" }),
        note(t("noWifiWarn"), "info")] : null),
    isWired() ? null : card(t("wifiSta"), field("staEnable", "sta.enabled", { type: "checkbox", rerender: true }),
      cfg.sta.enabled ? [el("div", { class: "row" }, field("ssid", "sta.ssid", { max: 32 }), field("wifiPassword", "sta.password", { type: "password" }))] : null,
      el("div", { class: "actions" }, el("button", { class: "b", tip: "scanNetworks", disabled: !isAdmin() || S.scan.busy, onclick: scanNetworks }, t("scanNetworks"))), scanResults(),
      el("p", { class: "hint" }, t("scanNote")), note(t("staNote"), "info"),
      cfg.sta.enabled ? backupNetworks() : null,
      cfg.sta.enabled && cfg.wifi_watch ? [field("wifiWatch", "wifi_watch.enabled", { type: "checkbox", rerender: true }),
        cfg.wifi_watch.enabled ? el("div", { class: "row" }, field("wifiWatchDbm", "wifi_watch.weak_dbm", { type: "number", min: -90, max: -60 }),
          field("wifiWatchMinutes", "wifi_watch.weak_minutes", { type: "number", min: 1, max: 60 })) : null,
        el("p", { class: "hint" }, t("wifiWatchHint"))] : null));
}

const MAX_BACKUP_NETWORKS = 3;
function backupNetworks() {
  const list = S.cfg.sta.backup;
  return el("div", {}, el("h3", {}, t("backupNetworksTitle")), el("p", { class: "hint" }, t("backupNetworksHint")),
    list.map((network, i) => {
      const base = "sta.backup." + i + ".";
      return el("div", { class: "row" }, field("backupUse", base + "enabled", { type: "checkbox" }), field("ssid", base + "ssid", { max: 32 }), field("wifiPassword", base + "password", { type: "password" }),
        el("button", { class: "b danger", tip: "removeNetwork", disabled: !isAdmin(), onclick: () => { list.splice(i, 1); refreshBar(); render(); } }, t("removeNetwork")));
    }),
    isAdmin() && list.length < MAX_BACKUP_NETWORKS
      ? el("div", { class: "actions" }, el("button", { class: "b", tip: "addBackupNetwork", onclick: () => { list.push({ ssid: "", password: "", enabled: true }); refreshBar(); render(); } }, t("addBackupNetwork")))
      : null);
}

const MAX_BACKUP_BROKERS = 2;
function backupBrokers() {
  const list = S.cfg.mqtt.backup;
  return el("div", {}, el("h3", {}, t("backupBrokersTitle")), el("p", { class: "hint" }, t("backupBrokersHint")),
    list.map((broker, i) => {
      const base = "mqtt.backup." + i + ".";
      return el("div", {}, el("div", { class: "row" }, field("backupBrokerUse", base + "enabled", { type: "checkbox" }), field("brokerUri", base + "uri", { placeholder: "mqtt://192.168.0.180:18883" }),
        el("button", { class: "b danger", tip: "removeNetwork", disabled: !isAdmin(), onclick: () => { list.splice(i, 1); refreshBar(); render(); } }, t("removeNetwork"))),
        el("div", { class: "row" }, field("brokerUser", base + "username"), field("brokerPassword", base + "password", { type: "password", hint: t("passwordHostBound") })));
    }),
    isAdmin() && list.length < MAX_BACKUP_BROKERS
      ? el("div", { class: "actions" }, el("button", { class: "b", tip: "addBackupBroker", onclick: () => { list.push({ uri: "", username: "", password: "", enabled: true }); refreshBar(); render(); } }, t("addBackupBroker")))
      : null);
}

// ---- the question to the server's store of firmware packages (off by default; asked only when the button is pressed, never on a timer) ----------------------------------------

// The settings of the question: the switch, the address of the server and the token of this node (never shown again once stored: the panel only learns that one is set).
function storeSettingsCard() {
  if (!S.cfg || !S.cfg.firmware_store) return null;
  return card(t("storeSettingsTitle"), field("storeCheckEnable", "firmware_store.check", { type: "checkbox", rerender: true }),
    S.cfg.firmware_store.check ? [field("storeUrl", "firmware_store.url", { placeholder: "https://armor.example.org:8443" }),
      field("storeToken", "firmware_store.token", { type: "password" })] : null,
    note(t("storeSettingsNote"), "info"));
}

// What the node found the last time it was asked (kept in its RAM only): from the answer of the button, or from the status the panel already reads.
function storeNotice() { return S.store.notice || (S.status && S.status.firmware_store) || null; }

function storeLine() {
  if (S.store.error) return el("p", { class: "err" }, S.store.error);
  if (S.store.busy) return el("p", { class: "muted" }, t("storeAsking"));
  const n = storeNotice();
  if (!n) return null;
  if (n.state === "newer") return el("p", { class: "msg ok" }, t("storeNewer", n.version));
  if (n.state === "up_to_date") return el("p", { class: "muted" }, t("storeUpToDate"));
  if (n.state === "store_off") return el("p", { class: "muted" }, t("storeStoreOff"));
  if (n.state === "off") return el("p", { class: "muted" }, t("storeOff"));
  if (n.state === "failed") return el("p", { class: "err" }, t("storeFailed", L["storeReason_" + n.reason] ? t("storeReason_" + n.reason) : String(n.reason || "?")));
  return null;
}

async function storeCheck() {
  S.store.busy = true; S.store.error = ""; render();
  // The question runs in the node in a task of its own (a TLS request takes seconds): it is started, and asked about every second or so.
  const start = await api("POST", "store/check", {});
  if (!start.ok) { S.store.busy = false; S.store.error = errorText((start.data && start.data.error) || "network"); render(); return; }
  const poll = async (tries) => {
    const r = await api("GET", "store/check");
    if (r.ok && r.data.asking && tries < 40) { setTimeout(() => poll(tries + 1), 800); return; }
    S.store.busy = false;
    if (r.ok) S.store.notice = r.data; else S.store.error = errorText((r.data && r.data.error) || "network");
    render();
  };
  setTimeout(() => poll(0), 800);
}

function storeCard() {
  return card(t("storeTitle"),
    el("div", { class: "actions" }, el("button", { class: "b", disabled: !isAdmin() || S.store.busy, onclick: storeCheck }, S.store.busy ? t("storeAsking") : t("storeAsk"))),
    storeLine(),
    note(t("storeNote"), "info"));
}

function brokerPage() {
  const cfg = S.cfg, mq = cfg.mqtt;
  return el("div", { class: "grid wide" },
    card(t("brokerTitle"), field("brokerEnable", "mqtt.enabled", { type: "checkbox", rerender: true }),
      mq.enabled ? [field("brokerUri", "mqtt.uri", { placeholder: mq.tls ? "mqtts://192.168.0.180:8883" : "mqtt://192.168.0.180:18883" }),
        el("div", { class: "row" }, field("brokerUser", "mqtt.username"), field("brokerPassword", "mqtt.password", { type: "password", hint: t("passwordHostBound") })),
        el("div", { class: "row" }, field("heartbeat", "mqtt.heartbeat_s", { type: "number", min: 2, max: 300 })),
        field("brokerTls", "mqtt.tls", { type: "checkbox", rerender: true }),
        mq.tls ? [field("brokerCa", "mqtt.ca_pem", { type: "textarea", rows: 8, max: 2048, placeholder: "-----BEGIN CERTIFICATE-----" }),
          isAdmin() ? el("div", { class: "actions" }, el("label", { class: "b", tip: "brokerCaUpload" }, t("brokerCaUpload"), el("input", { type: "file", accept: ".pem,.crt,.cer,.txt,text/plain", hidden: true, onchange: e => { if (e.target.files[0]) loadCaFile(e.target.files[0]); e.target.value = ""; } }))) : null,
          note(t("brokerTlsNote"), "info")] : null,
        backupBrokers()] : null,
      note(t("brokerNote"), "info")),
    storeSettingsCard());
}

// ---- the serial ports and the readings ------------------------------------------------------------------------------------------------

const KINDS = [["voltronic", "kind_voltronic", 2400], ["pylontech", "kind_pylontech", 115200], ["ant", "kind_ant", 19200], ["modbus", "kind_modbus", 9600], ["daly", "kind_daly", 9600], ["jbd", "kind_jbd", 9600], ["jk", "kind_jk", 115200], ["seplos", "kind_seplos", 9600], ["pace", "kind_pace", 9600], ["vedirect", "kind_vedirect", 19200], ["raw", "kind_raw", 9600]];
const kindOf = id => KINDS.find(k => k[0] === id) || KINDS[0];
// Brands and models a person knows, each one a kind of equipment and a variant of its protocol. Nothing else is stored: the choice shown is read back from those two.
const BRANDS = [
  ["Pylontech US2000 / US3000 / US5000 (console)", "pylontech", "auto"], ["Pylontech (RS485)", "pylontech", "rs485"], ["Pylontech US5000 / Force (RS485, system)", "pylontech", "rs485-system"], ["Gobel Power RN (RS485)", "pylontech", "rs485"],
  ["Dyness B4850 / Turbo Energy (RS485)", "pylontech", "rs485", "dyness", "2"],
  ["Dyness B4850 / Turbo Energy (RS485, Growatt mode)", "pylontech", "growatt-bms", "", "1"],
  ["Seplos (2.0, RS485 / RS232)", "seplos", "auto"], ["PACE BMS (RS485)", "pace", "auto"], ["ANT-BMS", "ant", "auto"], ["Daly", "daly", "auto"], ["JBD / Xiaoxiang / Overkill", "jbd", "auto"], ["JK BMS (RS485 / UART)", "jk", "auto"],
  ["JK BMS (Modbus RTU)", "jk", "modbus"], ["Daly (Modbus RTU)", "daly", "modbus"], ["Seplos V3 (Modbus RTU)", "seplos", "v3"], ["PACE BMS (Modbus RTU)", "pace", "modbus"],
  ["Victron SmartShunt / BMV", "vedirect", "monitor"], ["Growatt TL3-X / MAX / MIX / SPH / WIT", "modbus", "growatt"],
  ["Voltronic / MPP Solar Axpert, PIP, MKS (PI30)", "voltronic", "pi30"], ["Voltronic / MPP Solar, older units (PI00 / PI16, no CRC)", "voltronic", "pi00"], ["Revo / some PIP-GK (REVO)", "voltronic", "revo"],
  ["InfiniSolar 5K / LV6K / WP / TWIN (PI17)", "voltronic", "pi17"], ["InfiniSolar V / SunGoldPower / LV5048 (PI18)", "voltronic", "pi18"], ["Voltronic / MPP Solar MPPT (PI34)", "voltronic", "pi34"], ["LV5048 (PI41)", "voltronic", "pi41"],
  ["Easun / ISolar SMG II (Modbus)", "modbus", "smg2"], ["SRNE hybrid inverter (Modbus)", "modbus", "srne-hybrid"], ["SRNE MPPT charger (Modbus)", "modbus", "srne-mppt"], ["SRNE MPPT charger (Modbus, register table)", "modbus", "srne-mppt-table"]];
// The brand list is shown under one titled group per maker, so a Dyness or a Turbo Energy is found without knowing the equipment list below; the order of BRANDS is kept inside each group.
const BRAND_GROUPS = [["Pylontech / Gobel Power", /^(Pylontech|Gobel)/], ["Dyness / Turbo Energy", /^Dyness/], ["Seplos", /^Seplos/], ["PACE", /^PACE/], ["ANT", /^ANT/], ["Daly", /^Daly/], ["JBD", /^JBD/], ["JK", /^JK/],
  ["Voltronic / MPP Solar", /^(Voltronic|Revo|InfiniSolar|LV5048)/], ["Growatt", /^Growatt/], ["Victron", /^Victron/], ["SRNE / Easun", /^(SRNE|Easun)/]];
// A Dyness B4850 / Turbo Energy does not say who made it (it knows only 0x42 and 0x47), so the port carries the maker and the model the owner chose: the server, Studio and the screen then
// show "Dyness / Turbo Energy" and not an unknown maker. What the owner already wrote is kept.
const DYNESS_MAKER = "Dyness / Turbo Energy", DYNESS_MODEL = "B4850 / Series 2.4 kWh";
function nameDyness(base, cfg) {
  if (!cfg.maker) setValue(base + "maker", DYNESS_MAKER);
  if (!cfg.model) setValue(base + "model", DYNESS_MODEL);
}
function brandPicker(index, kindChanged) {
  const cfg = S.cfg.ports[index], base = "ports." + index + ".";
  // A brand of an RS485 battery is read back from three values: the kind, the dialect and the answers the battery gives (rs485_profile, "pylontech" unless the entry says otherwise).
  const current = BRANDS.findIndex(b => b[1] === cfg.kind && b[2] === (cfg.dialect || "auto") && (b[2] !== "rs485" || (b[3] || "pylontech") === (cfg.rs485_profile || "pylontech")));
  const pick = e => {
    const b = BRANDS[Number(e.target.value)];
    if (!b) return;
    // what the picker itself put in for the brand chosen before is taken back; what the owner wrote stays
    const before = BRANDS[current];
    if (before && before !== b) {
      if (before[4] && cfg.addresses === before[4]) setValue(base + "addresses", "");
      if (cfg.maker === DYNESS_MAKER) setValue(base + "maker", "");
      if (cfg.model === DYNESS_MODEL) setValue(base + "model", "");
    }
    setValue(base + "kind", b[1]);
    setValue(base + "dialect", b[2]);
    if (b[2] === "rs485") {
      setValue(base + "rs485_profile", b[3] || "pylontech");
      if (b[4] && !cfg.addresses) setValue(base + "addresses", b[4]);   // the address the battery has by default (2: the master)
      if (b[3] === "dyness") nameDyness(base, cfg);
    } else if (b[2] === "growatt-bms") {   // a Dyness / Turbo Energy battery with its DIP switches set to "Growatt SPF": Modbus at 9600 baud, the address its switches give (1 by default)
      if (b[4] && !cfg.addresses) setValue(base + "addresses", b[4]);
      nameDyness(base, cfg);
    }
    setValue(base + "baud", index === RS485_PORT && b[1] === "pylontech" ? 9600 : 0);   // an emulated line keeps 19200 baud at most: the console's default speed does not fit it
    kindChanged(b[1]);
    render();
  };
  return el("div", { class: "row" }, el("label", {}, t("brandLabel"), el("select", { class: "brand-picker", disabled: !isAdmin(), onchange: pick },
    el("option", { value: "-1", selected: current < 0 }, t("brandOther")),
      BRAND_GROUPS.map(([title, re]) => el("optgroup", { label: title }, BRANDS.map((b, i) => [b, i]).filter(([b]) => re.test(b[0])).map(([b, i]) => el("option", { value: String(i), selected: i === current }, b[0])))))), el("p", { class: "hint" }, t("brandHint")));
}

// How the equipment list is shown: titled groups, the usual brand first and the others by brand. The values are those of KINDS.
const KIND_GROUPS = [["groupInverters", ["voltronic", "modbus", "vedirect"]], ["groupBatteries", ["pylontech", "ant", "daly", "jbd", "jk", "seplos", "pace"]], ["groupOther", ["raw"]]];
const HARDWARE_BAUDS = [1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800], SOFT_BAUDS = [1200, 2400, 4800, 9600, 19200];
const portStatus = index => S.ports.find(p => p.port === index + 1) || { state: "disabled" };

function pinLabel(info) { return "GPIO " + info.gpio + (info.note ? " ⚠ " + t("pn_" + info.note) : "") + (info.on_header ? "" : " *"); }
// Every GPIO this draft config already claims (the mux groups and LEDs, or the direct ports' own rx/tx/de - whichever profile is
// active), except the one field at `exceptPath` - so a dropdown doesn't grey out its own value.
function claimedGpios(exceptPath) {
  const used = new Set();
  const add = (path, gpio) => { if (path !== exceptPath && gpio >= 0) used.add(gpio); };
  if (S.cfg.profile === "mux") {
    const module = S.cfg.ports[RS485_PORT];
    if (module && module.enabled && hasModule()) { const base = "ports." + RS485_PORT + "."; add(base + "rx", module.rx); add(base + "tx", module.tx); add(base + "de", module.de); }
    S.cfg.mux.forEach((g, i) => { const base = "mux." + i + "."; add(base + "tx", g.tx); add(base + "rx", g.rx); add(base + "s0", g.s0); add(base + "s1", g.s1); });
    add("leds.data", S.cfg.leds.data); add("leds.clock", S.cfg.leds.clock); add("leds.latch", S.cfg.leds.latch); add("leds.led9", S.cfg.leds.led9); add("leds.led10", S.cfg.leds.led10);
  } else {
    S.cfg.ports.forEach((p, i) => { if (p.enabled) { const base = "ports." + i + "."; add(base + "rx", p.rx); add(base + "tx", p.tx); add(base + "de", p.de); } });
  }
  if (S.cfg.can && S.cfg.can.enabled) { add("can.tx", S.cfg.can.tx); add("can.rx", S.cfg.can.rx); add("can.silent", S.cfg.can.silent); }
  return used;
}
function pinOptions(selected, includeNone, exceptPath) {
  const used = exceptPath !== undefined ? claimedGpios(exceptPath) : new Set();
  const assignable = S.catalog.filter(p => p.use !== "reserved" && (p.gpio === selected || !used.has(p.gpio)));
  const list = assignable.map(p => [p.gpio, pinLabel(p)]);
  if (selected >= 0 && !assignable.some(p => p.gpio === selected)) list.unshift([selected, "GPIO " + selected]);
  return (includeNone ? [[-1, t("none")]] : []).concat(list);
}

// Reading the settings of an ANT-BMS: started by an administrator, polled while it runs, the table shown when it is over. Read only.
async function readBmsSettings(index) {
  S.bms = { port: index, state: "running", step: 0, total: 0, result: null, error: "" };
  render();
  const start = await api("POST", "ports/ant-settings?port=" + (index + 1), {});
  if (!start.ok) { S.bms = { port: index, state: "error", error: start.data.error, step: 0, total: 0, result: null }; render(); return; }
  const poll = async () => {
    const r = await api("GET", "ports/ant-settings?port=" + (index + 1));
    if (!S.bms || S.bms.port !== index) return;
    if (!r.ok) { S.bms = { port: index, state: "error", error: r.data.error, step: 0, total: 0, result: null }; render(); return; }
    S.bms = { port: index, state: r.data.state, error: r.data.error, step: r.data.step, total: r.data.total, result: r.data.result || null };
    if (isPortsPage()) render(false);
    if (r.data.state === "running") setTimeout(poll, 1200);
  };
  setTimeout(poll, 1200);
}

const humanName = name => name.replace(/([a-z0-9])([A-Z])/g, "$1 $2").replace(/([A-Z]+)([A-Z][a-z])/g, "$1 $2");

function bmsSettingsView(index) {
  const b = S.bms;
  if (!b || b.port !== index) return null;
  if (b.state === "running") return el("p", { class: "muted" }, t("antReading", b.step, b.total || 57));
  if (b.state === "error") return el("p", { class: "err" }, errorText(b.error === "busy" ? "bms_busy" : b.error));
  if (b.state !== "done" || !b.result) return null;
  const r = b.result;
  return el("div", {}, el("h3", {}, t("antSettingsTitle")),
    el("p", { class: "muted" }, [r.model ? t("antModel") + ": " + r.model + " · " : "", r.version ? t("antVersion") + ": " + r.version + " · " : "", t("antSettingsCount", r.answered - (r.model ? 1 : 0), r.asked - 1)].join("")),
    el("div", { class: "scroll" }, el("table", {}, el("tbody", {}, r.settings.map(x => el("tr", {}, el("td", {}, humanName(x.name)), el("td", { class: "mono" }, x.value + (x.unit ? " " + x.unit : ""))))))),
    el("p", { class: "hint" }, t("antSettingsNote")));
}

async function showRaw(index) {
  S.rawOpen = S.rawOpen === index ? -1 : index; S.raw = "";
  if (S.rawOpen >= 0) await refreshRaw();
  render();
}
async function refreshRaw() {
  if (S.rawOpen < 0) return;
  const r = await api("GET", "ports/raw?port=" + (S.rawOpen + 1));
  if (r.ok) { S.raw = r.data.text; const box = document.getElementById("port-raw"); if (box) box.textContent = S.raw || t("rawEmpty"); }
}

// The dump of what port `index` heard, saved as a text file (an administrator only: the node refuses anybody else).
function downloadRaw(index) {
  const blob = new Blob([S.raw || ""], { type: "text/plain" });
  const link = document.createElement("a");
  link.href = URL.createObjectURL(blob);
  link.download = "port-" + (index + 1) + "-dump.txt";
  document.body.appendChild(link);
  link.click();
  link.remove();
  setTimeout(() => URL.revokeObjectURL(link.href), 1000);
}

// Where port `index` (0 to 7) sits in the mux profile: its group (0 to 2) and channel, from the sizes of the groups; null when the groups have no such port.
function muxSlotOf(index) {
  let first = 0;
  for (let g = 0; g < S.cfg.mux.length; ++g) {
    const size = S.cfg.mux[g].channels >= 1 && S.cfg.mux[g].channels <= 4 ? S.cfg.mux[g].channels : 0;
    if (index < first + size) return { group: g, channel: index - first };
    first += size;
  }
  return null;
}
const muxPortCount = () => S.cfg.mux.reduce((n, g) => n + (g.channels >= 1 && g.channels <= 4 ? g.channels : 0), 0);

function muxGroupRows(g) {
  const base = "mux." + g + ".", cfg = S.cfg.mux[g];
  return el("div", {}, el("h3", {}, t("muxGroup", "ABC"[g])),
    el("div", { class: "row" }, field("muxTx", base + "tx", { type: "select", number: true, options: pinOptions(cfg.tx, false, base + "tx") }), field("muxRx", base + "rx", { type: "select", number: true, options: pinOptions(cfg.rx, false, base + "rx") }),
      field("muxS0", base + "s0", { type: "select", number: true, options: pinOptions(cfg.s0, false, base + "s0") }), field("muxS1", base + "s1", { type: "select", number: true, options: pinOptions(cfg.s1, true, base + "s1") }),
      field("muxChannels", base + "channels", { type: "select", number: true, rerender: true, options: [1, 2, 3, 4].map(n => [n, String(n)]) })));
}

// The board profile (Configuration page): the wiring of the ten serial ports, "direct" (each port its own pins) or "mux" (the base board with multiplexers). The RS-485 module (SP3485) and
// the CAN module (TJA1057) are not profiles: they are separate additions, the CAN one on its own page and the RS-485 one a port with a DE pin on the RS-485 page.
function boardCard() {
  const mux = S.cfg.profile === "mux";
  return el("section", { class: "card" }, el("h2", {}, t("profileTitle")),
    field("profileLabel", "profile", { type: "select", rerender: true, options: [["direct", t("profileDirect")], ["mux", t("profileMux")]] }), el("p", { class: "hint" }, t("profileHint")),
    mux ? [el("p", { class: "muted" }, t("muxIntro")), [0, 1, 2].map(muxGroupRows),
      el("h3", {}, t("ledsTitle")),
      el("div", { class: "row" }, field("ledData", "leds.data", { type: "select", number: true, options: pinOptions(S.cfg.leds.data, true, "leds.data") }),
        field("ledClock", "leds.clock", { type: "select", number: true, options: pinOptions(S.cfg.leds.clock, true, "leds.clock") }), field("ledLatch", "leds.latch", { type: "select", number: true, options: pinOptions(S.cfg.leds.latch, true, "leds.latch") })),
      el("div", { class: "row" }, field("ledNine", "leds.led9", { type: "select", number: true, options: pinOptions(S.cfg.leds.led9, true, "leds.led9") }),
        field("ledTen", "leds.led10", { type: "select", number: true, options: pinOptions(S.cfg.leds.led10, true, "leds.led10") })),
      el("p", { class: "hint" }, t("ledsHint"))] : null);
}

// ---- the probe of a port: a diagnosis that only sends reading questions (core/port_probe.hpp) ----
// The node runs it and keeps its record, so it goes on when this page is closed; the page asks how it goes and adds the new lines of the record.
const probeState = () => (S.probe = S.probe || { status: null, log: "", asked: false, timer: null, all: false, extended: false, line: false, error: "", port: -1 });

async function refreshProbe() {
  const p = probeState();
  clearTimeout(p.timer);
  const r = await api("GET", "ports/probe");
  if (!r.ok) { p.error = r.data.error || "error"; render(); return; }
  const before = p.status ? p.status.port + p.status.state : "";
  p.status = r.data;
  if (r.data.port) {
    if ((r.data.log_size || 0) < p.log.length) p.log = "";
    try {
      const piece = await fetch("api/v1/ports/probe/log?from=" + p.log.length, { credentials: "same-origin" });
      if (piece.ok) p.log += await piece.text();
    } catch (error) { /* the next round asks again */ }
  }
  if (before !== r.data.port + r.data.state) render();
  else patchProbe();
  if (r.data.state === "running" && isPortsPage()) p.timer = setTimeout(refreshProbe, 1500);
}

// "All speeds" is offered only where the port can take them.
const allSpeedsShown = index => (S.cfg.profile === "mux" || index < 3) && ["voltronic", "modbus", "vedirect"].includes(S.cfg.ports[index].kind);

async function startProbe(index, soft) {
  const p = probeState();
  p.log = ""; p.error = ""; p.port = index + 1; p.status = null;
  const r = await api("POST", "ports/probe?port=" + (index + 1), { action: "start", speeds: p.all && allSpeedsShown(index) ? "all" : "", level: p.line && soft ? "line" : p.extended ? "extended" : "" });
  if (!r.ok) p.error = r.data.error || "error";
  await refreshProbe();
  render();
}

async function stopProbe() {
  await api("POST", "ports/probe", { action: "stop" });
  setTimeout(refreshProbe, 500);
}

const probeWhere = f => f.baud + " " + f.format + (f.inverted ? " " + t("probeInverted") : "");

// What the probe says, in the panel's language.
function probeVerdict(s) {
  if (!s || !s.port) return [];
  const lines = [];
  if (s.line_test) {   // the line test for a multimeter: no questions, so no verdict of answers; what to measure and how to read it
    if (s.state === "running") lines.push(t("probeRunning", s.step, s.total, "", s.query));
    if (s.state === "stopped") lines.push(t("probeStopped", s.step, s.total));
    if (s.state === "time_limit") lines.push(t("probeTimeLimit", s.step, s.total));
    lines.push(t(s.port === 12 ? "lineTestHowOwn" : "lineTestHowOther"));
    return lines;
  }
  if (s.state === "running") lines.push(t("probeRunning", s.step, s.total, probeWhere(s), s.query));
  if (s.state === "stopped") lines.push(t("probeStopped", s.step, s.total));
  if (s.state === "time_limit") lines.push(t("probeTimeLimit", s.step, s.total));
  (s.found || []).forEach(f => lines.push(t("probeAnswered", f.query, probeWhere(f), f.protocol)));
  if (s.state !== "running" && !(s.found || []).length) lines.push(t(s.verdict === "noise" ? "probeNoise" : s.verdict === "runs" ? "probeRuns" : s.verdict === "bytes" ? "probeBytes" : s.verdict === "echo" ? "probeEcho" : "probeSilent", s.combinations));
  lines.push(t("probeCounts", s.sent, s.rx_bytes, s.framing_errors, s.elapsed_s));
  if (s.truncated) lines.push(t("probeTruncated"));
  return lines;
}

const probeReport = () => probeVerdict(probeState().status).join("\n") + "\n\n" + probeState().log;
const probeShown = () => probeState().log.slice(-30000);

function patchProbe() {
  const p = probeState();
  const lines = document.getElementById("probe-verdict");
  if (lines) lines.textContent = probeVerdict(p.status).join("\n");
  const box = document.getElementById("probe-log");
  if (box) {
    const bottom = box.scrollTop + box.clientHeight >= box.scrollHeight - 30;
    box.textContent = probeShown();
    if (bottom) box.scrollTop = box.scrollHeight;
  }
}

function downloadProbe(port) {
  const blob = new Blob([probeReport()], { type: "text/plain" });
  const link = document.createElement("a");
  link.href = URL.createObjectURL(blob);
  link.download = "port-" + port + "-probe.txt";
  document.body.appendChild(link);
  link.click();
  link.remove();
  setTimeout(() => URL.revokeObjectURL(link.href), 1000);
}

function probeView(index, soft) {
  const p = probeState(), s = p.status, number = index + 1, cfg = S.cfg.ports[index];
  const mine = s && s.port === number, running = s && s.state === "running";
  const faster = allSpeedsShown(index);
  return el("div", { class: "probe" }, el("h3", {}, t("probeTitle")), el("p", { class: "hint" }, t("probeHint")),
    faster ? el("label", { class: "check" }, el("input", { type: "checkbox", checked: p.all, disabled: running, onchange: e => { p.all = e.target.checked; } }), " " + t("probeAllSpeeds")) : null,
    el("label", { class: "check probe-extended" }, el("input", { type: "checkbox", checked: p.extended, disabled: running || p.line, onchange: e => { p.extended = e.target.checked; } }), " " + t("probeExtended")),
    // the line test (off unless ticked), only for the emulated ports and the board's own RS-485: the node holds the line at one level and then at the other for a multimeter
    soft ? el("label", { class: "check probe-line" }, el("input", { type: "checkbox", checked: p.line, disabled: running, onchange: e => { p.line = e.target.checked; render(); } }), " " + t("lineTest")) : null,
    soft && p.line ? el("p", { class: "hint probe-line-help" }, t(index === RS485_PORT ? "lineTestHowOwn" : "lineTestHowOther")) : null,
    el("div", { class: "actions" },
      el("button", { class: "b probe-start", disabled: !isAdmin() || running, onclick: () => startProbe(index, soft) }, t("probeStart")),
      mine && running ? el("button", { class: "b danger probe-stop", onclick: stopProbe }, t("probeStop")) : null,
      mine && p.log ? el("button", { class: "b", onclick: e => copyText(probeReport(), e.currentTarget) }, t("probeCopy")) : null,
      mine && p.log ? el("button", { class: "b", onclick: () => downloadProbe(number) }, t("downloadRaw")) : null),
    running && !mine ? el("p", { class: "muted" }, t("probeElsewhere", s.port)) : null,
    p.error && p.port === number ? el("p", { class: "err" }, errorText(p.error === "busy" ? "probe_busy" : p.error)) : null,
    mine ? el("pre", { class: "log probe-verdict", id: "probe-verdict" }, probeVerdict(s).join("\n")) : null,
    mine ? el("pre", { class: "log", id: "probe-log" }, probeShown()) : null,
    s && !s.port && s.previous && s.previous.startsWith("\nSUMMARY (port " + number + ",") ? [el("p", { class: "muted" }, t("probePrevious")), el("pre", { class: "log" }, s.previous.trim())] : null);
}

// ---- asking a battery's console one question that only reads ----
// `forget` is not a question to the battery: it is an order to the node (take the modules that do not answer out of its list; what was saved for the port stays).
const CONSOLE_COMMANDS = [["pwrsys", false], ["pwr", false], ["help", false], ["bat", true], ["info", true], ["stat", true], ["soh", true], ["data", true], ["forget", false]];
async function forgetAbsent(index, button) {
  const done = await api("POST", "ports/forget_absent?port=" + (index + 1), {});
  if (button) { button.textContent = done.ok ? t("forgetAbsentDone") : errorText(done.data && done.data.error); setTimeout(() => { button.textContent = t("forgetAbsentButton"); }, 3000); }
  return done;
}
async function askConsole(index) {
  const [name, needsModule] = CONSOLE_COMMANDS.find(c => c[0] === S.consoleName) || CONSOLE_COMMANDS[0];
  const command = needsModule ? name + " " + (S.consoleModule || 1) : name;
  if (name === "forget") {
    const done = await forgetAbsent(index, null);
    S.console = done.ok ? { port: index, state: "done", command, text: t("forgetAbsentDone"), error: "" } : { port: index, state: "error", command, text: "", error: done.data && done.data.error ? done.data.error : "error" };
    render();
    return;
  }
  S.console = { port: index, state: "running", command, text: "", error: "" };
  render();
  const started = await api("POST", "ports/console?port=" + (index + 1), { command });
  if (!started.ok) { S.console = { port: index, state: "error", command, text: "", error: started.data && started.data.error ? started.data.error : "error" }; render(); return; }
  for (let i = 0; i < 40; ++i) {
    await new Promise(r => setTimeout(r, 400));
    const answer = await api("GET", "ports/console?port=" + (index + 1));
    if (answer.ok && answer.data.state !== "running") { S.console = { ...answer.data, port: index }; render(); return; }
  }
  S.console = { port: index, state: "error", command, text: "", error: "timeout" };
  render();
}
function consoleView(index) {
  const c = S.console && S.console.port === index ? S.console : null;
  const needs = (CONSOLE_COMMANDS.find(x => x[0] === (S.consoleName || "pwrsys")) || [])[1];
  return el("div", { class: "console" }, el("h3", {}, t("consoleTitle")), el("p", { class: "hint" }, t("consoleHint")),
    el("div", { class: "row" },
      el("label", {}, t("consoleCommand"), el("select", { onchange: e => { S.consoleName = e.target.value; render(); } }, CONSOLE_COMMANDS.map(c => el("option", { value: c[0], selected: (S.consoleName || "pwrsys") === c[0] }, c[0])))),
      needs ? el("label", {}, t("consoleModule"), el("input", { type: "number", min: 1, max: 16, value: S.consoleModule || 1, oninput: e => { S.consoleModule = Number(e.target.value) || 1; } })) : null),
    el("div", { class: "actions" }, el("button", { class: "b", disabled: !isAdmin() || (c && c.state === "running"), onclick: () => askConsole(index) }, t("consoleAsk")),
      c && c.state === "running" ? el("span", { class: "muted" }, t("consoleRunning")) : null),
    c && c.state === "error" ? el("p", { class: "err" }, t(c.error === "timeout" ? "consoleTimeout" : "consoleRefused")) : null,
    c && (c.state === "done" || (c.state === "error" && c.text)) ? el("pre", { class: "log", id: "console-answer" }, c.text || "") : null,
    c && c.truncated ? el("p", { class: "hint" }, t("consoleTruncated")) : null);
}

// On the base board each MAX3232 serves a pair of ports (1-2, 3-4, 5-6, 7-8): the pair is fitted either as RS232 (MAX3232 and RJ45: Pylontech, inverters) or as TTL (ANT connectors only: ANT-BMS).
// The number of the other port of the pair when it is switched on and wants the other kind of hardware, 0 otherwise.
function pairMismatch(index) {
  if (S.cfg.profile !== "mux" || index > 7) return 0;
  const other = index ^ 1, a = S.cfg.ports[index], b = S.cfg.ports[other];
  if (!a || !b || !a.enabled || !b.enabled) return 0;
  const ttl = p => p.kind === "ant" || p.kind === "daly" || p.kind === "jbd", rs232 = p => p.kind === "pylontech" || p.kind === "voltronic" || p.kind === "modbus" || p.kind === "seplos" || p.kind === "pace";
  return (ttl(a) && rs232(b)) || (rs232(a) && ttl(b)) ? other + 1 : 0;
}

// The USB inverter is port 11: a place of its own after the ten serial ports. It is on exactly when usb_host.enabled is, and has no pins.
const USB_PORT = 10;
const usbOn = () => !!(S.cfg && S.cfg.usb_host && S.cfg.usb_host.enabled);
function usbToggled(on) {
  const port = S.cfg.ports[USB_PORT];
  if (port) port.enabled = !!on;
  refreshBar();
}

// The speed of the USB inverter: it matters only when its USB is a serial converter inside; a HID inverter ignores it.
function usbSpeedRow(base, bauds, kind) {
  return el("div", { class: "row" }, field("baudRate", base + "baud", { type: "select", number: true, options: [[0, t("baudKind", kind[2])]].concat(bauds.map(b => [b, String(b)])) }), el("p", { class: "hint" }, t("usbBaudHint")));
}

function portCard(index) {
  const isUsb = index === USB_PORT;
  const isModule = index === RS485_PORT;
  const mux = S.cfg.profile === "mux", slot = mux && !isModule ? muxSlotOf(index) : null;
  const cfg = S.cfg.ports[index], base = "ports." + index + ".", soft = isModule || (!mux && index >= 3 && !isUsb), st = portStatus(index), kind = kindOf(cfg.kind);
  const bauds = soft ? SOFT_BAUDS : HARDWARE_BAUDS;
  const kindChanged = value => { if (!cfg.name || /^port\d$/.test(cfg.name)) setValue(base + "name", (value === "voltronic" || value === "modbus" ? "inverter" : value === "raw" ? "monitor" : value === "vedirect" ? "victron" : "battery") + "-" + (index + 1)); };
  return el("section", { class: "card" }, el("h2", {}, isUsb ? t("usbInverterTitle") : t("portN", index + 1), isUsb ? "" : " · " + (isModule ? t("portModule") : mux ? t("portGroup", "ABC"[slot.group], slot.channel + 1) : t(soft ? "portEmulated" : "portHardware")), cfg.enabled ? " · " + t(kind[1]).split(" (")[0] : ""),
    isUsb ? null : field("portEnabled", base + "enabled", { type: "checkbox", rerender: true, after: () => keepHome(index) }),
    cfg.enabled && pairMismatch(index) ? note(t("pairMismatch", index + 1, pairMismatch(index)), "") : null,
    cfg.enabled ? [
      isUsb ? null : brandPicker(index, kindChanged),
      isUsb ? usbSpeedRow(base, bauds, kind) : el("div", { class: "row" },
        field("equipment", base + "kind", { type: "select", rerender: true, after: kindChanged, groups: KIND_GROUPS.map(([title, ids]) => [t(title), ids.map(id => [id, t(kindOf(id)[1])])]) }),
        field("baudRate", base + "baud", { type: "select", number: true, options: [[0, t("baudKind", cfg.kind === "seplos" && cfg.dialect === "v3" ? 19200 : kind[2])]].concat(bauds.map(b => [b, String(b)])) })),
      cfg.kind === "pylontech" ? el("p", { class: "hint" }, t("pylontechBaudHint")) : null,
      cfg.kind === "pylontech" && st.enabled ? el("div", { class: "actions" }, el("button", { class: "b forget-absent", disabled: !isAdmin(), onclick: e => forgetAbsent(index, e.currentTarget) }, t("forgetAbsentButton")), el("span", { class: "hint" }, t("forgetAbsentHint"))) : null,
      el("div", { class: "row" }, field("deviceName", base + "name", { max: 32, hint: t("deviceNameHintSolar") }),
        cfg.kind === "raw" ? null : field("pollSeconds", base + "poll_s", { type: "number", min: 0, max: 3600, hint: t("pollHint") }),
        cfg.kind === "pylontech" ? field("modulesLabel", base + "modules", { type: "number", min: 0, max: 16, hint: t("modulesHint") }) : null,
        cfg.kind === "pylontech" ? field("cellsLabel", base + "cells_per_cycle", { type: "number", min: 0, max: 8, hint: t("cellsHint") }) : null,
        cfg.kind === "pylontech" ? field("absentAfterLabel", base + "absent_after_min", { type: "number", min: 0, max: 1440, hint: t("absentAfterHint") }) : null,
        cfg.kind === "voltronic" ? field("dialectLabel", base + "dialect", { type: "select", options: [["auto", t("dialectAuto")], ["pi30", t("dialectPi30")], ["pi00", t("dialectPi00")], ["pi17", "PI17 (InfiniSolar 5K, LV6K, WP, TWIN)"], ["pi18", t("dialectPi18")], ["pi34", "PI34 (MPPT)"], ["pi41", "PI41 (LV5048)"], ["revo", t("dialectRevo")]], hint: t("dialectHint") }) : null,
        cfg.kind === "modbus" ? field("dialectLabel", base + "dialect", { type: "select", options: [["auto", t("dialectAuto")], ["smg2", "Easun / ISolar SMG II"], ["srne-hybrid", "SRNE hybrid"], ["srne-mppt", "SRNE MPPT"], ["srne-mppt-table", t("dialectSrneTable")], ["growatt", "Growatt (TL3-X, MAX, MIX, SPH, WIT)"]], hint: t("modbusHint") }) : null,
        cfg.kind === "modbus" && cfg.dialect === "growatt" ? el("p", { class: "hint" }, t("growattHint")) : null,
        cfg.kind === "daly" ? field("dialectLabel", base + "dialect", { type: "select", rerender: true, options: [["auto", "UART / RS485 (A5)"], ["modbus", "Modbus RTU"]] }) : null,
        cfg.kind === "jk" ? field("dialectLabel", base + "dialect", { type: "select", rerender: true, options: [["auto", "RS485 / UART (4E 57)"], ["modbus", "Modbus RTU"]] }) : null,
        cfg.kind === "seplos" ? field("dialectLabel", base + "dialect", { type: "select", rerender: true, options: [["auto", "2.0 (9600)"], ["v3", "V3, Modbus RTU (19200)"]] }) : null,
        cfg.kind === "pace" ? field("dialectLabel", base + "dialect", { type: "select", rerender: true, options: [["auto", "RS485 2.5"], ["modbus", "Modbus RTU"]] }) : null,
        cfg.kind === "seplos" && cfg.dialect !== "v3" ? el("p", { class: "hint" }, t("seplosHint")) : null,
        cfg.kind === "pace" && cfg.dialect !== "modbus" ? el("p", { class: "hint" }, t("paceHint")) : null,
        cfg.dialect === "modbus" && (cfg.kind === "daly" || cfg.kind === "jk" || cfg.kind === "pace") || cfg.kind === "seplos" && cfg.dialect === "v3" ? el("p", { class: "hint" }, t("bmsModbusHint")) : null,
        cfg.kind === "seplos" && cfg.dialect !== "v3" || cfg.kind === "pace" && cfg.dialect !== "modbus" ? field("addressesLabel", base + "addresses", { max: 48, placeholder: cfg.kind === "pace" ? "1" : "", hint: t("packAddressesHint") }) : null,
        cfg.kind === "pylontech" ? field("dialectLabel", base + "dialect", { type: "select", rerender: true, options: [["auto", t("dialectPyConsole")], ["rs485", t("dialectPyRs485")], ["rs485-system", t("dialectPySystem")], ["growatt-bms", t("dialectPyGrowatt")]], hint: t("pyRs485Hint") }) : null,
        cfg.kind === "pylontech" && cfg.dialect === "rs485" ? field("addressesLabel", base + "addresses", { max: 48, placeholder: "2", hint: t("addressesHint") }) : null,
        cfg.kind === "pylontech" && cfg.dialect === "growatt-bms" ? field("addressesLabel", base + "addresses", { max: 48, placeholder: "1", hint: t("addressesHintGrowatt") }) : null,
        cfg.kind === "pylontech" && cfg.dialect === "rs485" ? field("rs485ProfileLabel", base + "rs485_profile", { type: "select", options: [["pylontech", t("rs485Profile_pylontech")], ["dyness", t("rs485Profile_dyness")]], hint: t("rs485ProfileHint") }) : null,
        cfg.kind === "vedirect" ? field("dialectLabel", base + "dialect", { type: "select", options: [["auto", t("dialectAuto")], ["monitor", "BMV / SmartShunt"], ["monitor-hex", "BMV / SmartShunt (HEX)"], ["inverter", "Phoenix inverter"], ["mppt", "SmartSolar MPPT"]], hint: t("vedirectHint") }) : null,
        cfg.kind === "voltronic" && (cfg.dialect === "auto" || cfg.dialect === "pi30") ? field("parallelLabel", base + "parallel", { type: "number", min: 0, max: 10, hint: t("parallelHint") }) : null),
      cfg.kind === "voltronic" && (cfg.dialect === "auto" || cfg.dialect === "pi30") ? [field("pv2Label", base + "pv2", { type: "checkbox" }), el("p", { class: "hint" }, t("pv2Hint"))] : null,
      cfg.kind === "pylontech" && !String(cfg.dialect).startsWith("rs485") && cfg.dialect !== "growatt-bms" && !isUsb ? [field("wake1200Label", base + "wake_1200", { type: "checkbox" }), el("p", { class: "hint" }, t("wake1200Hint"))] : null,
      // what the equipment answers about its model is kept only where something answers: a Pylontech console (pwrsys) and an SMG II (its register map and main block)
      (cfg.kind === "pylontech" && !String(cfg.dialect).startsWith("rs485") && cfg.dialect !== "growatt-bms") || (cfg.kind === "modbus" && (cfg.dialect === "auto" || cfg.dialect === "smg2"))
        ? [field("keepRepliesLabel", base + "keep_replies", { type: "checkbox" }), el("p", { class: "hint" }, t("keepRepliesHint"))] : null,
      batteryPort(cfg) ? chemistryBlock(index) : null,
      batteryPort(cfg) ? [el("div", { class: "row" }, field("makerLabel", base + "maker", { max: 32 }), field("modelLabel", base + "model", { max: 24 })), el("p", { class: "hint" }, t("makerHint"))] : null,
      cfg.kind === "voltronic" || cfg.kind === "modbus" || (cfg.kind === "vedirect" && cfg.dialect !== "monitor" && cfg.dialect !== "monitor-hex") ? [el("div", { class: "row" },
        field("calCurrentLabel", base + "current_factor", { type: "number", min: 0.5, max: 2, step: 0.01 }),
        field("calPowerLabel", base + "power_factor", { type: "number", min: 0.5, max: 2, step: 0.01 })), el("p", { class: "hint" }, t("calHint")),
        el("div", { class: "row" }, field("gridIdleLabel", base + "grid_idle_w", { type: "number", min: 0, max: 1000, hint: t("gridIdleHint") }))] : null,
      isUsb ? null : isModule ? el("p", { class: "hint" }, t("moduleFixedPins"))
        : mux ? [field("invertLabel", base + "invert", { type: "checkbox" }), el("p", { class: "hint" }, t("invertHint"))]
        : [el("div", { class: "row" }, field("rxPin", base + "rx", { type: "select", number: true, options: pinOptions(cfg.rx, false, base + "rx") }),
          field("txPin", base + "tx", { type: "select", number: true, options: pinOptions(cfg.tx, true, base + "tx") }),
          field("dePin", base + "de", { type: "select", number: true, options: pinOptions(cfg.de, true, base + "de"), hint: t("dePinHint") })),
          soft ? el("p", { class: "hint" }, t("softNote")) : null],
      st.enabled ? el("div", { class: "actions" }, psPill(st.state), el("span", { class: "muted", id: "port-live-" + index }, portLiveText(st))) : null,
      st.enabled && st.detail ? el("p", { class: "muted" }, t("portDetail") + ": " + st.detail) : null,
      st.enabled && (st.error || st.state === "error") ? el("p", { class: "err" }, portErrorText(st)) : null,
      st.state === "silent" || st.state === "garbled" || (st.state === "waiting" && !st.usb) ? el("p", { class: "hint" }, t(st.state === "silent" && cfg.kind === "pylontech" ? "hint_silent_pylontech" : st.state === "silent" && cfg.kind === "voltronic" ? "hint_silent_inverter" : st.state === "garbled" && CAUSES.includes(st.cause) ? "hint_cause_" + st.cause : "hint_" + st.state), st.slave_module) : null,
      st.state === "garbled" && st.cause ? el("p", { class: "muted mono" }, t("portLine", st.baud, st.rx, st.tx, st.bytes_rx, st.sample) + " · " + t(st.invert ? "portInverted" : "portNormal")) : null,
      st.enabled ? el("div", { class: "actions" }, el("button", { class: "b", onclick: () => showRaw(index) }, t(S.rawOpen === index ? "hideRaw" : "showRaw")),
        S.rawOpen === index && isAdmin() ? el("button", { class: "b", onclick: () => downloadRaw(index) }, t("downloadRaw")) : null,
        cfg.kind === "ant" ? el("button", { class: "b", disabled: !isAdmin() || (S.bms && S.bms.port === index && S.bms.state === "running"), onclick: () => readBmsSettings(index) }, t("antRead")) : null) : null,
      cfg.kind === "ant" ? bmsSettingsView(index) : null,
      cfg.kind === "pylontech" && st.enabled ? consoleView(index) : null,
      st.enabled && !st.usb && isAdmin() ? probeView(index, soft) : null,
      S.rawOpen === index ? el("pre", { class: "log", id: "port-raw" }, S.raw || t("rawEmpty")) : null] : null);
}

// The capture of the exchanges with the equipment (off by default): the switch and the size are settings; here is what is kept, the download as a text file and the button that forgets it.
function captureCard() {
  const result = el("p", { class: "muted", role: "status" });
  const look = async () => {
    const r = await api("GET", "capture");
    if (!r.ok) { result.textContent = errorText(r.data.error); result.className = "err"; return; }
    result.textContent = r.data.enabled ? t("captureStatus", r.data.stored, r.data.capacity, r.data.dropped) : t("captureOffNow"); result.className = "muted";
  };
  const clear = async () => {
    const r = await api("POST", "capture/clear", {});
    if (!r.ok) { result.textContent = errorText(r.data.error); result.className = "err"; return; }
    await look();
  };
  return card(t("captureTitle"), field("captureEnabled", "capture.enabled", { type: "checkbox" }), field("captureFrames", "capture.frames", { type: "number", min: 8, max: 128 }),
    el("p", { class: "muted" }, t("captureHelp")),
    el("div", { class: "actions" }, el("button", { class: "b", disabled: !isAdmin(), onclick: look }, t("captureRefresh")),
      isAdmin() ? el("a", { class: "b", href: "api/v1/capture/frames", download: "solar_frames.log" }, t("captureDownload")) : null,
      el("button", { class: "b danger", disabled: !isAdmin(), onclick: clear }, t("captureClear"))), result);
}

// A port that reads a battery: the chemistry of its cells, the nominal voltage and the cells in series of the pack, and the limits that mark it as faulty on the Readings page and raise
// the node's alerts for it. Choosing a chemistry puts its usual limits; every number can then be changed.
const batteryPort = cfg => ["pylontech", "ant", "daly", "jbd", "jk", "seplos", "pace"].includes(cfg.kind) || (cfg.kind === "vedirect" && /^monitor/.test(cfg.dialect || ""));
function chemistryBlock(index) {
  const cfg = S.cfg.ports[index], base = "ports." + index + ".";
  const chosen = value => { const c = CHEMISTRIES[value]; if (c) setValue(base + "cell_limits", Object.assign({}, c.limits)); };
  const series = chemistryCells(cfg.chemistry || "lfp", cfg.nominal_v);
  return el("div", {}, el("h3", {}, t("limitsTitle")),
    el("div", { class: "row" },
      field("chemistryLabel", base + "chemistry", { type: "select", rerender: true, after: chosen, options: Object.keys(CHEMISTRIES).map(id => [id, t(CHEMISTRIES[id].text)]) }),
      field("nominalLabel", base + "nominal_v", { type: "select", number: true, rerender: true, options: [0, 12, 24, 48].map(v => [v, v ? v + " V" : t("nominalUnset")]) }),
      field("seriesLabel", base + "cells", { type: "number", min: 0, max: 32, hint: t("seriesHint", series ? series + "S" : "—") })),
    cfg.cell_limits ? el("div", { class: "row" }, Object.keys(LIMIT_DEFAULTS).map(key => field("limit_" + key, base + "cell_limits." + key, { type: "number" }))) : null,
    el("p", { class: "hint" }, t("limitsHint")));
}

// The inverter on the native USB (off by default; the s3-wifi board only): its own section and its own port, number 11, apart from the ten serial ports.
function usbCard() {
  const usb = S.cfg.usb_host;
  if (!usb || (S.status && S.status.network && S.status.network.board === "s3-eth")) return null;
  return card(t("usbTitle"), note(t("usbWarn")), field("usbEnabled", "usb_host.enabled", { type: "checkbox", rerender: true, after: usbToggled }),
    usb.enabled ? el("div", { class: "row" },
      field("usbVid", "usb_host.vid", { max: 4, placeholder: "0665" }), field("usbPid", "usb_host.pid", { max: 4, placeholder: "5161" })) : null,
    usb.enabled ? [field("usbQuietLog", "usb_host.quiet_log", { type: "checkbox" }), el("div", { class: "row" },
      field("usbStormAfter", "usb_host.storm_after_s", { type: "number", min: 5, max: 600 }), field("usbCalm", "usb_host.calm_s", { type: "number", min: 5, max: 600 }),
      field("usbRetryPause", "usb_host.retry_pause_ms", { type: "number", min: 0, max: 10000, step: 100 })), el("p", { class: "hint" }, t("usbTroubleHint"))] : null,
    el("p", { class: "hint" }, t("usbHint")), el("p", { class: "hint" }, t("usbRecover")));
}

// A battery that talks only CAN: its settings (off by default), what is heard of it and the raw frames, to find out what an unknown battery says.
function canCard() {
  const can = S.cfg.can;
  if (!can) return null;
  const pins = (path, selected, none) => ({ type: "select", number: true, options: pinOptions(selected, none, path) });
  const live = S.can, m = live && live.reading, one = m && (m.stack || [])[0];
  const heard = !live ? null : [el("p", {}, t("can_state_" + live.state) + " · " + t("canFrames", live.frames_total)),
    m ? el("p", {}, [isNum(m.voltage_v) ? num(m.voltage_v, 2) + " V" : null, isNum(m.current_a) ? num(m.current_a, 1) + " A" : null, isNum(m.soc_percent) ? m.soc_percent + " %" : null,
      isNum(m.temperature_max_c) ? num(m.temperature_max_c, 1) + " °C" : null, m.manufacturer || null, one && isNum(one.max_charge_a) ? t("sxx_charge_current") + " " + num(one.max_charge_a, 1) + " A" : null,
      one && isNum(one.max_discharge_a) ? t("sxx_discharge_current") + " " + num(one.max_discharge_a, 1) + " A" : null, m.alarm ? t("rd_alarm") : null].filter(Boolean).join(" · ")) : el("p", { class: "muted" }, t("canNoBattery")),
    live.ids.length ? el("pre", { class: "mono" }, live.ids.map(x => [x.id, "[" + x.length + "]", x.data, "x" + x.count, x.period_ms + " ms"].join("  ")).join("\n")) : null];
  // the record of what the node was asked to send on this bus and what was decided (the verdict is the code the node answers with)
  const verdictText = { sent: "canTxSent", off: "canTxOff", listen_only: "canTxListen", not_listed: "canTxNotListed", too_soon: "canTxTooSoon", minute_full: "canTxMinuteFull", bus_error: "canTxBusError" };
  const canAudit = () => !live || !live.tx || !live.tx.audit || !live.tx.audit.length ? null : [el("p", { class: "muted" }, t("canTxAudit")),
    el("pre", { class: "mono" }, live.tx.audit.map(x => [x.id, "[" + x.length + "]", t(verdictText[x.verdict] || "canTxNotListed"), "x" + x.count].join("  ")).join("\n"))];
  return card(t("canTitle"), el("p", { class: "muted" }, t("canIntro")), field("canEnabled", "can.enabled", { type: "checkbox", rerender: true }),
    can.enabled ? [el("div", { class: "row" }, field("txPin", "can.tx", pins("can.tx", can.tx, false)), field("rxPin", "can.rx", pins("can.rx", can.rx, false)), field("canSilentPin", "can.silent", pins("can.silent", can.silent, true))),
      el("div", { class: "row" }, field("deviceName", "can.name", { max: 32 }), field("canBitrate", "can.bitrate", { type: "select", number: true, options: [125000, 250000, 500000, 1000000].map(v => [v, v / 1000 + " kbit/s"]) }),
        field("pollSeconds", "can.poll_s", { type: "number", min: 2, max: 3600 }),
        field("canLed", "can.led", { type: "select", number: true, options: [[0, t("none")]].concat([1, 2, 3, 4, 5, 6, 7, 8, 9, 10].map(n => [n, t("portN", n)])) })), el("p", { class: "hint" }, t("canLedHint")),
      field("canListenOnly", "can.listen_only", { type: "checkbox" }), el("p", { class: "hint" }, t("canListenHint")),
      field("canKeepalive", "can.keepalive", { type: "checkbox" }), el("p", { class: "hint" }, t("canKeepaliveHint")),
      field("canTransmit", "can.transmit", { type: "checkbox" }), note(t("canTransmitHint")),
      field("canTransmitMin", "can.transmit_min_ms", { type: "number", min: 1000, max: 60000 }), el("p", { class: "hint" }, t("canTransmitMinHint")), canAudit(), heard] : null);
}

// The ports of the node are shown in three menus: Serial ports (RS-232), RS-485 and USB. The settings are the same ones, in the same place of the settings file; only the page that shows
// each port changes. A port belongs to RS-485 when it has a DE pin (the direction pin of the transceiver) or an RS-485 protocol of a battery; the mux board has RS-232 ports only.
// A port that is not switched on is offered in both pages. The page a port is shown in is fixed while the person is on the page, so a card does not jump while it is being edited.
const isPortsPage = () => S.page === "ports" || S.page === "rs485" || S.page === "usb" || S.page === "can";
function portIsRs485(index) {
  const p = S.cfg.ports[index];
  if (index === RS485_PORT) return true;   // the board's own RS-485, in either profile
  if (!p || S.cfg.profile === "mux") return false;
  return p.de >= 0 || (p.kind === "pylontech" && (String(p.dialect).startsWith("rs485") || p.dialect === "growatt-bms")) || p.kind === "pace" || ((p.kind === "daly" || p.kind === "jk") && p.dialect === "modbus") || (p.kind === "seplos" && p.dialect === "v3");
}
function portHome(index) {
  S.home = S.home || {};
  if (index === RS485_PORT) return "rs485";   // never offered on the RS-232 page
  if (!(index in S.home)) S.home[index] = !S.cfg.ports[index].enabled ? "free" : portIsRs485(index) ? "rs485" : "rs232";
  return S.home[index];
}
// A port switched on from a page stays on that page until the person leaves it.
function keepHome(index) { if (index === RS485_PORT) return; portHome(index); S.home[index] = S.page === "rs485" ? "rs485" : "rs232"; }
function portCardsFor(home) {
  const count = S.cfg.profile === "mux" ? (home === "rs485" ? 0 : Math.min(10, muxPortCount())) : 10;   // the multiplexer ports are RS-232 only
  const cards = Array.from({ length: count }, (_, i) => i).filter(i => { const h = portHome(i); return h === "free" || h === home; }).map(i => portCard(i));
  if (home === "rs485" && hasModule()) cards.push(portCard(RS485_PORT));
  return cards;
}

// RS-232: the ports that are not RS-485 and the capture of the exchanges. The board profile is on the Configuration page and the battery that talks CAN on the CAN page.
function portsPage() {
  return el("div", {}, note(t("portsWarn")), el("p", { class: "muted" }, t("portsIntro")), el("p", { class: "muted" }, t("portsRs232Intro")), note(t("portsRestart"), "info"), captureCard(),
    el("div", { class: "grid wide" }, portCardsFor("rs232")));
}

// ---- the profile of the RS-485 page and the profile of the CAN page: maker, then model, then protocol, and nothing else ----------------------------------------------------
// Each menu has its own profile for its own port: no profile mixes the two. The RS-485 one is read back from the port (kind, dialect and answers); the CAN one is read back from the
// maker and the model kept in the settings (can.maker, can.model) together with the bitrate.
const MODULE_RS485 = { tx: 9, rx: 10, de: 11 }, MODULE_CAN = { tx: 12, rx: 13, silent: 14 }, MODULE_PORTS = [0, 1, 2];   // the board's SP3485 and TJA1057; the RS-485 port is a hardware UART's
// [maker, model, protocol, kind, dialect, rs485_profile (the answers of a Pylontech-like battery), the address asked by default, the speed on the board's own port 12 (0: not offered there,
// because an emulated line keeps 19200 baud at most)]. Only what the RS-485 page lists (portIsRs485).
const RS485_PROFILES = [
  ["Dyness / Turbo Energy", "B4850 / Lithium Series 2.4 kWh", "Dyness (RS485)", "pylontech", "rs485", "dyness", "2", 9600],
  ["Dyness / Turbo Energy", "B4850 / Lithium Series 2.4 kWh", "Dyness (RS485, Growatt mode)", "pylontech", "growatt-bms", "", "1", 9600],
  ["Pylontech", "US2000 / US3000 / US5000 / Gobel Power RN", "Pylontech RS485", "pylontech", "rs485", "pylontech", "", 9600],
  ["Pylontech", "US5000 / Force (system)", "Pylontech RS485 (system)", "pylontech", "rs485-system", "pylontech", "", 9600],
  ["Seplos", "V3", "Modbus RTU", "seplos", "v3", "", "", 19200],
  ["PACE", "BMS", "PACE RS485", "pace", "auto", "", "", 9600],
  ["PACE", "BMS", "Modbus RTU", "pace", "modbus", "", "", 9600],
  ["JK", "BMS", "Modbus RTU", "jk", "modbus", "", "", 0],
  ["Daly", "BMS", "Modbus RTU", "daly", "modbus", "", "", 9600],
];
// [maker, model, protocol, bitrate]. The node decodes the Pylontech CAN layout and lists every other frame raw. The maker and the model are kept in the settings (the model up to 24 characters).
const CAN_PROFILES = [
  ["Dyness / Turbo Energy", "B4850 / Series 2.4 kWh", "Pylontech CAN layout, 500 kbit/s (DIP 4 off)", 500000],
  ["Dyness / Turbo Energy", "B4850 / Series 2.4 kWh", "Pylontech CAN layout, 250 kbit/s (DIP 4 on)", 250000],
  ["Pylontech", "US2000-5000 / Force", "Pylontech CAN layout, 500 kbit/s", 500000],
];
const uniqueOf = list => list.filter((x, i) => list.indexOf(x) === i);
// Three lists one after the other: the makers, the models of the maker chosen and the protocols of that model. `at` is the row of the table that is chosen (-1: none); `choose(row)` takes another.
function profileCascade(table, at, choose) {
  const row = at >= 0 ? table[at] : null;
  const first = test => table.findIndex(test);
  const list = (labelKey, values, current, pick, enabled) => el("label", { class: "field" }, el("span", {}, t(labelKey)),
    el("select", { disabled: !isAdmin() || !enabled, onchange: e => { if (e.target.value !== "") pick(e.target.value); } },
      el("option", { value: "", selected: current === null }, t("profChoose")), values.map(([value, text]) => el("option", { value: String(value), selected: String(value) === String(current) }, text))));
  return el("div", { class: "row" },
    list("profMaker", uniqueOf(table.map(r => r[0])).map(m => [m, m]), row ? row[0] : null, m => choose(first(r => r[0] === m)), true),
    list("profModel", row ? uniqueOf(table.filter(r => r[0] === row[0]).map(r => r[1])).map(m => [m, m]) : [], row ? row[1] : null, m => choose(first(r => r[0] === row[0] && r[1] === m)), !!row),
    list("profProtocol", row ? table.map((r, i) => [i, r[2]]).filter(([i]) => table[i][0] === row[0] && table[i][1] === row[1]) : [], row ? at : null, i => choose(Number(i)), !!row));
}
function moduleRs485Port() {
  const at = MODULE_PORTS.find(i => { const p = S.cfg.ports[i]; return p && p.tx === MODULE_RS485.tx && p.rx === MODULE_RS485.rx && p.de === MODULE_RS485.de; });
  return at === undefined ? -1 : at;
}
// The places the RS-485 profile can set: port 12 (the board's own RS-485, in either board profile) and, with the Direct profile only, a hardware port that is then given the board's pins.
function rs485ProfilePorts() {
  if (S.cfg.profile === "mux") return hasModule() ? [RS485_PORT] : [];
  return (hasModule() ? [RS485_PORT] : []).concat(MODULE_PORTS);
}
// The port the RS-485 profile sets: the one chosen, else a hardware port that already has the board's pins, else port 12, else the first hardware port that is off.
function rs485ProfilePort() {
  const places = rs485ProfilePorts();
  if (places.includes(S.rs485Port)) return S.rs485Port;
  const at = S.cfg.profile === "mux" ? -1 : moduleRs485Port();
  if (at >= 0) return at;
  if (places.includes(RS485_PORT)) return RS485_PORT;
  const free = MODULE_PORTS.find(i => S.cfg.ports[i] && !S.cfg.ports[i].enabled);
  return free === undefined ? 0 : free;
}
// The rows of the table the port can take: an emulated line keeps 19200 baud at most, so port 12 has only the protocols that fit.
const rs485RowsFor = port => RS485_PROFILES.filter(r => port !== RS485_PORT || r[7] > 0);
function applyRs485Profile(r) {
  const port = rs485ProfilePort(), base = "ports." + port + ".", cfg = S.cfg.ports[port];
  setValue(base + "kind", r[3]); setValue(base + "dialect", r[4]); setValue(base + "baud", port === RS485_PORT ? r[7] : 0);
  if (r[4] === "rs485") setValue(base + "rs485_profile", r[5]);
  if (r[5] === "dyness" || r[4] === "growatt-bms") nameDyness(base, cfg);
  if (r[6] && !cfg.addresses) setValue(base + "addresses", r[6]);
  if (port !== RS485_PORT) { setValue(base + "tx", MODULE_RS485.tx); setValue(base + "rx", MODULE_RS485.rx); setValue(base + "de", MODULE_RS485.de); }
  render();
}
function rs485ProfileCard() {
  const port = rs485ProfilePort(), cfg = S.cfg.ports[port], rows = rs485RowsFor(port);
  const at = rows.findIndex(r => r[3] === cfg.kind && r[4] === (cfg.dialect || "auto") && (r[4] !== "rs485" || r[5] === (cfg.rs485_profile || "pylontech")));
  return card(t("rs485ProfileTitle"), el("p", { class: "muted" }, t("rs485ProfileIntro")),
    el("label", { class: "field" }, el("span", {}, t("profPort")), el("select", { disabled: !isAdmin(), onchange: e => { S.rs485Port = Number(e.target.value); render(); } },
      rs485ProfilePorts().map(i => el("option", { value: String(i), selected: i === port }, t("portN", i + 1) + (i === RS485_PORT ? " · " + t("portModule") : ""))))),
    profileCascade(rows, at, i => applyRs485Profile(rows[i])), el("p", { class: "hint" }, t("rs485ProfileHint")));
}
// The CAN profile is read back from what the node keeps: the maker, the model and the bitrate.
function canProfileCard() {
  const can = S.cfg.can;
  if (!can) return null;
  const at = CAN_PROFILES.findIndex(r => r[0] === can.maker && r[1] === can.model && r[3] === can.bitrate);
  return card(t("canProfileTitle"), el("p", { class: "muted" }, t("canProfileIntro")),
    profileCascade(CAN_PROFILES, at, i => { const r = CAN_PROFILES[i]; setValue("can.maker", r[0]); setValue("can.model", r[1]); setValue("can.bitrate", r[3]); setValue("can.tx", MODULE_CAN.tx); setValue("can.rx", MODULE_CAN.rx); setValue("can.silent", MODULE_CAN.silent); render(); }),
    el("p", { class: "hint" }, t("canProfileHint")));
}

// RS-485: the board's own port 12, the hardware ports with a DE pin or an RS-485 protocol (Direct profile), and the profile that sets one of them. The Ethernet board has no port 12.
function rs485Page() {
  const mux = S.cfg.profile === "mux", module = hasModule();
  return el("div", {}, note(t("portsWarn")), el("p", { class: "muted" }, t("rs485Intro")), el("p", { class: "hint" }, t("rs485ModuleHint")), note(t("portsRestart"), "info"),
    mux ? note(t(module ? "rs485MuxNote" : "rs485EthNote"), "info") : null,
    rs485ProfilePorts().length ? rs485ProfileCard() : null,
    mux && !module ? el("div", { class: "actions" }, el("button", { class: "b", onclick: () => go("setup") }, t("navSetup"))) : el("div", { class: "grid wide" }, portCardsFor("rs485")));
}

// CAN: the battery that talks only CAN (its settings, what is heard of it and the raw frames). It is its own menu and works with either board profile (it uses no serial port).
function canPage() {
  return el("div", {}, note(t("portsWarn")), el("p", { class: "hint" }, t("canModuleHint")), note(t("portsRestart"), "info"), canProfileCard(), canCard() || el("p", { class: "muted" }, t("canUnavailable")));
}

// USB: the inverter on the native USB socket (its settings and its port 11).
function usbPage() {
  return el("div", {}, note(t("portsRestart"), "info"), usbCard() || note(t("usbUnavailable"), "info"), usbOn() ? el("div", { class: "grid wide" }, portCard(USB_PORT)) : null);
}

// ---- the readings page --------------------------------------------------------------------------------------------------------------
// The readings come one port at a time (readings?port=N) and only when that port has a new one: the node never builds or sends them all at once. No inline style in the
// markup (the panel's content-security policy): the sizes of the bars are set from here. The look is in readings.css.

const num = (value, digits) => (Number.isFinite(value) ? value.toFixed(digits) : "—");
const watts = w => (!Number.isFinite(w) ? "—" : Math.abs(w) >= 10000 ? (w / 1000).toFixed(1) + " kW" : Math.round(w) + " W");
const isNum = v => Number.isFinite(v);

// What marks a battery as faulty: the node's own settings (these are their defaults). A cell is coloured by [low alarm, low warning, high warning, high alarm] in volts: the settings for
// lithium iron phosphate (every Pylontech); a battery whose cells go above 3.8 V is another lithium chemistry and has fixed limits.
const LIMIT_DEFAULTS = { low_alarm_mv: 2800, low_warn_mv: 3000, high_warn_mv: 3550, high_alarm_mv: 3650, delta_warn_mv: 50, delta_bad_mv: 100, temp_low_c: 0, temp_high_c: 50 };
// The chemistries a battery port can be set to, with the limits and the cells in series the node starts them with (core/solar_config.hpp, kChemistries: the same numbers).
const CHEMISTRIES = {
  lfp: { text: "chem_lfp", limits: LIMIT_DEFAULTS, cells: { 12: 4, 24: 8, 48: 16 } },
  lto: { text: "chem_lto", limits: { low_alarm_mv: 1800, low_warn_mv: 2000, high_warn_mv: 2700, high_alarm_mv: 2800, delta_warn_mv: 50, delta_bad_mv: 100, temp_low_c: -30, temp_high_c: 55 }, cells: { 12: 5, 24: 10, 48: 21 } },
  "li-ion": { text: "chem_liion", limits: { low_alarm_mv: 3000, low_warn_mv: 3300, high_warn_mv: 4150, high_alarm_mv: 4200, delta_warn_mv: 50, delta_bad_mv: 100, temp_low_c: 0, temp_high_c: 45 }, cells: { 12: 3, 24: 7, 48: 14 } },
};
const chemistryCells = (chemistry, nominal) => ((CHEMISTRIES[chemistry] || CHEMISTRIES.lfp).cells[nominal] || 0);
// The limits of one port: its own, then the node-wide ones, then the defaults. `getter(key)` reads one of them.
const lim = key => { const own = S.cfg && S.cfg.cell_limits; return own && isNum(own[key]) ? own[key] : LIMIT_DEFAULTS[key]; };
const portSetting = portNo => (S.cfg && S.cfg.ports ? S.cfg.ports[portNo - 1] : undefined);
const limGetter = portNo => { const p = portSetting(portNo), own = p && p.cell_limits; return key => (own && isNum(own[key]) ? own[key] : lim(key)); };
// The cell limits of a battery in volts [low alarm, low warning, high warning, high alarm], with the getter of the others and the cells in series of the pack (0: not said). The chemistry is the one of the port:
// cells high for it are an alarm, never a reason to assume another chemistry.
function cellLimits(portNo) {
  const p = portSetting(portNo), get = limGetter(portNo), chemistry = (p && p.chemistry) || "lfp";
  const limits = [get("low_alarm_mv"), get("low_warn_mv"), get("high_warn_mv"), get("high_alarm_mv")].map(mv => mv / 1000);
  limits.get = get;
  limits.cells = p ? (p.cells || chemistryCells(chemistry, p.nominal_v)) : 0;
  return limits;
}
const deltaLevel = (delta, get = lim) => (delta >= get("delta_bad_mv") ? 2 : delta >= get("delta_warn_mv") ? 1 : 0);
const tempOut = (c, get = lim) => c <= get("temp_low_c") || c >= get("temp_high_c");
const cellLevel = (v, limits) => (v < limits[0] || v > limits[3] ? 2 : v < limits[1] || v > limits[2] ? 1 : 0);
// The voltage of a whole pack against its cells in series and the cell limits: the same levels as a cell.
const packLevel = (volts, limits) => (limits.cells > 0 && isNum(volts) && volts > 0 ? cellLevel(volts / limits.cells, limits) : 0);

// The three levels of what a battery says of itself: 1 a notice (High, Low and the like: not an alarm), 2 a protection or an alarm (OV, UV, OC, temperature, and any word that
// is not known: it is shown as it is), 3 a fault of the battery's own electronics (SysError, cells it does not read). The words are the battery's.
const flagLevel = f => (f.word === "SysError" ? 3 : /^(High|Low|COCAlm|DOCAlm)$/.test(f.word) && f.column !== "system" ? 1 : 2);
const unreadCells = x => x.cells_unread || [];
const leftOut = x => x.left_out || [];
const readCells = x => (x.cells_v || []).filter((v, i) => !unreadCells(x).includes(i));
const bmsFault = x => unreadCells(x).length > 0 || (x.flags || []).some(f => flagLevel(f) === 3) || x.state === "SysError";
const flagText = f => (f.cell === undefined ? "" : t("rv_cell", f.cell + 1) + " · ") + t("rv_col_" + f.column) + " · " + f.word;
const makerText = m => (m.manufacturer ? m.manufacturer + (m.manufacturer_source === "deduced" ? " (" + t("rv_deduced") + ")" : "") : "");

// What is wrong with one battery of a stack: level 0 (nothing), 1 (look at it) or 2 (alarm or fault), and the words for it.
function moduleHealth(x, limits) {
  const problems = [];
  const add = (level, key, arg) => problems.push([level, key, arg]);
  if (unreadCells(x).length) add(2, "rv_unread", unreadCells(x).map(i => i + 1).join(", "));
  (x.flags || []).forEach(f => add(flagLevel(f) === 1 ? 1 : 2, "rv_lvl" + flagLevel(f), flagText(f)));
  if (leftOut(x).length) add(1, "rv_leftOut", leftOut(x).join(", "));
  const cells = readCells(x);
  if (cells.length) {
    const low = Math.min(...cells), high = Math.max(...cells), delta = Math.round((high - low) * 1000);
    if (low < limits[1]) add(cellLevel(low, limits), "rv_cellLow");
    if (high > limits[2]) add(cellLevel(high, limits), "rv_cellHigh");
    if (deltaLevel(delta, limits.get)) add(deltaLevel(delta, limits.get), "rv_deltaHigh");
  }
  if (packLevel(x.voltage_v, limits)) add(packLevel(x.voltage_v, limits), "rv_packOut", num(x.voltage_v, 2) + " V / " + limits.cells + "S");
  const temps = (x.temperatures_c || []).concat(isNum(x.temperature_c) ? [x.temperature_c] : []);
  if (temps.some(c => tempOut(c, limits.get))) add(2, "rv_tempOut");
  if (x.soh_abnormal && x.soh_abnormal.length) add(1, "rv_soh");
  if (!x.flags && x.state && !/^(idle|charge|dischg|normal|full|balance)$/i.test(x.state)) add(2, "rv_stateBad");
  return { level: problems.reduce((a, p) => Math.max(a, p[0]), 0), problems };
}

// A blink that stays in step when the page is drawn again, so a new reading does not restart it.
function blink(node) { node.classList.add("rv-alarm"); node.style.animationDelay = "-" + (Date.now() % 1600) + "ms"; return node; }
const levelClass = level => ["ok", "warn", "bad"][level];
const chip = (label, value, level) => el("div", { class: "rv-chip " + (level === undefined ? "" : levelClass(level)) }, el("span", {}, label), el("strong", {}, value));

function meter(percent, kind) {
  const fill = el("i", { class: kind || "" });
  fill.style.width = Math.max(0, Math.min(100, percent || 0)) + "%";
  return el("div", { class: "rv-meter" }, fill);
}
const socKind = soc => (soc <= 10 ? "bad" : soc <= 25 ? "warn" : "ok");

function ring(percent) {
  const known = isNum(percent) && percent >= 0;
  const node = el("div", { class: "rv-ring " + (known ? socKind(percent) : "") }, el("div", {}, el("strong", {}, known ? Math.round(percent) + " %" : "—"), el("small", {}, "SOC")));
  node.style.setProperty("--p", String(known ? Math.min(100, percent) : 0));
  return node;
}

// The cells of a battery in rows as even as they can be: 15 are three rows of five, 16 four of four.
const cellColumns = count => (count % 5 === 0 ? 5 : count % 4 === 0 ? 4 : count < 5 ? count : 5);

function cellBars(x, limits) {
  const cells = x.cells_v || [];
  if (!cells.length) return el("p", { class: "muted" }, t("rv_noCells"));
  // soh_abnormal and cells_unread count from 0, like cells_v: the console's own `bat` and `soh` tables number the cells from 0. A person counts from 1.
  const read = readCells(x), low = Math.min(...read), high = Math.max(...read), abnormal = x.soh_abnormal || [];
  const box = el("div", { class: "rv-cells" }, cells.map((v, i) => {
    const unread = unreadCells(x).includes(i), poor = abnormal.includes(i);
    const level = unread ? 2 : cellLevel(v, limits);
    const bar = el("i");
    bar.style.width = Math.max(6, Math.min(100, (v - limits[0]) / (limits[3] - limits[0]) * 100)) + "%";
    // (the marks of the highest and the lowest cell have names of their own: a bare "top" is the header of the page in style.css)
    const mark = !unread && high - low >= 0.01 ? (v === high ? " rv-max" : v === low ? " rv-min" : "") : "";
    const words = (unread ? " · " + t("rv_notRead") : "") + (poor ? " · " + t("rv_sohBad") : "");
    const cell = el("div", { class: "rv-cell " + levelClass(level) + mark + (poor ? " soh" : "") + (unread ? " unread" : ""), title: t("rv_cell", i + 1) + ": " + v.toFixed(3) + " V" + words },
      el("small", {}, String(i + 1)), el("b", {}, unread ? "✕ 0 V" : v.toFixed(3)), el("span", { class: "rv-tube" }, bar));
    // a cell of poor health blinks in red, bar and all; a cell that is not read is red and still (a fault is told without a fuss)
    return poor || (level === 2 && !unread) ? blink(cell) : cell;
  }));
  box.style.setProperty("--cols", String(cellColumns(cells.length)));
  return box;
}

// A battery of a console stack that is there and has told nothing about itself: its `info` and `stat` were asked with the first reading and got no answer.
const noSheet = x => !!x.present && !!(x.cells_v && x.cells_v.length) && x.model === undefined && x.full_capacity_ah === undefined && x.cycles === undefined && x.counters === undefined && x.soft_version === undefined;

function moduleCard(x, limits, key, console_) {
  if (!x.present) return el("div", { class: "rv-module absent" }, el("header", {}, el("h3", {}, t("rd_module") + " " + x.n), el("span", { class: "pill" + (x.absent ? " warn" : "") }, t(x.absent ? "rv_silent" : "rv_absent"))));
  const health = moduleHealth(x, limits), cells = x.cells_v || [];
  const read = readCells(x);
  const delta = read.length ? Math.round((Math.max(...read) - Math.min(...read)) * 1000) : null;
  const current = x.current_a, fault = bmsFault(x);
  const flow = current > 0.5 ? "rv_charging" : current < -0.5 ? "rv_discharging" : "rv_idle";
  const details = [x.health_percent === undefined ? null : [t("rv_health"), x.health_percent + " %"], x.cycles === undefined ? null : [t("rd_cycles"), x.cycles],
    x.capacity_ah === undefined ? null : [t("rd_capacity"), num(x.capacity_ah, 1) + " / " + num(x.full_capacity_ah, 1) + " Ah"],
    x.temperatures_c ? [t("rd_temp"), x.temperatures_c.map(c => num(c, 1)).join(" · ") + " °C"] : null, x.state ? [t("rd_state"), x.state] : null,
    x.model ? [t("rv_model"), x.model] : null, x.manufacturer ? [t("rv_maker"), makerText(x)] : null, x.serial ? [t("rv_serial"), x.serial] : null, x.chip ? [t("rv_chip"), t("rv_chip_" + x.chip)] : null, x.board ? [t("rv_board"), x.board] : null,
    x.specification ? [t("rv_spec"), x.specification] : null, x.soft_version ? [t("firmware"), x.soft_version] : null, x.main_soft_version ? [t("rv_mainSoft"), x.main_soft_version] : null,
    x.boot_version ? [t("rv_boot"), x.boot_version] : null, x.comm_version ? [t("rv_comm"), x.comm_version] : null, x.board_version ? [t("rv_boardVersion"), x.board_version] : null,
    x.release_date ? [t("rv_released"), x.release_date] : null,
    isNum(x.cell_count) ? [t("rv_cellCount"), x.cell_count] : null,
    isNum(x.max_charge_a) || isNum(x.max_discharge_a) ? [t("rv_maxCurrent"), (isNum(x.max_charge_a) ? x.max_charge_a : "–") + " / " + (isNum(x.max_discharge_a) ? x.max_discharge_a : "–") + " A"] : null,
    isNum(x.console_baud) ? [t("rv_baud"), x.console_baud] : null,
    x.soh_counts && x.soh_counts.length ? [t("rv_sohCounts"), x.soh_counts.map((n, i) => (i + 1) + ":" + n).join(" · ")] : null,
    x.cells_balancing && x.cells_balancing.length ? [t("rv_balancingCells"), x.cells_balancing.map(i => i + 1).join(", ")] : null,
    x.soh_abnormal && x.soh_abnormal.length ? [t("rv_soh"), x.soh_abnormal.map(i => i + 1).join(", ")] : null,
    x.last_event ? [t("rv_event"), [x.last_event.time, x.last_event.voltage_state, x.last_event.current_state, x.last_event.temperature_state, x.last_event.power_events, x.last_event.battery_events].filter(Boolean).join(" · ")] : null].filter(Boolean);
  const box = el("div", { class: "rv-module " + levelClass(health.level) + (fault ? " fault" : "") },
    el("header", {}, el("h3", {}, t("rd_module") + " " + x.n), el("span", { class: "pill " + levelClass(health.level) }, fault ? t("rv_lvl3") : health.level ? t(health.level === 2 ? "rd_alarm" : "rv_check") : t(flow))),
    el("div", { class: "rv-soc" }, meter(x.soc_percent, socKind(x.soc_percent)), el("strong", {}, x.soc_percent === undefined ? "—" : x.soc_percent + " %")),
    el("div", { class: "rv-chips" }, chip("V", num(x.voltage_v, 2)), chip("A", num(current, 2)), chip("°C", num(x.temperature_c, 1), isNum(x.temperature_c) && tempOut(x.temperature_c, limits.get) ? 2 : undefined),
      delta === null ? null : chip("Δ mV", String(delta), deltaLevel(delta, limits.get))),
    cellBars(x, limits),
    console_ && noSheet(x) ? el("p", { class: "muted rv-nosheet" }, t("rv_noSheet")) : null,
    health.problems.length ? el("ul", { class: "rv-problems" }, health.problems.map(p => el("li", { class: levelClass(p[0]) }, p[2] === undefined ? t(p[1]) : p[1] === "rv_unread" ? t(p[1], p[2]) : t(p[1]) + ": " + p[2]))) : null,
    details.length ? el("details", { open: !!S.open[key], ontoggle: e => { S.open[key] = e.target.open; } }, el("summary", {}, t("rv_details")), kv(details)) : null);
  return health.level === 2 && !fault ? blink(box) : box;
}

const stale = port => port.state !== "reporting";
const staleNote = port => (stale(port) ? el("span", { class: "pill warn" }, t("rv_stale")) : null);
const stackAlarm = (m, portNo) => !!m.alarm || !!m.protecting || (m.stack || []).some(x => x.present && moduleHealth(x, cellLimits(portNo)).level === 2);

// The full capacity of a stack is an estimate when a battery that is there has not told its own: it is counted as the others.
const aboutFull = m => ((m.stack || []).some(x => x.present && x.full_capacity_ah === undefined) ? "≈ " : "");

// What the first battery of a stack says of the whole stack (pwrsys) and what an inverter counts itself: shown only when said.
function stackChips(m) {
  const s = m.bms_system;
  if (!s) return null;
  const said = (label, value, unit, digits) => (isNum(value) ? chip(t(label), num(value, digits) + " " + unit) : null);
  const chips = [said("rd_stackSoc", s.soc_percent, "%", 0), said("rd_stackHealth", s.health_percent, "%", 0), said("rd_stackLeft", s.remaining_ah, "Ah", 1), said("rd_stackFull", s.full_capacity_ah, "Ah", 1),
    isNum(s.modules_sleep) ? chip(t("rd_stackAsleep"), String(s.modules_sleep)) : null, said("rd_chargeVolts", s.charge_voltage_v, "V", 1), said("rd_chargeAmps", s.charge_current_a, "A", 1),
    said("rd_dischargeVolts", s.discharge_voltage_v, "V", 1), said("rd_dischargeAmps", s.discharge_current_a, "A", 1)].filter(Boolean);
  return chips.length ? el("div", { class: "rv-chips" }, chips) : null;
}

function counterChips(m) {
  const e = m.energy || {};
  const counted = [["rd_pvToday", e.pv_today_wh], ["rd_pvMonth", e.pv_month_wh], ["rd_pvYear", e.pv_year_wh], ["rd_pvTotal", m.pv_energy_total_wh], ["rd_loadToday", e.load_today_wh], ["rd_loadMonth", e.load_month_wh],
    ["rd_loadYear", e.load_year_wh], ["rd_loadTotal", e.load_total_wh]].filter(([, wh]) => isNum(wh)).map(([label, wh]) => chip(t(label), num(wh / 1000, 1) + " kWh"));
  return counted.length ? el("div", { class: "rv-chips" }, counted) : null;
}

function batterySection(port, m) {
  const limits = cellLimits(port.port), alarm = stackAlarm(m, port.port), fault = (m.stack || []).some(x => x.present && bmsFault(x));
  const head = el("header", { class: "rv-head" },
    el("div", {}, el("h2", {}, m.device), el("p", { class: "muted" }, t("portN", port.port) + " · " + t("rd_battery_stack") + (m.model ? " · " + m.model : "") + (m.manufacturer ? " · " + makerText(m) : "") + " · " + t("rv_batteries", m.modules))),
    el("div", { class: "rv-pills" }, staleNote(port), psPill(port.state), m.protecting ? el("span", { class: "pill bad" }, t("rv_protect")) : null,
      m.modules ? el("span", { class: "pill " + (alarm ? "bad" : "ok") }, fault ? t("rv_lvl3") : alarm ? t("rd_alarm") : t("rv_allOk")) : null));
  if (!m.modules) return el("section", { class: "rv-section" }, head, note(t("rd_no_modules")));
  // the batteries the port's limit leaves out are said, not left looking broken
  const setting = S.cfg.ports[port.port - 1], limit = (setting && setting.modules) || 16;
  const beyond = (m.stack || []).some(x => x.present && x.n > limit) ? note(t("rv_beyondLimit", limit)) : null;
  const delta = Math.round((m.cell_max_v - m.cell_min_v) * 1000);
  const section = el("section", { class: "rv-section" + (stale(port) ? " old" : "") }, head, beyond,
    el("div", { class: "rv-summary" }, ring(m.soc_percent),
      el("div", { class: "rv-chips" }, chip(t("rd_voltage"), num(m.voltage_v, 2) + " V · " + num(m.current_a, 1) + " A"), chip(t("rv_power"), watts(isNum(m.power_w) ? m.power_w : isNum(m.voltage_v) && isNum(m.current_a) ? m.voltage_v * m.current_a : undefined)),
        chip(t("rv_cellRange"), num(m.cell_min_v, 3) + " – " + num(m.cell_max_v, 3) + " V"), chip("Δ mV", String(delta), deltaLevel(delta, limits.get)),
        chip(t("rd_temp"), num(m.temperature_min_c, 1) + " – " + num(m.temperature_max_c, 1) + " °C"),
        m.capacity_ah === undefined || m.full_capacity_ah === undefined ? null : chip(t("rd_capacity"), aboutFull(m) + num(m.capacity_ah, 1) + " / " + num(m.full_capacity_ah, 1) + " Ah" + (m.energy_kwh === undefined ? "" : " · " + num(m.energy_kwh, 2) + " kWh")),
        m.balancing ? chip(t("rv_balancing"), String(m.balancing)) : null,
        isNum(m.charge_mos) ? chip(t("bmsMos"), m.charge_mos + " / " + (isNum(m.discharge_mos) ? m.discharge_mos : "–")) : null,
        m.modules_absent ? chip(t("rv_modulesSilent"), String(m.modules_absent), 2) : null)),
    stackChips(m),
    el("div", { class: "rv-modules" }, (m.stack || []).map(x => moduleCard(x, limits, port.port + ":" + x.n, port.kind === "pylontech"))));
  return section;
}

// Everything else the inverter told: its identity, its settings and factory values, its options, the units of a parallel system and the battery as it hears it. Only what was said.
function inverterDetails(key, m) {
  const choice = (name, v) => (["battery_type", "input_range", "output_priority", "charger_priority"].includes(name) ? t("rt_" + name + "_" + v) : v + " " + (name.endsWith("_va") ? "VA" : name.endsWith("_w") ? "W" : name.endsWith("_hz") ? "Hz" : name.endsWith("_a") ? "A" : "V"));
  const ratings = r => Object.keys(r || {}).map(name => [t("rt_" + name), choice(name, r[name])]);
  const said = (label, v, unit) => (isNum(v) ? [t(label), v + " " + unit] : null);
  const list = (label, items, unit) => (items && items.length ? [t(label), items.join(", ") + unit] : null);
  const bms = m.bms, yes = v => (v === undefined ? null : t(v ? "sxx_yes" : "sxx_no"));
  const identity = [m.model_name ? [t("rv_model"), m.model_name] : null, m.serial ? [t("rv_serial"), m.serial] : null, m.firmware ? [t("firmware"), m.firmware] : null, said("solarBus", m.bus_v, "V"),
    isNum(m.total_out_w) ? [t("rv_systemTotal"), watts(m.total_out_w) + " · " + m.total_out_va + " VA · " + m.total_load_percent + " % · " + m.total_charging_a + " A"] : null,
    ...(m.units || []).map(u => [t("rv_unitN") + " " + (u.unit + 1), [u.serial, t("sm_" + u.mode), watts(u.out_w), u.load_percent + " %", num(u.battery_v, 1) + " V", u.fault_code && u.fault_code !== "00" ? "!" + u.fault_code : ""].filter(Boolean).join(" · ")])];
  const options = [m.options_on && m.options_on.length ? [t("rv_optionsOn"), m.options_on.map(o => t("sxx_opt_" + o)).join(", ")] : null,
    m.options_off && m.options_off.length ? [t("rv_optionsOff"), m.options_off.map(o => t("sxx_opt_" + o)).join(", ")] : null,
    list("sxx_currents", m.charge_current_options_a, " A"), list("sxx_ac_currents", m.ac_charge_current_options_a, " A")];
  const heard = !bms ? [] : !bms.connected ? [[t("sxx_bms_title"), t("sxx_bms_none")]] : [said("rd_stackSoc", bms.soc_percent, "%"),
    ...["force_charge", "stop_charge", "stop_discharge"].map(k => (yes(bms[k]) ? [t("sxx_" + k), yes(bms[k])] : null)),
    said("sxx_charge_voltage", bms.bulk_v, "V"), said("rt_battery_float_v", bms.float_v, "V"), said("sxx_discharge_voltage", bms.cutoff_v, "V"), said("sxx_charge_current", bms.max_charge_a, "A"), said("sxx_discharge_current", bms.max_discharge_a, "A")];
  const groups = [[null, [...identity, ...ratings(m.ratings), ...options]], ["sxx_defaults", ratings(m.defaults)], ["sxx_bms_title", heard]]
    .map(([title, rows]) => [title, rows.filter(Boolean)]).filter(([, rows]) => rows.length);
  if (!groups.length) return null;
  return el("details", { open: !!S.open[key], ontoggle: e => { S.open[key] = e.target.open; } }, el("summary", {}, t("rv_unitData")),
    groups.map(([title, rows]) => el("div", {}, title ? el("h3", {}, t(title)) : null, kv(rows))));
}

// Where the house is fed from, worked out from what the inverter says (docs/CONTRACTS.md of ARMOR-COMMON, "Where the house is fed from"): shown only, nothing is ordered.
const noAcSide = m => !m.grid_v && !m.grid_hz && !m.out_v && !m.out_hz;
function supplyOf(m, old) {
  if (old || !m.mode || m.mode === "unknown" || m.mode === "fault") return "unknown";
  if (["standby", "power_on", "shutdown"].includes(m.mode) || m.load_on === false) return "off";
  if (noAcSide(m)) return "unknown";
  if (m.mode === "line") return "grid";
  if (m.mode !== "battery" && m.mode !== "power_saving") return "unknown";
  if (isNum(m.out_v) && m.out_v < 50) return "off";
  if (!(m.pv_w > 20)) return "battery";
  return m.battery_a < -1 ? "solar_battery" : "solar";
}

// Which way the power flows at the grid, as the node tells it (grid_direction, sent only with grid_w): nothing when the inverter does not report its grid power.
const GRID_DIRECTIONS = ["import", "export", "idle"];
function gridFlow(m) {
  if (!GRID_DIRECTIONS.includes(m.grid_direction)) return null;
  return t("gd_" + m.grid_direction) + (isNum(m.grid_w) && m.grid_direction !== "idle" ? " " + watts(Math.abs(m.grid_w)) : "");
}

function inverterSection(port, m) {
  const fault = m.mode === "fault";
  const supply = supplyOf(m, stale(port)), priority = (m.ratings || {}).output_priority, today = (m.energy || {}).pv_today_wh;
  const two = isNum(m.pv2_v), three = isNum(m.pv3_v), noAc = noAcSide(m);
  const input = (v, a) => num(v, 1) + " V · " + num(a, 1) + " A";
  const tile = (icon, label, value, detail, percent) => el("div", { class: "rv-tile" }, el("span", { class: "rv-icon", "aria-hidden": "true" }, icon), el("span", {}, label), el("strong", {}, value), el("small", {}, detail), percent === undefined ? null : meter(percent, percent >= 90 ? "bad" : percent >= 70 ? "warn" : "ok"));
  const warnings = (m.warnings || []).map(w => w.replace(/_/g, " "));
  const section = el("section", { class: "rv-section" + (stale(port) ? " old" : "") },
    el("header", { class: "rv-head" }, el("div", {}, el("h2", {}, m.device), el("p", { class: "muted" }, t("portN", port.port) + " · " + t("rd_inverter") + (port.detail ? " · " + port.detail.toUpperCase() : "") + (m.manufacturer ? " · " + makerText(m) : ""))),
      el("div", { class: "rv-pills" }, staleNote(port), psPill(port.state), el("span", { class: "pill " + (fault ? "bad" : m.mode === "battery" ? "warn" : "ok") }, t("sm_" + m.mode)))),
    el("div", { class: "rv-tiles" },
      tile("☀", t("rd_pv"), watts(m.pv_w), [two ? null : input(m.pv_v, m.pv_a), isNum(today) ? t("rd_pvToday") + " " + num(today / 1000, 1) + " kWh" : null].filter(Boolean).join(" · ")),
      two ? tile("☀", t("rd_pv") + " 1", watts(Math.max(0, m.pv_w - m.pv2_w - (isNum(m.pv3_w) ? m.pv3_w : 0))), input(m.pv_v, m.pv_a)) : null,
      two ? tile("☀", t("rd_pv") + " 2", watts(m.pv2_w), input(m.pv2_v, m.pv2_a)) : null,
      three ? tile("☀", t("rd_pv") + " 3", watts(m.pv3_w), input(m.pv3_v, m.pv3_a)) : null,
      tile("⚡", t("rd_grid"), noAc ? "--" : num(m.grid_v, 0) + " V", [noAc ? null : num(m.grid_hz, 1) + " Hz", gridFlow(m)].filter(Boolean).join(" · ")),
      tile("⌂", t("rd_load"), watts(m.out_w), noAc ? "--" : Math.round(m.out_va) + " VA · " + num(m.out_v, 0) + " V · " + num(m.out_hz, 1) + " Hz · " + Math.round(m.load_percent) + " %", m.load_percent),
      tile("⇄", t("rd_supply"), supply === "unknown" ? "--" : t("sup_" + supply), t("rt_output_priority") + ": " + (priority ? t("rt_output_priority_" + priority) : "--")),
      tile("▮", t("rd_battery"), Math.round(m.battery_percent) + " %", num(m.battery_v, 2) + " V · " + num(m.battery_a, 1) + " A"),
      tile("°", t("rd_temp"), Math.round(m.heatsink_c) + " °C", "")),
    counterChips(m),
    m.warnings_known === false ? el("p", { class: "muted" }, t("rd_warnings") + ": —") : warnings.length
      ? el("ul", { class: "rv-problems" }, warnings.map(w => el("li", { class: fault ? "bad" : "warn" }, w))) : el("p", { class: "muted" }, t("rd_warnings") + ": " + t("rd_none")),
    inverterDetails(port.port + ":" + m.device, m));
  return fault ? blink(section) : section;
}

// The whole of what answers now: a port that went silent does not stay in the totals. A total of charge is only given when every stack gives its own.
function bankSummary(list) {
  const banks = list.filter(r => r.m.kind === "battery" && r.m.modules > 0 && !stale(r.port)).map(r => r.m);
  const inverters = list.filter(r => r.m.kind === "inverter" && !stale(r.port)).map(r => r.m);
  if (!banks.length && !inverters.length) return null;
  const sum = (items, f) => items.reduce((a, m) => a + (f(m) || 0), 0);
  const modules = sum(banks, m => m.modules);
  // a stack that says it holds more than its full capacity is not counted: the total would be wrong (the state of charge then comes from the stacks' own)
  const known = banks.length > 0 && banks.every(m => isNum(m.capacity_ah) && m.full_capacity_ah > 0 && m.capacity_ah <= m.full_capacity_ah * 1.05);
  const withSoc = banks.filter(m => isNum(m.soc_percent));
  const soc = known ? sum(banks, m => m.capacity_ah) * 100 / sum(banks, m => m.full_capacity_ah) : withSoc.length ? sum(withSoc, m => m.soc_percent * m.modules) / sum(withSoc, m => m.modules) : undefined;
  const power = sum(banks, m => (isNum(m.power_w) ? m.power_w : m.voltage_v * m.current_a));
  // a battery that does not give its cells or temperatures does not spoil the figures of the others
  const ends = (key, pick) => { const known = banks.map(m => m[key]).filter(isNum); return known.length ? pick(...known) : undefined; };
  const low = ends("cell_min_v", Math.min), high = ends("cell_max_v", Math.max);
  // the spread that matters is the one inside a battery: two banks at different voltages are not a fault
  // only the cells that were read, each battery judged by the limits of its own port
  const spreads = list.filter(r => r.m.kind === "battery").flatMap(r => (r.m.stack || []).filter(x => x.present && readCells(x).length)
    .map(x => ({ mv: Math.round((Math.max(...readCells(x)) - Math.min(...readCells(x))) * 1000), get: limGetter(r.port.port) })));
  const delta = Math.max(0, ...spreads.map(s => s.mv));
  const deltaWorst = Math.max(0, ...spreads.map(s => deltaLevel(s.mv, s.get)));
  const alarms = list.filter(r => r.m.kind === "battery" && r.m.modules > 0 && !stale(r.port) && stackAlarm(r.m, r.port.port)).length + inverters.filter(m => m.mode === "fault").length;
  const section = el("section", { class: "rv-section rv-bank" },
    el("header", { class: "rv-head" }, el("div", {}, el("h2", {}, t("rv_bank")), el("p", { class: "muted" }, t("rv_bankNote"))),
      el("div", { class: "rv-pills" }, el("span", { class: "pill " + (alarms ? "bad" : "ok") }, alarms ? t("rd_alarm") + ": " + alarms : t("rv_allOk")))),
    el("div", { class: "rv-summary" }, banks.length ? ring(soc) : null,
      el("div", { class: "rv-chips" },
        banks.length ? [chip(t("rv_batteriesLabel"), String(modules)), chip(t("rd_voltage"), num(sum(banks, m => m.voltage_v * m.modules) / modules, 2) + " V · " + num(sum(banks, m => m.current_a), 1) + " A"),
          chip(t("rv_power"), watts(power)), chip(t("rv_cellRange"), num(low, 3) + " – " + num(high, 3) + " V"), chip(t("rv_worstDelta"), String(delta), deltaWorst),
          chip(t("rd_temp"), num(ends("temperature_min_c", Math.min), 1) + " – " + num(ends("temperature_max_c", Math.max), 1) + " °C"),
          known ? chip(t("rd_capacity"), (banks.some(aboutFull) ? "≈ " : "") + num(sum(banks, m => m.capacity_ah), 0) + " / " + num(sum(banks, m => m.full_capacity_ah), 0) + " Ah · " + num(sum(banks, m => m.energy_kwh), 2) + " kWh") : null] : null,
        inverters.length ? [chip(t("rd_pv"), watts(sum(inverters, m => m.pv_w))), chip(t("rd_load"), watts(sum(inverters, m => m.out_w)))] : null)));
  return alarms ? blink(section) : section;
}

const readingList = () => S.ports.filter(p => S.readings[p.port]).map(p => ({ port: p, m: S.readings[p.port].m }));
const readingsSignature = () => lang + "|" + S.ports.map(p => p.port + p.state + (S.readings[p.port] ? S.readings[p.port].count : "")).join(",");

function readingsPage() {
  const list = readingList();
  S.readingsDrawn = readingsSignature();
  return el("div", { class: "rv" }, el("p", { class: "muted" }, t("readingsIntro")),
    list.length ? [bankSummary(list), list.map(r => (r.m.kind === "inverter" ? inverterSection(r.port, r.m) : batterySection(r.port, r.m)))] : el("p", { class: "muted" }, t("readingsNone")));
}

// One request per port that has something new, one after another.
async function refreshReadings() {
  const wanted = S.ports.filter(p => p.enabled && p.readings > 0 && p.kind !== "raw");
  Object.keys(S.readings).forEach(n => { if (!wanted.some(p => String(p.port) === n)) delete S.readings[n]; });
  for (const p of wanted) {
    const kept = S.readings[p.port];
    if (kept && kept.count === p.readings) continue;
    const r = await api("GET", "readings?port=" + p.port);
    if (r.ok && r.data.kind) S.readings[p.port] = { m: r.data, count: p.readings };
  }
}

// ---- users and system ------------------------------------------------------------------------------------------------------------------

const usersMessage = { text: "", kind: "" };
async function usersAction(promise, done) {
  const r = await promise;
  usersMessage.text = r.ok ? (done || t("saved")) : errorText(r.data.error); usersMessage.kind = r.ok ? "ok" : "bad";
  const list = await api("GET", "users");
  if (list.ok) S.users = list.data;
  render();
  return r;
}

function usersPage() {
  const form = { name: "", password: "", role: "viewer" }, mine = { current: "", password: "" };
  const rows = S.users.map(u => {
    const pw = el("input", { type: "password", placeholder: t("newPassword"), autocomplete: "new-password" });
    return el("tr", {}, el("td", {}, u.name, u.name === S.session.user ? el("span", { class: "hint" }, " (" + t("you") + ")") : null),
      el("td", {}, el("select", { onchange: e => usersAction(api("PUT", "users/" + u.name, { role: e.target.value })) },
        [["admin", t("roleAdmin")], ["viewer", t("roleViewer")]].map(([v, text]) => el("option", { value: v, selected: u.role === v }, text)))),
      el("td", {}, eyeRow(pw)), el("td", { class: "actions" }, el("button", { class: "b", onclick: () => usersAction(api("PUT", "users/" + u.name, { password: pw.value })) }, t("setPassword")),
        el("button", { class: "b danger", onclick: () => confirm(t("confirmAsk")) && usersAction(api("DELETE", "users/" + u.name)) }, t("delete"))));
  });
  return el("div", { class: "grid wide" },
    isAdmin() ? card(t("usersTitle"), el("div", { class: "scroll" }, el("table", {}, el("thead", {}, el("tr", {}, el("th", {}, t("user")), el("th", {}, t("role")), el("th", {}, t("newPassword")), el("th", {}))), el("tbody", {}, rows))),
      el("h3", {}, t("addUser")),
      el("div", { class: "row" }, el("label", { class: "field" }, el("span", {}, t("user")), el("input", { oninput: e => { form.name = e.target.value; } })),
        el("label", { class: "field" }, el("span", {}, t("newPassword")), eyeRow(el("input", { type: "password", autocomplete: "new-password", oninput: e => { form.password = e.target.value; } }))),
        el("label", { class: "field" }, el("span", {}, t("role")), el("select", { onchange: e => { form.role = e.target.value; } }, [["viewer", t("roleViewer")], ["admin", t("roleAdmin")]].map(([v, text]) => el("option", { value: v }, text))))),
      el("div", { class: "actions" }, el("button", { class: "b primary", onclick: () => usersAction(api("POST", "users", form)) }, t("add"))),
      usersMessage.text ? el("p", { class: usersMessage.kind === "ok" ? "hint" : "err" }, usersMessage.text) : null) : null,
    card(t("myAccount"),
      el("label", { class: "field" }, el("span", {}, t("currentPassword")), eyeRow(el("input", { type: "password", autocomplete: "current-password", oninput: e => { mine.current = e.target.value; } }))),
      el("label", { class: "field" }, el("span", {}, t("newPassword")), eyeRow(el("input", { type: "password", autocomplete: "new-password", oninput: e => { mine.password = e.target.value; } }))),
      el("div", { class: "actions" }, el("button", { class: "b primary", onclick: async () => {
        const r = await api("PUT", "account", mine);
        if (r.ok) { alert(t("passwordChanged")); S.session.authenticated = false; start(); } else { usersMessage.text = errorText(r.data.error); usersMessage.kind = "bad"; render(); }
      } }, t("changePassword"))), !isAdmin() && usersMessage.text ? el("p", { class: "err" }, usersMessage.text) : null));
}

async function uploadFirmware(file, signatureFile, progressBar, label, done) {
  const security = (S.cfg && S.cfg.security) || {};
  let password = "", signature = "";
  if (signatureFile) signature = (await signatureFile.text()).trim();
  else if (security.ota_require_sig !== false) { done({ ok: false, error: "signature_needed" }); return; }
  if (security.sensitive_lock !== false) {
    if (location.protocol !== "https:") { done({ ok: false, error: "https_required" }); return; }
    password = await askPassword();
    if (!password) { done({ ok: false, error: "password_required" }); return; }
  }
  const request = new XMLHttpRequest();
  request.open("POST", "api/v1/ota");
  request.setRequestHeader("X-Requested-With", "armor");
  if (password) request.setRequestHeader("X-Armor-Password", encodeURIComponent(password));
  if (signature) request.setRequestHeader("X-Armor-Signature", signature);
  request.upload.onprogress = e => { if (e.lengthComputable) { const pct = Math.round(e.loaded * 100 / e.total); progressBar.style.width = pct + "%"; label.textContent = t("uploading", pct); } };
  request.onload = () => {
    let data = {};
    try { data = JSON.parse(request.responseText); } catch (error) { /* keep {} */ }
    done(request.status === 200 ? { ok: true, version: data.version } : { ok: false, error: data.error || "network" });
  };
  request.onerror = () => done({ ok: false, error: "network" });
  request.send(file);
}

async function githubCheck() {
  S.github.busy = true; S.github.error = ""; render();
  // The look for a release is done by the node in a task of its own: it is started, and asked about every second or so.
  const start = await api("POST", "ota/check", {});
  if (!start.ok) { S.github.busy = false; S.github.checked = true; S.github.available = false; S.github.error = errorText((start.data && start.data.error) || "network"); render(); return; }
  const poll = async (tries) => {
    const r = await api("GET", "ota/check");
    if (r.ok && r.data.state === "checking" && tries < 40) { setTimeout(() => poll(tries + 1), 800); return; }
    S.github.busy = false;
    if (r.ok && r.data.ok) { S.github.checked = true; S.github.available = r.data.update_available; S.github.latest = r.data.latest_version; }
    else { S.github.checked = true; S.github.available = false; S.github.error = errorText((r.data && r.data.error) || "network"); }
    render();
  };
  setTimeout(() => poll(0), 800);
}
// The install runs in the node (a task of its own): this starts it and asks, twice a second, how far it is - the bar of the file upload, for the download.
async function githubInstall() {
  S.github.installing = true; S.github.error = ""; S.github.state = "downloading"; S.github.pct = 0; render();
  const r = await api("POST", "ota/install");
  if (!r.ok) { S.github.installing = false; S.github.error = errorText(r.data.error); render(); return; }
  const restarted = () => { S.rebooting = true; render(); setTimeout(() => { const wait = async () => { const q = await api("GET", "session"); if (q.ok) location.reload(); else setTimeout(wait, 2000); }; wait(); }, 6000); };
  let unanswered = 0;
  const poll = async () => {
    const q = await api("GET", "ota/progress");
    // one lost answer is not a restart: only several in a row are
    if (!q.ok) { if (++unanswered >= 3) restarted(); else setTimeout(poll, 500); return; }
    unanswered = 0;
    const d = q.data;
    S.github.state = d.state;
    S.github.pct = d.total ? Math.round(d.got * 100 / d.total) : 0;
    if (d.state === "done") { restarted(); return; }
    if (d.state === "failed") { S.github.installing = false; S.github.error = errorText(d.error); render(); return; }
    if (S.page === "update") render(false); setTimeout(poll, 500);
  };
  setTimeout(poll, 500);
}

function aboutPage() {
  const s = S.status;
  return el("div", { class: "grid wide" },
    card(null,
      el("p", { class: "eyebrow" }, "AUTONOMOUS RADAR & MULTIMODAL OBSERVATION RANGE"),
      el("h2", {}, "A.R.M.O.R. Solar"),
      el("p", {}, t("aboutDescription")),
      kv([[t("nodeId"), s ? s.node_id : "—"], [t("nodeName"), s ? s.name : "—"], [t("firmware"), s ? s.version : "—"],
        [t("author"), "JuanenRac · Electro Hobby 3D"], [t("license"), "GPL-3.0-or-later"]]),
      el("p", { class: "muted mono" }, "github.com/JuanenRac/ARMOR-NODE-SOLAR")));
}

const HELP_TOPICS = ["overview", "ports", "usb", "rs485", "can", "readings", "network", "setup", "wifi", "broker", "users", "update"];
let helpTopic = "overview";
function helpPage() {
  const paragraphs = t("help_" + helpTopic + "_text").split("\n\n");
  return el("div", { class: "help" },
    el("div", { class: "help-nav" }, HELP_TOPICS.map(topic => el("button", { class: topic === helpTopic ? "active" : "", onclick: () => { helpTopic = topic; render(); } }, t("navHelpTab_" + topic)))),
    card(t("help_" + helpTopic + "_title"), ...paragraphs.map(p => el("p", {}, p))));
}

// The two firmware slots and the switch between them: the node boots the other one at the next restart.
function slotCard() {
  const parts = ((S.status && S.status.flash && S.status.flash.partitions) || []).filter(p => p.app);
  const other = parts.find(p => !p.running);
  const running = parts.find(p => p.running);
  const usable = !!(other && other.used);
  const result = el("p", { class: "muted" });
  return card(t("slotsTitle"), el("p", { class: "muted" }, t("slotsHelp")),
    kv(parts.map(p => [p.label, p.used ? "v" + p.version + (p.running ? " · " + t("slotRunning") : p.next_boot ? " · " + t("slotNextBoot") : "") : t("slotEmpty")])), result,
    el("div", { class: "actions" }, el("button", { class: "b danger", disabled: !isAdmin() || !usable, onclick: async () => {
      if (!usable || !confirm(t("switchAsk", other.label, other.version))) return;
      const r = await api("POST", "ota/switch", {});
      if (!r.ok) { result.textContent = errorText(r.data.error); result.className = "err"; return; }
      S.rebooting = true; render();
      const wait = async () => { const q = await api("GET", "session"); if (q.ok) location.reload(); else setTimeout(wait, 2000); };
      setTimeout(wait, 4000);
    } }, usable ? t("switchSlot", other.label) : t("switchSlotNone")),
    el("button", { class: "b", disabled: !isAdmin() || !running, onclick: async () => {
      if (!running || !confirm(t("copyAsk", running.label, running.version, other ? other.label : ""))) return;
      const start = await api("POST", "ota/copy", {});
      if (!start.ok) { result.textContent = errorText(start.data.error); result.className = "err"; return; }
      result.className = "muted";
      const follow = async () => {
        const q = await api("GET", "ota/copy");
        if (!q.ok) { result.textContent = errorText(q.data.error); result.className = "err"; return; }
        const d = q.data;
        if (d.state === "copying") { result.textContent = t("copyRunning", d.total ? Math.round(d.done * 100 / d.total) : 0); setTimeout(follow, 700); return; }
        if (d.state === "done") { result.textContent = t("copyDone", d.version || ""); await refreshLive(); render(); return; }
        result.textContent = errorText(d.error || "unknown"); result.className = "err";
      };
      result.textContent = t("copyRunning", 0);
      setTimeout(follow, 700);
    } }, t("copySlot", running ? running.label : "", other ? other.label : ""))));
}

// Copies text to the clipboard. navigator.clipboard only exists on a secure page (HTTPS), and the panel is often opened over plain HTTP, so
// there is a fallback through a hidden text area. The button says what happened for a moment.
function copyText(text, button) {
  const done = ok => {
    const note = button.querySelector(".copy-note");
    if (note) { note.textContent = ok ? t("copied") : t("copyFailed"); button.classList.toggle("bad", !ok); setTimeout(() => { note.textContent = ""; button.classList.remove("bad"); }, 1800); return; }
    const label = button.textContent; button.textContent = ok ? t("copied") : t("copyFailed"); setTimeout(() => { button.textContent = label; }, 1500);
  };
  const fallback = () => {
    const area = el("textarea", { style: "position:fixed;left:-1000px;top:0" }); area.value = text;
    document.body.appendChild(area); area.select();
    let ok = false;
    try { ok = document.execCommand("copy"); } catch (error) { ok = false; }
    area.remove(); done(ok);
  };
  if (navigator.clipboard && window.isSecureContext) navigator.clipboard.writeText(text).then(() => done(true), fallback); else fallback();
}

// The copy button of a log: a small icon (no words), "Copied" next to it for a moment.
function copyButton(getText) {
  const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
  svg.setAttribute("viewBox", "0 0 24 24"); svg.setAttribute("width", "16"); svg.setAttribute("height", "16"); svg.setAttribute("aria-hidden", "true");
  svg.setAttribute("fill", "none"); svg.setAttribute("stroke", "currentColor"); svg.setAttribute("stroke-width", "1.8"); svg.setAttribute("stroke-linecap", "round"); svg.setAttribute("stroke-linejoin", "round");
  svg.innerHTML = '<rect x="8" y="8" width="12" height="12" rx="2"></rect><path d="M16 8V6a2 2 0 0 0-2-2H6a2 2 0 0 0-2 2v8a2 2 0 0 0 2 2h2"></path>';
  const note = el("span", { class: "copy-note", role: "status" });
  const button = el("button", { class: "b copy-btn", type: "button", tip: "copyLog", "aria-label": t("copyLog"), onclick: e => copyText(getText(), e.currentTarget) }, svg, note);
  return button;
}

// The core dump of the last crash: an administrator looks for it, downloads it or erases it (the node refuses anyone else).
function coredumpCard() {
  const result = el("p", { class: "muted", role: "status" });
  const actions = el("div", { class: "actions" });
  const look = async () => {
    const r = await api("GET", "coredump/info");
    actions.textContent = "";
    actions.appendChild(el("button", { class: "b", disabled: !isAdmin(), onclick: look }, t("coredumpCheck")));
    if (!r.ok) { result.textContent = errorText(r.data.error); result.className = "err"; return; }
    if (!r.data.present) { result.textContent = t("coredumpNone"); result.className = "muted"; return; }
    const sum = r.data.summary || {};
    result.textContent = t("coredumpFound", r.data.size, sum.task || "?", sum.pc || "?"); result.className = "muted";
    actions.appendChild(el("a", { class: "b", href: "api/v1/coredump", download: "coredump.bin" }, t("coredumpDownload")));
    actions.appendChild(el("button", { class: "b danger", onclick: async () => {
      if (!confirm(t("confirmAsk"))) return;
      const e = await api("POST", "coredump/erase", {});
      result.textContent = e.ok ? t("coredumpErased") : errorText(e.data.error); result.className = e.ok ? "muted" : "err";
      if (e.ok) actions.textContent = "";
    } }, t("coredumpErase")));
  };
  actions.appendChild(el("button", { class: "b", disabled: !isAdmin(), onclick: look }, t("coredumpCheck")));
  return card(t("coredumpTitle"), el("p", { class: "muted" }, t("coredumpHelp")), actions, result);
}

function updatePage() {
  const s = S.status;
  const progress = el("i"), label = el("p", { class: "muted" }), file = el("input", { type: "file", accept: ".bin" }), signature = el("input", { type: "file", accept: ".sig2" });
  const logBox = el("pre", { class: "log", id: "log-box" }, S.log.text);
  const confirmBox = el("input", { placeholder: "RESET" });
  const result = el("p", { class: "muted" });
  return el("div", { class: "grid wide" },
    card(t("updateTitle"), s ? kv([[t("firmware"), s.version], [t("slot"), s.partition]]) : null, el("p", { class: "muted" }, t("updateHelp")),
      el("label", { class: "field" }, el("span", {}, t("chooseFile")), file), el("label", { class: "field" }, el("span", {}, t("signatureFile")), signature), el("div", { class: "progress" }, progress), label, result,
      el("div", { class: "actions" }, el("button", { class: "b primary", disabled: !isAdmin(), onclick: () => {
        if (!file.files[0]) return;
        uploadFirmware(file.files[0], signature.files[0], progress, label, r => {
          if (r.ok) { result.textContent = t("updateDone", r.version); S.rebooting = true; render(); setTimeout(() => { const wait = async () => { const q = await api("GET", "session"); if (q.ok) location.reload(); else setTimeout(wait, 2000); }; wait(); }, 6000); }
          else { result.textContent = errorText(r.error); result.className = "err"; }
        });
      } }, t("upload")))),
    slotCard(),
    storeCard(),
    card(t("githubUpdateTitle"),
      el("div", { class: "actions" }, el("button", { class: "b", tip: "checkGithub", disabled: !isAdmin() || S.github.busy, onclick: githubCheck }, S.github.busy ? t("checking") : t("checkGithub"))),
      S.github.checked && !S.github.error ? el("p", { class: "muted" }, S.github.available ? t("githubAvailable", S.github.latest) : t("githubUpToDate")) : null,
      S.github.error ? el("p", { class: "err" }, S.github.error) : null,
      S.github.available ? el("div", { class: "actions" }, el("button", { class: "b danger", disabled: !isAdmin() || S.github.installing, onclick: githubInstall }, S.github.installing ? t("installing") : t("installUpdate"))) : null,
      S.github.installing ? el("div", { class: "progress" }, el("i", { style: "width:" + S.github.pct + "%" })) : null,
      S.github.installing ? el("p", { class: "muted" }, S.github.state === "verifying" ? t("githubVerifying") : t("githubDownloading", S.github.pct)) : null,
      note(t("githubUpdateNote"), "info")),
    card(t("maintenance"), el("div", { class: "actions" }, el("button", { class: "b", tip: "rebootNode", disabled: !isAdmin(), onclick: () => confirm(t("confirmAsk")) && reboot() }, t("rebootNode"))),
      el("h3", {}, t("factoryTitle")), el("p", { class: "muted" }, t("factoryHelp")),
      el("div", { class: "actions" }, confirmBox, el("button", { class: "b danger", disabled: !isAdmin(), onclick: async () => {
        const r = await api("POST", "factory-reset", { confirm: confirmBox.value });
        if (r.ok) { S.rebooting = true; render(); setTimeout(() => location.reload(), 6000); } else alert(errorText(r.data.error));
      } }, t("factoryTitle")))),
    coredumpCard(),
    card(t("logTitle"), logBox, el("div", { class: "actions" }, el("button", { class: "b", onclick: async () => { S.log = { next: 0, text: "" }; await refreshLog(); } }, t("refresh")),
      copyButton(() => S.log.text))));
}

// ---- data, polling and the shell -------------------------------------------------------------------------------------------------------

async function setClockFromBrowser() {
  const r = await api("POST", "time", { epoch: Math.floor(Date.now() / 1000) });
  S.message = r.ok ? { kind: "ok", text: t("timeSetOk") } : { kind: "err", text: errorText(r.data.error) };
  await refreshLive(); render();
}

// One request after another (the node has few connections and little memory), and the readings only while their page is shown.
async function refreshLive() {
  const status = await api("GET", "status");
  if (status.ok) { S.status = status.data; S.lost = 0; S.seenAt = Date.now(); }
  else S.lost = (S.lost || 0) + 1;
  const ports = await api("GET", "ports");
  if (ports.ok) { S.catalog = ports.data.catalog; S.ports = ports.data.ports; }
  if (S.page === "readings") await refreshReadings();
}

async function refreshLog() {
  const r = await api("GET", "log?from=" + S.log.next);
  if (!r.ok) return;
  S.log.text = (S.log.text + r.data.text).slice(-24000); S.log.next = r.data.next;
  const box = document.getElementById("log-box");
  if (box) { const bottom = box.scrollTop + box.clientHeight >= box.scrollHeight - 30; box.textContent = S.log.text; if (bottom) box.scrollTop = box.scrollHeight; }
}

// Two polls in a row without an answer: what the page shows is old.
const isStale = () => (S.lost || 0) >= 2;
const contactNote = () => (isStale() ? el("p", { class: "note bad", role: "alert" }, t("unreachable") + (S.seenAt ? " " + t("lastReadingAt", new Date(S.seenAt).toLocaleTimeString()) : "")) : null);
let pollTimer = null;
async function poll() {
  if (!S.session || !S.session.authenticated || S.rebooting || S.polling || document.hidden) return;
  S.polling = true;
  const wasStale = isStale();
  try { await refreshLive(); } finally { S.polling = false; }
  // the page is drawn again when contact is lost or comes back (not while something is being typed)
  if (isStale() !== wasStale) render(false);
  if (S.page === "overview" || (S.page === "readings" && S.readingsDrawn !== readingsSignature())) render(false);
  else if (isPortsPage()) {
    patchLive();
    await refreshRaw();
    if (S.cfg.can && S.cfg.can.enabled) {
      const heard = await api("GET", "can");
      // the page holds forms: it is drawn again only when nothing is being typed
      if (heard.ok) { S.can = heard.data; if (!document.activeElement || !["INPUT", "SELECT", "TEXTAREA"].includes(document.activeElement.tagName)) render(false); }
    }
    // a probe started before this page was opened (or by somebody else) is picked up here
    const p = probeState();
    if (isAdmin() && (!p.asked || (p.status && p.status.state === "running"))) { p.asked = true; await refreshProbe(); }
  }
  else if (S.page === "update") await refreshLog();
  updatePills();
}

// The ports page holds forms: only its live numbers are patched, so what is being typed is not lost.
function patchLive() {
  S.ports.forEach((p, i) => {
    const node = document.getElementById("port-live-" + i);
    if (node && p.enabled) node.textContent = portLiveText(p);
  });
}

function updatePills() {
  const box = document.getElementById("pills");
  if (!box || !S.status) return;
  const s = S.status, n = s.network;
  box.replaceChildren(...[
    el("span", { class: "pill " + (n.has_ip ? "ok" : "bad") }, n.has_ip ? n.ip : t("linkDown")),
    s.mqtt.enabled ? el("span", { class: "pill " + (s.mqtt.connected ? "ok" : "warn") }, "MQTT " + (s.mqtt.connected ? t("connected") : t("notConnected"))) : null,
    n.ap_active ? el("span", { class: "pill" }, "AP " + n.ap_clients) : null,
    el("span", { class: "pill" }, "v" + s.version)].filter(Boolean));
}

function shell(content) {
  const groups = [...new Set(PAGES.map(p => p.group))];
  const nav = el("nav", { class: "nav" }, groups.map(g => [el("div", { class: "nav-title" }, t(g)),
    PAGES.filter(p => p.group === g && (!p.admin || isAdmin())).map(p => el("button", { class: p.id === S.page ? "active" : "", tip: p.label, onclick: () => go(p.id) }, el("span", { class: "ico" }, p.icon), t(p.label)))]));
  const langSelect = el("select", { "aria-label": t("language"), onchange: e => { lang = Number(e.target.value); try { localStorage.setItem("armor_lang", LANGS[lang][0]); } catch (error) { /* ignore */ } document.documentElement.lang = LANGS[lang][0]; persistLanguage(); render(); } },
    LANGS.map((l, i) => el("option", { value: String(i), selected: i === lang }, l[1])));
  const page = PAGES.find(p => p.id === S.page);
  barNode = el("div", { class: "bar", hidden: true });
  const view = el("div", { class: "shell" },
    el("aside", { class: "side" }, el("div", { class: "brand" }, el("div", { class: "brand-mark" }, "A"), el("div", {}, el("strong", {}, "A.R.M.O.R."), el("small", {}, S.session.node_id))), nav,
      el("div", { class: "side-foot" }, el("div", {}, el("span", { class: "dot " + (!isStale() && S.status && S.status.network.has_ip ? "ok" : "bad") }), S.session.user + " · " + (S.session.role === "admin" ? t("roleAdmin") : t("roleViewer"))),
        langSelect, el("button", { class: "b", tip: "signOut", onclick: async () => { await api("POST", "logout", {}); S.session.authenticated = false; start(); } }, t("signOut")))),
    el("main", {}, el("header", { class: "top" }, el("div", {}, el("p", { class: "eyebrow" }, t(page.group)), el("h1", {}, t(page.label))), el("div", { class: "pills", id: "pills" })), contactNote(), content),
    barNode);
  return view;
}

function go(id) { S.page = id; S.home = null; S.message = S.message && S.message.kind === "ok" ? null : S.message; location.hash = "#/" + id; }

function render(full = true) {
  if (S.rebooting) { $app.replaceChildren(el("div", { class: "center" }, el("div", { class: "login" }, el("h1", {}, t("restarting")), el("p", { class: "muted" }, t("loading"))))); return; }
  if (!S.session || S.session.setup) { $app.replaceChildren(setupScreen()); return; }
  if (!S.session.authenticated) { $app.replaceChildren(loginScreen()); return; }
  if (!S.cfg) {
    const retry = async () => { S.cfgError = ""; render(); await loadConfig(); render(); };
    $app.replaceChildren(S.cfgError ? el("div", { class: "center" }, el("div", { class: "login" }, el("p", { class: "err", role: "alert" }, errorText(S.cfgError)), el("button", { class: "b", onclick: retry }, t("retry"))))
      : el("p", { class: "muted" }, t("loading")));
    return;
  }
  const focus = !full && document.activeElement && ["INPUT", "SELECT", "TEXTAREA"].includes(document.activeElement.tagName);
  if (focus) return;
  let content;
  switch (S.page) {
    case "network": content = networkPage(); break;
    case "setup": content = setupPage(); break;
    case "wifi": content = wifiPage(); break;
    case "broker": content = brokerPage(); break;
    case "ports": content = portsPage(); break;
    case "rs485": content = rs485Page(); break;
    case "can": content = canPage(); break;
    case "usb": content = usbPage(); break;
    case "readings": content = readingsPage(); break;
    case "battery": content = loadedBatteryPage(); break;
    case "users": content = usersPage(); break;
    case "update": content = updatePage(); break;
    case "help": content = helpPage(); break;
    case "about": content = aboutPage(); break;
    default: content = overviewPage();
  }
  $app.replaceChildren(shell(content));
  updatePills();
  refreshBar();
}

// The page that writes to batteries is a script of its own (maintenance.js), asked for when it is first opened.
function loadedBatteryPage() {
  if (typeof batteryPage === "function") return batteryPage();
  if (!document.getElementById("bm-js")) document.head.append(el("script", { id: "bm-js", src: "maintenance.js", onload: () => render() }));
  return el("p", { class: "muted" }, t("loading"));
}

// ---- login and set-up screens -----------------------------------------------------------------------------------------------------------


// An eye beside a password input: it shows what was typed and hides it again, and its label always says what the next press does. Every password, token and key
// field of the panel goes through it (tools/check_password_eye.py fails the build when one does not).
function eyeRow(input) {
  const toggle = el("button", { type: "button", class: "eye-toggle", "aria-label": t("showPassword"), title: t("showPassword"), "aria-pressed": "false" }, "👁");
  toggle.addEventListener("click", () => {
    const hidden = input.type === "password";
    const label = t(hidden ? "hidePassword" : "showPassword");
    input.type = hidden ? "text" : "password";
    toggle.textContent = hidden ? "🙈" : "👁";
    toggle.setAttribute("aria-label", label);
    toggle.setAttribute("aria-pressed", hidden ? "true" : "false");
    toggle.title = label;
  });
  return el("div", { class: "password-row" }, input, toggle);
}

// A password field with an eye to show what was typed - the login and set-up screens are the one place a mistyped password locks
// someone out with no other field to cross-check it against.
function passwordField(labelKey, inputAttrs) {
  const input = el("input", Object.assign({ type: "password" }, inputAttrs));
  return el("label", { class: "field" }, el("span", {}, t(labelKey)), eyeRow(input));
}

function langPicker() {
  return el("select", { "aria-label": t("language"), onchange: e => { lang = Number(e.target.value); try { localStorage.setItem("armor_lang", LANGS[lang][0]); } catch (error) { /* ignore */ } render(); } },
    LANGS.map((l, i) => el("option", { value: String(i), selected: i === lang }, l[1])));
}

// The panel remembers, if asked, only the user name of the person (never the password: that belongs to the browser's own password manager).
const REMEMBER_USER_KEY = "armor_remember_user";
function rememberedUser() { try { return localStorage.getItem(REMEMBER_USER_KEY) || ""; } catch (error) { return ""; } }
function rememberUserName(on, user) { try { if (on && user) localStorage.setItem(REMEMBER_USER_KEY, user); else localStorage.removeItem(REMEMBER_USER_KEY); } catch (error) { /* storage may be blocked: the panel works without it */ } }

// What is typed on the sign-in and set-up screens lives outside the screens: choosing another language draws them again, and nothing typed may be lost.
// It is only in memory, and it is emptied as soon as the node has taken it.
const LOGIN = { user: null, password: "", remember: false, keepUser: false };
const SETUP = { code: "", user: "admin", password: "", language: "", wifi_ssid: "", wifi_password: "", ip: { dhcp: true, address: "", netmask: "255.255.255.0", gateway: "", dns1: "", dns2: "" } };

function loginScreen() {
  if (LOGIN.user === null) { LOGIN.user = rememberedUser(); LOGIN.keepUser = LOGIN.user !== ""; }
  const form = LOGIN;
  const message = el("p", { class: "err" });
  const submit = async e => {
    e.preventDefault();
    const r = await api("POST", "login", { user: form.user, password: form.password, remember: form.remember });
    if (r.ok) { rememberUserName(form.keepUser, form.user.trim()); form.user = null; form.password = ""; form.remember = false; await start(); return; }
    message.textContent = r.data.error === "too_many_attempts" && r.data.wait_s ? errorText("too_many_attempts") + " (" + r.data.wait_s + " s)" : errorText(r.data.error);
  };
  return el("div", { class: "center" }, el("form", { class: "login", id: "login-form", name: "login", method: "post", action: "#", onsubmit: submit },
    el("div", { class: "brand" }, el("div", { class: "brand-mark" }, "A"), el("div", {}, el("strong", {}, "A.R.M.O.R."), el("small", {}, S.session.node_id))), el("h1", {}, t("signIn")),
    el("label", { class: "field" }, el("span", {}, t("user")), el("input", { id: "login-user", name: "username", value: form.user, autocomplete: "username", autocapitalize: "none", spellcheck: false, autofocus: true, required: true, oninput: e => { form.user = e.target.value; } })),
    passwordField("password", { id: "login-password", name: "password", value: form.password, autocomplete: "current-password", required: true, oninput: e => { form.password = e.target.value; } }),
    el("label", { class: "check" }, el("input", { type: "checkbox", id: "login-remember-user", name: "remember_user", checked: form.keepUser, onchange: e => { form.keepUser = e.target.checked; if (!form.keepUser) rememberUserName(false, ""); } }), t("rememberUser")),
    el("label", { class: "check" }, el("input", { type: "checkbox", id: "login-remember", name: "remember", checked: form.remember, onchange: e => { form.remember = e.target.checked; } }), t("rememberMe")),
    el("small", { class: "muted" }, t("loginNote")),
    message, el("button", { class: "b primary", type: "submit" }, t("signIn")), langPicker()));
}

// The address the node takes on the connection it will use: automatic unless the person types a fixed one here, on the first screen.
function setupAddress(form) {
  const ip = form.ip;
  const input = name => el("label", { class: "field" }, el("span", {}, t(name)), el("input", { id: "setup-ip-" + name, value: ip[name], autocomplete: "off", maxLength: 15, oninput: e => { ip[name] = e.target.value.trim(); } }));
  return [el("h3", {}, t("addressTitle")), el("p", { class: "hint" }, t("setupIpHelp")),
    el("label", { class: "check" }, el("input", { id: "setup-dhcp", type: "checkbox", checked: ip.dhcp, onchange: e => { ip.dhcp = e.target.checked; render(); } }), t("dhcp")),
    ip.dhcp ? null : ["address", "netmask", "gateway", "dns1", "dns2"].map(input)];
}

function setupScreen() {
  const form = SETUP;
  const message = el("p", { class: "err" });
  const submit = async e => {
    e.preventDefault();
    form.language = LANGS[lang][0];
    const r = await api("POST", "setup", form);
    if (r.ok) { form.password = ""; form.wifi_password = ""; S.rebooting = true; render(); setTimeout(() => { const wait = async () => { const q = await api("GET", "session"); if (q.ok) location.reload(); else setTimeout(wait, 2000); }; wait(); }, 6000); return; }
    const refused = (r.data.problems || []).map(p => p.path.startsWith("ip.") ? t(p.path.slice(3)) : p.path);
    message.textContent = errorText(r.data.error) + (refused.length ? " (" + refused.join(", ") + ")" : "");
  };
  return el("div", { class: "center" }, el("form", { class: "login", onsubmit: submit },
    el("div", { class: "brand" }, el("div", { class: "brand-mark" }, "A"), el("div", {}, el("strong", {}, "A.R.M.O.R."), el("small", {}, S.session.node_id))), el("h1", {}, t("setupTitle")),
    el("p", { class: "muted" }, t("setupIntro")), S.session.setup_ssid ? el("p", { class: "hint" }, t("setupWifi") + ": " + S.session.setup_ssid) : null,
    S.session.mac ? el("p", { class: "hint mono" }, t("mac") + ": " + S.session.mac) : null,
    el("label", { class: "field" }, el("span", {}, t("setupCode")), el("input", { id: "setup-code", value: form.code, autocomplete: "off", autocapitalize: "characters", oninput: e => { form.code = e.target.value.trim().toUpperCase(); } })),
    el("label", { class: "field" }, el("span", {}, t("adminName")), el("input", { id: "setup-user", name: "username", value: form.user, autocomplete: "username", oninput: e => { form.user = e.target.value; } })),
    passwordField("newPassword", { id: "setup-password", name: "password", value: form.password, autocomplete: "new-password", oninput: e => { form.password = e.target.value; } }),
    ...([
      el("h3", {}, t(hasEthernet() ? "setupWifiOptionalTitle" : "setupWifiTitle")), el("p", { class: "hint" }, t(hasEthernet() ? "setupWifiOptionalHelp" : "setupWifiHelp")),
      el("label", { class: "field" }, el("span", {}, t("ssid")), el("input", { id: "setup-ssid", value: form.wifi_ssid, autocomplete: "off", maxLength: 32, oninput: e => { form.wifi_ssid = e.target.value; } })),
      passwordField("wifiPassword", { id: "setup-wifi-password", value: form.wifi_password, autocomplete: "off", oninput: e => { form.wifi_password = e.target.value; } })]),
    ...setupAddress(form),
    message, el("button", { class: "b primary", type: "submit" }, t("createAdmin")), langPicker()));
}

// ---- start ---------------------------------------------------------------------------------------------------------------------------------

async function start() {
  if (!document.getElementById("rv-css")) document.head.append(el("link", { id: "rv-css", rel: "stylesheet", href: "readings.css" }));
  const r = await api("GET", "session");
  if (!r.ok) { $app.replaceChildren(el("div", { class: "center" }, el("p", { class: "note bad" }, t("unreachable")))); setTimeout(start, 3000); return; }
  S.session = r.data;
  pickLanguage(S.session.language);
  if (S.session.authenticated) {
    await loadConfig();
    await refreshLive();
    const users = isAdmin() ? await api("GET", "users") : null;
    if (users && users.ok) S.users = users.data;
    S.page = (location.hash.replace("#/", "") || "overview");
    if (!PAGES.some(p => p.id === S.page)) S.page = "overview";
    if (S.page === "readings") await refreshReadings();
    if (S.page === "update") await refreshLog();
  }
  render();
  clearInterval(pollTimer);
  pollTimer = setInterval(poll, 3000);
}

window.addEventListener("hashchange", () => {
  const id = location.hash.replace("#/", "");
  if (PAGES.some(p => p.id === id) && S.session && S.session.authenticated) { S.page = id; S.home = null; if (id === "update") refreshLog(); render(); if (id === "readings") refreshReadings().then(() => { if (S.page === "readings") render(false); }); }
});
start();
