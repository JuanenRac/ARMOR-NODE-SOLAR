// =============================================================================
// ARMOR-COMMON - firmware_base/tests/check_login_panel.mjs
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// =============================================================================
// ARMOR-NODE-SOLAR - the sign-in and set-up screens of the panel run for real (panel/text.js and app.js) against a made-up browser and a made-up node: what is typed stays when another of the
// eight languages is chosen (which draws the screen again), only what the node reads goes with the sign-in, and the passwords are forgotten once the node has taken them.
//   node tests/check_login_panel.mjs
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D). GPL-3.0-or-later.
import { readFileSync } from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { fileURLToPath } from "node:url";

const panel = path.join(path.dirname(fileURLToPath(import.meta.url)), "..", "panel");
const read = name => readFileSync(path.join(panel, name), "utf8");

class Node {
  constructor(tag) { this.tag = tag; this.kids = []; this.listeners = {}; this.attrs = {}; this.style = {}; this.className = ""; this.title = ""; this.value = ""; this.checked = false; this.disabled = false; this.id = ""; }
  append(...kids) { this.kids.push(...kids); }
  replaceChildren(...kids) { this.kids = kids; }
  addEventListener(name, fn) { this.listeners[name] = fn; }
  setAttribute(name, value) { this.attrs[name] = value; }
  get textContent() { return this.tag === "#text" ? this.data : this.kids.map(k => k.textContent).join(" "); }
  set textContent(v) { const n = new Node("#text"); n.data = String(v); this.kids = [n]; }
  all(tag, out = []) { if (this.tag === tag) out.push(this); for (const k of this.kids) k.all(tag, out); return out; }
}
const app = new Node("div");
const orders = [];
let session = { authenticated: false, setup: false, node_id: "node-1" };
const reply = data => ({ ok: true, status: 200, json: async () => data });
const sandbox = {
  console, JSON, Math, Date, Number, String, Array, Object, RegExp, Promise, Boolean, Set, Map, URLSearchParams,
  Node,
  setTimeout: () => 1, clearTimeout: () => {}, setInterval: () => 1, clearInterval: () => {},
  confirm: () => true, alert: () => {},
  localStorage: { getItem: () => null, setItem: () => {}, removeItem: () => {} },
  navigator: { language: "en" },
  location: { hostname: "node.example", hash: "", reload: () => {} },
  window: { addEventListener: () => {}, isSecureContext: true },
  XMLHttpRequest: class {},
  fetch: async (url, init) => {
    if (init.method === "POST") orders.push({ url, body: JSON.parse(init.body ?? "{}") });
    if (url.endsWith("session")) return reply(session);
    return reply({});
  },
  document: {
    hidden: false, documentElement: {}, head: new Node("head"), activeElement: null,
    getElementById: id => (id === "app" ? app : new Node("div")), createElement: tag => new Node(tag),
    createTextNode: text => { const n = new Node("#text"); n.data = String(text); return n; },
    addEventListener: () => {},
  },
};
sandbox.addEventListener = () => {};
vm.createContext(sandbox);
vm.runInContext(read("text.js") + "\n" + read("app.js") + "\nthis.T = { S, render, languages: LANGS.length, eyeRow, t };", sandbox);
const T = sandbox.T;
const wait = async () => { for (let i = 0; i < 20; i += 1) await new Promise(resolve => setImmediate(resolve)); };

let failed = 0, checks = 0;
const check = (name, ok, extra = "") => { checks += 1; if (!ok) { failed += 1; console.log("FAIL", name, extra); } };

const fields = () => app.all("input");
const field = id => fields().find(input => input.id === id || input.attrs.id === id);
const type = (id, value) => { const input = field(id); input.value = value; input.listeners.input({ target: input }); };
const tick = (id, on) => { const box = field(id); box.checked = on; box.listeners.change({ target: box }); };
const choose = language => { const select = app.all("select")[0]; select.value = String(language); select.listeners.change({ target: select }); };
const send = async () => { await app.all("form")[0].listeners.submit({ preventDefault: () => {} }); await wait(); };
const isOn = id => field(id).checked === true || field(id).attrs.checked !== undefined;

await wait();   // the panel's own start (it finds no session) draws the sign-in screen
T.S.session = session;
T.render();
check("eight languages", T.languages === 8);
type("login-user", "keeper");
type("login-password", "typed-by-hand");
tick("login-remember-user", true);
tick("login-remember", true);
for (let language = T.languages - 1; language >= 0; language -= 1) {
  choose(language);
  check(`user name stays ${language}`, field("login-user").value === "keeper", field("login-user").value);
  check(`password stays ${language}`, field("login-password").value === "typed-by-hand");
  check(`ticks stay ${language}`, isOn("login-remember-user") && isOn("login-remember"));
}
orders.length = 0;
await send();
const login = orders.find(order => order.url.endsWith("login"));
check("sign-in sends what the node reads and no more", !!login && JSON.stringify(Object.keys(login.body)) === JSON.stringify(["user", "password", "remember"]), JSON.stringify(login && Object.keys(login.body)));
check("sign-in sends what was typed", !!login && login.body.user === "keeper" && login.body.password === "typed-by-hand" && login.body.remember === true);
T.S.session = { authenticated: false, setup: false, node_id: "node-1" };
T.render();
check("the password is forgotten after signing in", field("login-password").value === "");

session = { authenticated: false, setup: true, node_id: "node-1" };
T.S.session = session;
T.render();
const typed = { "setup-code": "ABCD1234", "setup-user": "owner", "setup-password": "first-one-typed", "setup-ssid": "house", "setup-wifi-password": "second-one-typed" };
for (const [id, value] of Object.entries(typed)) type(id, value);
for (let language = T.languages - 1; language >= 0; language -= 1) {
  choose(language);
  for (const [id, value] of Object.entries(typed)) check(`${id} stays ${language}`, field(id).value === value, field(id).value);
}
choose(1);
orders.length = 0;
await send();
const setup = orders.find(order => order.url.endsWith("setup"));
check("set-up sends what was typed, in the chosen language", !!setup && setup.body.code === "ABCD1234" && setup.body.user === "owner" && setup.body.password === "first-one-typed" && setup.body.wifi_ssid === "house" && setup.body.wifi_password === "second-one-typed" && setup.body.language === "es", JSON.stringify(setup && setup.body.language));

// every password field has an eye: it starts hidden, shows on a press and hides again, and the label of the button says what the next press does
{
  const secret = new sandbox.Node("input"); secret.type = "password";
  const row = T.eyeRow(secret);
  const button = row.all("button")[0];
  check("the eye is beside the field", row.all("input").length === 1 && !!button);
  check("the field is hidden at the start", secret.type === "password" && button.attrs["aria-label"] === T.t("showPassword"));
  button.listeners.click();
  check("the eye shows what was typed", secret.type === "text" && button.attrs["aria-label"] === T.t("hidePassword") && button.attrs["aria-pressed"] === "true");
  button.listeners.click();
  check("the eye hides it again", secret.type === "password" && button.attrs["aria-label"] === T.t("showPassword") && button.attrs["aria-pressed"] === "false");
}

console.log(failed ? `LOGIN_PANEL=FAIL ${failed}/${checks}` : `LOGIN_PANEL=PASS checks=${checks}`);
process.exit(failed ? 1 : 0);
