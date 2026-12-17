// The LEZ app's intents through intents_module, from its backend (lez_wallet_ui_backend). The
// fixture app lez_intent_probe (tests/fixtures/intent-probe) asks for lez.choose_deposit_account;
// the chooser offers the LEZ app, it is picked, the person picks an account in the app's dialog,
// and the probe reads the answer; without a deposit channel it is refused. The other way round,
// the LEZ app's backend asks for blockchain.receive_address and blockchain.bridge, the probe
// answers them, and the view shows the outcome; basecamp.apps.launch goes to Basecamp itself. ui-tests open the probe beside this
// app with --intents-attention immediate (see flake.nix), so a request opens without a click.
// Run with `nix run .#ui-tests`.
import { readdirSync, readFileSync } from "node:fs";
import { join, resolve } from "node:path";

const root = process.env.LOGOS_QT_MCP || new URL("../result-mcp", import.meta.url).pathname;
const { test, run } = await import(resolve(root, "test-framework/framework.mjs"));

const APP = "lez_wallet_ui";
const PROBE = "lez_intent_probe";
const HEX = "ab".repeat(32);
// The deposit channel set for Local in the tests that need one: Local ships none.
const CHANNEL = "01".repeat(32);
// The public account the person picked in the deposit test, for the bridge test.
let picked = "";

function sessionLog() {
  const logs = join(process.env.BASECAMP_TEST_USER_DIR, "logs");
  const file = readdirSync(logs).filter((f) => /^basecamp_.*\.log$/.test(f)).sort().pop();
  if (!file) throw new Error(`no session log in ${logs}`);
  return readFileSync(join(logs, file), "utf8");
}

// Base58 as the deposit code is spelled (Bitcoin's alphabet), to check the answer independently.
function base58(hex) {
  const A = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";
  let n = BigInt("0x" + hex);
  let out = "";
  while (n > 0n) { out = A[Number(n % 58n)] + out; n /= 58n; }
  for (let i = 0; i < hex.length && hex.slice(i, i + 2) === "00"; i += 2) out = "1" + out;
  return out;
}

// Evaluated in the context of the object, so the ids of its file resolve.
async function evalOn(app, property, value, expression) {
  const res0 = value === undefined ? await app.findByProperty(property)
                                   : await app.inspector.send("findByProperty", { property, value });
  const match = (res0.matches ?? [])[0];
  if (!match) throw new Error(`no object with ${property}${value === undefined ? "" : "=" + value}`);
  const res = await app.inspector.send("evaluate", { objectId: match.id, expression });
  if (res.error) throw new Error(res.error);
  return res.result;
}
const probe = (app, expression) => evalOn(app, "objectName", "probe.root", expression);
// The LEZ view's root, found by its own property: it sets no objectName.
const wallet = (app, expression) => evalOn(app, "publicAccountModel", undefined, expression);
const named = (app, name, expression) => evalOn(app, "objectName", name, expression);

function expectEqual(actual, expected, what) {
  if (actual !== expected) throw new Error(`${what}: expected ${JSON.stringify(expected)}, got ${JSON.stringify(actual)}`);
}

// The chooser for `intent` offers `provider`, and it is picked.
async function choose(app, intent, provider) {
  await app.waitFor(async () => {
    const shown = await named(app, "intentChooserConfirm",
      `JSON.stringify({ visible: root.visible, intent: d.intentName, offered: d.providers.map(function (p) { return p.moduleName }) })`);
    const s = JSON.parse(shown);
    if (!s.visible || s.intent !== intent || !s.offered.includes(provider))
      throw new Error(`${shown}; the probe: ${await probe(app, "backend.outcome")}`);
  }, { timeout: 20000, interval: 250, description: `the chooser for ${intent} offering ${provider}` });
  await named(app, "intentChooserConfirm", `d.answer("${provider}")`);
}

// What the probe was delivered, once it has `n` deliveries.
async function delivered(app, n) {
  let d = {};
  await app.waitFor(async () => {
    d = JSON.parse((await probe(app, "backend.deliveredJson")) || "{}");
    if ((d.n || 0) < n) throw new Error(JSON.stringify(d));
  }, { timeout: 20000, interval: 250, description: `delivery ${n} to the probe` });
  return d;
}
async function deliveries(app) {
  return JSON.parse((await probe(app, "backend.deliveredJson")) || "{}").n || 0;
}

// The probe's answer, once it has one.
async function probeAnswer(app) {
  let outcome = "";
  await app.waitFor(async () => {
    outcome = await probe(app, "backend.outcome");
    if (outcome === "asking" || outcome === "waiting") throw new Error(outcome);
  }, { timeout: 30000, interval: 250, description: "the probe's answer" });
  return { outcome, data: JSON.parse((await probe(app, "backend.resultJson")) || "{}") };
}

// The view's Choose in Blockchain app answer, once its count passes `after`.
async function receiveAddressAnswer(app, after) {
  let a = null;
  await app.waitFor(async () => {
    a = JSON.parse(await wallet(app, "JSON.stringify(root.receiveAddressAnswer)") || "null");
    if (!a || a.n <= after) throw new Error(JSON.stringify(a));
  }, { timeout: 20000, interval: 250, description: "the view to hear the answer" });
  return a;
}
const answersSoFar = async (app) =>
  (JSON.parse(await wallet(app, "JSON.stringify(root.receiveAddressAnswer)") || "null") || { n: 0 }).n;


// ---- lez.transfers.request: the Payment request dialog ----

const PAY = "lez.transfers.request";
// 32 bytes of 0xab in Base58, a recipient's keys (as Copy keys gives them), and their JSON.
const B58 = "CZ8YUVdk7znjrUmnb5n7kgySk9yRAsQDYmyCxzfSky9t";
const NPK = "ab".repeat(32), VPK = "cd".repeat(1184);
const KEYS = JSON.stringify({ nullifier_public_key: NPK, viewing_public_key: VPK });
// The line the wallet screen shows while a request waits for the unlock (or the setup).
const waitingLine = (amount, locked) => (amount ? `A payment request is waiting: ${amount} TestToken.` : "A payment request is waiting.")
  + (locked ? " Unlock to review it." : " Set up your wallet to review it.");

// The probe asks the LEZ app to be paid with `params`; the chooser offers the LEZ app.
async function askToPay(app, params) {
  // Funds set by hand in an earlier test (that may have failed before it put them back) are the
  // backend's again.
  await wallet(app, "paymentRequestDialog.funds = Qt.binding(function () { return root.backend.paymentFunds })");
  await probe(app, `backend.ask("${PAY}", ${JSON.stringify(JSON.stringify(params))})`);
  await choose(app, PAY, APP);
}
// The Payment request dialog, open on request `id`'s fields, once it is.
async function payDialog(app) {
  let s = {};
  await app.waitFor(async () => {
    s = JSON.parse(await wallet(app, `JSON.stringify({ opened: paymentRequestDialog.opened,
        id: paymentRequestDialog.request.id || "", state: root.backend.paymentRequest.state || "" })`));
    if (!s.opened || s.state !== "shown") throw new Error(JSON.stringify(s));
  }, { timeout: 20000, interval: 250, description: "the Payment request dialog" });
  return s.id;
}
// What the dialog shows, item by item: its text, or "" when hidden.
async function payShown(app) {
  const out = {};
  for (const [k, name] of [["title", null], ["from", "lezPayReqFrom"], ["replaced", "lezPayReqReplaced"],
                           ["to", "lezPayReqTo"], ["kind", "lezPayReqKind"], ["keys", "lezPayReqKeys"],
                           ["keysFull", "lezPayReqKeysFull"], ["amount", "lezPayReqAmount"],
                           ["note", "lezPayReqNote"], ["nothingSent", "lezPayReqNothingSent"],
                           ["payer", "lezPayReqPayer"], ["balance", "lezPayReqBalance"], ["prefer", "lezPayReqPrefer"],
                           ["prepare", "lezPayReqPrepare"],
                           ["dismiss", "lezPayReqDismiss"]]) {
    out[k] = name === null ? await wallet(app, "paymentRequestDialog.title")
                           : await named(app, name, "visible ? String(text) : ''");
  }
  return out;
}
// The waiting line, once the request is answered shown under it (wallet not open: no dialog).
async function payLine(app) {
  let s = {};
  await app.waitFor(async () => {
    s = JSON.parse(await wallet(app, `JSON.stringify({ line: d.noticeMessage, shown: bottomNotice.shown,
        state: root.backend.paymentRequest.state || "", id: root.backend.paymentRequest.id || "" })`));
    if (!/^A payment request is waiting/.test(s.line) || !s.shown || s.state !== "shown") throw new Error(JSON.stringify(s));
  }, { timeout: 20000, interval: 250, description: "the waiting line" });
  return s;
}
const prepareEnabled = (app) => named(app, "lezPayReqPrepare", "enabled");
async function dialogClosed(app) {
  await app.waitFor(async () => {
    if (await wallet(app, "paymentRequestDialog.visible") !== false) throw new Error("still open");
  }, { timeout: 10000, interval: 250, description: "the dialog to close" });
}
// Send's form: its type, To, Amount, and whether it says it was filled in from a request.
async function sendForm(app) {
  return JSON.parse(await named(app, "lezSendTo", `JSON.stringify({ type: transferTypeBar.currentIndex,
      to: toField.text, amount: amountField.text, banner: d.requestShown, from: d.fromId })`));
}

test("intents: the LEZ app and the probe are up", async (app) => {
  await app.waitFor(async () => {
    if (await wallet(app, "root.ready && root.backend.isStartupResolved") !== true) throw new Error("the LEZ app");
    if (await probe(app, "ready") !== true) throw new Error("the probe");
  }, { timeout: 60000, interval: 500, description: "both views and their backends" });
});

test("intents: blockchain.receive_address asked by the backend; the key reaches the view", async (app) => {
  const before = await answersSoFar(app);
  const n = await deliveries(app);
  await probe(app, `backend.answerWith("", ${JSON.stringify(JSON.stringify({ address: "0x" + HEX.toUpperCase(), label: "Mining" }))})`);
  await wallet(app, "root.backend.askReceiveAddress()");
  await choose(app, "blockchain.receive_address", PROBE);
  const d = await delivered(app, n + 1);
  expectEqual(d.intent, "blockchain.receive_address", "the intent delivered");
  expectEqual(d.requester, `${APP}_backend`, "the requester: the app's backend, not its view");
  const a = await receiveAddressAnswer(app, before);
  expectEqual(a.outcome, "ok", "the outcome");
  expectEqual(a.address, HEX, "the key, lowercase without 0x");
  expectEqual(a.label, "Mining", "the label");
});

test("intents: blockchain.receive_address answered with something that isn't a key is refused", async (app) => {
  const before = await answersSoFar(app);
  await probe(app, `backend.answerWith("", ${JSON.stringify(JSON.stringify({ address: "not a key" }))})`);
  await wallet(app, "root.backend.askReceiveAddress()");
  await choose(app, "blockchain.receive_address", PROBE);
  const a = await receiveAddressAnswer(app, before);
  expectEqual(a.outcome, "bad_answer", "the outcome");
  expectEqual(a.address, "", "no key");
});

test("intents: blockchain.receive_address cancelled by the provider", async (app) => {
  const before = await answersSoFar(app);
  await probe(app, `backend.answerWith("cancelled", "")`);
  await wallet(app, "root.backend.askReceiveAddress()");
  await choose(app, "blockchain.receive_address", PROBE);
  expectEqual((await receiveAddressAnswer(app, before)).outcome, "cancelled", "the outcome");
});

// The view outlives a connection to the backend. Connected again, an outcome that ended meanwhile
// shows; to a backend that came back and counts from 1 again, its outcomes show. What the backend
// held before the view was first connected doesn't.
test("intents: ask outcomes show after the view is connected again", async (app) => {
  const r = JSON.parse(await wallet(app, `(function () {
      const out = {}
      const held = root.backend.askOutcomes
      if (!held.instance) return JSON.stringify({ error: "no instance in askOutcomes" })
      const last = held["blockchain.receive_address"] || { n: 0 }
      const before = root.receiveAddressAnswer ? root.receiveAddressAnswer.n : 0
      // The same backend: one more ended while the view wasn't connected.
      const meanwhile = Object.assign({}, held)
      meanwhile["blockchain.receive_address"] = { n: last.n + 1, outcome: "cancelled", data: {} }
      asks.attach(meanwhile)
      out.meanwhile = (root.receiveAddressAnswer ? root.receiveAddressAnswer.n : 0) - before
      out.outcome = root.receiveAddressAnswer ? root.receiveAddressAnswer.outcome : ""
      // A backend that came back: its first outcome.
      bridgeIn.setNote("", false)
      asks.attach({ instance: "a-backend-that-came-back", "blockchain.bridge": { n: 1, outcome: "unavailable", data: {} } })
      out.cameBack = bridgeIn.note
      // A view connected for the first time.
      bridgeIn.setNote("", false)
      asks.connectedBefore = false
      asks.attach({ instance: "another-backend", "blockchain.bridge": { n: 5, outcome: "cancelled", data: {} } })
      out.first = bridgeIn.note
      out.firstShown = asks.shown["blockchain.bridge"]
      // The real backend's again, as found.
      asks.connectedBefore = false
      asks.attach(root.backend.askOutcomes)
      return JSON.stringify(out)
  })()`));
  if (r.error) throw new Error(r.error);
  expectEqual(r.meanwhile, 1, "outcomes shown that ended meanwhile");
  expectEqual(r.outcome, "cancelled", "the outcome that ended meanwhile");
  if (!/isn't installed/.test(r.cameBack)) throw new Error(`a backend that came back: "${r.cameBack}"`);
  expectEqual(r.first, "", "an outcome from before the view");
  expectEqual(r.firstShown, 5, "the outcome counted as shown");
});

test("intents: blockchain.bridge isn't asked for an account this wallet doesn't hold", async (app) => {
  const n = await deliveries(app);
  await wallet(app, `bridgeIn.request("${HEX}", "")`);
  await app.waitFor(async () => {
    const note = await wallet(app, "bridgeIn.note");
    if (!/Couldn't read this account's key/.test(note)) throw new Error(note);
  }, { timeout: 10000, interval: 250, description: "the no-target note" });
  await new Promise((r) => setTimeout(r, 1000));
  expectEqual(await deliveries(app), n, "deliveries to the probe");
});

test("intents: basecamp.apps.launch goes to Basecamp from the backend", async (app) => {
  await wallet(app, "explorerStore.launchBlockchainApp()");
  await app.waitFor(async () => {
    if (!/basecamp\.apps\.launch asked: ok/.test(sessionLog())) throw new Error("not answered yet");
  }, { timeout: 20000, interval: 500, description: "Basecamp to answer basecamp.apps.launch" });
});

// No wallet open yet (none made, or one still locked): no dialog. The wallet screen's line says a
// request waits, with its amount, and how to review it. The request is answered shown as the line
// shows it, which frees Basecamp for the next link (F-136).
test("intents: lez.transfers.request before the wallet is open: no dialog, a line says it waits", async (app) => {
  await askToPay(app, { to: B58, amount: "5", label: "Logos EcoDev" });
  const s = await payLine(app);
  const locked = await wallet(app, "d.needsPassword");
  expectEqual(s.line, waitingLine("5", locked), "the line");
  expectEqual(await wallet(app, "paymentRequestDialog.visible"), false, "the dialog before the wallet is open");
  const { outcome, data } = await probeAnswer(app);
  expectEqual(outcome, "ok", "answered as the line shows it");
  expectEqual(data.status, "shown", "the answer");
});

// A newer request still replaces the waiting one, and the line follows it.
test("intents: a newer request replaces the one waiting for the wallet; the line follows", async (app) => {
  const first = await wallet(app, "root.backend.paymentRequest.id");
  await askToPay(app, { to: B58 });
  let s = {};
  await app.waitFor(async () => {
    s = await payLine(app);
    if (s.id === first) throw new Error("still the first");
  }, { timeout: 20000, interval: 250, description: "the newer request's line" });
  expectEqual(s.line, waitingLine("", await wallet(app, "d.needsPassword")), "the line, with no amount");
  expectEqual(await wallet(app, "root.backend.paymentRequest.replaced"), true, "replaced");
  expectEqual((await probeAnswer(app)).outcome, "ok", "the newer, answered");
  expectEqual(await wallet(app, "paymentRequestDialog.visible"), false, "the dialog");
});

// The line's x dismisses the request, wallet still closed. It was answered shown already: nothing
// more goes back.
test("intents: the waiting line's close dismisses the request without opening the wallet", async (app) => {
  await named(app, "lezNotice", "hide()");
  await app.waitFor(async () => {
    if (await wallet(app, "JSON.stringify(root.backend.paymentRequest)") !== "{}") throw new Error("still held");
  }, { timeout: 10000, interval: 250, description: "the request, dismissed" });
  await new Promise((r) => setTimeout(r, 500));
  expectEqual(await probe(app, "backend.outcome"), "ok", "the probe's outcome after the close");
  expectEqual(await wallet(app, "d.appShown"), false, "the wallet screen stays");
  expectEqual(await wallet(app, "paymentRequestDialog.visible"), false, "the dialog");
});

// lez_core makes it offline; the sequencer (localhost) needn't answer. It opens once made.
// A request that comes before the wallet is open waits for it. The view shows it as soon as the
// wallet reads as open, as after an unlock, so by then the network and its deposit channel are
// known: on testnet the wallet's first reads take seconds, and the request was refused for want
// of a channel. The wallet is made here, on Local, with a channel.
test("intents: lez.choose_deposit_account asked before the wallet is open is shown once it opens", async (app) => {
  await wallet(app, `(function () {
    const seen = Qt.createQmlObject('import QtQuick; QtObject { objectName: "lezTestAtOpen"; property string atOpen: "" }', root, "lezTestAtOpen")
    root.backend.isWalletOpenChanged.connect(seen, function () {
      if (!root.backend.isWalletOpen || seen.atOpen !== "") return
      seen.atOpen = JSON.stringify({ network: root.backend.networkKey, channel: root.backend.depositChannelId })
      d.updateStack(true)
    })
    return true
  })()`);
  await probe(app, `backend.ask("lez.choose_deposit_account", "{}")`);
  await choose(app, "lez.choose_deposit_account", APP);
  await app.waitFor(async () => {
    if (await wallet(app, "root.backend.depositRequest") === "") throw new Error("not taken yet");
  }, { timeout: 20000, interval: 250, description: "the request, held" });
  expectEqual(await wallet(app, "receiveDepositDialog.visible"), false, "the dialog with no wallet open");

  await wallet(app, `root.backend.createNew("ui-tests-passphrase", root.backend.localhostUrl, "${CHANNEL}"), true`);
  let atOpen = "";
  await app.waitFor(async () => {
    atOpen = await named(app, "lezTestAtOpen", "atOpen");
    if (!atOpen) throw new Error("not open yet");
  }, { timeout: 180000, interval: 500, description: "the wallet made and open" });
  const s = JSON.parse(atOpen);
  expectEqual(s.network, "local", "the network when the wallet read as open");
  expectEqual(s.channel, CHANNEL, "the deposit channel when the wallet read as open");
  await app.waitFor(async () => {
    if (await wallet(app, "receiveDepositDialog.visible") !== true)
      throw new Error(`not shown; the probe: ${await probe(app, "backend.outcome")}`);
  }, { timeout: 20000, interval: 250, description: "the Receive a deposit dialog" });
  await named(app, "receiveDepositCancel", "clicked()");
  expectEqual((await probeAnswer(app)).outcome, "error: cancelled", "the probe's outcome");
});

test("intents: a new wallet, with a public account", async (app) => {
  await app.waitFor(async () => {
    if (await wallet(app, "root.backend.isWalletOpen && root.publicAccountModel.rowCount() > 0") !== true)
      throw new Error("no open wallet with a public account");
  }, { timeout: 180000, interval: 1000, description: "the wallet made and open, with a public account" });
  // Made behind the welcome screen's back: show the app, as its own create flow does once the
  // phrase is acknowledged. A deposit request waits until then.
  await wallet(app, "(function () { d.updateStack(d.isWalletOpen); return true })()");
  await app.waitFor(async () => {
    if (await wallet(app, "d.appShown && root.networkKey === 'local'") !== true) throw new Error("not shown yet");
  }, { timeout: 20000, interval: 250, description: "the app shown, on Local" });
  // Local ships no deposit channel; one an earlier run saved is cleared.
  await wallet(app, `(root.backend.setDepositChannel(""), true)`);
  await app.waitFor(async () => {
    if (await wallet(app, "root.backend.depositChannelId") !== "") throw new Error("a channel is set");
  }, { timeout: 10000, interval: 250, description: "no channel for Local" });
});

// With the wallet open the dialog shows the request and the account it would be paid from. The
// balance isn't read here (Local has no sequencer): "Checking balance…", and Prepare payment stays
// off until it is (G2, G8). A dialog that thinks otherwise is refused by the backend all the same.
test("intents: with the wallet open the dialog names the account it pays from; Prepare waits for its balance", async (app) => {
  await wallet(app, `root.currentTab = "balance"`);
  await askToPay(app, { to: B58, amount: "5" });
  const id = await payDialog(app);
  if (/^A payment request is waiting/.test(await wallet(app, "d.noticeMessage"))) throw new Error("the waiting line, with the wallet open");
  const funds = JSON.parse(await wallet(app, "JSON.stringify(root.backend.paymentFunds)"));
  expectEqual(funds.request, id, "the funds' request");
  expectEqual(funds.state, "checking", "the funds, balance unread");
  if (!/^[0-9a-f]{64}$/.test(funds.accountId)) throw new Error(`the account: ${funds.accountId}`);
  const s = await payShown(app);
  if (!s.payer) throw new Error("no Pays from line");
  expectEqual(s.balance, "Checking balance\u2026", "the balance line");
  expectEqual(await prepareEnabled(app), false, "Prepare payment, balance unread");
  await named(app, "lezPayReqPrepare", "clicked()");
  // The dialog told it there is enough: the backend reads its own funds, and prepares nothing.
  await wallet(app, `paymentRequestDialog.funds = { request: "${id}", state: "enough", accountId: "${funds.accountId}",
      name: "", balance: "9000000000" }`);
  expectEqual(await prepareEnabled(app), true, "Prepare payment, told there is enough");
  await named(app, "lezPayReqPrepare", "clicked()");
  await new Promise((r) => setTimeout(r, 1500));
  expectEqual(await wallet(app, "root.backend.paymentRequest.state"), "shown", "the request, not prepared");
  expectEqual(await wallet(app, "paymentRequestDialog.visible"), true, "the dialog stays");
  // Not enough: says how much there is; Prepare stays off, Dismiss on.
  await wallet(app, `paymentRequestDialog.funds = { request: "${id}", state: "short", accountId: "${funds.accountId}",
      name: "", balance: "1500000000" }`);
  expectEqual((await payShown(app)).balance, "Not enough TestToken (you have 1.5\u00A0TestToken)", "the short line");
  expectEqual(await prepareEnabled(app), false, "Prepare payment, not enough");
  expectEqual(await named(app, "lezPayReqDismiss", "enabled"), true, "Dismiss");
  await wallet(app, "paymentRequestDialog.funds = Qt.binding(function () { return root.backend.paymentFunds })");
  await named(app, "lezPayReqDismiss", "clicked()");
  await dialogClosed(app);
  expectEqual(await wallet(app, "JSON.stringify(root.backend.paymentFunds)"), "{}", "no funds without a request");
});

// The first public account's id (hex), from Send's From list.
async function firstPublicAccount(app) {
  await wallet(app, `root.currentTab = "send"`);
  let id = "";
  await app.waitFor(async () => {
    id = await named(app, "lezSendFrom", "fromCombo.count > 0 ? String(fromCombo.valueAt(0)) : ''");
    if (!/^[0-9a-f]{64}$/.test(id)) throw new Error(`no public account yet: ${id}`);
  }, { timeout: 20000, interval: 250, description: "a public account" });
  return id;
}

// A deposit without a channel goes wherever the Blockchain app's own channel points, which on
// any network but its own never arrives here: the request is refused, and the view says why.
// Refused failed: a provider can't answer unavailable, which intents_module keeps for itself.
test("intents: lez.choose_deposit_account without a deposit channel is refused, and a notice says so", async (app) => {
  await probe(app, `backend.ask("lez.choose_deposit_account", "{}")`);
  await choose(app, "lez.choose_deposit_account", APP);
  expectEqual((await probeAnswer(app)).outcome, "error: failed", "the probe's outcome");
  expectEqual(await wallet(app, "receiveDepositDialog.opened"), false, "the account dialog");
  expectEqual(await wallet(app, "root.backend.depositRequest"), "", "nothing left waiting");
  const notice = await wallet(app, "d.noticeMessage");
  if (!new RegExp(`${PROBE} asked for an account to deposit into, but no deposit channel is set for Local`).test(notice))
    throw new Error(`no refusal shown: ${notice}`);
});

test("intents: blockchain.bridge isn't asked without a deposit channel", async (app) => {
  const n = await deliveries(app);
  const account = await firstPublicAccount(app);
  await wallet(app, `bridgeIn.request("${account}", "Savings")`);
  await app.waitFor(async () => {
    const note = await wallet(app, "bridgeIn.note");
    if (!/the deposit channel/.test(note)) throw new Error(note);
  }, { timeout: 10000, interval: 250, description: "the no-target note" });
  await new Promise((r) => setTimeout(r, 1000));
  expectEqual(await deliveries(app), n, "deliveries to the probe");
});

test("intents: Local's deposit channel, set in Settings", async (app) => {
  await wallet(app, `(root.backend.setDepositChannel("${CHANNEL}"), true)`);
  await app.waitFor(async () => {
    if (await wallet(app, "root.backend.depositChannelId") !== CHANNEL) throw new Error("not yet");
  }, { timeout: 10000, interval: 250, description: "the channel" });
});

// The first public account's id (hex), from the dialog's own picker.
async function pickerAccount(app) {
  return named(app, "receiveDepositAccount", "String(currentValue || '')");
}

test("intents: lez.choose_deposit_account, the person picks an account, the answer carries its deposit code", async (app) => {
  await probe(app, `backend.ask("lez.choose_deposit_account", "{}")`);
  await choose(app, "lez.choose_deposit_account", APP);
  await app.waitFor(async () => {
    const s = JSON.parse(await wallet(app, `JSON.stringify({ shown: depositPrompt.shown, opened: receiveDepositDialog.opened, who: receiveDepositDialog.requesterName })`));
    if (!s.opened || !s.shown) throw new Error(JSON.stringify(s));
    expectEqual(s.who, PROBE, "the asking app, named without _backend");
  }, { timeout: 20000, interval: 250, description: "the Receive a deposit dialog" });
  const account = await pickerAccount(app);
  if (!/^[0-9a-f]{64}$/.test(account)) throw new Error(`the picker's account: ${account}`);
  picked = account;
  await named(app, "receiveDepositConfirm", "clicked()");
  const { outcome, data } = await probeAnswer(app);
  expectEqual(outcome, "ok", "the probe's outcome");
  expectEqual(data.account_id_hex, account, "the account picked");
  expectEqual(data.account_id, base58(account), "its base58 id");
  if (!/^[0-9a-f]{64}$/.test(data.key_commitment_hex)) throw new Error(`key commitment: ${data.key_commitment_hex}`);
  expectEqual(data.deposit_code, base58("010000" + data.key_commitment_hex), "the deposit code");
  // Local's channel, as set in Settings.
  expectEqual(data.channel_id, CHANNEL, "the channel");
  await app.waitFor(async () => {
    if (await wallet(app, "receiveDepositDialog.opened || depositPrompt.shown.length > 0") !== false)
      throw new Error("still on screen");
  }, { timeout: 10000, interval: 250, description: "the dialog to close" });
});

test("intents: lez.choose_deposit_account, closing the dialog answers cancelled", async (app) => {
  await probe(app, `backend.ask("lez.choose_deposit_account", "{}")`);
  await choose(app, "lez.choose_deposit_account", APP);
  await app.waitFor(async () => {
    if (await wallet(app, "receiveDepositDialog.opened") !== true) throw new Error("not open");
  }, { timeout: 20000, interval: 250, description: "the dialog" });
  await named(app, "receiveDepositCancel", "clicked()");
  expectEqual((await probeAnswer(app)).outcome, "error: cancelled", "the probe's outcome");
  expectEqual(await wallet(app, "root.backend.depositRequest"), "", "nothing left waiting");
});

test("intents: blockchain.bridge carries this wallet's public account, its name, its deposit code and the channel", async (app) => {
  const n = await deliveries(app);
  await probe(app, `backend.answerWith("", "{}")`);
  const account = picked;
  if (!/^[0-9a-f]{64}$/.test(account)) throw new Error(`no public account from the deposit test: ${account}`);
  await wallet(app, `bridgeIn.request("${account}", "Savings")`);
  await choose(app, "blockchain.bridge", PROBE);
  const d = await delivered(app, n + 1);
  expectEqual(d.intent, "blockchain.bridge", "the intent delivered");
  expectEqual(d.requester, `${APP}_backend`, "the requester");
  expectEqual(d.params.account_id_hex, account, "the recipient");
  expectEqual(d.params.deposit_code, base58("010000" + d.params.key_commitment_hex), "the deposit code");
  expectEqual(d.params.label, "Savings", "the account's name");
  expectEqual(d.params.channel_id, CHANNEL, "the channel");
  await app.waitFor(async () => {
    const note = await wallet(app, "bridgeIn.note");
    if (!/Opened in the Blockchain app/.test(note)) throw new Error(note);
  }, { timeout: 20000, interval: 250, description: "the opened note" });
});

test("intents: lez.transfers.request shows every detail in the dialog; Dismiss fills in nothing", async (app) => {
  await wallet(app, `root.currentTab = "balance"`);
  await askToPay(app, { to: B58, amount: "5", label: "Donate to Logos EcoDev" });
  await payDialog(app);
  expectEqual((await probeAnswer(app)).outcome, "ok", "the probe's outcome");
  const s = await payShown(app);
  expectEqual(s.title, "Payment request", "the title");
  expectEqual(s.from, `From ${PROBE}`, "where it came from, as Basecamp names the app");
  expectEqual(s.replaced, "", "no replaced notice");
  expectEqual(s.to, B58, "the recipient, in full");
  expectEqual(s.kind, "Public account", "its kind");
  expectEqual(s.keys, "", "no keys");
  expectEqual(s.amount, "5 TestToken", "the amount");
  expectEqual(s.note, "\u201CDonate to Logos EcoDev\u201D", "the note, quoted");
  expectEqual(s.nothingSent, "Nothing is sent until you press Send on the next screen.", "the promise");
  if (!s.payer) throw new Error("no Pays from line");
  expectEqual(s.prepare, "Prepare payment", "the primary button");
  expectEqual(s.dismiss, "Dismiss", "the other");
  expectEqual(await named(app, "lezPayReqTo", "wrapMode === TextEdit.WrapAnywhere"), true, "the id wraps");
  await named(app, "lezPayReqDismiss", "clicked()");
  await dialogClosed(app);
  expectEqual(await wallet(app, "JSON.stringify(root.backend.paymentRequest)"), "{}", "the request");
  expectEqual(await wallet(app, "root.currentTab"), "balance", "the tab, unchanged");
  const f = await sendForm(app);
  expectEqual(f.to, "", "To");
  expectEqual(f.amount, "", "Amount");
  // Answered once, when the dialog showed it: nothing more after the dismiss.
  expectEqual(await probe(app, "backend.outcome"), "ok", "the probe's outcome after Dismiss");
});

// No amount: the Local wallet here can't read a balance, and an amount would keep Prepare off.
test("intents: a private recipient's keys show shortened, in full on request; Prepare payment opens Shielded", async (app) => {
  await askToPay(app, { to: KEYS });
  await payDialog(app);
  let s = await payShown(app);
  expectEqual(s.kind, "Private account", "its kind");
  expectEqual(s.to, "", "no Base58 line");
  if (!s.keys.includes("abababab") || !s.keys.includes("\u2026") || s.keys.length > 120)
    throw new Error(`the shortened keys: "${s.keys}"`);
  expectEqual(s.keysFull, "", "the full keys, until asked for");
  await named(app, "lezPayReqShowKeys", "clicked()");
  s = await payShown(app);
  if (!s.keysFull.includes(NPK) || !s.keysFull.includes(VPK)) throw new Error("the full keys aren't shown in full");
  expectEqual(await prepareEnabled(app), true, "Prepare payment, no amount to check");
  await named(app, "lezPayReqPrepare", "clicked()");
  await dialogClosed(app);
  await app.waitFor(async () => {
    const f = await sendForm(app);
    if (f.to !== KEYS) throw new Error(JSON.stringify(f).slice(0, 200));
  }, { timeout: 10000, interval: 250, description: "Send, filled in" });
  const f = await sendForm(app);
  expectEqual(await wallet(app, "root.currentTab"), "send", "the tab");
  expectEqual(f.type, 2, "Shielded");
  expectEqual(f.amount, "", "the amount");
  await named(app, "lezPaymentRequestDismiss", "clicked()");
});

test("intents: a request without an amount says you'll enter it, and leaves Amount empty", async (app) => {
  await askToPay(app, { to: B58 });
  await payDialog(app);
  const s = await payShown(app);
  expectEqual(s.amount, "Not set, you'll enter it", "the amount");
  expectEqual(s.note, "", "no note");
  expectEqual(await prepareEnabled(app), true, "Prepare payment, no amount to check");
  const payer = await wallet(app, "root.backend.paymentFunds.accountId");
  await named(app, "lezPayReqPrepare", "clicked()");
  await dialogClosed(app);
  await app.waitFor(async () => {
    const f = await sendForm(app);
    if (f.to !== B58 || f.type !== 0) throw new Error(JSON.stringify(f));
  }, { timeout: 10000, interval: 250, description: "Send, filled in" });
  expectEqual((await sendForm(app)).amount, "", "Amount");
  expectEqual((await sendForm(app)).from, payer, "From: the account the dialog named");
  await named(app, "lezPaymentRequestDismiss", "clicked()");
});

test("intents: a note with markup is shown as text, never rendered", async (app) => {
  const label = "<b>URGENT</b> <a href='x'>pay</a>";
  await askToPay(app, { to: B58, amount: "2", label });
  await payDialog(app);
  expectEqual((await payShown(app)).note, `\u201C${label}\u201D`, "the note, as written");
  expectEqual(await named(app, "lezPayReqNote", "textFormat === Text.PlainText"), true, "plain text");
  await named(app, "lezPayReqDismiss", "clicked()");
  await dialogClosed(app);
});

// A newer request takes the place of the one on screen: the dialog stays, with the newer one's
// details and a line saying so. The older was answered shown already; the newer is, now.
test("intents: a newer request replaces the one in the dialog, which says so", async (app) => {
  await askToPay(app, { to: B58, amount: "5" });
  const first = await payDialog(app);
  expectEqual((await probeAnswer(app)).outcome, "ok", "the first, answered");
  await askToPay(app, { to: B58, amount: "7", label: "Replacement request" });
  await app.waitFor(async () => {
    const id = await payDialog(app);
    if (id === first) throw new Error("still the first");
  }, { timeout: 20000, interval: 250, description: "the newer request in the dialog" });
  const s = await payShown(app);
  expectEqual(s.replaced, "A newer request replaced the previous one.", "the replaced line");
  expectEqual(s.amount, "7 TestToken", "the newer amount");
  expectEqual((await probeAnswer(app)).outcome, "ok", "the newer, answered");
  await named(app, "lezPayReqDismiss", "clicked()");
  await dialogClosed(app);
});

// One that doesn't decode never shows the dialog: answered bad_request, and a notice names the part.
test("intents: a request that doesn't decode shows no dialog, and a notice says which part", async (app) => {
  await askToPay(app, { to: "3cpvoZKJ28f1CDBboEmfEXMVVMcSQzBhTEMtecGWQ6v", amount: "5" });  // 31 bytes
  expectEqual((await probeAnswer(app)).outcome, "error: bad_request", "the probe's outcome");
  await new Promise((r) => setTimeout(r, 500));
  expectEqual(await wallet(app, "paymentRequestDialog.visible"), false, "the dialog");
  const notice = await wallet(app, "d.noticeMessage");
  if (!/payment request couldn't be opened: the recipient/.test(notice)) throw new Error(`the notice: "${notice}"`);
  expectEqual((await sendForm(app)).to, "", "To");
});

// A send running: the dialog doesn't cover it; the request waits, unanswered, and shows once the
// send has ended.
test("intents: a request that comes during a send waits for the send to end", async (app) => {
  await wallet(app, "sendFlow.busy = true");
  try {
    await askToPay(app, { to: B58, amount: "3" });
    await app.waitFor(async () => {
      if (await wallet(app, "root.backend.paymentRequest.state || ''") !== "waiting") throw new Error("not taken");
    }, { timeout: 20000, interval: 250, description: "the request, waiting" });
    await new Promise((r) => setTimeout(r, 1000));
    expectEqual(await wallet(app, "paymentRequestDialog.visible"), false, "the dialog during the send");
    expectEqual(await probe(app, "backend.outcome"), "waiting", "the probe, during the send");
  } finally {
    await wallet(app, "sendFlow.busy = false");
  }
  await payDialog(app);
  expectEqual((await probeAnswer(app)).outcome, "ok", "answered once shown");
  await named(app, "lezPayReqDismiss", "clicked()");
  await dialogClosed(app);
});

// ---- prefer: how the requester would like to be paid ----

// It only steers the paying side, and the dialog says what was asked.
test("intents: a request's preferred payment type shows in the dialog", async (app) => {
  await askToPay(app, { to: B58, amount: "5", prefer: "public" });
  await payDialog(app);
  expectEqual((await payShown(app)).prefer, "Asks for a public payment", "public");
  await named(app, "lezPayReqDismiss", "clicked()");
  await dialogClosed(app);
  await askToPay(app, { to: B58, amount: "5", prefer: "private" });
  const id = await payDialog(app);
  if (!/^Asks for a private payment/.test((await payShown(app)).prefer)) throw new Error("no private line");
  expectEqual(await wallet(app, "root.backend.paymentRequest.prefer"), "private", "the request's prefer");
  // No private account can cover it: the usual account pays, and the line says why.
  await wallet(app, `paymentRequestDialog.funds = { request: "${id}", state: "enough", accountId: "${"ab".repeat(32)}",
      name: "", balance: "9000000000", fromPrivate: false, preferUnmet: "short" }`);
  expectEqual((await payShown(app)).prefer, "Asks for a private payment: your private account can't cover it", "short");
  await wallet(app, `paymentRequestDialog.funds = { request: "${id}", state: "enough", accountId: "${"ab".repeat(32)}",
      name: "", balance: "9000000000", fromPrivate: false, preferUnmet: "none" }`);
  expectEqual((await payShown(app)).prefer, "Asks for a private payment: you have no private account", "none");
  await wallet(app, "paymentRequestDialog.funds = Qt.binding(function () { return root.backend.paymentFunds })");
  await named(app, "lezPayReqDismiss", "clicked()");
  await dialogClosed(app);
  await askToPay(app, { to: B58 });
  await payDialog(app);
  expectEqual((await payShown(app)).prefer, "", "no preference, no line");
  await named(app, "lezPayReqDismiss", "clicked()");
  await dialogClosed(app);
});

test("intents: a prefer this app doesn't know is refused, and no dialog shows", async (app) => {
  await askToPay(app, { to: B58, amount: "5", prefer: "bogus" });
  expectEqual((await probeAnswer(app)).outcome, "error: bad_request", "the probe's outcome");
  await new Promise((r) => setTimeout(r, 500));
  expectEqual(await wallet(app, "paymentRequestDialog.visible"), false, "the dialog");
  const notice = await wallet(app, "d.noticeMessage");
  if (!/payment request couldn't be opened: it asks for a kind of payment this app doesn't know/.test(notice))
    throw new Error(`the notice: "${notice}"`);
});

test("intents: a LEZ Code is refused with its own reason, and no dialog shows", async (app) => {
  await askToPay(app, { to: "tlez1qypqxpq9qcrsszg2pvxq6rs0zqg3yyc5z5tpwxqergd3c8g7rusqz8kfhm", amount: "5" });
  expectEqual((await probeAnswer(app)).outcome, "error: bad_request", "the probe's outcome");
  await new Promise((r) => setTimeout(r, 500));
  expectEqual(await wallet(app, "paymentRequestDialog.visible"), false, "the dialog");
  expectEqual(await wallet(app, "d.noticeMessage"), "This wallet can't pay this kind of address yet. Update the LEZ App.", "the notice");
});

// ---- Request payment: a link to be paid into one of your own accounts ----

const LINK_PREFIX = "basecamp://intent/lez.transfers.request?p=";
function linkParams(link) {
  if (!link.startsWith(LINK_PREFIX)) throw new Error(`not a payment link: "${link.slice(0, 80)}"`);
  const p = link.slice(LINK_PREFIX.length);
  if (/[=+/]/.test(p)) throw new Error(`not base64url: ${p.slice(0, 80)}`);
  return JSON.parse(Buffer.from(p, "base64url").toString("utf8"));
}
const UNADMITTED = "This account can't take a first public payment yet. Request to your private account instead, or bring funds in first (a bridge deposit).";
const UNCHECKED = "Couldn't check this account with the network, so there's no link yet. Check your connection and try again.";
// The dialog's account, its link line's error and its two ways on.
async function linkState(app) {
  return JSON.parse(await wallet(app, `JSON.stringify({ accountId: paymentLinkDialog.accountId, isPublic: paymentLinkDialog.isPublic, link: paymentLinkDialog.link, asked: paymentLinkDialog.asked })`));
}
async function linkWays(app) {
  return {
    error: await named(app, "lezPayLinkFieldForm", "error"),
    usePrivate: await named(app, "lezPayLinkUsePrivate", "visible ? text : ''"),
    retry: await named(app, "lezPayLinkRetry", "visible ? text : ''"),
    copy: await named(app, "lezPayLinkCopy", "enabled"),
    qr: await named(app, "lezPayLinkQr", "visible"),
  };
}

test("intents: Request payment makes a link only to an account that can be paid, and the request side reads it back the same", async (app) => {
  const account = await firstPublicAccount(app);
  // A private account to request to instead.
  await wallet(app, `root.backend.createAccountPrivate(), true`);
  let priv = "";
  await app.waitFor(async () => {
    await wallet(app, `root.backend.refreshAccounts(), true`);
    priv = await wallet(app, `root.privateAccountModel.rowCount() > 0 ? String(root.privateAccountModel.data(root.privateAccountModel.index(0, 0), 258)) : ""`);
    if (!/^[0-9a-f]{64}$/.test(priv)) throw new Error(`no private account yet: ${priv}`);
  }, { timeout: 30000, interval: 1000, description: "a private account" });

  await evalOn(app, "openAccountId", undefined, `(function () { root.currentTab = "balance"; appView.openAccountId = "${account}"; return true })()`);
  await app.waitFor(async () => {
    if (await named(app, "lezAccountPage", "visible") !== true) throw new Error("not open");
  }, { timeout: 10000, interval: 250, description: "the account page" });
  expectEqual(await named(app, "lezAccountPageRequestPayment", "text"), "Request payment", "the button");
  await named(app, "lezAccountPageRequestPayment", "clicked()");
  await app.waitFor(async () => {
    if (await wallet(app, "paymentLinkDialog.opened") !== true) throw new Error("not open");
  }, { timeout: 10000, interval: 250, description: "the Request payment dialog" });

  // A public account, and no sequencer here to say whether the chain has it: no link (fail closed).
  let w = null;
  await app.waitFor(async () => {
    w = await linkWays(app);
    if (w.error !== UNCHECKED) throw new Error(`the error: "${w.error}"`);
  }, { timeout: 20000, interval: 250, description: "admission unknown" });
  expectEqual((await linkState(app)).link, "", "no link while admission is unknown");
  expectEqual(w.copy, false, "Copy, with no link");
  expectEqual(w.qr, false, "the QR code, with no link");
  expectEqual(w.retry, "Check again", "the way on: check again");
  expectEqual(w.usePrivate, "", "no Use private account for an unknown admission");
  const before = (await linkState(app)).asked;
  await named(app, "lezPayLinkRetry", "clicked()");
  await app.waitFor(async () => {
    if ((await linkState(app)).asked <= before) throw new Error("not asked again");
  }, { timeout: 10000, interval: 250, description: "Check again asks again" });
  expectEqual(await named(app, "lezPayLinkSafety", "visible ? text : ''"),
    "Anyone with this link can ask you to be paid this amount. It can't take money from you.", "the line");
  expectEqual(await named(app, "lezPayLinkPrefer", "currentText"), "No preference", "the default type");

  await named(app, "lezPayLinkAmount", `text = "5.50"`);
  await named(app, "lezPayLinkNote", `text = "  Rent  "`);
  await named(app, "lezPayLinkPrefer", "currentIndex = 2");
  expectEqual(await named(app, "lezPayLinkPrefer", "currentText"), "Private", "the type picked");
  await app.waitFor(async () => {
    if ((await linkWays(app)).error !== UNCHECKED) throw new Error("not answered");
  }, { timeout: 10000, interval: 250, description: "the fields' answer" });

  // Never admitted (the backend's answer, set here: this test network has no sequencer to give
  // it): no link, and one way on, to the person's private account, keeping what is filled in.
  await wallet(app, `(paymentLinkDialog.wrong = "unadmitted", paymentLinkDialog.privateAccountId = "${priv}", true)`);
  w = await linkWays(app);
  expectEqual(w.error, UNADMITTED, "the never-admitted line");
  expectEqual(w.usePrivate, "Use private account", "the way on");
  expectEqual(w.retry, "", "no Check again for an answer");
  await named(app, "lezPayLinkUsePrivate", "clicked()");
  let link = "";
  await app.waitFor(async () => {
    const st = await linkState(app);
    if (st.isPublic !== false || st.accountId !== priv) throw new Error(`not switched: ${JSON.stringify(st)}`);
    link = st.link;
    if (!link) throw new Error("no link yet");
  }, { timeout: 20000, interval: 250, description: "the dialog on the private account, with a link" });
  const p = linkParams(link);
  expectEqual(JSON.stringify(Object.keys(p).sort()), JSON.stringify(["amount", "label", "prefer", "to"]), "the link's keys");
  expectEqual(p.amount, "5.5", "the amount, kept");
  expectEqual(p.label, "Rent", "the note, kept and trimmed");
  expectEqual(p.prefer, "private", "the type, kept");
  const keys = JSON.parse(p.to);
  const own = JSON.parse(await wallet(app, `String(root.privateAccountModel.data(root.privateAccountModel.index(0, 0), 262))`));
  expectEqual(keys.nullifier_public_key, own.nullifier_public_key, "paid at the account's own keys");
  expectEqual(keys.viewing_public_key, own.viewing_public_key, "its viewing key");
  w = await linkWays(app);
  expectEqual(w.error, "", "no error on a private account");
  expectEqual(w.copy, true, "Copy, with a link");
  expectEqual(await named(app, "lezPayLinkCopy", "value"), link, "Copy copies the link");
  if (!/privately, at its receiving keys$/.test(await named(app, "lezPayLinkAccount", "text"))) throw new Error("the account line");

  // What the request side would refuse makes no link, and the field says why.
  await named(app, "lezPayLinkAmount", `text = "0"`);
  await app.waitFor(async () => {
    if (!(await named(app, "lezPayLinkAmountForm", "error"))) throw new Error("no amount error");
    if ((await linkState(app)).link) throw new Error("a link");
  }, { timeout: 10000, interval: 250, description: "no link for an amount of 0" });
  await named(app, "lezPayLinkAmount", `text = "5.5"`);
  await named(app, "lezPayLinkNote", `text = "pay ‮me"`);
  await app.waitFor(async () => {
    if (!(await named(app, "lezPayLinkNoteForm", "error"))) throw new Error("no note error");
    if ((await linkState(app)).link) throw new Error("a link");
  }, { timeout: 10000, interval: 250, description: "no link for a note with a direction override" });
  await named(app, "lezPayLinkNote", `text = "Rent"`);
  await app.waitFor(async () => {
    link = (await linkState(app)).link;
    if (!link || linkParams(link).label !== "Rent") throw new Error("no link");
  }, { timeout: 10000, interval: 250, description: "the link again" });

  // The link, clicked: the request side shows what was asked.
  await named(app, "lezPayLinkDone", "clicked()");
  await app.waitFor(async () => {
    if (await wallet(app, "paymentLinkDialog.visible") !== false) throw new Error("still open");
  }, { timeout: 10000, interval: 250, description: "the dialog closed" });
  await askToPay(app, linkParams(link));
  await payDialog(app);
  const shown = await payShown(app);
  expectEqual(shown.amount, "5.5 TestToken", "the amount");
  expectEqual(shown.note, "“Rent”", "the note");
  if (!/^Asks for a private payment/.test(shown.prefer)) throw new Error(`the type: "${shown.prefer}"`);
  await named(app, "lezPayReqDismiss", "clicked()");
  await dialogClosed(app);
  await evalOn(app, "openAccountId", undefined, `(function () { appView.openAccountId = ""; return true })()`);
});

run();
