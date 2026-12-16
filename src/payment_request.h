#pragma once

#include <QJsonObject>
#include <QString>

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

}  // namespace payment_request
