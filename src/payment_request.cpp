#include "payment_request.h"

#include <cstring>

#include <QJsonDocument>
#include <QRegularExpression>
#include <QVector>

namespace payment_request {
namespace {

const char kAlphabet[] = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";
// What the wallet takes: an account id is 32 bytes; a private recipient's nullifier public key
// 32 bytes and viewing public key 1184 (ML-KEM-768; lez_core's VIEWING_PUBLIC_KEY_LEN).
constexpr int kAccountBytes = 32;
constexpr int kNpkBytes = 32;
constexpr int kVpkBytes = 1184;
constexpr int kTokenDecimals = 9;
constexpr int kMaxLabel = 64;
// The largest amount the wallet sends, in base units (u128).
const QString kU128Max = QStringLiteral("340282366920938463463374607431768211455");

QByteArray base58Decode(const QString& text) {
    QVector<int> bytes;  // little-endian base 256
    for (const QChar c : text) {
        const char* at = c.unicode() < 128 ? std::strchr(kAlphabet, char(c.unicode())) : nullptr;
        if (!at || *at == '\0') return {};
        int carry = int(at - kAlphabet);
        for (int& b : bytes) {
            carry += b * 58;
            b = carry & 0xff;
            carry >>= 8;
        }
        while (carry > 0) {
            bytes.append(carry & 0xff);
            carry >>= 8;
        }
    }
    QByteArray out;
    for (const QChar c : text) {
        if (c != QLatin1Char('1')) break;
        out.append(char(0));
    }
    for (int i = bytes.size() - 1; i >= 0; --i) out.append(char(bytes[i]));
    return out;
}

QString base58Encode(const QByteArray& data) {
    QVector<int> digits;  // little-endian base 58
    for (const char ch : data) {
        int carry = static_cast<unsigned char>(ch);
        for (int& d : digits) {
            carry += d * 256;
            d = carry % 58;
            carry /= 58;
        }
        while (carry > 0) {
            digits.append(carry % 58);
            carry /= 58;
        }
    }
    QString out;
    for (const char ch : data) {
        if (ch != 0) break;
        out.append(QLatin1Char('1'));
    }
    for (int i = digits.size() - 1; i >= 0; --i) out.append(QLatin1Char(kAlphabet[digits[i]]));
    return out;
}

bool isHex(const QString& s, int bytes) {
    if (s.size() != 2 * bytes) return false;
    for (const QChar c : s)
        if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f'))
              || (c >= QLatin1Char('A') && c <= QLatin1Char('F'))))
            return false;
    return true;
}

// A private recipient's keys JSON: exactly the two keys, each the exact length in hex. Written
// back compact and lowercase, as Copy keys gives it.
QString privateKeys(const QString& text) {
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return {};
    const QJsonObject o = doc.object();
    const QString npkKey = QStringLiteral("nullifier_public_key");
    const QString vpkKey = QStringLiteral("viewing_public_key");
    if (o.size() != 2 || !o.value(npkKey).isString() || !o.value(vpkKey).isString()) return {};
    const QString npk = o.value(npkKey).toString();
    const QString vpk = o.value(vpkKey).toString();
    if (!isHex(npk, kNpkBytes) || !isHex(vpk, kVpkBytes)) return {};
    const QJsonObject clean{{npkKey, npk.toLower()}, {vpkKey, vpk.toLower()}};
    return QString::fromUtf8(QJsonDocument(clean).toJson(QJsonDocument::Compact));
}

// Display units, canonical; "" unless it is a decimal over zero the wallet can send.
QString canonicalAmount(const QString& text) {
    static const QRegularExpression shape(QStringLiteral("^([0-9]+)(?:\\.([0-9]{1,9}))?$"));
    const QRegularExpressionMatch m = shape.match(text);
    if (!m.hasMatch()) return {};
    QString whole = m.captured(1);
    QString frac = m.captured(2);
    // In base units, against u128.
    QString base = whole + frac + QString(kTokenDecimals - frac.size(), QLatin1Char('0'));
    while (base.size() > 1 && base.startsWith(QLatin1Char('0'))) base.remove(0, 1);
    if (base == QLatin1String("0")) return {};
    if (base.size() > kU128Max.size() || (base.size() == kU128Max.size() && base > kU128Max)) return {};
    while (whole.size() > 1 && whole.startsWith(QLatin1Char('0'))) whole.remove(0, 1);
    while (frac.endsWith(QLatin1Char('0'))) frac.chop(1);
    return frac.isEmpty() ? whole : whole + QLatin1Char('.') + frac;
}

// The requester's words: one short line of visible characters. Controls, format characters
// (bidi overrides, zero-width), separators other than the space, surrogates, private-use and
// unassigned code points are refused rather than stripped.
bool goodLabel(const QString& label) {
    const QList<uint> points = label.toUcs4();
    if (points.isEmpty() || points.size() > kMaxLabel) return false;
    for (const uint p : points) {
        switch (QChar::category(char32_t(p))) {
        case QChar::Other_Control:
        case QChar::Other_Format:
        case QChar::Other_Surrogate:
        case QChar::Other_PrivateUse:
        case QChar::Other_NotAssigned:
        case QChar::Separator_Line:
        case QChar::Separator_Paragraph:
            return false;
        case QChar::Separator_Space:
            if (p != 0x20) return false;
            break;
        default:
            break;
        }
    }
    return true;
}

// A LEZ Code: Bech32m, "lez1" on mainnet, "tlez1" on testnet (LEZ #1197, draft #1208), all lower or
// all upper case. Base58 has no lowercase L, so a lowercase one never reads as an account id; an
// upper case one is only asked about once it didn't read as one.
bool looksLikeLezCode(const QString& text) {
    const QString lower = text.toLower();
    return lower.startsWith(QLatin1String("lez1")) || lower.startsWith(QLatin1String("tlez1"));
}

}  // namespace

QString publicAccountHex(const QString& text) {
    const QByteArray bytes = base58Decode(text);
    if (bytes.size() != kAccountBytes || base58Encode(bytes) != text) return {};
    return QString::fromLatin1(bytes.toHex());
}

QString decode(const QString& paramsJson, Request* out) {
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(paramsJson.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return QStringLiteral("params");
    const QJsonObject p = doc.object();
    for (auto it = p.begin(); it != p.end(); ++it)
        if (it.key() != QLatin1String("to") && it.key() != QLatin1String("amount") && it.key() != QLatin1String("label")
            && it.key() != QLatin1String("prefer"))
            return QStringLiteral("params");

    Request r;
    const QJsonValue to = p.value(QStringLiteral("to"));
    if (!to.isString()) return QStringLiteral("to");
    const QString toText = to.toString();
    if (toText.startsWith(QLatin1Char('{'))) {
        r.kind = QStringLiteral("private");
        r.to = privateKeys(toText);
    } else {
        r.kind = QStringLiteral("public");
        r.toHex = publicAccountHex(toText);
        if (!r.toHex.isEmpty()) r.to = toText;
    }
    if (r.to.isEmpty()) return looksLikeLezCode(toText) ? QStringLiteral("lez_code") : QStringLiteral("to");

    if (p.contains(QStringLiteral("amount"))) {
        const QJsonValue amount = p.value(QStringLiteral("amount"));
        r.amount = amount.isString() ? canonicalAmount(amount.toString()) : QString();
        if (r.amount.isEmpty()) return QStringLiteral("amount");
    }
    if (p.contains(QStringLiteral("label"))) {
        const QJsonValue label = p.value(QStringLiteral("label"));
        r.label = label.isString() ? label.toString().trimmed() : QString();
        if (!goodLabel(r.label)) return QStringLiteral("label");
    }
    if (p.contains(QStringLiteral("prefer"))) {
        const QJsonValue prefer = p.value(QStringLiteral("prefer"));
        r.prefer = prefer.isString() ? prefer.toString() : QString();
        if (r.prefer != QLatin1String("public") && r.prefer != QLatin1String("private"))
            return QStringLiteral("prefer");
    }
    if (out) *out = r;
    return {};
}

namespace {

// A whole number in decimal, without leading zeros ("0" for zero).
QString trimZeros(const QString& digits) {
    int i = 0;
    while (i < digits.size() - 1 && digits.at(i) == QLatin1Char('0')) ++i;
    return digits.isEmpty() ? QStringLiteral("0") : digits.mid(i);
}

// Two whole numbers in decimal, of any size: <0, 0 or >0.
int compareUnits(const QString& a, const QString& b) {
    const QString x = trimZeros(a), y = trimZeros(b);
    if (x.size() != y.size()) return x.size() < y.size() ? -1 : 1;
    return x.compare(y);
}

}  // namespace

QString baseUnits(const QString& amount) {
    const int dot = amount.indexOf(QLatin1Char('.'));
    const QString whole = dot < 0 ? amount : amount.left(dot);
    const QString fraction = dot < 0 ? QString() : amount.mid(dot + 1);
    return trimZeros(whole + fraction.leftJustified(kTokenDecimals, QLatin1Char('0'), true));
}

QString accountBase58(const QString& accountIdHex) {
    if (!isHex(accountIdHex, kAccountBytes)) return {};
    return base58Encode(QByteArray::fromHex(accountIdHex.toLatin1()));
}

QString encodeLink(const QString& to, const QString& amount, const QString& label, const QString& prefer,
                   QString* wrong) {
    QJsonObject params{{QStringLiteral("to"), to}};
    if (!amount.isEmpty()) params.insert(QStringLiteral("amount"), amount);
    if (!label.trimmed().isEmpty()) params.insert(QStringLiteral("label"), label.trimmed());
    if (!prefer.isEmpty()) params.insert(QStringLiteral("prefer"), prefer);
    // The request side's own check, so a link made here is one it takes; then written as it
    // reads it back (canonical amount, trimmed note).
    Request r;
    const QString bad = decode(QString::fromUtf8(QJsonDocument(params).toJson(QJsonDocument::Compact)), &r);
    if (wrong) *wrong = bad;
    if (!bad.isEmpty()) return {};
    QJsonObject clean{{QStringLiteral("to"), r.to}};
    if (!r.amount.isEmpty()) clean.insert(QStringLiteral("amount"), r.amount);
    if (!r.label.isEmpty()) clean.insert(QStringLiteral("label"), r.label);
    if (!r.prefer.isEmpty()) clean.insert(QStringLiteral("prefer"), r.prefer);
    const QByteArray json = QJsonDocument(clean).toJson(QJsonDocument::Compact);
    return QStringLiteral("basecamp://intent/lez.transfers.request?p=")
           + QString::fromLatin1(json.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

namespace {

// The account Send's From list starts on among `accounts`: the one holding the most (the first of
// equals) once every balance is read, else the first; -1 for none. `allRead` says which.
int startingAccount(const QVector<Payer>& accounts, bool* allRead) {
    *allRead = true;
    if (accounts.isEmpty()) return -1;
    int pick = 0;
    for (int i = 0; i < accounts.size(); ++i) {
        const QString& b = accounts.at(i).balance;
        if (b.isEmpty())
            *allRead = false;
        else if (*allRead && compareUnits(b, accounts.at(pick).balance) > 0)
            pick = i;
    }
    return *allRead ? pick : 0;
}

}  // namespace

Funds fundsFor(const QString& amount, const QVector<Payer>& publicAccounts, const QVector<Payer>& privateAccounts,
               const QString& prefer) {
    Funds f;
    if (prefer == QLatin1String("private")) {
        bool privateRead = false;
        const int i = startingAccount(privateAccounts, &privateRead);
        if (i >= 0 && !privateRead) {
            // Which account pays isn't known until every private balance is read.
            f.state = QStringLiteral("checking");
            return f;
        }
        if (i >= 0) {
            const Payer& p = privateAccounts.at(i);
            const bool covers = amount.isEmpty() ? compareUnits(p.balance, QStringLiteral("0")) > 0
                                                 : compareUnits(baseUnits(amount), p.balance) <= 0;
            if (covers) {
                f.state = amount.isEmpty() ? QStringLiteral("any") : QStringLiteral("enough");
                f.accountId = p.accountId;
                f.name = p.name;
                f.balance = p.balance;
                f.fromPrivate = true;
                return f;
            }
        }
        f = fundsFor(amount, publicAccounts);
        f.preferUnmet = i < 0 ? QStringLiteral("none") : QStringLiteral("short");
        return f;
    }
    if (publicAccounts.isEmpty()) {
        f.state = QStringLiteral("none");
        return f;
    }
    // Send's From list shows the first account until every balance is read, then the one holding
    // the most (AccountComboBox's preferFunded).
    bool allRead = false;
    const int pick = startingAccount(publicAccounts, &allRead);
    const Payer& p = publicAccounts.at(pick);
    f.accountId = p.accountId;
    f.name = p.name;
    f.balance = allRead ? p.balance : QString();
    if (amount.isEmpty())
        f.state = QStringLiteral("any");
    else if (!allRead)
        f.state = QStringLiteral("checking");
    else
        f.state = compareUnits(baseUnits(amount), p.balance) <= 0 ? QStringLiteral("enough") : QStringLiteral("short");
    return f;
}

QString admission(const QString& accountJson, qint64 heightBefore, qint64 heightAfter) {
    const QString json = accountJson.trimmed();
    if (json.isEmpty())
        return heightBefore > 0 && heightAfter > 0 ? QStringLiteral("no") : QStringLiteral("unknown");
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &err);
    return err.error == QJsonParseError::NoError && doc.isObject() ? QStringLiteral("yes") : QStringLiteral("unknown");
}

QString linkRefusal(bool isPublic, const QString& admission) {
    if (!isPublic || admission == QLatin1String("yes")) return {};
    return admission == QLatin1String("no") ? QStringLiteral("unadmitted") : QStringLiteral("unchecked");
}

}  // namespace payment_request
