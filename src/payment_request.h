#pragma once

#include <QJsonObject>
#include <QString>
#include <QVector>

// lez.transfers.request's params (a payment link, or another app asking the person to pay),
// decoded to exactly what the Send form pays. Untrusted input: a link is written by anyone, so
// nothing is filled in unless every field decodes. Qt Core only, so tests/backend checks it.
namespace payment_request {

struct Request {
    // "public": a public account (to = its Base58 id, toHex = its 32 bytes as 64 lowercase hex);
    // "private": a private recipient (to = their keys JSON, lowercase hex, as Copy keys gives it).
    QString kind;
    QString to;
    QString toHex;
    // In display units, canonical ("5", "0.25"); "" when the request names none.
    QString amount;
    // The requester's own words, shown as theirs; "" when none.
    QString label;
    // How the requester would like to be paid: "public", "private", or "" for no preference. It
    // only steers the paying side; the payer can always switch.
    QString prefer;
};

// "" when `paramsJson` is a request this app can show (`out` filled), else what was wrong:
// "params" (not an object, or a key this version doesn't know), "to", "amount", "label" or
// "prefer".
QString decode(const QString& paramsJson, Request* out);

// `text` as a public account id: Base58 of exactly 32 bytes, written canonically. Its 64
// lowercase hex, else "".
QString publicAccountHex(const QString& text);

// An account Send can pay from: its id (hex), its name ("" for none), its balance in base units
// ("" while it isn't read).
struct Payer {
    QString accountId;
    QString name;
    QString balance;
};

// The account a payment request would be paid from, and whether it covers the amount.
struct Funds {
    // "checking": a balance isn't read yet; "enough" or "short" for the amount asked; "any": the
    // request names no amount, so nothing to check; "none": no public account to pay from.
    QString state;
    QString accountId;
    QString name;
    QString balance;
    // Paid from a private account (a request preferring a private payment, which it covers).
    bool fromPrivate = false;
    // Why a preferred private payment isn't the one offered: "short" (no private account holds
    // enough), "none" (no private account); "" when it is, or none was asked for.
    QString preferUnmet;
};

// For a request asking `amount` (display units, canonical; "" for none), paid from one of
// `publicAccounts`: the one Send's From list starts on, the one holding the most (the first of
// equals), or the first while any balance is unread. With `prefer` "private": the private
// account holding the most, when every private balance is read and it covers the amount (or
// holds anything, with no amount); else the public one, and preferUnmet says why.
Funds fundsFor(const QString& amount, const QVector<Payer>& publicAccounts,
               const QVector<Payer>& privateAccounts = {}, const QString& prefer = {});

// `amount` (display units, canonical) in base units: "0.25" is "250000000".
QString baseUnits(const QString& amount);

// A public account's id (64 hex) in Base58, as a request's `to` takes it; "" if it isn't one.
QString accountBase58(const QString& accountIdHex);

// The link that asks to be paid: basecamp://intent/lez.transfers.request?p=<base64url JSON>
// (section 2 of the spec), from `to` (Base58 or keys JSON), `amount`, `label` and `prefer`
// ("" for none of each). Checked by decode() itself, so it never makes a link the request side
// would refuse: "" and `wrong` set to the part ("to", "amount", "label", "prefer") then.
// Whether the chain has admitted a public account, from what lez_core answered:
// `accountJson` is get_account_public's answer (JSON when the sequencer returns the account,
// "" both when it doesn't have it and when it can't be reached), `heightBefore`/`heightAfter`
// get_current_block_height's answers around it (0 when the sequencer can't be reached).
// "yes", "no" (empty while the sequencer answered on both sides) or "unknown".
QString admission(const QString& accountJson, qint64 heightBefore, qint64 heightAfter);

// Why a link to this account can't be made yet: "" when it can (a private account, or a public
// one the chain has admitted), "unadmitted" (never admitted: lez_core can't make a first
// public transfer to it), "unchecked" (admission unknown).
QString linkRefusal(bool isPublic, const QString& admission);

QString encodeLink(const QString& to, const QString& amount, const QString& label, const QString& prefer,
                   QString* wrong);

}  // namespace payment_request
