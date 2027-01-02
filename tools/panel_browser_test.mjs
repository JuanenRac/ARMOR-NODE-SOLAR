// =============================================================================
// ARMOR-NODE-SOLAR - tools/panel_browser_test.mjs
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// ARMOR-NODE-SOLAR - the web panel in a real browser (headless Microsoft Edge) against the stand-in node of tools/panel_mock.mjs: set-up, login, the pages, saving with a refused and a
// corrected value, every page in the eight languages, the width of a phone. Development tool; it needs Edge, and `ws` from ARMOR-SERVER's node_modules.
//   node tools/panel_browser_test.mjs [s3-wifi|s3-eth]
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
import { spawn } from "node:child_process";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { createRequire } from "node:module";
import { fileURLToPath } from "node:url";
const HERE = path.dirname(fileURLToPath(import.meta.url));
const R = path.resolve(HERE, "..", "..");   // the folder that holds the ARMOR repositories
const require = createRequire(R + "/ARMOR-SERVER/package.json");
const WebSocket = require("ws");
const OUT = path.join(os.tmpdir(), "armor-panel-shots");   // where the screenshots go
fs.mkdirSync(OUT, { recursive: true });
const sleep = ms => new Promise(r => setTimeout(r, ms));
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), "armor-spanel-"));
const board = process.argv[2] ?? "s3-wifi";
const mock = spawn("node", ["tools/panel_mock.mjs", "18132", "--user", "admin:adminpass123", "--board", board, "--mux"], { cwd: R + "/ARMOR-NODE-SOLAR", stdio: "ignore" });
const fresh = spawn("node", ["tools/panel_mock.mjs", "18133", "--board", board], { cwd: R + "/ARMOR-NODE-SOLAR", stdio: "ignore" });
let edge;
const cleanup = () => { for (const p of [mock, fresh, edge]) try { p?.kill(); } catch { /* ignore */ } };
process.on("exit", cleanup);
const results = [];
let failed = false;
const check = (name, ok, extra = "") => { results.push(ok); console.log(ok ? "PASS" : "FAIL", name, ok ? "" : extra); };
try {
  await sleep(1500);
  const login = await fetch("http://127.0.0.1:18132/api/v1/login", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ user: "admin", password: "adminpass123" }) });
  const cookie = login.headers.getSetCookie()[0].split(";")[0];
  const [cname, cvalue] = [cookie.slice(0, cookie.indexOf("=")), cookie.slice(cookie.indexOf("=") + 1)];
  edge = spawn("C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe", ["--headless=new", "--remote-debugging-port=9376", "--user-data-dir=" + path.join(tmp, "edge"), "--no-first-run", "--disable-gpu", "--window-size=1300,900", "about:blank"], { stdio: "ignore" });
  let targets;
  for (let i = 0; i < 40; i += 1) { try { targets = await (await fetch("http://127.0.0.1:9376/json")).json(); if (targets.length) break; } catch { /* wait */ } await sleep(300); }
  const page = targets.find(t => t.type === "page");
  const ws = new WebSocket(page.webSocketDebuggerUrl);
  await new Promise(r => ws.on("open", r));
  let id = 0; const waiting = new Map(); const errors = [];
  ws.on("message", raw => {
    const m = JSON.parse(raw);
    if (m.id && waiting.has(m.id)) { waiting.get(m.id)(m.result ?? m.error); waiting.delete(m.id); }
    if (m.method === "Runtime.exceptionThrown") errors.push(m.params.exceptionDetails.exception?.description ?? m.params.exceptionDetails.text);
    if (m.method === "Runtime.consoleAPICalled" && m.params.type === "error") errors.push(m.params.args.map(a => a.value ?? a.description).join(" "));
    if (m.method === "Log.entryAdded" && m.params.entry.level === "error") errors.push(m.params.entry.text + " " + (m.params.entry.url ?? ""));
  });
  const send = (method, params = {}) => new Promise(r => { id += 1; waiting.set(id, r); ws.send(JSON.stringify({ id, method, params })); });
  await send("Page.enable"); await send("Network.enable"); await send("Runtime.enable"); await send("Log.enable");
  await send("Emulation.setDeviceMetricsOverride", { width: 1300, height: 900, deviceScaleFactor: 1, mobile: false });
  const ev = async expr => { const r = await send("Runtime.evaluate", { expression: expr, returnByValue: true, awaitPromise: true }); if (r.exceptionDetails) console.log("EXC", r.exceptionDetails.exception?.description ?? r.exceptionDetails.text); return r.result?.value; };
  const shot = async file => { const r = await send("Page.captureScreenshot", { format: "png", captureBeyondViewport: true }); fs.writeFileSync(path.join(OUT, file), Buffer.from(r.data, "base64")); };
  const text = () => ev("document.body.innerText");
  const goto = async hash => { await call("function (hash) { location.hash = '#/' + hash; }", hash); await sleep(900); };
  // The data go to the page as arguments of a function declared once (never spliced into a piece of code).
  const call = async (declaration, ...args) => { const doc = await send("Runtime.evaluate", { expression: "document" }); const r = await send("Runtime.callFunctionOn", { objectId: doc.result.objectId, functionDeclaration: declaration, arguments: args.map(value => ({ value })), returnByValue: true, awaitPromise: true }); if (r.exceptionDetails) console.log("EXC", r.exceptionDetails.exception?.description ?? r.exceptionDetails.text); return r.result?.value; };
  const setText = (selector, value) => call("function (selector, value) { const e = this.querySelector(selector); if (!e) return false; e.focus(); e.value = value; e.dispatchEvent(new Event('input', { bubbles: true })); return true; }", selector, value);
  const clickButton = label => call("function (label) { const b = [...this.querySelectorAll('button')].find(x => x.textContent.trim() === label); if (!b) return false; b.click(); return true; }", label);

  await send("Network.setCookie", { name: cname, value: cvalue, url: "http://127.0.0.1:18132/", path: "/" });
  await send("Page.navigate", { url: "http://127.0.0.1:18132/" });
  await sleep(1800);

  // ---- the ports page in the mux profile
  await goto("ports");
  let body = await text();
  check("the board profile is no longer on the serial ports page", !body.includes("Base board: ten RS-232 ports") && !body.includes("Battery on CAN"));
  await goto("setup");
  body = await text();
  check("the board card is shown with the mux profile chosen on the Configuration page", body.includes("Base board: ten RS-232 ports") && body.includes("Group A") && body.includes("Group B") && body.includes("Group C") && body.includes("LEDs of the ports"));
  await goto("ports");
  body = await text();
  const cards = await ev("[...document.querySelectorAll('section.card')].map(c => c.querySelector('h2')?.textContent ?? '')");
  const portCards = cards.filter(h => /^Port \d+/.test(h));
  check("ten port cards, in their groups", portCards.length === 10 && portCards[0].includes("Group A · channel 1") && portCards[3].includes("Group A · channel 4") && portCards[4].includes("Group B · channel 1") && portCards[7].includes("Group B · channel 4") && portCards[8].includes("Group C · channel 1") && portCards[9].includes("Group C · channel 2"), JSON.stringify(portCards));
  check("a port in the mux profile has no pins of its own", !body.includes("RX pin (receives"));
  const rxLabels = await ev("[...document.querySelectorAll('section.card')].filter(c => /^Port \d+/.test(c.querySelector('h2')?.textContent ?? '')).filter(c => /RX pin|TX pin|Driver-enable/i.test(c.innerText)).length");
  check("no port card asks for RX, TX or driver-enable pins", rxLabels === 0, String(rxLabels));
  check("the inversion and the rotation settings are there", body.includes("Signals arrive inverted") && body.includes("Modules' cells per cycle"));
  check("no pair warning while the pairs agree", !body.includes("share one MAX3232"));
  await ev("S.cfg.ports[4].kind = 'pylontech'; render();");   // port 5 on RS232 next to port 6 on ANT-BMS (TTL)
  await sleep(300);
  body = await text();
  check("a pair that mixes RS232 and TTL hardware is warned about", body.includes("Ports 5 and 6 share one MAX3232") && body.includes("Ports 6 and 5 share one MAX3232"));
  await ev("S.cfg.ports[4].kind = 'raw'; render();");
  await sleep(300);
  body = await text();
  check("the warning goes away when the pair agrees again", !body.includes("share one MAX3232"));
  await shot(`spanel-${board}-mux-ports.png`);

  // change the profile back to direct (on the Configuration page): ten ports with their own pins
  await goto("setup");
  await ev(`(() => { const sel = [...document.querySelectorAll('select')].find(s => [...s.options].some(o => o.value === 'direct')); sel.value = 'direct'; sel.dispatchEvent(new Event('change', { bubbles: true })); })()`);
  await sleep(500);
  await goto("ports");
  const directCards = (await ev("[...document.querySelectorAll('section.card')].map(c => c.querySelector('h2')?.textContent ?? '')")).filter(h => /^Port \d+/.test(h));
  body = await text();
  // port 2 has a DE pin, so the RS-485 page shows it and the RS-232 page shows the other nine
  check("the direct profile shows nine ports with their pins on the RS-232 page", directCards.length === 9 && !directCards.some(h => h.startsWith("Port 2 ")) && body.includes("RX pin") && !body.includes("Signals arrive inverted"), String(directCards.length));
  await goto("rs485");
  const rs485Cards = (await ev("[...document.querySelectorAll('section.card')].map(c => c.querySelector('h2')?.textContent ?? '')")).filter(h => /^Port \d+/.test(h));
  check("the RS-485 page shows the port with a DE pin and the ports that are free, not the other equipment", rs485Cards.some(h => h.startsWith("Port 2 ")) && rs485Cards.length === (board === "s3-eth" ? 6 : 7) && rs485Cards.some(h => h.startsWith("Port 12 ")) === (board !== "s3-eth") && !rs485Cards.some(h => h.startsWith("Port 1 ")), rs485Cards.join("|"));
  await goto("usb");
  check("the USB page has the USB card (or says the board has no USB socket) and no serial port card", (await text()).includes(board === "s3-eth" ? "not available on this board" : "While this is on") && (await ev("[...document.querySelectorAll('section.card')].filter(c => /^Port \\d+ /.test(c.querySelector('h2')?.textContent ?? '')).length")) === 0);
  await goto("ports");
  await shot(`spanel-${board}-direct-ports.png`);
  await clickButton("Discard changes"); await sleep(400);

  // a group with fewer ports leaves the rest without a place: a port that is on there is refused
  await goto("setup");
  await ev(`(() => { const sel = [...document.querySelectorAll('select')].find(s => [...s.options].map(o => o.value).join(',') === '1,2,3,4'); sel.value = '1'; sel.dispatchEvent(new Event('change', { bubbles: true })); })()`);
  await sleep(500);
  await goto("ports");
  const fewer = (await ev("[...document.querySelectorAll('section.card')].map(c => c.querySelector('h2')?.textContent ?? '')")).filter(h => /^Port \d+/.test(h));
  check("with one port in the first group there are seven ports in all", fewer.length === 7, String(fewer.length));
  await clickButton("Save"); await sleep(900);
  const saved = await (await fetch("http://127.0.0.1:18132/api/v1/config", { headers: { Cookie: cookie } })).json();
  check("the sizes of the groups and the profile are saved", saved.config.mux[0].channels === 1 && saved.config.profile === "mux", JSON.stringify(saved.config.mux[0]));
  // port 6 is on in the mock's settings and is now outside the groups
  check("the node refuses a port that has no place and the panel says so", (await ev("document.querySelectorAll('.err, input.bad, select.bad').length")) > 0 || (await text()).includes("does not exist on the board"), (await text()).slice(0, 100));
  await shot(`spanel-${board}-mux-problem.png`);
  await clickButton("Discard changes"); await sleep(400);

  // the live counters of a port refresh without losing what is typed
  await goto("ports");
  const before = await ev("document.getElementById('port-live-0')?.textContent");
  await sleep(4500);
  const after = await ev("document.getElementById('port-live-0')?.textContent");
  check("the counters of a port refresh by themselves", before && after && before !== after, `${before} -> ${after}`);

  // ask a battery's console one question that only reads (the Pylontech port has a DE pin: it is on the RS-485 page)
  await goto("rs485");
  check("a Pylontech port offers to ask its battery", (await text()).includes("Ask the battery") && (await ev("[...document.querySelectorAll('.console')].length")) >= 1);
  await clickButton("Ask"); await sleep(2200);
  console.log("DEBUG", await ev("JSON.stringify(S.console)")); check("the answer of the console is shown as it came", ((await ev("document.getElementById('console-answer')?.textContent")) ?? "").includes("System Volt"));
  await ev(`(() => { const sel = [...document.querySelectorAll('.console select')][0]; sel.value = 'bat'; sel.dispatchEvent(new Event('change', { bubbles: true })); })()`); await sleep(400);
  await ev(`(() => { const inp = document.querySelector('.console input[type=number]'); inp.value = '99'; inp.dispatchEvent(new Event('input', { bubbles: true })); })()`);
  await clickButton("Ask"); await sleep(1000);
  check("a question outside the allowed list is refused and the panel says so", (await text()).includes("did not send that question"));
  await shot(`spanel-${board}-console.png`);

  // ---- the probe of a port: start, the record while it runs, stop, and the result
  await goto("ports"); await sleep(400);
  check("a port that is on offers to be probed", (await ev("document.querySelectorAll('.probe-start').length")) >= 1 && (await text()).includes("Probe this port"));
  check("the probe offers the extended level, off by default", (await ev("document.querySelectorAll('.probe-extended input').length")) >= 1 && (await ev("document.querySelector('.probe-extended input').checked")) === false && (await text()).includes("Extended probe"));
  await ev("document.querySelector('.probe-start').click()"); await sleep(2500);
  check("the record of the probe shows while it runs", ((await ev("document.getElementById('probe-log')?.textContent")) ?? "").includes("serial port probe") && ((await ev("document.getElementById('probe-verdict')?.textContent")) ?? "").includes("Probing, step"));
  await ev("document.querySelector('.probe-stop').click()"); await sleep(2000);
  check("the probe can be stopped and says how it ended", ((await ev("document.getElementById('probe-verdict')?.textContent")) ?? "").includes("Stopped by hand"));
  await shot(`spanel-${board}-probe.png`);

  // ---- the firmware page can ask GitHub for a newer version (every node has it)
  await goto("update");
  body = await text();
  check("the firmware page offers the GitHub check", body.includes("Check GitHub for a new version") && body.includes("Check now"), body.slice(0, 200));
  await clickButton("Check now"); await sleep(1800);   // the node looks in a task of its own: started, then asked about after 0.8 s
  body = await text();
  check("the check says a newer version is available and offers to install it", body.includes("Version 9.9.9 is available.") && body.includes("Download and install"), body.slice(0, 300));
  await clickButton("Download and install"); await sleep(1200);
  check("the install shows its progress", /Downloading the firmware from GitHub/.test(await text()));
  await ev("location.reload()"); await sleep(1500);

  // ---- the CAN page, the RS-485 module hint and the Dyness brand
  await goto("can");
  body = await text();
  check("the CAN page has its own card, with the TJA1057 pins", body.includes("Read a battery on CAN") && body.includes("TJA1057") && body.includes("GPIO 12"), body.slice(0, 200));
  await goto("rs485");
  body = await text();
  check("the RS-485 page tells the pins of the SP3485 module", body.includes("SP3485") && body.includes("GPIO 9") && body.includes("GPIO 11"));
  // the profile of the RS-485 page: maker, then model, then protocol, set on one port with the board's pins
  const pick = (cardTitle, index, value) => call("function (cardTitle, index, value) { const c = [...this.querySelectorAll('section.card')].find(x => x.querySelector('h2')?.textContent === cardTitle); const sel = c.querySelectorAll('select')[index]; sel.value = value; sel.dispatchEvent(new Event('change', { bubbles: true })); }", cardTitle, index, value);
  // with the multiplexer board the profile is offered too, and sets the board's own port 12 (the only place there)
  if (board !== "s3-eth") {   // the Ethernet board has no RS-485 of its own
    await ev("S.cfg.profile = 'mux'; render();"); await sleep(300);
    await pick("RS-485 profile", 1, "Seplos"); await sleep(400);
    await pick("RS-485 profile", 2, "V3"); await sleep(400);
    const muxProf = JSON.parse(await ev(`(() => { const p = S.cfg.ports[11]; const cards = [...document.querySelectorAll('section.card')].map(c => c.querySelector('h2')?.textContent ?? '').filter(h => /^Port \\d+/.test(h)); return JSON.stringify([p.kind, p.dialect, p.baud, p.tx, p.rx, p.de, rs485ProfilePort(), cards]); })()`));
    check("with the multiplexer board the RS-485 profile sets port 12 and the page lists only that port", muxProf[0] === "seplos" && muxProf[1] === "v3" && muxProf[2] === 19200 && muxProf[3] === 9 && muxProf[4] === 10 && muxProf[5] === 11 && muxProf[6] === 11 && muxProf[7].length === 1 && muxProf[7][0].startsWith("Port 12 "), JSON.stringify(muxProf));
    await clickButton("Discard changes"); await sleep(400);
  }
  await ev("S.cfg.profile = 'direct'; render();"); await sleep(300);
  await ev("S.rs485Port = 0; render();"); await sleep(300);   // a hardware port takes the board's pins in the direct profile
  await pick("RS-485 profile", 1, "Dyness / Turbo Energy"); await sleep(400);
  await pick("RS-485 profile", 2, "B4850 / Lithium Series 2.4 kWh"); await sleep(400);
  const prof = JSON.parse(await ev(`(() => { const p = S.cfg.ports[rs485ProfilePort()]; const c = [...document.querySelectorAll('section.card')].find(x => x.querySelector('h2')?.textContent === 'RS-485 profile'); return JSON.stringify([p.kind, p.dialect, p.rs485_profile, p.tx, p.rx, p.de, [...c.querySelectorAll('select')].map(s => s.selectedOptions[0].text)]); })()`));
  check("the RS-485 profile sets the equipment, the dyness answers and the pins of the SP3485, and shows the maker and model", prof[0] === "pylontech" && prof[1] === "rs485" && prof[2] === "dyness" && prof[3] === 9 && prof[4] === 10 && prof[5] === 11 && prof[6][1] === "Dyness / Turbo Energy" && prof[6][3] === "Dyness (RS485)", JSON.stringify(prof));
  const named = JSON.parse(await ev(`(() => { const p = S.cfg.ports[rs485ProfilePort()]; return JSON.stringify([p.maker, p.model]); })()`));
  check("the Dyness RS-485 profile also writes the maker and the model of the port (the battery does not say them), so the readings are not of an unknown maker", named[0] === "Dyness / Turbo Energy" && named[1] === "B4850 / Series 2.4 kWh" && named[1].length <= 24, JSON.stringify(named));
  await clickButton("Discard changes"); await sleep(400);
  await goto("can");
  await pick("CAN profile", 0, "Pylontech"); await sleep(400);
  const canProf = JSON.parse(await ev(`JSON.stringify([S.cfg.can.bitrate, S.cfg.can.tx, S.cfg.can.rx, S.cfg.can.silent, S.cfg.can.maker, S.cfg.can.model])`));
  check("the CAN profile sets the bitrate of its protocol, the pins of the TJA1057 and keeps the maker and the model", canProf[0] === 500000 && canProf[1] === 12 && canProf[2] === 13 && canProf[3] === 14 && canProf[4] === "Pylontech" && canProf[5] === "US2000-5000 / Force", JSON.stringify(canProf));
  await ev("render()"); await sleep(300);
  const canBack = JSON.parse(await ev(`(() => { const c = [...document.querySelectorAll('section.card')].find(x => x.querySelector('h2')?.textContent === 'CAN profile'); return JSON.stringify([...c.querySelectorAll('select')].map(s => s.selectedOptions[0].text)); })()`));
  check("the CAN profile is read back from the settings after the page is drawn again", canBack[0] === "Pylontech" && canBack[1] === "US2000-5000 / Force", JSON.stringify(canBack));
  await clickButton("Discard changes"); await sleep(400);
  await goto("rs485");
  await ev("S.cfg.profile = 'direct'; render();"); await sleep(300);
  await ev(`(() => { const sel = document.querySelector('.brand-picker'); const o = [...sel.options].find(x => x.text.startsWith('Dyness B4850')); sel.value = o.value; sel.dispatchEvent(new Event('change', { bubbles: true })); })()`);
  await sleep(500);
  const dyness = JSON.parse(await ev(`(() => { const sel = document.querySelector('.brand-picker'); const h = sel.closest('section.card').querySelector('h2').textContent; const p = S.cfg.ports[Number(/^Port (\\d+)/.exec(h)[1]) - 1]; return JSON.stringify([sel.selectedOptions[0].text, p.kind, p.dialect, p.rs485_profile, String(p.addresses)]); })()`));
  check("the Dyness brand sets Pylontech, RS485 and the dyness answers, and is read back", dyness[0].startsWith("Dyness B4850") && dyness[1] === "pylontech" && dyness[2] === "rs485" && dyness[3] === "dyness" && dyness[4] !== "", JSON.stringify(dyness));
  await clickButton("Discard changes"); await sleep(400);

  // ---- every page in every language
  const pages = ["overview", "ports", "usb", "rs485", "can", "setup", "readings", "network", "wifi", "broker", "users", "update"];
  const langs = await ev("LANGS.map(l => l[0])");
  let rawBad = 0;
  for (let li = 0; li < langs.length; li += 1) {
    await call("function (li) { lang = li; document.documentElement.lang = LANGS[li][0]; }", li);
    for (const p of pages) {
      await call("function (hash) { location.hash = '#/' + hash; }", p); await sleep(300);
      const raw = await ev(`(() => { const keys = new Set(Object.keys(L)); const bad = []; document.querySelectorAll('h1,h2,h3,label,span,button,p,dt,th,option,small,a').forEach(n => { const s = n.childNodes.length === 1 && n.childNodes[0].nodeType === 3 ? n.textContent.trim() : ''; if (s && keys.has(s) && L[s][0] !== s) bad.push(s); }); return bad; })()`);
      if (raw.length) { rawBad += 1; check(`no raw text keys on ${p} in ${langs[li]}`, false, raw.join(",")); }
      if (li === 5 && p === "ports") await shot(`spanel-${board}-ports-${langs[li]}.png`);
    }
  }
  check(`all ${pages.length} pages in all ${langs.length} languages have their texts`, rawBad === 0);
  // ---- phone width
  await send("Emulation.setDeviceMetricsOverride", { width: 390, height: 800, deviceScaleFactor: 2, mobile: true });
  await ev(`(() => { lang = 0; })()`);
  await ev(`location.hash = '#/ports'`); await sleep(600);
  const overflow = await ev("document.documentElement.scrollWidth - document.documentElement.clientWidth");
  check("the ports page fits a phone's width", overflow <= 1, `overflow ${overflow}px`);
  await shot(`spanel-${board}-ports-phone.png`);
  const real = errors.filter(e => !/favicon|401|403|422/.test(e));
  check("no errors in the browser console", real.length === 0, JSON.stringify(real).slice(0, 400));
  console.log(`${results.filter(Boolean).length}/${results.length} checks passed`);
} catch (e) { console.log("FAILED", e); failed = true; } finally { cleanup(); process.exit(failed || results.some(ok => !ok) ? 1 : 0); }
