# Payment request link for the LEZ App: spec

Status: draft, 2026-12-17. Experiment on a fork, for https://github.com/logos-blockchain/logos-execution-zone-wallet-ui/issues/62. Every design decision is listed in sections 9 to 12 so it can be questioned or overturned.

## 1. What it is

The feature is a **payment request** that can come from the web or any messenger (a link, a QR
code). A donation is one use of it, not the feature.


A link anyone can put on a web page or in chat. Clicking it opens Basecamp's LEZ App. With the
wallet locked (or not made yet) the wallet screen says a payment request is waiting, with its
amount; once the wallet is open a **Payment request** dialog shows where the request came from,
the recipient, the amount, the link's note as untrusted text, and the account it would be paid
from with its balance. **Prepare payment** (only once that balance covers the amount) opens Send
with the recipient (and, if given, the amount) filled in, From on that account; **Dismiss** fills
in nothing. The person can change any of it, reviews, and presses Send themselves. Nothing is sent
by the link.

The link may say how the requester would like to be paid (`prefer`: public or private); it only
steers which of the payer's accounts and transfer type Send starts on. The person makes such a link
for one of their own accounts with **Request payment** on its page (section 5a).

## 2. Link format

Basecamp's existing link grammar (logos-basecamp `app/links/LinkUrl.h`), no new syntax:

    basecamp://intent/lez.transfers.request?p=<base64url of a JSON object>

The JSON object (the intent's params):

| name     | type   | required | meaning |
|----------|--------|----------|---------|
| `to`     | string | yes      | the recipient, exactly as the Send form's To field takes it: a public account id in Base58 (what Receive shows), or a private recipient's keys JSON as *Copy keys* gives it. **Reserved:** a LEZ Code (below) |
| `amount` | string | no       | in display units (TestToken), a decimal string with `.` and at most 9 decimals, e.g. `"5"`, `"0.25"` |
| `label`  | string | no       | a short note from whoever made the link, e.g. `"Winter seed swap"`; shown as their words, never as an identity |
| `prefer` | string | no       | how the requester would like to be paid: `"public"` or `"private"`. The recipient's kind already decides the receiving side, so it only steers the **paying** side (section 5); the payer can always switch. Absent: no preference |

Example (public recipient, 5 TestToken, a note):

    {"to":"<Base58 account id>","amount":"5","label":"Winter seed swap"}
    -> basecamp://intent/lez.transfers.request?p=eyJ0byI6...

The person makes such a link for one of their own accounts with **Request payment** (section
5a); the app builds it exactly as above.

**Reserved for `to`: the LEZ Code.** `to` will also accept a LEZ Code: Bech32m, HRP `tlez` on
testnet (`tlez1…`) and `lez` on mainnet (`lez1…`), carrying an account's initial key (LEZ #1197,
codec in draft #1208), once lez_core can pay an initial-key recipient (lez-module#86). That is
what lets one link pay an account the chain hasn't admitted yet. This version refuses it with
its own reason (section 4), so a link made by a newer app reads as "update", not as a bad
address.

Why base64url JSON and not query pairs: that is how Basecamp links already carry params
(LinkUrl.h explains: types survive, one decoding path). A URL is at most 8192 characters
(LinkUrl), which fits a private recipient's keys (about 3.4k characters encoded).

A web page can't tell whether Basecamp is installed. The link works only where Basecamp
registered the `basecamp://` scheme (it does on first run; see Basecamp's docs).

## 3. The intent (the contract, G7)

Name: **`lez.transfers.request`** (the name #62 proposed). Provided by the LEZ App's backend
`lez_wallet_ui_backend` through intents_module, declared in `metadata.json`:

    {"intent": "lez.transfers.request", "web": true,
     "params": [{"name": "to", "type": "string", "required": true},
                {"name": "amount", "type": "string"},
                {"name": "label", "type": "string"}],
     "result": [{"name": "status", "type": "string", "required": true}]}

- `"web": true` publishes it to `basecamp://` links (IntentRegistry / intents_module derive the
  link requester's `uses` from it). Any installed app may ask for it too (app to app).
- Basecamp needs **no change**: links become intents from the requester `logos_link`, go
  through intents_module (`MainUIBackend.cpp` setSubmitter -> `shellRequest(asLink=true)`),
  face the chooser/consent, and are delivered to the provider's backend `deliver()`.

**Answer** (what the requester gets back):

- `ok` with `{"status": "shown"}` once the request is on screen: the wallet screen's waiting line
  while the wallet is locked or not made yet, else the Payment request dialog. The answer does
  not wait for the unlock, the person's choice or the send: they may dismiss it, take their
  time, change the amount or not send at all, and a link has nobody to tell anyway (Basecamp
  sends nothing back to a browser). **Changed 2026-12-17:** "shown" first meant "filled in on
  Send" (after the unlock), then "in the dialog", and now "on screen, line or dialog" (the dialog
  waits for the unlock, section 11). Same codes, same result shape, so a requester written for
  the first version reads it the same way. Why not "when the dialog opens after the unlock": Basecamp's
  link coordinator (`app/links/LinkRequestCoordinator.cpp`) keeps one link in flight until the
  provider answers and **drops any other link meanwhile** ("Another link is already being
  handled."), and shows "The link could not be completed." for any answer that is not `ok`.
  Holding the answer while the unlock waits is what dropped a second link in an earlier build, and would
  make "a newer link replaces the waiting one" unreachable from links while the wallet is
  locked; answering `cancelled` when the person closes the line or the dialog would show that
  error for a choice the person made.
- `bad_request` when the params fail validation (section 4). No dialog, nothing filled in.
- `cancelled` when a newer request replaces it, or the app closes, while it still waits to be
  shown (only during a send in progress, see section 5).
- Closing the waiting line, Dismiss, Prepare payment, or a replacement after it was shown: no
  second answer (one answer per request). The requester of a request dismissed from the line
  has `ok {status: "shown"}` and nothing more.
- A request still waiting when intents_module gives up on it (10 minutes) is dropped
  unanswered, as `lez.choose_deposit_account` does.

One request at a time: a newer one replaces the one waiting (the older is answered
`cancelled`), the one on the waiting line (the line follows the newer one), the one in the
dialog, or the one prepared (its filled values are cleared); the dialog then says "A newer
request replaced the previous one."

## 4. What is validated (G3), in the backend, before anything is shown

Refused as a whole (`bad_request`, nothing half-filled) when any of these fails:

- params is a JSON object whose keys are only `to`, `amount`, `label`, `prefer`. An unknown key is
  refused, not ignored: a newer caller may mean something by it (a sender, a mode, a memo we
  would not show) that this version would silently drop.
- `to` is a string and exactly one of:
  - **public**: Base58 (Bitcoin alphabet) that decodes to exactly **32 bytes** and re-encodes
    to the same text (no extra leading `1`s, no whitespace). This is the account id the
    wallet's `transfer_public` / `transfer_deshielded` take (64 hex after decoding).
  - **private keys**: a JSON object with exactly the keys `nullifier_public_key` (64 hex
    characters, 32 bytes) and `viewing_public_key` (2368 hex characters, 1184 bytes, the
    ML-KEM-768 key length lez_core requires: `VIEWING_PUBLIC_KEY_LEN` in
    logos-execution-zone-module `src/lez_core_module.cpp`). Hex digits only, no `0x`.
    This is what `transfer_private` / `transfer_shielded` take as `to_keys_json`.
- `amount`, when present: a string matching `^[0-9]+(\.[0-9]{1,9})?$`, greater than zero,
  and at most u128 in base units (the wallet's own `amountToLe16Hex` limit).
- `label`, when present: a string, 1 to 64 characters after trimming, with no control,
  format (bidi overrides, zero-width), surrogate, private-use or unassigned characters.
- `prefer`, when present: exactly the string `"public"` or `"private"`. Anything else (another
  word, another case, `""`, a number, `null`) is refused: a preference this version doesn't know
  may mean something it would silently drop.
- A `to` that is neither of the two above but starts with `lez1` or `tlez1` (either case, as
  Bech32m allows) is a LEZ Code: refused with its own reason, `lez_code`, not `to`. The requester
  gets `bad_request` as for any refusal; the person sees "This wallet can't pay this kind of
  address yet. Update the LEZ App." Base58 has no lowercase L, so a lowercase code never reads
  as an account id; an upper case one is only taken as a code once it didn't decode as one.

The view checks the same on its side (the To field's existing rules) and the backend
checks again when the person sends (the existing transfer slots), so a link can't reach a
send the form itself would not allow.

## 5. What the person sees

1. Clicks the link. Basecamp comes forward and asks which app should handle it (the chooser
   always applies to links). The LEZ App's backend gets the request and decodes it (section 4).
2. **A request that decodes** is put on screen at once and answered `ok {status: shown}` then.
   - **Wallet locked or not made yet**: no dialog. The wallet screen's notice line (the bottom
     toast, kept up) says "A payment request is waiting: 5 TestToken. Unlock to review it." (no
     amount: "A payment request is waiting. Unlock to review it."; no wallet yet: "... Set up
     your wallet to review it."). Its × dismisses the request without unlocking (no second
     answer). A newer request replaces it, and the line updates to the newer one.
   - **Wallet open** (straight away, or once unlocked or set up): the **Payment request** dialog
     (LogosDialog; a bottom sheet at a phone's width) shows, top to bottom:
   - title "Payment request";
   - where it came from: "From a link. Basecamp can't tell who made it." or "From <App>" (the
     app name the host attests);
   - "A newer request replaced the previous one." when it took the place of another;
   - **To**: a public recipient's Base58 id in full (wraps anywhere, selectable, copy button)
     and "Public account"; or for private keys, "Private account" with both keys shortened
     (first and last 8 hex digits), "Show full keys" to see them in full (selectable), and a
     copy button for the keys JSON;
   - **Amount**: "<n> TestToken", or "Not set, you'll enter it";
   - with `prefer`: "Asks for a public payment", or "Asks for a private payment", followed by
     ": your private account can't cover it" or ": you have no private account" when the
     private payment isn't the one offered;
   - **Pays from**: the public account Send's From list starts on (the one holding the most,
     the first of equals; the first while any balance is unread), as the From list names it
     ("<name>  ·  <short address>"); with `prefer: "private"`, the private account holding the
     most when every private balance is read and it covers the amount (or holds anything, with
     no amount), marked "(private)", else the public one. Under it "<balance> available", "Checking balance…"
     while it isn't read, or "Not enough TestToken (you have <balance>)" in the error colour when
     it is below the amount. "No public account to pay from" when there is none;
   - **Note** (only with a label): the label in quotes, `Text.PlainText`, so markup shows as
     written;
   - "Nothing is sent until you press Send on the next screen.";
   - buttons **Dismiss** (secondary, always on) and **Prepare payment** (primary; the label is
     one string, `prepareText` in `PaymentRequestDialog.qml`). Prepare payment is on only when
     the balance is read and covers the amount, or the request names no amount (nothing to
     check); off while "Checking balance…", when it is short, and with no public account (G2,
     G8). The backend decides it again from its own funds when pressed, whatever the dialog
     showed.
3. **Dismiss** (or Escape, a press outside, a sheet dragged down): the dialog closes, nothing is
   filled in, nothing more is answered. If the wallet closes while the dialog is up, the dialog
   goes without dismissing, and the waiting line is back.
4. **Prepare payment**: the request becomes "prepared" in the backend, paying from the account
   the dialog named, and the app switches to **Send**: transfer type Public for a public
   recipient, Shielded for private keys (a public balance pays it); paid from a private account
   (a request preferring a private payment, which it covers): Deshielded for a public recipient,
   Private for keys. The person can switch to the other type that pays the same kind of
   recipient and the recipient stays filled in; **To** and
   **Amount** filled in, Amount editable; **From** on the account the dialog named (the person
   can change it). A request never picks the sender: the wallet's own default (largest public
   balance) does, and the dialog said which.
   - Above the form, a short notice "Filled in from a payment request" with **Dismiss**, which
     clears what the request filled in. Kept (not removed) because the form can be left and
     come back to: it marks which values came from outside and gives a one-step way to clear
     them. Where it came from and the note are in the dialog, so the form no longer repeats them
     (one place less where untrusted text is drawn).
5. The fee is estimated as for any send; **amount over balance** shows the form's existing
   error ("More than this account holds") and Send stays off.
6. Pressing Send sends as any send. After a successful send the notice goes; a failed one
   keeps it, to fix and retry.
7. **Send in progress**: the dialog waits until the send ends (the request waits, unanswered),
   then shows. Chosen over "show it but hold Prepare payment" because the dialog would cover a
   real send and its result (an error included) while it is the person's money in flight, and
   Prepare would change the form under it. Cost: a second link clicked during that send meets
   Basecamp's one-link-at-a-time rule.

## 5a. Making a link: Request payment

On an account's page (Accounts, then the account), **Request payment**, a secondary button
before Send, opens the **Request payment** dialog for that account:

- "Paid into <name>  ·  <short address>" (or, for a private account, "Paid into <name>,
  privately, at its receiving keys");
- **Amount** (optional): checked with the request side's rules (section 4); "An amount over
  zero, with at most 9 decimals." otherwise;
- **Note** (optional): the same limits and character rules as `label`; "Up to 64 characters,
  without control or text-direction characters." otherwise;
- **Preferred type**: a picker, **No preference** (the default: no `prefer` key), **Public**,
  **Private**;
- **Link**: the link in a read-only field, with the design system's copy icon button at its end
  (no separate Copy link button). Empty while a field is refused;
- a QR code of the link (the design system's LogosQrCode, in the 0.4.2 runtime) when it fits a
  QR code; a private account's link carries its keys (about 3.4k characters), which no QR code
  holds: "Too long for a QR code: share the link." instead;
- "Anyone with this link can ask you to be paid this amount. It can't take money from you.";
- **Done**.

**Only for an account that can be paid.** lez_core 0.8.1 can't make a first public transfer to
a public account the chain hasn't admitted (the sender's transaction fails with "A delivery
named …, whose account is declared public but not admitted"; LEZ #1197 / #1199, lez-module#86).
So:

- **public, admitted** (it has received something, even if empty now): a link;
- **public, never admitted**: no link. The Link field says "This account can't take a first
  public payment yet. Request to your private account instead, or bring funds in first (a bridge
  deposit)." and one button, **Use private account**, switches the dialog to the person's
  (first) private account, keeping what is filled in; no button if they have none;
- **private**: a link (paid at its receiving keys, no admission involved);
- **unknown** (still asking: "Checking this account…" in the field; or no answer: "Couldn't
  check this account with the network, so there's no link yet. Check your connection and try
  again." and **Check again**): no link (G2, G8).

How admitted is told, from what lez_core 0.8.1 exposes (no guess from the balance: an admitted
account can be empty):

- the chain admits a public recipient when its state has the account:
  `admits()` = `state.get_account_by_id_ref(id).is_some() || evidence.contains(id)`
  (logos-execution-zone `lee/state_machine/src/validated_state_diff/public_backend.rs`), else
  `UnadmittedPublicActor` ("declared public but not admitted",
  `lee/state_machine/core/src/execution_state.rs`). `evidence` is the initial-key route the LEZ
  Code will use; this version doesn't take it;
- the sequencer's `getAccount` reads the same entry: `state.get_account_by_id_ref(id).cloned()`
  (`lez/sequencer/actors/executor/src/actor.rs`), and lez_core's `get_account_public` returns it
  as JSON. So **JSON from `get_account_public` = admitted**;
- an empty answer is ambiguous: lez_core maps both `AccountNotFound` and `NetworkError` to ""
  (`lez_core_module.cpp` `get_account_public`). The backend asks `get_current_block_height`
  just before and just after; both above 0 (the sequencer answered on both sides) =
  **never admitted**; anything else, or an answer that isn't a JSON object = **unknown**.
  (`payment_request::admission`, `linkRefusal`; the backend remembers admitted accounts for the
  session and asks again for the rest.)

`to` is the account's Base58 id for a public account, its receiving keys JSON (as Copy keys
gives it) for a private one. The backend builds the link (`paymentLink` slot,
`payment_request::encodeLink`): it runs the request side's own `decode` on the params and writes
back what that reads (canonical amount, trimmed note), so a link made here always decodes on the
request side to the same values (tested both ways, public and private).

Never: auto-send, a send without the person's press, anything filled in without Prepare
payment, a sender picked by the request, the label shown as who asked, the dialog over the
unlock screen.

## 6. Refusal states

| case | what happens |
|------|--------------|
| bad address / bad keys / bad amount / bad label / unknown key | answered `bad_request`; no dialog; the app shows a warning toast naming which field was wrong (our words, never the link's text); nothing filled in. A dialog or prepared request on screen goes too, so an older request is never taken for the link just clicked. Basecamp also shows its own "The link could not be completed." |
| wallet locked | no dialog; the line "A payment request is waiting: <n> TestToken. Unlock to review it." (answered shown); the dialog shows once unlocked |
| no wallet yet (onboarding) | the same, "Set up your wallet to review it."; the dialog shows once the wallet is open |
| the line's × | the request goes, wallet still closed; no second answer (the requester has `ok {status: shown}`) |
| balance not read yet | "Checking balance…"; Prepare payment off until it is (Dismiss on) |
| balance below the amount | "Not enough TestToken (you have <balance>)"; Prepare payment off (Dismiss on) |
| no amount asked | no balance check; Prepare payment on |
| no public account | "No public account to pay from"; Prepare payment off |
| Prepare payment pressed while the backend's own funds say otherwise | refused by the backend (`preparePaymentRequest` returns the funds' state); the dialog stays |
| LEZ App not installed | Basecamp's existing path: intents_module answers `not_declared`, Basecamp offers to install a catalog package whose manifest says `"web": true` for the intent (`MainUIBackend.cpp` offerInstall). Works once a release with this `provides` entry is in the catalog |
| amount over balance | the Send form's existing error; Send stays off |
| `prefer` other than `"public"` / `"private"` | answered `bad_request`; the notice says "it asks for a kind of payment this app doesn't know." |
| `prefer: "private"`, no private account covers it | the usual public account pays; the dialog says "Asks for a private payment: your private account can't cover it" (or "you have no private account") |
| Request payment with a refused amount or note | no link (field empty, copy off), the field says why |
| Request payment on a public account the chain hasn't admitted | no link, copy off, no QR; "This account can't take a first public payment yet. …"; **Use private account** when there is one |
| Request payment, admission unknown (sequencer unreachable, error answer) | "Checking this account…" while asking; then no link and "Couldn't check this account with the network, …" with **Check again** |
| `to` is a LEZ Code (`lez1…` / `tlez1…`) | answered `bad_request` (reason `lez_code`); no dialog; the notice says "This wallet can't pay this kind of address yet. Update the LEZ App." |
| a second link while the line or the dialog is up (or prepared) | the newer one replaces it; the line follows it, the dialog says "A newer request replaced the previous one." Reachable from links because the first was already answered |
| Dismiss | nothing filled in; no second answer |
| send in progress | the dialog waits until the send ends, then shows; a request replaced meanwhile is answered `cancelled` |
| app closes while a request waits | answered `cancelled` |

## 7. Guards

- G1: the link only suggests a recipient, an amount, a note and a preferred type (which only
  picks the starting account and type; the person can switch on Send); provenance is the first line
  of the dialog (a link, or the host-attested app); the note is in quotes under "Note", never
  as who asked; the person picks the sender and presses Send.
- G2: refused unless every field decodes exactly; nothing is filled in without Prepare
  payment; Prepare payment stays off until the balance is read and covers the amount, and the
  backend refuses it from its own funds whatever the view showed; the waiting/expired/replaced/dismissed states all end in "nothing filled"; a
  refused request takes an older one off the screen.
- G3: section 4, in the backend (`src/payment_request.cpp`) and in the view (To field rules);
  Request payment checks with the same `decode` before it makes a link.
- G4: the request, its state (`waiting`, `shown`, `prepared`, `refused`), `replaced`, `from`
  and its answer live in the C++ backend (`LezIntents`), exposed as the PROP `paymentRequest`;
  the account that pays it and its balance check too (`payment_request::fundsFor`, the PROP
  `paymentFunds`, recomputed as the accounts, balances and the wallet change). The dialog
  (`popups/PaymentRequestDialog.qml`) takes the request and the funds and emits
  `prepareRequested` / `dismissed`; the view forwards them to `preparePaymentRequest` /
  `dismissPaymentRequest`. Request payment: the dialog (`popups/PaymentLinkDialog.qml`) takes the
  account, the link and what was refused, and emits `linkWanted`; the backend builds the link
  (`paymentLink`).
- G5: LogosDialog, LogosNotice, LogosButton, LogosText, LogosSelectableText, LogosCopyButton,
  LogosToast as they are; Theme tokens only.
- G7: this file is the contract; name and params match #62's proposal. Same codes and result
  shape; the moment `shown` is sent is documented in section 3.
- G8: "Checking balance…" until the balance is read; never a guessed account or balance.
  Request payment: no link while admission is unknown, never "admitted" from a balance.
- G9: refusal paths covered in `tests/backend/backend_test.cpp` and, through intents_module
  and the probe app, in `tests/intents.mjs` (the waiting line, replacement under it and its
  close; dialog fields per case, Pays from, the checking and short states, Prepare refused by the
  backend, Dismiss, Prepare, replacement, refused, send in progress, `prefer` shown and refused,
  Request payment's link read back through the request side, its unknown and never-admitted
  states, Use private account, a LEZ Code refused; backend: admitted, never admitted, private,
  unknown, error answers) and `tests/narrow-width.mjs`
  (bottom sheet at a phone's width, fits); each first run failed before the implementation.

## 8. Not in scope (later)

- **The creator side emits a LEZ Code.** Request payment still writes account ids (public) and
  receiving keys (private). Once lez-module#86 (paying an initial-key recipient) and the LEZ
  Code codec (LEZ #1197, draft #1208) land, it writes the account's LEZ Code instead, so one link
  works for new and funded accounts alike, and the never-admitted refusal above goes away.

- A link carrying **both** an account id and private keys, so the payer picks (a later step of
  `prefer`).
- Answering with the tx hash after the send (#62 proposed it; useful app to app, useless for a
  link). Can be added as a second answer shape without breaking `status`.
- A `network` param (testnet/devnet). Account ids are the same on every network, so today a
  link can't say which network it means; the form shows the wallet's network.
- An `https://` fallback page for people without Basecamp.

## 9. Design decisions: the link

1. Name `lez.transfers.request` (from #62), not `lez.pay`: the issue already proposed it to the
   team, and it reads like the other intents (`blockchain.receive_address`,
   `evm.transactions.send`).
2. Link grammar: Basecamp's existing `basecamp://intent/<name>?p=<base64url JSON>`; no new
   query-pair form, so no Basecamp change.
3. No `mode` param: the recipient's kind decides which types apply (#62's open question).
4. `amount` in display units as a decimal string (#62's open question); never a JSON number.
5. The answer is `ok {status: "shown"}` when it is on screen, not after the send: Basecamp's
   link coordinator handles one link at a time until the answer, and a dismissed request would
   otherwise show Basecamp's "The link could not be completed."
6. Unknown params are refused (fail closed), unlike intents_module's own forward-compatible
   rule for undescribed params.
7. A private recipient opens on Shielded (public balance pays), not Private.
8. Label: max 64 characters, plain text only, no format characters.

## 10. Design decisions: the Payment request dialog

- A valid request shows a "Payment request" modal with all details; buttons Dismiss and **Prepare payment** (wording chosen over "Use these details", "Continue to Send", "Fill in payment"). Prepare payment fills Send; nothing is applied without that click.
- The answer moves to "the dialog shows it" (section 3), so Dismiss sends no `cancelled`: a
  Basecamp link coordinator constraint, not a preference. Overturn it only together with a
  Basecamp change (queue links, or a quiet code for a person's dismissal).
- Send in progress: the dialog waits for the send to end (section 5.7).
- The notice on Send stays, shortened to "Filled in from a payment request" + Dismiss (5.4).
- A second link dropped while the first waited for the unlock: fixed for this app, as
  the link is answered when the dialog opens. Basecamp's one-link-at-a-time rule itself is
  unchanged: any provider that holds its answer still drops other links.

## 11. Design decisions: the dialog after the unlock

- The Payment request dialog shows only once the wallet is open, never over the unlock screen.
  While locked (or not made yet), the wallet screen's notice line says a request waits, with its
  amount; its × dismisses it. A newer request still replaces it and the line follows.
- `shown` is sent when the request is first on screen, the line included, not when the dialog
  opens after the unlock (section 3). Overturn it only together with a Basecamp change (links
  queued while one waits): until then, holding the answer through the unlock brings back the dropped second link,
  makes the line's replacement unreachable from links, and a request left locked for 10 minutes
  is dropped by intents_module.
- The dialog has a **Pays from** row: the account Send starts on and its balance. Prepare payment
  waits for the balance and needs it to cover the amount (no amount: no check). The balance check
  is in the backend (`paymentFunds`), which also refuses a Prepare its funds don't allow.
- Send's From starts on the account the dialog named, so what the dialog said is what Send does.
- The amount alone is checked, not amount plus fee: the fee depends on the type and speed picked
  on Send, which shows its own "More than this account holds" and fee total there.
- `prefer` and Request payment. `prefer` ships
  in v1, optional, so a link without it reads as before; apps of the first version refuse links
  that carry it (their unknown-key rule), which is why it is in now and not later.
- Request payment's button: "Request payment", secondary, before Send on the account page
  (Accounts has no Send per row; the account page's actions are where Send is). The type is a
  three-way picker, not a switch; the link sits in a read-only field with the copy icon button
  at its end.

## 12. Design decisions: links only to accounts that can be paid

- Request payment makes a link only to an account that can receive it today: a public account the
  chain has admitted, or a private account. Never admitted: no link, the reason, and **Use private
  account**. Admission unknown: no link (fail closed).
- Admitted is what the sequencer returns, the same state entry the chain admits by (section 5a);
  never admitted is an empty answer while the sequencer answers just before and just after it.
  The one gap: a transient error on exactly that call reads as "never admitted" for that answer;
  the next change or Check again asks again, and an admitted account stays admitted once seen.
- The LEZ Code is reserved in `to` now and refused with its own reason, so links from a newer app
  read as "update the LEZ App".

