// LezIntents end to end against a fake intents_module (fakes/logos_sdk.h): what the LEZ app's
// backend answers to lez.choose_deposit_account and what it asks. An answer ends another app's
// request, so it has to arrive, once, and the app's close has to wait for it.
#include <QtTest>

#include "logos_sdk.h"
#include "lez_intents.h"
#include "payment_request.h"

namespace {
QJsonObject parse(const QString &s) { return QJsonDocument::fromJson(s.toUtf8()).object(); }
const QString kTaken = QStringLiteral("{\"ok\":true}");
const QString kRefused = QStringLiteral("{\"ok\":false}");
const QString kChoose = QStringLiteral("lez.choose_deposit_account");
const QString kHex = QStringLiteral("ab").repeated(32);

const QString kPay = QStringLiteral("lez.transfers.request");
// 32 bytes of 0xab, and 0x00 + 31 bytes of 0x11 (a leading zero byte is a leading '1').
const QString kB58 = QStringLiteral("CZ8YUVdk7znjrUmnb5n7kgySk9yRAsQDYmyCxzfSky9t");
const QString kB58Zero = QStringLiteral("1G6ShajrrdiRnD4mW22j8T5kXyKSvwXaC64S9VGSzFA");
QString payParams(const QJsonObject &o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); }
QString keysJson(int npkHex = 64, int vpkHex = 2368) {
    return payParams(QJsonObject{{"nullifier_public_key", QStringLiteral("1").repeated(npkHex)},
                                 {"viewing_public_key", QStringLiteral("2").repeated(vpkHex)}});
}

QJsonObject target() {
    return QJsonObject{{"account_id", "CZ8YUVdk7znjrUmnb5n7kgySk9yRAsQDYmyCxzfSky9t"},
                       {"account_id_hex", kHex},
                       {"key_commitment_hex", kHex},
                       {"deposit_code", "6nfTYfwrnWUH4CCm1eoxz3YQB7joLbwMoxMATcWRrFw3Htn"}};
}
}  // namespace

class BackendTest : public QObject {
    Q_OBJECT

    LogosModules *m = nullptr;
    LezIntents *in = nullptr;
    int closed = 0;
    QString request, requester;
    QVariantMap payment;
    QList<QStringList> asks;  // intent, outcome, dataJson

    FakeIntents &intents() { return m->intents; }
    int answers(const QString &dispatch) const {
        int n = 0;
        for (const FakeIntents::Respond &r : m->intents.responds) n += r.dispatch == dispatch;
        return n;
    }
    FakeIntents::Respond answer(const QString &dispatch) const {
        for (const FakeIntents::Respond &r : m->intents.responds)
            if (r.dispatch == dispatch) return r;
        return {};
    }
    // A deposit request from `requester`, waiting for the person.
    void waiting(const QString &dispatch, const QString &from = QStringLiteral("blockchain_ui_backend")) {
        QCOMPARE(in->deliver(dispatch, kChoose, "{}", from), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(request, dispatch, 5000);
    }
    // A lez.transfers.request with `params` from a link, answered bad_request and nothing waiting.
    void refused(const QString &dispatch, const QString &params, const QString &reason) {
        QCOMPARE(in->deliver(dispatch, kPay, params, "logos_link"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(answers(dispatch), 1, 5000);
        QVERIFY(!answer(dispatch).ok);
        QCOMPARE(answer(dispatch).error, QStringLiteral("bad_request"));
        QCOMPARE(payment.value("state").toString(), QStringLiteral("refused"));
        QCOMPARE(payment.value("reason").toString(), reason);
        QVERIFY(payment.value("to").toString().isEmpty());
        QVERIFY(payment.value("amount").toString().isEmpty());
    }
    // A lez.transfers.request waiting for the person.
    void payWaiting(const QString &dispatch, const QJsonObject &params, const QString &from = QStringLiteral("logos_link")) {
        QCOMPARE(in->deliver(dispatch, kPay, payParams(params), from), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(payment.value("id").toString(), dispatch, 5000);
        QCOMPARE(payment.value("state").toString(), QStringLiteral("waiting"));
    }
    QStringList lastAsk() const { return asks.isEmpty() ? QStringList() : asks.last(); }

private slots:
    void init() {
        m = new LogosModules;
        in = new LezIntents;
        closed = 0;
        request.clear();
        requester.clear();
        asks.clear();
        connect(in, &LezIntents::depositRequestChanged, this, [this](const QString &r, const QString &who) {
            request = r;
            requester = who;
        });
        payment.clear();
        connect(in, &LezIntents::paymentRequestChanged, this, [this](const QVariantMap &p) { payment = p; });
        connect(in, &LezIntents::asked, this, [this](const QString &i, const QString &o, const QString &d) {
            asks << QStringList{i, o, d};
        });
        connect(in, &LezIntents::closed, this, [this] { ++closed; });
        in->attach(m);
    }
    void cleanup() {
        delete in;
        delete m;
    }

    // ---- lez.choose_deposit_account ----

    // It waits for the person, named by the asking app (its backend's name without _backend), and
    // the account picked answers it with the deposit target.
    void aPickAnswersTheRequestWithItsTarget() {
        waiting("d1");
        QCOMPARE(requester, QStringLiteral("blockchain_ui"));
        QVERIFY(intents().responds.isEmpty());
        QCOMPARE(in->answerDeposit("d1", [] { return target(); }), QString());
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 1, 5000);
        QVERIFY(answer("d1").ok);
        QCOMPARE(parse(answer("d1").dataJson), target());
        QCOMPARE(request, QString());
        // Picked again, it answers nothing more.
        QCOMPARE(in->answerDeposit("d1", [] { return target(); }), QStringLiteral("replaced"));
        QTest::qWait(100);
        QCOMPARE(answers("d1"), 1);
    }

    void onlyLezChooseDepositAccountIsTaken() {
        QCOMPARE(in->deliver("d1", "blockchain.bridge", "{}", "x_backend"), kRefused);
        QTest::qWait(50);
        QCOMPARE(request, QString());
    }

    // A newer request takes the dialog; the older is answered cancelled, and a pick made for the
    // older answers nothing.
    void aNewerRequestReplacesTheOlder() {
        waiting("d1", "a_backend");
        waiting("d2", "b_backend");
        QCOMPARE(requester, QStringLiteral("b"));
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 1, 5000);
        QCOMPARE(answer("d1").error, QStringLiteral("cancelled"));
        QCOMPARE(in->answerDeposit("d1", [] { return target(); }), QStringLiteral("replaced"));
        QTest::qWait(100);
        QCOMPARE(answers("d1"), 1);
        QCOMPARE(answers("d2"), 0);
    }

    // Building the target can run the event loop (a lez_core call). A newer request arriving
    // meanwhile takes the dialog: the older is answered cancelled once, never with the account.
    void aRequestReplacedWhileItsTargetIsBuiltGetsNoAccount() {
        waiting("d1", "a_backend");
        const QString out = in->answerDeposit("d1", [this] {
            in->deliver("d2", kChoose, "{}", "b_backend");
            QTest::qWait(100);
            return target();
        });
        QCOMPARE(out, QStringLiteral("replaced"));
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 1, 5000);
        QCOMPARE(answer("d1").ok, false);
        QCOMPARE(answer("d1").error, QStringLiteral("cancelled"));
        QCOMPARE(request, QStringLiteral("d2"));
        QTest::qWait(100);
        QCOMPARE(answers("d1"), 1);
    }

    // No target (the account's key couldn't be read): the request still waits, unanswered.
    void noTargetLeavesTheRequestWaiting() {
        waiting("d1");
        QCOMPARE(in->answerDeposit("d1", [] { return QJsonObject(); }), QStringLiteral("key"));
        QTest::qWait(100);
        QCOMPARE(answers("d1"), 0);
        QCOMPARE(request, QStringLiteral("d1"));
    }

    // Closing the dialog answers cancelled; closing one it no longer shows answers nothing.
    void declineAnswersCancelled() {
        waiting("d1");
        in->declineDeposit("other");
        QTest::qWait(50);
        QCOMPARE(answers("d1"), 0);
        in->declineDeposit("d1");
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 1, 5000);
        QCOMPARE(answer("d1").error, QStringLiteral("cancelled"));
        QCOMPARE(request, QString());
    }

    // A refusal (the network has no deposit channel) answers the request waiting with its error.
    void refuseAnswersWithItsError() {
        waiting("d1");
        in->refuseDeposit("other", QStringLiteral("failed"), QStringLiteral("no channel"));
        QTest::qWait(50);
        QCOMPARE(answers("d1"), 0);
        in->refuseDeposit("d1", QStringLiteral("failed"), QStringLiteral("no channel"));
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 1, 5000);
        QCOMPARE(answer("d1").error, QStringLiteral("failed"));
        QVERIFY(!answer("d1").ok);
        QCOMPARE(request, QString());
    }

    // An answer whose call got no reply is sent again, and one intents_module refused is not.
    void anAnswerIsSentAgainOnlyWhenItsCallFailed() {
        intents().replies = {FakeIntents::Fail};
        waiting("d1");
        in->answerDeposit("d1", [] { return target(); });
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 2, 8000);
        QVERIFY(answer("d1").ok);
        intents().replies = {FakeIntents::Refuse};
        waiting("d2");
        in->declineDeposit("d2");
        QTRY_COMPARE_WITH_TIMEOUT(answers("d2"), 1, 5000);
        QTest::qWait(2500);
        QCOMPARE(answers("d2"), 1);
        QCOMPARE(answers("d1"), 2);
    }

    // ---- lez.transfers.request ----

    // A public recipient from a link waits for the person, decoded: nothing is answered until the
    // Payment request dialog shows it, and then only that it was shown.
    void aPaymentRequestWaitsThenIsAnsweredShown() {
        payWaiting("p1", {{"to", kB58}, {"amount", "5"}, {"label", "Donate to Logos EcoDev"}});
        QCOMPARE(payment.value("replaced").toBool(), false);
        QCOMPARE(payment.value("fromLink").toBool(), true);
        QCOMPARE(payment.value("kind").toString(), QStringLiteral("public"));
        QCOMPARE(payment.value("to").toString(), kB58);
        QCOMPARE(payment.value("toHex").toString(), kHex);
        QCOMPARE(payment.value("amount").toString(), QStringLiteral("5"));
        QCOMPARE(payment.value("label").toString(), QStringLiteral("Donate to Logos EcoDev"));
        QTest::qWait(100);
        QCOMPARE(answers("p1"), 0);
        QCOMPARE(in->presentPayment("p1"), QString());
        QTRY_COMPARE_WITH_TIMEOUT(answers("p1"), 1, 5000);
        QVERIFY(answer("p1").ok);
        QCOMPARE(parse(answer("p1").dataJson), QJsonObject({{"status", "shown"}}));
        QCOMPARE(payment.value("state").toString(), QStringLiteral("shown"));
        // Shown once: a second present answers nothing more.
        QCOMPARE(in->presentPayment("p1"), QStringLiteral("replaced"));
        QTest::qWait(100);
        QCOMPARE(answers("p1"), 1);
        // The person dismisses it, or sent it: it is gone.
        in->dismissPayment("p1");
        QVERIFY(payment.isEmpty());
        QCOMPARE(answers("p1"), 1);
    }

    // Nothing is filled in without the person's click: Prepare payment on the dialog that shows
    // the request makes it "prepared", with what it asks unchanged. A request not shown yet, or
    // another one, isn't prepared. Prepared or dismissed, it is answered nothing more.
    void prepareFillsInOnlyTheRequestShown() {
        payWaiting("p1", {{"to", kB58}, {"amount", "5"}, {"label", "Donate"}});
        in->preparePayment("p1", kHex);
        QCOMPARE(payment.value("state").toString(), QStringLiteral("waiting"));
        QCOMPARE(in->presentPayment("p1"), QString());
        in->preparePayment("other", kHex);
        QCOMPARE(payment.value("state").toString(), QStringLiteral("shown"));
        in->preparePayment("p1", kHex);
        QCOMPARE(payment.value("state").toString(), QStringLiteral("prepared"));
        QCOMPARE(payment.value("id").toString(), QStringLiteral("p1"));
        QCOMPARE(payment.value("to").toString(), kB58);
        QCOMPARE(payment.value("amount").toString(), QStringLiteral("5"));
        QCOMPARE(payment.value("label").toString(), QStringLiteral("Donate"));
        // Prepared twice, or shown again: no change, no answer.
        in->preparePayment("p1", kHex);
        QCOMPARE(in->presentPayment("p1"), QStringLiteral("replaced"));
        QCOMPARE(payment.value("state").toString(), QStringLiteral("prepared"));
        in->dismissPayment("p1");
        QVERIFY(payment.isEmpty());
        QTest::qWait(100);
        QCOMPARE(answers("p1"), 1);
        QVERIFY(answer("p1").ok);
    }

    // Dismissed on the dialog: it was answered shown when the dialog opened, so the requester hears
    // nothing more (a second answer would be a contract breach), and nothing is filled in.
    void aDismissedDialogAnswersNothingMore() {
        payWaiting("p1", {{"to", kB58}});
        QCOMPARE(in->presentPayment("p1"), QString());
        in->dismissPayment("p1");
        QVERIFY(payment.isEmpty());
        QTest::qWait(100);
        QCOMPARE(answers("p1"), 1);
        QVERIFY(answer("p1").ok);
        in->preparePayment("p1", kHex);
        QVERIFY(payment.isEmpty());
    }

    // A newer request takes the place of one the dialog shows, or one prepared: the older was
    // already answered shown, so it hears nothing more; the newer says it replaced one.
    void aNewerRequestReplacesOneOnScreen() {
        payWaiting("p1", {{"to", kB58}, {"amount", "5"}});
        QCOMPARE(in->presentPayment("p1"), QString());
        payWaiting("p2", {{"to", kB58Zero}, {"amount", "7"}});
        QCOMPARE(payment.value("replaced").toBool(), true);
        QCOMPARE(payment.value("to").toString(), kB58Zero);
        in->preparePayment("p1", kHex);
        QCOMPARE(payment.value("id").toString(), QStringLiteral("p2"));
        QCOMPARE(payment.value("state").toString(), QStringLiteral("waiting"));
        QCOMPARE(in->presentPayment("p2"), QString());
        in->preparePayment("p2", kHex);
        payWaiting("p3", {{"to", kB58}});
        QCOMPARE(payment.value("replaced").toBool(), true);
        QTest::qWait(100);
        QCOMPARE(answers("p1"), 1);
        QVERIFY(answer("p1").ok);
        QCOMPARE(answers("p2"), 1);
        QVERIFY(answer("p2").ok);
        // Once dismissed, the next one replaced nothing.
        in->dismissPayment("p3");
        payWaiting("p4", {{"to", kB58}});
        QCOMPARE(payment.value("replaced").toBool(), false);
    }

    // A request that doesn't decode takes the place of one on screen too: never left showing an
    // older request the person might take for the link they just clicked.
    void aRefusedRequestReplacesOneOnScreen() {
        payWaiting("p1", {{"to", kB58}});
        QCOMPARE(in->presentPayment("p1"), QString());
        refused("b1", payParams({{"to", kHex}}), "to");
        in->preparePayment("p1", kHex);
        QCOMPARE(payment.value("state").toString(), QStringLiteral("refused"));
        QCOMPARE(answers("p1"), 1);
        QVERIFY(answer("p1").ok);
    }

    // Prepare payment carries the account the dialog named, which Send starts on. Without one
    // nothing is prepared (fail closed): Send never opens on an account nobody was shown.
    void prepareCarriesTheAccountItPaysFrom() {
        payWaiting("p1", {{"to", kB58}, {"amount", "5"}});
        QCOMPARE(in->presentPayment("p1"), QString());
        in->preparePayment("p1", QString());
        QCOMPARE(payment.value("state").toString(), QStringLiteral("shown"));
        QVERIFY(!payment.contains("from"));
        in->preparePayment("p1", kHex);
        QCOMPARE(payment.value("state").toString(), QStringLiteral("prepared"));
        QCOMPARE(payment.value("from").toString(), kHex);
    }

    // The account a request is paid from is the one Send's From list starts on: the one holding
    // the most (the first of equals) once every balance is read, the first until then. Its balance
    // is checked against the amount only once it is read, and only when there is an amount.
    void theFundsNameTheAccountSendStartsOn() {
        using payment_request::fundsFor;
        const QString checking = QStringLiteral("checking"), enough = QStringLiteral("enough"),
                      shortOf = QStringLiteral("short"), any = QStringLiteral("any");
        QCOMPARE(fundsFor("5", {}).state, QStringLiteral("none"));
        QCOMPARE(fundsFor(QString(), {}).state, QStringLiteral("none"));

        const QVector<payment_request::Payer> unread{{"a1", "One", ""}, {"a2", "Two", "9000000000"}};
        auto f = fundsFor("5", unread);
        QCOMPARE(f.state, checking);
        QCOMPARE(f.accountId, QStringLiteral("a1"));
        QCOMPARE(f.balance, QString());
        f = fundsFor(QString(), unread);
        QCOMPARE(f.state, any);
        QCOMPARE(f.accountId, QStringLiteral("a1"));

        const QVector<payment_request::Payer> read{
            {"a1", "One", "4000000000"}, {"a2", "Two", "7000000000"}, {"a3", "Three", "7000000000"}};
        f = fundsFor("5", read);
        QCOMPARE(f.state, enough);
        QCOMPARE(f.accountId, QStringLiteral("a2"));
        QCOMPARE(f.name, QStringLiteral("Two"));
        QCOMPARE(f.balance, QStringLiteral("7000000000"));
        QCOMPARE(fundsFor("7", read).state, enough);
        QCOMPARE(fundsFor("7.000000001", read).state, shortOf);
        QCOMPARE(fundsFor(QString(), read).state, any);
        QCOMPARE(fundsFor(QString(), read).accountId, QStringLiteral("a2"));

        QCOMPARE(fundsFor("0.25", {{"a1", "", "250000000"}}).state, enough);
        QCOMPARE(fundsFor("0.25", {{"a1", "", "249999999"}}).state, shortOf);
        QCOMPARE(fundsFor("5", {{"a1", "", "0"}}).state, shortOf);
        // Past 64 bits: compared as numbers, not as text.
        QCOMPARE(fundsFor("340282366920938463463", {{"a1", "", "340282366920938463462999999999"}}).state, shortOf);
        QCOMPARE(fundsFor("340282366920938463463", {{"a1", "", "340282366920938463463000000000"}}).state, enough);
        QCOMPARE(fundsFor("9", {{"a1", "", "10000000000"}}).state, enough);
    }

    void anAmountInBaseUnits() {
        QCOMPARE(payment_request::baseUnits("5"), QStringLiteral("5000000000"));
        QCOMPARE(payment_request::baseUnits("0.25"), QStringLiteral("250000000"));
        QCOMPARE(payment_request::baseUnits("0.000000001"), QStringLiteral("1"));
        QCOMPARE(payment_request::baseUnits("12.5"), QStringLiteral("12500000000"));
    }

    // prefer: how the requester would like to be paid. "public" or "private"; absent is fine.
    void aPreferIsTaken() {
        payWaiting("p1", {{"to", kB58}, {"prefer", "private"}});
        QCOMPARE(payment.value("prefer").toString(), QStringLiteral("private"));
        payWaiting("p2", {{"to", keysJson()}, {"prefer", "public"}});
        QCOMPARE(payment.value("prefer").toString(), QStringLiteral("public"));
        payWaiting("p3", {{"to", kB58}});
        QCOMPARE(payment.value("prefer").toString(), QString());
    }

    // Anything else is refused whole (G3): a preference this version doesn't know may mean
    // something it would silently drop.
    void aBadPreferIsRefused() {
        refused("b1", payParams({{"to", kB58}, {"prefer", "bogus"}}), "prefer");
        refused("b2", payParams({{"to", kB58}, {"prefer", "Private"}}), "prefer");
        refused("b3", payParams({{"to", kB58}, {"prefer", ""}}), "prefer");
        refused("b4", payParams({{"to", kB58}, {"prefer", 1}}), "prefer");
        refused("b5", payParams({{"to", kB58}, {"prefer", QJsonValue()}}), "prefer");
    }

    // prefer "private" steers the paying side only: the private account holding the most pays,
    // when it covers the amount; else the usual public account, and why not is said.
    void preferPrivatePaysFromAPrivateAccountThatCovers() {
        using payment_request::fundsFor;
        const QVector<payment_request::Payer> pub{{"pa", "Pub", "9000000000"}};
        const QVector<payment_request::Payer> priv{{"v1", "Priv", "1000000000"}, {"v2", "Priv2", "3000000000"}};
        auto f = fundsFor("2", pub, priv, "private");
        QCOMPARE(f.state, QStringLiteral("enough"));
        QCOMPARE(f.accountId, QStringLiteral("v2"));
        QCOMPARE(f.name, QStringLiteral("Priv2"));
        QCOMPARE(f.balance, QStringLiteral("3000000000"));
        QCOMPARE(f.fromPrivate, true);
        QCOMPARE(f.preferUnmet, QString());
        f = fundsFor("5", pub, priv, "private");
        QCOMPARE(f.state, QStringLiteral("enough"));
        QCOMPARE(f.accountId, QStringLiteral("pa"));
        QCOMPARE(f.fromPrivate, false);
        QCOMPARE(f.preferUnmet, QStringLiteral("short"));
        f = fundsFor("5", pub, {}, "private");
        QCOMPARE(f.accountId, QStringLiteral("pa"));
        QCOMPARE(f.preferUnmet, QStringLiteral("none"));
        // Which account pays isn't known until every private balance is read.
        f = fundsFor("2", pub, {{"v1", "", ""}, {"v2", "", "3000000000"}}, "private");
        QCOMPARE(f.state, QStringLiteral("checking"));
        QCOMPARE(f.accountId, QString());
        QCOMPARE(f.fromPrivate, false);
        f = fundsFor(QString(), pub, priv, "private");
        QCOMPARE(f.state, QStringLiteral("any"));
        QCOMPARE(f.accountId, QStringLiteral("v2"));
        QCOMPARE(f.fromPrivate, true);
        f = fundsFor(QString(), pub, {{"v1", "", "0"}}, "private");
        QCOMPARE(f.accountId, QStringLiteral("pa"));
        QCOMPARE(f.preferUnmet, QStringLiteral("short"));
        // "public", or none: the usual account.
        for (const QString& prefer : {QStringLiteral("public"), QString()}) {
            f = fundsFor("2", pub, priv, prefer);
            QCOMPARE(f.accountId, QStringLiteral("pa"));
            QCOMPARE(f.fromPrivate, false);
            QCOMPARE(f.preferUnmet, QString());
        }
    }

    void prepareSaysWhetherItPaysFromAPrivateAccount() {
        payWaiting("p1", {{"to", kB58}, {"prefer", "private"}});
        QCOMPARE(in->presentPayment("p1"), QString());
        in->preparePayment("p1", kHex, true);
        QCOMPARE(payment.value("state").toString(), QStringLiteral("prepared"));
        QCOMPARE(payment.value("fromPrivate").toBool(), true);
        payWaiting("p2", {{"to", kB58}});
        QCOMPARE(in->presentPayment("p2"), QString());
        in->preparePayment("p2", kHex);
        QCOMPARE(payment.value("fromPrivate").toBool(), false);
    }

    // The link the person makes to be paid decodes, on the request side, to what they asked.
    void aPaymentLinkRoundTrips() {
        const QString prefix = QStringLiteral("basecamp://intent/lez.transfers.request?p=");
        const auto paramsOf = [&](const QString& link) {
            if (!link.startsWith(prefix)) return QString();
            const QString p = link.mid(prefix.size());
            if (p.contains(QLatin1Char('=')) || p.contains(QLatin1Char('+')) || p.contains(QLatin1Char('/')))
                return QString();
            return QString::fromUtf8(QByteArray::fromBase64(
                p.toLatin1(), QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
        };
        QString wrong = QStringLiteral("unset");
        const QString pubLink = payment_request::encodeLink(kB58, "5.50", "  Rent  ", "private", &wrong);
        QCOMPARE(wrong, QString());
        const QString pubParams = paramsOf(pubLink);
        payment_request::Request r;
        QCOMPARE(payment_request::decode(pubParams, &r), QString());
        QCOMPARE(r.kind, QStringLiteral("public"));
        QCOMPARE(r.to, kB58);
        QCOMPARE(r.amount, QStringLiteral("5.5"));
        QCOMPARE(r.label, QStringLiteral("Rent"));
        QCOMPARE(r.prefer, QStringLiteral("private"));
        // And through the app's own intake, as a clicked link.
        QCOMPARE(in->deliver("l1", kPay, pubParams, "logos_link"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(payment.value("id").toString(), QStringLiteral("l1"), 5000);
        QCOMPARE(payment.value("state").toString(), QStringLiteral("waiting"));
        QCOMPARE(payment.value("amount").toString(), QStringLiteral("5.5"));
        QCOMPARE(payment.value("prefer").toString(), QStringLiteral("private"));

        // A private account's receiving keys, nothing else: only `to` in the link.
        const QString privLink = payment_request::encodeLink(keysJson(), QString(), QString(), QString(), &wrong);
        QCOMPARE(wrong, QString());
        const QString privParams = paramsOf(privLink);
        QCOMPARE(parse(privParams).keys(), QStringList({"to"}));
        QCOMPARE(payment_request::decode(privParams, &r), QString());
        QCOMPARE(r.kind, QStringLiteral("private"));
        QCOMPARE(parse(r.to), parse(keysJson()));
        QCOMPARE(r.amount, QString());
        QCOMPARE(r.prefer, QString());
        QVERIFY(privLink.size() <= 8192);
    }

    // It refuses what the request side would refuse, and says which part.
    void aPaymentLinkRefusesWhatTheRequestWould() {
        const auto wrongOf = [](const QString& to, const QString& amount, const QString& label, const QString& prefer) {
            QString wrong;
            const QString link = payment_request::encodeLink(to, amount, label, prefer, &wrong);
            return link.isEmpty() ? wrong : QStringLiteral("made a link");
        };
        QCOMPARE(wrongOf(kB58, "0", QString(), QString()), QStringLiteral("amount"));
        QCOMPARE(wrongOf(kB58, "1.0000000001", QString(), QString()), QStringLiteral("amount"));
        QCOMPARE(wrongOf(kB58, "1,5", QString(), QString()), QStringLiteral("amount"));
        QCOMPARE(wrongOf(kB58, QString(), QStringLiteral("pay ‮me"), QString()), QStringLiteral("label"));
        QCOMPARE(wrongOf(kB58, QString(), QStringLiteral("x").repeated(65), QString()), QStringLiteral("label"));
        QCOMPARE(wrongOf(kHex, QString(), QString(), QString()), QStringLiteral("to"));
        QCOMPARE(wrongOf(kB58, QString(), QString(), "bogus"), QStringLiteral("prefer"));
        QCOMPARE(wrongOf(kB58, QString(), QStringLiteral("   "), QString()), QStringLiteral("made a link"));
    }

    void anAccountIdInBase58() {
        QCOMPARE(payment_request::accountBase58(kHex), kB58);
        QCOMPARE(payment_request::accountBase58(QStringLiteral("abc")), QString());
    }

    // A LEZ Code (Bech32m, "lez1" on mainnet, "tlez1" on testnet) is the address a never-funded
    // public account will be paid at, once lez_core can pay an initial key. Until then it is
    // refused with its own reason, not as a bad address. Base58 has no lowercase L, so a
    // lowercase one never reads as an account id.
    void aLezCodeIsRefusedWithItsOwnReason() {
        refused("lc1", payParams({{"to", "tlez1qypqxpq9qcrsszg2pvxq6rs0zqg3yyc5z5tpwxqergd3c8g7rusqz8kfhm"}}), "lez_code");
        refused("lc2", payParams({{"to", "lez1qypqxpq9qcrsszg2pvxq6rs0zqg3yyc5z5tpwxqergd3c8g7rusq"}, {"amount", "5"}}), "lez_code");
        refused("lc3", payParams({{"to", "TLEZ1QYPQXPQ9QCRSSZG2PVXQ6RS0ZQG3YYC5Z5TPWXQERGD3C8G7RUSQZ8KFHM"}}), "lez_code");
        refused("lc4", payParams({{"to", "xyz"}}), "to");
        refused("lc5", payParams({{"to", "lez"}}), "to");
        payment_request::Request r;
        QCOMPARE(payment_request::decode(payParams({{"to", "tlez1abc"}}), &r), QStringLiteral("lez_code"));
        QCOMPARE(payment_request::decode(payParams({{"to", kB58}}), &r), QString());
    }

    // Admitted: the sequencer returns the account (getAccount reads the same state entry the
    // chain's admits() does). Never admitted: an empty answer while the sequencer answers on
    // both sides of it. Anything else is unknown: lez_core gives "" for a network error too.
    void anAdmittedAccountIsOneTheSequencerReturns() {
        using payment_request::admission;
        const QString account = QStringLiteral("{\"balance\":\"0\",\"nonce\":\"3\",\"program_owner\":\"00\",\"data\":\"\"}");
        QCOMPARE(admission(account, 120, 121), QStringLiteral("yes"));
        QCOMPARE(admission(account, 0, 0), QStringLiteral("yes"));
        QCOMPARE(admission(QStringLiteral("  ") + account, 5, 5), QStringLiteral("yes"));
    }
    void aNeverAdmittedAccountIsAnEmptyAnswerWhileTheSequencerAnswers() {
        QCOMPARE(payment_request::admission(QString(), 120, 120), QStringLiteral("no"));
        QCOMPARE(payment_request::admission(QStringLiteral(" "), 1, 2), QStringLiteral("no"));
    }
    void anUnreachableSequencerLeavesAdmissionUnknown() {
        using payment_request::admission;
        QCOMPARE(admission(QString(), 0, 0), QStringLiteral("unknown"));
        QCOMPARE(admission(QString(), 120, 0), QStringLiteral("unknown"));
        QCOMPARE(admission(QString(), 0, 120), QStringLiteral("unknown"));
        QCOMPARE(admission(QString(), -1, 120), QStringLiteral("unknown"));
    }
    void anErrorAnswerLeavesAdmissionUnknown() {
        using payment_request::admission;
        QCOMPARE(admission(QStringLiteral("Error: sequencer said no"), 120, 120), QStringLiteral("unknown"));
        QCOMPARE(admission(QStringLiteral("{not json"), 120, 120), QStringLiteral("unknown"));
        QCOMPARE(admission(QStringLiteral("[]"), 120, 120), QStringLiteral("unknown"));
    }
    // A public account gets a link only once admitted; a private one is paid at its keys and
    // needs no admission.
    void aLinkWaitsForAdmission() {
        using payment_request::linkRefusal;
        QCOMPARE(linkRefusal(true, QStringLiteral("yes")), QString());
        QCOMPARE(linkRefusal(true, QStringLiteral("no")), QStringLiteral("unadmitted"));
        QCOMPARE(linkRefusal(true, QStringLiteral("unknown")), QStringLiteral("unchecked"));
        QCOMPARE(linkRefusal(true, QString()), QStringLiteral("unchecked"));
        QCOMPARE(linkRefusal(true, QStringLiteral("maybe")), QStringLiteral("unchecked"));
        QCOMPARE(linkRefusal(false, QString()), QString());
        QCOMPARE(linkRefusal(false, QStringLiteral("no")), QString());
    }

    // The amount and the label are optional; an app's request names the app, not a link.
    void aRecipientAloneFromAnAppIsTaken() {
        payWaiting("p1", {{"to", kB58Zero}}, "fundraiser_backend");
        QCOMPARE(payment.value("fromLink").toBool(), false);
        QCOMPARE(payment.value("requester").toString(), QStringLiteral("fundraiser"));
        QCOMPARE(payment.value("toHex").toString(), QStringLiteral("00") + QStringLiteral("11").repeated(31));
        QVERIFY(payment.value("amount").toString().isEmpty());
        QVERIFY(payment.value("label").toString().isEmpty());
    }

    // A private recipient's keys, as Copy keys gives them, are taken as private.
    void privateKeysAreTaken() {
        payWaiting("p1", {{"to", keysJson()}, {"amount", "0.000000001"}});
        QCOMPARE(payment.value("kind").toString(), QStringLiteral("private"));
        QCOMPARE(parse(payment.value("to").toString()).keys(),
                 QStringList({"nullifier_public_key", "viewing_public_key"}));
        QCOMPARE(payment.value("amount").toString(), QStringLiteral("0.000000001"));
    }

    // Every recipient that isn't exactly what Send pays is refused, with nothing filled in.
    void aBadRecipientIsRefused() {
        refused("b1", payParams({{"amount", "1"}}), "to");
        refused("b2", payParams({{"to", 5}}), "to");
        refused("b3", payParams({{"to", ""}}), "to");
        refused("b4", payParams({{"to", QStringLiteral("3cpvoZKJ28f1CDBboEmfEXMVVMcSQzBhTEMtecGWQ6v")}}), "to");  // 31 bytes
        refused("b5", payParams({{"to", QStringLiteral("szpHvMPBKt4t9PagDS68oqS8dUc1gZTUPFV5p9Wgh4rF4")}}), "to");  // 33 bytes
        refused("b6", payParams({{"to", QStringLiteral("1") + kB58}}), "to");   // an extra leading zero byte
        refused("b7", payParams({{"to", kB58 + QStringLiteral(" ")}}), "to");
        refused("b8", payParams({{"to", QString(kB58).replace(0, 1, "0")}}), "to");  // 0 isn't Base58
        refused("b9", payParams({{"to", kHex}}), "to");                          // hex, not Base58
        refused("b10", payParams({{"to", keysJson(62)}}), "to");
        refused("b11", payParams({{"to", keysJson(64, 2366)}}), "to");
        refused("b12", payParams({{"to", QStringLiteral("{\"nullifier_public_key\":\"0x") + QStringLiteral("1").repeated(62) + "\"}"}}), "to");
        QJsonObject extra = parse(keysJson());
        extra.insert("account_id", kHex);
        refused("b13", payParams({{"to", payParams(extra)}}), "to");
        refused("b14", payParams({{"to", QString(keysJson()).replace("\"1111", "\"zz11")}}), "to");
        refused("b15", payParams({{"to", QStringLiteral("{not json")}}), "to");
    }

    void aBadAmountIsRefused() {
        int n = 0;
        for (const QJsonValue &bad : {QJsonValue(5), QJsonValue("0"), QJsonValue("0.0"), QJsonValue("-1"),
                                      QJsonValue("1,5"), QJsonValue("1."), QJsonValue(".5"), QJsonValue("1e3"),
                                      QJsonValue("0.0000000001"), QJsonValue(" 1"),
                                      QJsonValue(QStringLiteral("9").repeated(40))})
            refused("a" + QString::number(++n), payParams({{"to", kB58}, {"amount", bad}}), "amount");
    }

    void aBadLabelIsRefused() {
        int n = 0;
        for (const QJsonValue &bad : {QJsonValue(1), QJsonValue(""), QJsonValue("   "), QJsonValue("two\nlines"),
                                      QJsonValue(QStringLiteral("x").repeated(65)),
                                      QJsonValue(QStringLiteral("pay ‮evil")),     // right-to-left override
                                      QJsonValue(QStringLiteral("zero​width"))})
            refused("l" + QString::number(++n), payParams({{"to", kB58}, {"label", bad}}), "label");
    }

    // A key this version doesn't know is refused, not ignored: the caller may mean a sender.
    void anUnknownParamIsRefused() {
        refused("u1", payParams({{"to", kB58}, {"from", kB58}}), "params");
        refused("u2", QStringLiteral("[1]"), "params");
        refused("u3", QStringLiteral("not json"), "params");
    }

    // A newer request replaces the one waiting, which is answered cancelled.
    void aNewerPaymentRequestReplacesTheOlder() {
        payWaiting("p1", {{"to", kB58}});
        payWaiting("p2", {{"to", kB58Zero}});
        QTRY_COMPARE_WITH_TIMEOUT(answers("p1"), 1, 5000);
        QCOMPARE(answer("p1").error, QStringLiteral("cancelled"));
        QCOMPARE(in->presentPayment("p1"), QStringLiteral("replaced"));
        QCOMPARE(payment.value("to").toString(), kB58Zero);
        QCOMPARE(payment.value("replaced").toBool(), true);
        QCOMPARE(answers("p2"), 0);
    }

    // Dismissed before the dialog showed it (a send was running): answered cancelled, and gone.
    void aDismissedPaymentRequestIsAnsweredCancelled() {
        payWaiting("p1", {{"to", kB58}});
        in->dismissPayment("other");
        QTest::qWait(50);
        QCOMPARE(answers("p1"), 0);
        in->dismissPayment("p1");
        QTRY_COMPARE_WITH_TIMEOUT(answers("p1"), 1, 5000);
        QCOMPARE(answer("p1").error, QStringLiteral("cancelled"));
        QVERIFY(payment.isEmpty());
    }

    // The app closes: the payment request waiting is answered cancelled, and the close waits.
    void theCloseCancelsThePaymentRequest() {
        payWaiting("p1", {{"to", kB58}});
        intents().replies = {FakeIntents::Hold};
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QCOMPARE(answers("p1"), 1);
        QCOMPARE(answer("p1").error, QStringLiteral("cancelled"));
        QVERIFY(payment.isEmpty());
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
    }

    // A deposit request and a payment request wait side by side, each answered on its own.
    void depositAndPaymentRequestsAreSeparate() {
        waiting("d1");
        payWaiting("p1", {{"to", kB58}});
        QCOMPARE(request, QStringLiteral("d1"));
        in->declineDeposit("d1");
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 1, 5000);
        QCOMPARE(payment.value("id").toString(), QStringLiteral("p1"));
        QCOMPARE(answers("p1"), 0);
    }

    // ---- the close ----

    // The request waiting is answered cancelled, and the close waits for that answer to settle.
    void theCloseCancelsTheRequestAndWaitsForTheAnswer() {
        waiting("d1");
        intents().replies = {FakeIntents::Hold};
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QCOMPARE(answers("d1"), 1);
        QCOMPARE(answer("d1").error, QStringLiteral("cancelled"));
        QCOMPARE(answer("d1").timeoutMs, 2000);
        QCOMPARE(request, QString());
        QTest::qWait(100);
        QCOMPARE(closed, 0);
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
    }

    // Nothing held: done at once, and Synchronous says so without closed().
    void aCloseWithNothingHeldIsSynchronous() {
        QCOMPARE(int(in->close()), int(LogosShutdown::Synchronous));
        QTest::qWait(50);
        QCOMPARE(closed, 0);
        // Done: a delivery now is refused, as the host may tear the backend down.
        QCOMPARE(in->deliver("d9", kChoose, "{}", "a_backend"), kRefused);
    }

    // Taken, its turn not come yet: answered cancelled, and the close waits for it.
    void aDeliveryJustTakenIsAnsweredCancelledByTheClose() {
        QCOMPARE(in->deliver("d1", kChoose, "{}", "a_backend"), kTaken);
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
        QCOMPARE(answers("d1"), 1);
        QCOMPARE(answer("d1").error, QStringLiteral("cancelled"));
        QTest::qWait(100);
        QCOMPARE(request, QString());
    }

    // A delivery during the close is taken and answered cancelled; the close waits for it too.
    void aDeliveryDuringTheCloseIsAnsweredCancelled() {
        waiting("d1");
        intents().replies = {FakeIntents::Hold};
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QCOMPARE(in->deliver("d2", kChoose, "{}", "a_backend"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(answers("d2"), 1, 5000);
        QCOMPARE(answer("d2").error, QStringLiteral("cancelled"));
        QCOMPARE(closed, 0);
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
    }

    // An answer whose call got no reply as the app closes gets one last, short try, and the close
    // waits for it.
    void aLostAnswerGetsOneLastTryInTheClose() {
        waiting("d1");
        intents().replies = {FakeIntents::Fail, FakeIntents::Hold};
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QTRY_COMPARE_WITH_TIMEOUT(answers("d1"), 2, 5000);
        QCOMPARE(closed, 0);
        intents().release();
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
        QTest::qWait(2500);
        QCOMPARE(answers("d1"), 2);
    }

    // ---- intents_module restarts ----

    // It went: the request it delivered is dropped unanswered, the dialog comes down, and open
    // asks end failed. Once per restart: armed again under the new generation drops nothing more.
    void aRestartDropsWhatItHeld() {
        intents().subscription(logos::SubStatus::Armed, 1);
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(intents().resultReads > 0, 5000);
        waiting("d1");
        intents().subscription(logos::SubStatus::Lost, 1);
        QTRY_COMPARE_WITH_TIMEOUT(request, QString(), 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("failed"));
        // A delivery from the new instance, before its generation is armed, stays.
        waiting("d2");
        intents().subscription(logos::SubStatus::Armed, 2);
        QTest::qWait(100);
        QCOMPARE(request, QStringLiteral("d2"));
        QCOMPARE(answers("d1"), 0);
        // The close then has nothing of d1 to wait for.
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
        QCOMPARE(answers("d1"), 0);
    }

    // The loss is handled on a later turn of the event loop than the one that reported it. A
    // delivery from the new instance in between is the new instance's: it stays, and its answer
    // goes out. One taken before the loss is dropped, and the close has none of either to wait for.
    void aDeliveryRightAfterTheLossStays() {
        intents().subscription(logos::SubStatus::Armed, 1);
        QCOMPARE(in->deliver("d1", kChoose, "{}", "a_backend"), kTaken);
        intents().subscription(logos::SubStatus::Lost, 1);
        QCOMPARE(in->deliver("d2", kChoose, "{}", "b_backend"), kTaken);
        QTRY_COMPARE_WITH_TIMEOUT(request, QStringLiteral("d2"), 5000);
        QTest::qWait(100);
        QCOMPARE(request, QStringLiteral("d2"));
        QCOMPARE(answers("d1"), 0);
        QCOMPARE(in->answerDeposit("d2", [] { return target(); }), QString());
        QTRY_COMPARE_WITH_TIMEOUT(answers("d2"), 1, 5000);
        QVERIFY(answer("d2").ok);
        QTest::qWait(50);
        QCOMPARE(int(in->close()), int(LogosShutdown::Synchronous));
        QCOMPARE(answers("d1"), 0);
    }

    // Armed under a new generation with no loss seen: it started over.
    void aNewGenerationWithNoLossIsARestart() {
        intents().subscription(logos::SubStatus::Armed, 1);
        waiting("d1");
        intents().subscription(logos::SubStatus::Armed, 2);
        QTRY_COMPARE_WITH_TIMEOUT(request, QString(), 5000);
        QTest::qWait(50);
        QCOMPARE(answers("d1"), 0);
    }

    // ---- asks ----

    // blockchain.receive_address: the answer reaches the view as data, the key checked and
    // lowercased; the label is passed as is.
    void aReceiveAddressAnswerReachesTheView() {
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QCOMPARE(intents().requests[0].intent, QStringLiteral("blockchain.receive_address"));
        QCOMPARE(parse(intents().requests[0].paramsJson), QJsonObject());
        QTest::qWait(50);
        QVERIFY(asks.isEmpty());
        intents().settle("h1", QStringLiteral("{\"ok\":true,\"data\":{\"address\":\"0x%1\",\"label\":\"Mining <b>\"}}")
                                   .arg(QStringLiteral("AB").repeated(32)));
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        QCOMPARE(lastAsk().value(0), QStringLiteral("blockchain.receive_address"));
        QCOMPARE(lastAsk().value(1), QStringLiteral("ok"));
        const QJsonObject data = parse(lastAsk().value(2));
        QCOMPARE(data.value("address").toString(), kHex);
        QCOMPARE(data.value("label").toString(), QStringLiteral("Mining <b>"));
    }

    // The outcomes are kept, the last of each intent, counted, for a view that wasn't connected
    // when they came; the instance tells this backend from one before it.
    void theOutcomesAreKeptForAViewConnectedLater() {
        const QVariantMap none = in->outcomes();
        QVERIFY(!none.value("instance").toString().isEmpty());
        QVERIFY(!none.contains("blockchain.receive_address"));
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        intents().settle("h1", QStringLiteral("{\"ok\":false,\"error\":\"cancelled\"}"));
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 2, 5000);
        intents().settle("h2", QStringLiteral("{\"ok\":true,\"data\":{\"address\":\"%1\",\"label\":\"Mining\"}}").arg(kHex));
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 2, 5000);
        in->askBridge(QJsonObject());
        const QVariantMap held = in->outcomes();
        QCOMPARE(held.value("instance"), none.value("instance"));
        const QVariantMap address = held.value("blockchain.receive_address").toMap();
        QCOMPARE(address.value("n").toInt(), 2);
        QCOMPARE(address.value("outcome").toString(), QStringLiteral("ok"));
        QCOMPARE(address.value("data").toMap(), (QVariantMap{{"address", kHex}, {"label", "Mining"}}));
        const QVariantMap bridge = held.value("blockchain.bridge").toMap();
        QCOMPARE(bridge.value("n").toInt(), 1);
        QCOMPARE(bridge.value("outcome").toString(), QStringLiteral("no_target"));
        LezIntents other;
        QVERIFY(other.outcomes().value("instance") != none.value("instance"));
    }

    // An answer that isn't a public key is no answer.
    void aReceiveAddressThatIsNoKeyIsABadAnswer() {
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        intents().settle("h1", QStringLiteral("{\"ok\":true,\"data\":{\"address\":\"not a key\"}}"));
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("bad_answer"));
        QCOMPARE(parse(lastAsk().value(2)), QJsonObject());
    }

    // The provider's refusal reaches the view as its error.
    void aProvidersErrorReachesTheView() {
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        intents().settle("h1", QStringLiteral("{\"ok\":false,\"error\":\"cancelled\"}"));
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("cancelled"));
    }

    // blockchain.bridge carries the deposit target as its params; no target asks nothing.
    void aBridgeAskCarriesTheTarget() {
        in->askBridge(QJsonObject());
        QCOMPARE(lastAsk(), (QStringList{"blockchain.bridge", "no_target", "{}"}));
        QTest::qWait(50);
        QVERIFY(intents().requests.isEmpty());
        in->askBridge(target());
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QCOMPARE(intents().requests[0].intent, QStringLiteral("blockchain.bridge"));
        QCOMPARE(parse(intents().requests[0].paramsJson), target());
        intents().settle("h1", QStringLiteral("{\"ok\":true,\"data\":{}}"));
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 2, 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("ok"));
    }

    // No target replaces the open bridge ask like any newer ask: it is withdrawn, and its late
    // answer reaches nobody.
    void noTargetWithdrawsTheOpenBridgeAsk() {
        in->askBridge(target());
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(intents().resultReads > 0, 5000);
        in->askBridge(QJsonObject());
        QCOMPARE(lastAsk(), (QStringList{"blockchain.bridge", "no_target", "{}"}));
        QTRY_VERIFY_WITH_TIMEOUT(intents().cancels.contains("h1"), 5000);
        intents().settle("h1", QStringLiteral("{\"ok\":true,\"data\":{}}"));
        QTest::qWait(200);
        QCOMPARE(asks.size(), 1);
    }

    // No target while the open ask's request() reply is still to come: that reply, when it comes,
    // is withdrawn, not taken as the open ask.
    void noTargetWithdrawsABridgeAskStillToBeTaken() {
        intents().requestReplies = {FakeIntents::Hold};
        in->askBridge(target());
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        in->askBridge(QJsonObject());
        QCOMPARE(lastAsk().value(1), QStringLiteral("no_target"));
        intents().release();
        QTRY_VERIFY_WITH_TIMEOUT(intents().cancels.contains("h1"), 5000);
        intents().settle("h1", QStringLiteral("{\"ok\":true,\"data\":{}}"));
        QTest::qWait(200);
        QCOMPARE(asks.size(), 1);
        QCOMPARE(lastAsk().value(1), QStringLiteral("no_target"));
    }

    // basecamp.apps.launch names the Blockchain app, nothing else.
    void openBlockchainAppAsksForTheBlockchainApp() {
        in->askOpenBlockchainApp();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QCOMPARE(intents().requests[0].intent, QStringLiteral("basecamp.apps.launch"));
        QCOMPARE(parse(intents().requests[0].paramsJson), (QJsonObject{{"app", "blockchain_ui"}}));
    }

    // intents_module refused the request itself (not declared, over its rate): it ends at once.
    void aRefusedRequestEndsWithItsError() {
        intents().requestReplies = {FakeIntents::Refuse};
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("not_declared"));
    }

    // A request call that got no reply ends as failed: it may still open, so not "not installed".
    void aRequestWithNoReplyEndsFailed() {
        intents().requestReplies = {FakeIntents::Fail};
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("failed"));
    }

    // A newer ask withdraws the older, whose late answer reaches nobody; only the newer's outcome
    // is reported, and the withdrawal never reads as the provider's "cancelled".
    void aNewerAskWithdrawsTheOlder() {
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QTest::qWait(50);
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 2, 5000);
        QVERIFY(intents().cancels.contains("h1"));
        intents().settle("h1", QStringLiteral("{\"ok\":true,\"data\":{\"address\":\"%1\"}}").arg(kHex));
        QTest::qWait(200);
        QVERIFY(asks.isEmpty());
        intents().settle("h2", QStringLiteral("{\"ok\":false,\"error\":\"unavailable\"}"));
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("unavailable"));
    }

    // Asked twice before the first request() reply: the first, taken late, is withdrawn.
    void aReplacedAskTakenLateIsWithdrawn() {
        intents().requestReplies = {FakeIntents::Hold};
        in->askReceiveAddress();
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 2, 5000);
        intents().release();
        QTRY_VERIFY_WITH_TIMEOUT(intents().cancels.contains("h1"), 5000);
        QVERIFY(!intents().cancels.contains("h2"));
    }

    // A settled event that never came: the result is read again when the subscription is armed,
    // the first time included.
    void aMissedSettledEventIsCaughtOnArmed() {
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QTest::qWait(50);
        intents().settle("h1", QStringLiteral("{\"ok\":false,\"error\":\"timeout\"}"), false);
        QTest::qWait(100);
        QVERIFY(asks.isEmpty());
        intents().subscription(logos::SubStatus::Armed, 1);
        QTRY_COMPARE_WITH_TIMEOUT(asks.size(), 1, 5000);
        QCOMPARE(lastAsk().value(1), QStringLiteral("timeout"));
    }

    // The close withdraws an open ask and waits for the withdrawal; no ask starts after.
    void theCloseWithdrawsOpenAsks() {
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QTest::qWait(50);
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QVERIFY(intents().cancels.contains("h1"));
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
        in->askOpenBlockchainApp();
        QTest::qWait(50);
        QCOMPARE(intents().requests.size(), 1);
    }

    // Closed while a request() reply is still to come: the close waits for it, and withdraws it.
    void theCloseWaitsForARequestReplyStillToCome() {
        intents().requestReplies = {FakeIntents::Hold};
        in->askReceiveAddress();
        QTRY_COMPARE_WITH_TIMEOUT(intents().requests.size(), 1, 5000);
        QCOMPARE(int(in->close()), int(LogosShutdown::Asynchronous));
        QTest::qWait(100);
        QCOMPARE(closed, 0);
        intents().release();
        QTRY_VERIFY_WITH_TIMEOUT(intents().cancels.contains("h1"), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 5000);
        QVERIFY(asks.isEmpty());
    }
};

QTEST_GUILESS_MAIN(BackendTest)
#include "backend_test.moc"
