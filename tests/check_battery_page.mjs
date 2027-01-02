// =============================================================================
// ARMOR-NODE-SOLAR - tests/check_battery_page.mjs
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// ARMOR-NODE-SOLAR - the battery page of the panel run for real (panel/text.js, app.js and maintenance.js) against a made-up browser and made-up answers of the node: what is shown over
// plain HTTP, with the writes off, while an operation is armed, running and ended, and along a campaign; that the password goes only with an order and is then forgotten, and that the
// page never offers to execute what another session armed. In the eight languages.
//   node tests/check_battery_page.mjs
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
import { readFileSync } from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { fileURLToPath } from "node:url";

const panel = path.join(path.dirname(fileURLToPath(import.meta.url)), "..", "panel");
const read = name => readFileSync(path.join(panel, name), "utf8");

class Node {
  constructor(tag) { this.tag = tag; this.kids = []; this.listeners = {}; this.attrs = {}; this.style = { setProperty() {} }; this.classList = { add: () => {} }; this.className = ""; this.title = ""; this.value = ""; this.disabled = false; this.onclick = null; }
  append(...kids) { this.kids.push(...kids); }
  replaceChildren(...kids) { this.kids = kids; }
  addEventListener(name, fn) { this.listeners[name] = fn; }
  setAttribute(name, value) { this.attrs[name] = value; }
  get textContent() { return this.tag === "#text" ? this.data : this.kids.map(k => k.textContent).join(" "); }
  set textContent(v) { const n = new Node("#text"); n.data = String(v); this.kids = [n]; }
  all(tag, out = []) { if (this.tag === tag) out.push(this); for (const k of this.kids) k.all(tag, out); return out; }
}
const orders = [];
let answer = () => ({});
const sandbox = {
  console, JSON, Math, Date, Number, String, Array, Object, RegExp, Promise, Boolean, Set, Map, URLSearchParams,
  Node,
  setTimeout: () => 1, clearTimeout: () => {}, setInterval: () => 1, clearInterval: () => {},
  confirm: () => true, alert: () => {},
  localStorage: { getItem: () => null, setItem: () => {}, removeItem: () => {} },
  navigator: { language: "en" },
  location: { hostname: "node.example", hash: "#/battery", reload: () => {} },
  window: { addEventListener: () => {}, isSecureContext: true },
  XMLHttpRequest: class {},
  fetch: async (url, init) => {
    if (init.method === "POST") orders.push({ url, body: JSON.parse(init.body ?? "{}") });
    if (url.endsWith("session")) return { ok: true, status: 200, json: async () => ({ authenticated: false, setup: false }) };
    return { ok: true, status: 200, json: async () => answer(url) };
  },
  document: {
    hidden: false, documentElement: {}, head: new Node("head"), activeElement: null,
    getElementById: () => new Node("div"), createElement: tag => new Node(tag),
    createTextNode: text => { const n = new Node("#text"); n.data = String(text); return n; },
    addEventListener: () => {},
  },
};
sandbox.addEventListener = () => {};
vm.createContext(sandbox);
vm.runInContext(read("text.js") + "\n" + read("app.js") + "\n" + read("maintenance.js") + "\nthis.T = { S, B, moduleHealth, cellLimits, bankSummary, refreshLive, isStale, contactNote, supplyOf, batterySection, inverterSection, batteryPage, bmRefresh, bmOrder, reboot, brandPicker, loadConfig, save, L, setLang: n => { lang = n; }, say: t };", sandbox);
const T = sandbox.T;
const wait = () => new Promise(resolve => setImmediate(resolve));

let failed = 0, checks = 0;
const check = (name, ok, extra = "") => { checks += 1; if (!ok) { failed += 1; console.log("FAIL", name, extra); } };

for (let i = 0; i < 5; i += 1) await wait();   // the panel's own start (it finds no session) runs first
T.S.session = { authenticated: true, role: "admin", user: "admin", node_id: "solar-1" };
T.S.cfg = {};
T.S.ports = [{ port: 2, enabled: true, kind: "pylontech", name: "stack" }];
const page = () => T.batteryPage();
const buttons = root => root.all("button").map(b => b.textContent.trim());
const show = async state => { answer = () => state; await T.bmRefresh(false); await wait(); return page(); };
const base = { enabled: true, password: true, https: true, port: 2, facts: { pylontech: true, present: true, current_ma: 0 }, image: null, operation: null, campaign: null };

for (let language = 0; language < 8; language += 1) {
  T.setLang(language);
  const say = key => T.say(key);

  let view = await show({ https: false, enabled: true, password: true });
  check(`plain HTTP ${language}`, view.textContent.includes(say("e_https_required")) && view.all("input").length === 0);
  view = await show({ https: true, enabled: false, password: false });
  check(`writes off ${language}`, view.textContent.includes(say("bmn_off")) && !buttons(view).includes(say("bm_prepare")));
  view = await show({ ...base, password: false });
  check(`no service password ${language}`, view.textContent.includes(say("e_no_password")) && !buttons(view).includes(say("bm_prepare")));
  view = await show(base);
  check(`ready ${language}`, buttons(view).includes(say("bm_prepare")) && view.all("input").some(i => i.attrs.type === "password") && view.all("option").length >= 19);
  const optionTexts = view.all("option").map(o => o.textContent.trim());
  check(`sending firmware is not offered ${language}`, !optionTexts.includes(say("bm_op_firmware_update")) && !buttons(view).includes(say("bc_start")) && !buttons(view).includes(say("bmn_upload")) && !view.all("input").some(i => i.attrs.type === "file"));
  check(`the reason is shown ${language}`, view.textContent.includes(say("bm_firmware_blocked")));
  check(`the refusal "disabled" says firmware is blocked, not that a sensor is off ${language}`, say("bm_ref_disabled") !== "bm_ref_disabled" && say("bm_ref_disabled") !== say("e_disabled") && say("bm_ref_disabled") === say("bm_ref_disabled").trim());

  const armed = { stage: "armed", op: "set_clock", user: "admin", mine: true, campaign: false, left_s: 100, reply: { risk: "low", summary: "set the clock", battery: { model: "US3000C", serial: "PPTBH01111100001", soft_version: "V3.0" } } };
  view = await show({ ...base, operation: armed });
  check(`armed ${language}`, buttons(view).includes(say("bm_execute")) && !buttons(view).includes(say("bm_prepare")) && view.textContent.includes("set the clock"));
  view = await show({ ...base, operation: { ...armed, mine: false } });
  check(`armed elsewhere ${language}`, !buttons(view).includes(say("bm_execute")) && view.textContent.includes(say("bmn_other_session")));
  view = await show({ ...base, operation: { ...armed, stage: "running", reply: { packets_sent: 5, packets_total: 100 } } });
  check(`running ${language}`, buttons(view).includes(say("bm_cancel_op")) && !buttons(view).includes(say("bm_execute")));
  view = await show({ ...base, operation: { ...armed, stage: "rejected", reply: { refusal: "preflight_failed", code: "bootloader" } } });
  check(`rejected ${language}`, view.textContent.includes(say("bc_code_bootloader")));
  view = await show({ ...base, operation: { ...armed, stage: "final", reply: { outcome: "partial", code: "firmware:battery_reported_error", transcript: "> updata" } } });
  check(`ended ${language}`, view.textContent.includes(say("bm_result_partial")) && view.textContent.includes("> updata"));

  const modules = status => [{ n: 1, serial: "PPTBH01111100001", model: "US3000C", board: "", chip: "older", status, code: "" }];
  const campaign = (state, status, extra = {}) => ({ state, port: 2, current: 0, stop_reason: "", image: { board: "US2000C", version: "3.1" }, modules: modules(status), ...extra });
  // a campaign left in the node's memory by an older firmware is never drawn: there is nothing to check, retry, execute or finish
  for (const [state, status] of [["active", "pending"], ["active", "ready"], ["stopped", "failed"], ["return_cable", "done"]]) {
    view = await show({ ...base, campaign: campaign(state, status, { stop_reason: "chip_unknown" }) });
    const shown = buttons(view);
    check(`no campaign is drawn (${state}) ${language}`, ![say("bc_check"), say("bc_retry"), say("bc_finish"), say("bc_start"), say("bc_cancel")].some(label => shown.includes(label)) && shown.includes(say("bm_prepare")) && view.textContent.includes(say("bm_firmware_blocked")));
  }
  check(`no raw key shows ${language}`, !/\b(bm|bmn|bc)_[a-z_]+\b/.test(view.textContent), view.textContent.match(/\b(bm|bmn|bc)_[a-z_]+\b/)?.[0]);
}

// the Readings page tells everything the node read, and nothing the equipment did not say
const inverter = { device: "inv", kind: "inverter", mode: "line", warnings: [], serial: "INV-0001", firmware: "VERFW:00123", bus_v: 395, ratings: { output_priority: "sbu", max_charge_a: 60 },
  defaults: { battery_type: "agm" }, options_on: ["buzzer"], bms: { connected: true, stop_charge: true }, units: [{ unit: 0, serial: "U1", mode: "line", out_w: 500, load_percent: 10, battery_v: 52, fault_code: "00" }] };
const stack = { device: "bat", kind: "battery", modules: 1, modules_absent: 1, charge_mos: 0, discharge_mos: 1, cell_min_v: 3.3, cell_max_v: 3.31,
  stack: [{ n: 1, present: true, cells_v: [3.3, 3.31], cell_count: 16, max_charge_a: 25, console_baud: 115200, soh_counts: [0, 3], cells_balancing: [1] }, { n: 2, present: false, absent: true }] };
const port = { port: 2, kind: "pylontech", state: "reporting" };
T.S.cfg = { ports: [] };
for (let language = 0; language < 8; language += 1) {
  T.setLang(language);
  const say = key => T.say(key);
  const inv = T.inverterSection(port, inverter).textContent;
  check(`inverter details ${language}`, ["INV-0001", "VERFW:00123", say("rt_output_priority_sbu"), say("sxx_opt_buzzer"), say("sxx_defaults"), say("sxx_stop_charge"), "U1"].every(word => inv.includes(word)), inv);
  check(`an inverter that said no more has no section ${language}`, !T.inverterSection(port, { device: "inv", mode: "line", warnings: [] }).textContent.includes(say("rv_unitData")));
  const bat = T.batterySection(port, stack).textContent;
  check(`battery details ${language}`, [say("rv_modulesSilent"), say("bmsMos"), say("rv_cellCount"), say("rv_baud"), "115200", "2:3", say("rv_balancingCells")].every(word => bat.includes(word)), bat);
}

// the two panel inputs, where the house is fed from (each rule of the contract) and an inverter with no AC side
const ac = { device: "inv", mode: "battery", load_on: true, grid_v: 230, grid_hz: 50, out_v: 230, out_hz: 50, out_va: 500, out_w: 450, load_percent: 9, pv_w: 1500, pv_v: 300, pv_a: 3.3, pv2_v: 200, pv2_a: 2.5, pv2_w: 500, battery_a: 5, ratings: { output_priority: "sbu" }, energy: { pv_today_wh: 12300 }, warnings: [] };
const supplies = [[{}, false, "solar"], [{ battery_a: -9 }, false, "solar_battery"], [{ pv_w: 0 }, false, "battery"], [{ mode: "line" }, false, "grid"], [{ load_on: false }, false, "off"], [{ mode: "standby" }, false, "off"],
  [{ mode: "fault" }, false, "unknown"], [{}, true, "unknown"], [{ out_v: 10 }, false, "off"], [{ grid_v: 0, grid_hz: 0, out_v: 0, out_hz: 0 }, false, "unknown"]];
for (const [change, old, want] of supplies) check(`supply ${JSON.stringify(change)} ${old}`, T.supplyOf({ ...ac, ...change }, old) === want, T.supplyOf({ ...ac, ...change }, old));
T.setLang(0);
const two = T.inverterSection(port, ac).textContent;
check("both panel inputs, the day, the supply and the priority", [T.say("rd_pv") + " 1", T.say("rd_pv") + " 2", "200.0 V", "12.3 kWh", T.say("sup_solar"), T.say("rt_output_priority_sbu")].every(word => two.includes(word)), two);
const none = T.inverterSection(port, { device: "mppt", mode: "unknown", warnings: [], pv_w: 100, pv_v: 90, pv_a: 1.1, grid_v: 0, grid_hz: 0, out_v: 0, out_hz: 0 }).textContent;
check("no AC side is not zero volts", !none.includes(" 0 V") && !none.includes(T.say("rd_pv") + " 2"), none);

// only a port whose battery takes orders is offered: 1 to 10, on the console dialect
T.S.cfg = { ports: [{}, { dialect: "auto" }, { dialect: "rs485" }, { dialect: "growatt-bms" }] };
T.S.ports = [2, 3, 4, 12].map(n => ({ port: n, enabled: true, kind: "pylontech", name: "p" + n }));
T.B.port = 2;
const offered = (await show({ ...base })).all("option").map(o => o.value).filter(v => ["2", "3", "4", "12"].includes(String(v))).map(String);
check("maintenance offers only console ports 1 to 10", offered.join() === "2", offered.join());

// cells far above the limits of the port's chemistry are an alarm, not another chemistry guessed
T.S.cfg = { ports: [] };
const high = { n: 1, present: true, cells_v: Array(16).fill(3.9) };
check("16 cells at 3.9 V on lithium iron phosphate", T.moduleHealth(high, T.cellLimits(1)).level === 2);

// a cell that was not read is not 0 V in the summary of the whole system
T.S.ports = [{ port: 1, enabled: true, kind: "pylontech", state: "reporting" }];
const bank = { kind: "battery", modules: 1, voltage_v: 50, current_a: 0, cell_min_v: 3.33, cell_max_v: 3.33, temperature_min_c: 20, temperature_max_c: 21,
  stack: [{ n: 1, present: true, cells_v: [...Array(15).fill(3.33), 0], cells_unread: [15] }] };
const summary = T.bankSummary([{ port: T.S.ports[0], m: bank }]).textContent;
check("the spread ignores unread cells", summary.includes(T.say("rv_worstDelta") + " 0"), summary);

// the node stops answering: after two polls the page says so, and from when the readings are
answer = url => (url.endsWith("status") ? { network: { has_ip: true } } : { catalog: [], ports: [] });
await T.refreshLive();
check("in contact", !T.isStale() && T.contactNote() === null);
const realFetch = sandbox.fetch;
sandbox.fetch = async () => ({ ok: false, status: 0, json: async () => ({}) });
await T.refreshLive();
check("one lost poll is not stale yet", !T.isStale());
await T.refreshLive();
check("two lost polls are", T.isStale() && T.contactNote().textContent.includes(T.say("unreachable")));
sandbox.fetch = realFetch;

// an order carries the password once; it is then forgotten
T.S.cfg = {};
T.S.ports = [{ port: 2, enabled: true, kind: "pylontech", name: "stack" }];
T.setLang(0);
await show(base);
T.B.password = "a person's password";
orders.length = 0;
await T.bmOrder("battery/arm", { op: "set_clock", params: {}, serial: "PPTBH01111100001", password: T.B.password });
check("the order is sent with the port, the serial and the password", orders.length === 1 && orders[0].url.endsWith("battery/arm") && orders[0].body.port === 2 && orders[0].body.password === "a person's password" && orders[0].body.serial === "PPTBH01111100001");
check("the password is forgotten", T.B.password === "");
// a viewer sees nothing of it
T.S.session.role = "viewer";
check("a viewer gets no form", page().all("input").length === 0 && page().all("button").length === 0);

// only the current changing does not draw the page again: a field keeps its cursor
T.S.page = "battery";
T.S.session.role = "admin";
T.S.status = null;
await show(base);
const drawn = T.B.drawn;
await show({ ...base, facts: { ...base.facts, current_ma: 5000 } });
check("a change of current alone redraws nothing and is written in its place", T.B.drawn === drawn && T.B.amps.textContent === "5.0 A", T.B.amps && T.B.amps.textContent);

// bad data does not spoil the page
T.setLang(0);
T.S.session.role = "admin";
T.S.page = "battery";
const live = { port: 2, state: "reporting" };
const noCells = { device: "meter", kind: "battery", modules: 1, voltage_v: 51, current_a: 1, stack: [] };
const withCells = { device: "bat", kind: "battery", modules: 1, voltage_v: 52, current_a: 2, cell_min_v: 3.2, cell_max_v: 3.3, temperature_min_c: 20, temperature_max_c: 22, stack: [] };
const mixed = T.bankSummary([{ port: live, m: withCells }, { port: live, m: noCells }]).textContent;
check("a battery with no cells leaves no NaN and does not hide the others", !mixed.includes("NaN") && mixed.includes("3.200 – 3.300 V") && mixed.includes("20.0 – 22.0 °C"), mixed);
const three = T.inverterSection(T.S.ports[0], { device: "t", mode: "line", warnings: [], pv_w: 600, pv_v: 300, pv_a: 1, pv2_w: 200, pv2_v: 200, pv2_a: 1, pv3_w: 300, pv3_v: 150, pv3_a: 2 }).textContent;
check("the third panel input is shown and is not counted in the first", three.includes(T.say("rd_pv") + " 3") && three.includes("100 W") && three.includes("300 W"), three);
answer = () => ({ error: "battery_busy" });
T.S.status = null;
const plain = sandbox.fetch;
sandbox.fetch = async () => ({ ok: false, status: 409, json: async () => ({ error: "battery_busy" }) });
await T.reboot();
check("a refused restart does not say it is restarting", !T.S.rebooting);
await T.loadConfig();
check("a configuration that could not be read is said", T.S.cfgError === "battery_busy");
sandbox.fetch = plain;
// what is typed while the node saves is kept
T.S.cfg = { node_name: "before" };
sandbox.fetch = async (url, init) => {
  if (init.method === "PUT") { T.S.cfg.node_name = "typed while saving"; return { ok: true, status: 200, json: async () => ({}) }; }
  return { ok: true, status: 200, json: async () => ({ config: { node_name: "before" } }) };
};
await T.save(false);
check("a change typed while saving is not thrown away", T.S.cfg.node_name === "typed while saving", JSON.stringify(T.S.cfg));
sandbox.fetch = plain;
// another brand: what the picker wrote for the old one goes, what the owner wrote stays
T.S.cfg = { profile: "direct", ports: [{ kind: "none", dialect: "auto" }] };
const pick = name => {
  const select = T.brandPicker(0, () => {}).all("select")[0];
  const option = select.all("option").find(o => o.textContent.trim().startsWith(name));
  select.listeners.change({ target: { value: option.value } });
};
pick("Dyness B4850 / Turbo Energy (RS485)");
const dyness = { ...T.S.cfg.ports[0] };
pick("Pylontech");
check("the maker, the model and the address of the brand before are taken back", !!dyness.maker && !!dyness.addresses && !T.S.cfg.ports[0].maker && !T.S.cfg.ports[0].model && T.S.cfg.ports[0].addresses !== dyness.addresses, JSON.stringify([dyness, T.S.cfg.ports[0]]));

console.log(`${checks} checks, ${failed} failed`);
process.exit(failed ? 1 : 0);
