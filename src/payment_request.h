#pragma once

#include <QJsonObject>
#include <QString>
#include <QVector>

// lez.transfers.request's params (a donation link, or another app asking the person to pay),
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
};

// "" when `paramsJson` is a request this app can show (`out` filled), else what was wrong:
// "params" (not an object, or a key this version doesn't know), "to", "amount" or "label".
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
};

// For a request asking `amount` (display units, canonical; "" for none), paid from one of
// `publicAccounts`: the one Send's From list starts on, the one holding the most (the first of
// equals), or the first while any balance is unread.
Funds fundsFor(const QString& amount, const QVector<Payer>& publicAccounts);

// `amount` (display units, canonical) in base units: "0.25" is "250000000".
QString baseUnits(const QString& amount);

}  // namespace payment_request
