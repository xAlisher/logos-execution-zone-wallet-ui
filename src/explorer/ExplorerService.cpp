#include "ExplorerService.h"

#include "sync_status.h"

#include <algorithm>
#include <functional>
#include <utility>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QNetworkAccessManager>
#include <QEventLoop>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QTimer>

// Generated umbrella: LogosModules (behind modules()) built from
// metadata.json#dependencies — the Qt-typed wrappers for lez_core.
#include "logos_sdk.h"

namespace {

    constexpr int kPollIntervalMs = 2000;
    // The core module process can come up well after our onContextReady
    // (tens of seconds), and a typed call made before it listens silently
    // returns 0 — so the launch auto-start re-attempts on this many polls.
    constexpr int kAutoStartRetries = 45;
    // Polls between attempts to start again after a failed start, such as one made before the node was up.
    constexpr int kFailedStartRetryPolls = 5;
    // Polls between checks that the Blockchain node answers (a local HTTP GET).
    constexpr int kNodeProbePolls = 3;
    // After a proof: the calls queued behind it come back refused for a moment.
    constexpr qint64 kLezBusyGraceMs = 30000;
    // Above this gap we rebuild the feed from the backend rather than fetch every
    // missing block one by one.
    constexpr quint64 kGapRebuildThreshold = 8;

    // Map the core FFI's FfiOperationError to a human message.
    QString startErrorMessage(qlonglong code) {
        switch (code) {
        case 4: // FfiOperationError::SequencerInitializationError
            return QStringLiteral(
                "Sequencer failed to initialize: This is usually a "
                "storage problem. The data directory is locked by another running "
                "sequencer / isn't writable, or there is an invalid config field."
                "It is also possible, that bedrock node address is unreachable."
            );
        case 14: // FfiOperationError::RuntimeError
            return QStringLiteral(
                "The previous sequencer start is still waiting on its node and holds the "
                "data directory. The explorer starts it again once that start gives up."
            );
        case 1: // FfiOperationError::NullPointer
            return QStringLiteral("Sequencer failed to start (NullPointer).");
        case 3: // FfiOperationError::InvalidArgument
            return QStringLiteral(
                "Sequencer failed to start: the config has an unknown or invalid field."
            );
        default:
            return QStringLiteral("Sequencer failed to start (FfiOperationError %1).").arg(code);
        }
    }

    // The explorer only follows a channel, so it never inscribes and its Bedrock funding key is
    // never used; setting a home up still takes a valid one (as lez-explorer-ui does).
    const char* const kUnusedFundingPublicKey =
        "0000000000000000000000000000000000000000000000000000000000000000";

    QString compactJson(const QJsonObject& object) {
        return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
    }

    // Starter config shown in the Settings editor (and its "Reset to default").
    // Follows the testnet LEZ channel through the local Blockchain node; the Settings
    // form edits the node URL and channel id.
    const char* const kDefaultConfig = R"JSON({
    "max_num_tx_in_block": 100,
    "mempool_max_size": 100,
    "block_create_timeout": "1h",
    "retry_pending_blocks_timeout": "7s",
    "metrics_listen_address": null,
    "bedrock_config": {
        "node_url": "http://localhost:8080",
        "channel_id": "0404040404040404040404040404040404040404040404040404040404040404"
    },
    "gossip": {
        "listen_addr": "/ip4/127.0.0.1/udp/0/quic-v1",
        "bootstrap_peers": []
    }
})JSON";

    // 64/128-bit values arrive as decimal strings (to dodge JSON double precision
    // loss), but be lenient and also accept a JSON number.
    quint64 jsonU64(const QJsonValue& value) {
        if (value.isString()) {
            bool ok = false;
            const qulonglong parsed = value.toString().toULongLong(&ok);
            return ok ? parsed : 0;
        }
        if (value.isDouble()) {
            const double number = value.toDouble();
            return number > 0.0 ? static_cast<quint64>(number) : 0;
        }
        return 0;
    }

    QString jsonStr(const QJsonValue& value) {
        if (value.isString()) {
            return value.toString();
        }
        if (value.isDouble()) {
            return QString::number(static_cast<qulonglong>(value.toDouble()));
        }
        return {};
    }

    // Account ids are Base58 (matching the wallet UI and canonical LEZ); block/tx
    // hashes are hex. These mirror the sequencer module's codec so the explorer can
    // recognise an account-shaped query and always display the canonical Base58
    // form.
    const char* const kBase58Alphabet = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";

    int base58Index(char c) {
        for (int i = 0; i < 58; ++i) {
            if (kBase58Alphabet[i] == c) {
                return i;
            }
        }
        return -1;
    }

    // Decode a Base58 string (plain Bitcoin alphabet, no checksum) into raw bytes.
    // Returns false on any non-Base58 character. Leading '1's map to leading zeros.
    bool base58Decode(const QString& s, QByteArray& out) {
        const QString t = s.trimmed();
        if (t.isEmpty()) {
            return false;
        }
        int leadingZeros = 0;
        for (int i = 0; i < t.size() && t.at(i) == QLatin1Char('1'); ++i) {
            ++leadingZeros;
        }
        QByteArray digits; // base-256, least-significant first
        for (const QChar qc : t) {
            const int idx = qc.unicode() < 128 ? base58Index(static_cast<char>(qc.unicode())) : -1;
            if (idx < 0) {
                return false;
            }
            int carry = idx;
            for (int j = 0; j < digits.size(); ++j) {
                carry += static_cast<unsigned char>(digits[j]) * 58;
                digits[j] = static_cast<char>(carry & 0xFF);
                carry >>= 8;
            }
            while (carry > 0) {
                digits.append(static_cast<char>(carry & 0xFF));
                carry >>= 8;
            }
        }
        out = QByteArray(leadingZeros, '\0');
        for (int i = digits.size(); i-- > 0;) {
            out.append(digits[i]);
        }
        return true;
    }

    // The account id if `query` is one, else "". Accounts are Base58 with a 32-byte
    // payload — a 64-hex string is a block/tx hash, not an account (matches the web
    // explorer's AccountId::from_str, which is Base58-only with no hex fallback).
    QString accountIdOrEmpty(const QString& query) {
        const QString trimmed = query.trimmed();
        QByteArray decoded;
        if (base58Decode(trimmed, decoded) && decoded.size() == 32) {
            return trimmed;
        }
        return {};
    }

    QString timestampText(quint64 timestamp) {
        QDateTime dt;
        // Tolerate either seconds or milliseconds since epoch.
        if (timestamp > 1000000000000ULL) {
            dt = QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(timestamp), QTimeZone::UTC);
        } else {
            dt = QDateTime::fromSecsSinceEpoch(static_cast<qint64>(timestamp), QTimeZone::UTC);
        }
        if (!dt.isValid()) {
            dt = QDateTime::currentDateTimeUtc();
        }
        return dt.toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")) + QStringLiteral(" UTC");
    }

    QVariantMap txObjectToMap(const QJsonObject& obj) {
        QVariantMap tx;
        if (obj.isEmpty()) {
            return tx;
        }

        tx.insert(QStringLiteral("hash"), jsonStr(obj.value(QStringLiteral("hash"))));
        const QString type = obj.value(QStringLiteral("type")).toString();
        tx.insert(QStringLiteral("type"), type);

        const auto accountsOf = [](const QJsonArray& arr) {
            QVariantList accounts;
            for (const auto& entry : arr) {
                const QJsonObject account = entry.toObject();
                QVariantMap ref;
                ref.insert(QStringLiteral("accountId"), jsonStr(account.value(QStringLiteral("account_id"))));
                // The program whose actor state the transaction touches on this account.
                const QString programAccountId = jsonStr(account.value(QStringLiteral("program_account_id")));
                if (!programAccountId.isEmpty()) {
                    ref.insert(QStringLiteral("programAccountId"), programAccountId);
                }
                // Only accounts whose nonce the transaction bumps carry one.
                const QString nonce = jsonStr(account.value(QStringLiteral("nonce")));
                if (!nonce.isEmpty()) {
                    ref.insert(QStringLiteral("nonce"), nonce);
                }
                accounts.append(ref);
            }
            return accounts;
        };

        if (type == QLatin1String("Public")) {
            tx.insert(QStringLiteral("programAccountId"), jsonStr(obj.value(QStringLiteral("program_account_id"))));
            tx.insert(QStringLiteral("accounts"), accountsOf(obj.value(QStringLiteral("accounts")).toArray()));
            tx.insert(QStringLiteral("message"), jsonStr(obj.value(QStringLiteral("message"))));
            tx.insert(QStringLiteral("signatureCount"), obj.value(QStringLiteral("signature_count")).toInt());
            // Declared fee caps (null for fee-exempt/system txs); omitted when absent.
            const QJsonValue feeValue = obj.value(QStringLiteral("fee"));
            if (feeValue.isObject()) {
                const QJsonObject feeObj = feeValue.toObject();
                QVariantMap fee;
                fee.insert(QStringLiteral("payer"), jsonStr(feeObj.value(QStringLiteral("payer"))));
                fee.insert(QStringLiteral("gasLimit"), jsonStr(feeObj.value(QStringLiteral("gas_limit"))));
                fee.insert(QStringLiteral("tip"), jsonStr(feeObj.value(QStringLiteral("tip"))));
                fee.insert(QStringLiteral("maxFee"), jsonStr(feeObj.value(QStringLiteral("max_fee"))));
                tx.insert(QStringLiteral("fee"), fee);
            }
        } else if (type == QLatin1String("PrivacyPreserving")) {
            tx.insert(QStringLiteral("accounts"), accountsOf(obj.value(QStringLiteral("accounts")).toArray()));
            // One private action = nullifier + root + commitment + encrypted
            // post-state, so a single count replaced the former per-list ones.
            tx.insert(
                QStringLiteral("privateActionsCount"), obj.value(QStringLiteral("private_actions_count")).toInt()
            );
            tx.insert(
                QStringLiteral("validityWindowStart"),
                static_cast<qlonglong>(jsonU64(obj.value(QStringLiteral("validity_window_start"))))
            );
            tx.insert(
                QStringLiteral("validityWindowEnd"),
                static_cast<qlonglong>(jsonU64(obj.value(QStringLiteral("validity_window_end"))))
            );
            tx.insert(QStringLiteral("signatureCount"), obj.value(QStringLiteral("signature_count")).toInt());
            tx.insert(QStringLiteral("proofSizeBytes"), obj.value(QStringLiteral("proof_size")).toInt());
            // The fee is paid inside the proof; only its refund target is public.
            const QJsonValue feeValue = obj.value(QStringLiteral("fee"));
            if (feeValue.isObject()) {
                const QJsonObject feeObj = feeValue.toObject();
                QVariantMap fee;
                fee.insert(QStringLiteral("refundTo"), jsonStr(feeObj.value(QStringLiteral("refund_to"))));
                fee.insert(QStringLiteral("hasFallback"), feeObj.value(QStringLiteral("has_fallback")).toBool());
                tx.insert(QStringLiteral("fee"), fee);
            }
        }

        return tx;
    }

    QVariantMap blockObjectToMap(const QJsonObject& obj) {
        QVariantMap block;
        if (obj.isEmpty()) {
            return block;
        }

        block.insert(QStringLiteral("blockId"), static_cast<qlonglong>(jsonU64(obj.value(QStringLiteral("block_id")))));
        block.insert(QStringLiteral("hash"), jsonStr(obj.value(QStringLiteral("hash"))));
        block.insert(QStringLiteral("prevBlockHash"), jsonStr(obj.value(QStringLiteral("prev_block_hash"))));
        block.insert(QStringLiteral("timestampText"), timestampText(jsonU64(obj.value(QStringLiteral("timestamp")))));

        const QString status = obj.value(QStringLiteral("bedrock_status")).toString(QStringLiteral("Pending"));
        block.insert(QStringLiteral("status"), status);

        const QJsonArray txArray = obj.value(QStringLiteral("transactions")).toArray();
        QVariantList transactions;
        transactions.reserve(txArray.size());
        for (const auto& txValue : txArray) {
            const QVariantMap tx = txObjectToMap(txValue.toObject());
            if (!tx.isEmpty()) {
                transactions.append(tx);
            }
        }
        block.insert(QStringLiteral("transactions"), transactions);
        block.insert(QStringLiteral("txCount"), transactions.size());

        return block;
    }

    QVariantMap blockJsonToMap(const QString& json) {
        if (json.isEmpty()) {
            return {};
        }
        const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
        return doc.isObject() ? blockObjectToMap(doc.object()) : QVariantMap();
    }

    // The native token program's address; an account's native balance is its actor state there.
    const char* const kNativeTokenProgramHex = "0000000000000000000000000000000000000000000000000000000000000000";

    // Decodes a native balance actor state like LEZ's `native_token::decode_balance`: empty is 0,
    // otherwise 16 little-endian bytes of a non-zero u128, and false for anything else.
    // (Ported from lez-explorer-ui #45.)
    bool decodeNativeBalance(const QByteArray& data, QString& out) {
        if (data.isEmpty()) {
            out = QStringLiteral("0");
            return true;
        }
        if (data.size() != 16) {
            return false;
        }
        QByteArray value(16, '\0'); // big-endian, for long division by 10
        for (int i = 0; i < 16; ++i) {
            value[i] = data.at(15 - i);
        }
        const auto isZero = [&value]() {
            return std::all_of(value.cbegin(), value.cend(), [](char byte) { return byte == '\0'; });
        };
        if (isZero()) {
            return false;
        }
        QString digits;
        while (!isZero()) {
            int remainder = 0;
            for (int i = 0; i < value.size(); ++i) {
                const int current = (remainder << 8) | static_cast<unsigned char>(value.at(i));
                value[i] = static_cast<char>(current / 10);
                remainder = current % 10;
            }
            digits.prepend(QLatin1Char(static_cast<char>('0' + remainder)));
        }
        out = digits;
        return true;
    }

    // Two shapes arrive here: lez_core 0.8's getAccount (actor_states as `{ program, data }` in
    // hex, the native token program's holding the balance) and the indexer path's, already
    // mapped to `balance` + `{ program_account_id, data_size }` by srcGetAccount.
    QVariantMap accountJsonToMap(
        const QString& accountId, const QString& json, const std::function<QString(const QString&)>& idHexToBase58
    ) {
        if (json.isEmpty()) {
            return {};
        }
        const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
        if (!doc.isObject()) {
            return {};
        }
        const QJsonObject obj = doc.object();

        QVariantMap account;
        account.insert(QStringLiteral("accountId"),
                       accountId); // payload omits it; inject the queried id
        QString nonce = jsonStr(obj.value(QStringLiteral("nonce")));
        account.insert(QStringLiteral("nonce"), nonce.isEmpty() ? QStringLiteral("0") : nonce);

        const bool indexerShape = obj.contains(QStringLiteral("balance"));
        QString balance = QStringLiteral("0");
        bool balanceValid = true;
        if (indexerShape) {
            // Null means the native actor state holds an invalid encoding.
            const QJsonValue balanceValue = obj.value(QStringLiteral("balance"));
            balanceValid = !balanceValue.isNull();
            const QString s = jsonStr(balanceValue);
            if (!s.isEmpty()) {
                balance = s;
            }
        }

        QVariantList actorStates;
        for (const auto& entry : obj.value(QStringLiteral("actor_states")).toArray()) {
            const QJsonObject stateObj = entry.toObject();
            QVariantMap state;
            if (indexerShape) {
                state.insert(QStringLiteral("programAccountId"),
                             jsonStr(stateObj.value(QStringLiteral("program_account_id"))));
                state.insert(QStringLiteral("dataSizeBytes"), stateObj.value(QStringLiteral("data_size")).toInt());
            } else {
                const QString programHex = stateObj.value(QStringLiteral("program")).toString();
                const QByteArray data =
                    QByteArray::fromHex(stateObj.value(QStringLiteral("data")).toString().toLatin1());
                if (programHex.compare(QLatin1String(kNativeTokenProgramHex), Qt::CaseInsensitive) == 0) {
                    balanceValid = decodeNativeBalance(data, balance);
                }
                state.insert(QStringLiteral("programAccountId"), idHexToBase58(programHex));
                state.insert(QStringLiteral("dataSizeBytes"), data.size());
            }
            actorStates.append(state);
        }
        // The view shows "Invalid encoding" when balanceValid is false.
        account.insert(QStringLiteral("balanceValid"), balanceValid);
        if (balanceValid) {
            account.insert(QStringLiteral("balance"), balance);
        }
        account.insert(QStringLiteral("actorStates"), actorStates);
        return account;
    }

    QVariantMap txJsonToMap(const QString& json) {
        if (json.isEmpty()) {
            return {};
        }
        const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
        return doc.isObject() ? txObjectToMap(doc.object()) : QVariantMap();
    }

} // namespace

ExplorerService::ExplorerService(LogosModules* modules, QObject* parent)
    : QObject(parent), m_modules(modules) {
    setDefaultConfig(QString::fromUtf8(kDefaultConfig));
}

ExplorerService::~ExplorerService() {
    // Defensive: ensure no poll fires while the backend is being torn down.
    if (m_pollTimer) {
        m_pollTimer->stop();
    }
}

void ExplorerService::start() {
    setConnectionStatus(QStringLiteral("Connecting"));

    // Reload the previously-saved config — or, on first launch, seed the
    // built-in default so the sequencer starts without a Settings visit — and
    // auto-start (set-once UX).
    QString saved = readConfigFile();
    if (saved.trimmed().isEmpty() && writeConfigFile(defaultConfig())) {
        saved = defaultConfig();
    }
    if (!saved.trimmed().isEmpty()) {
        setConfigText(saved);
        // This first attempt races the core module's own startup: the call
        // no-ops (returns 0) if the module isn't listening yet. pollTip keeps
        // retrying while the status stays silent.
        if (m_indexerUrl.isEmpty()) {
            m_autoStartRetriesLeft = kAutoStartRetries;
            startSequencerFromFile();
        }
    }

    // The core pushes no events — poll the tip for live head updates.
    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(kPollIntervalMs);
    connect(m_pollTimer, &QTimer::timeout, this, &ExplorerService::pollTip);
    m_pollTimer->start();

    // pollTip() makes a synchronous cross-process call into lez_core.
    // On shutdown the host SIGTERMs that dependency and only waits ~3s before
    // SIGKILL, while our IPC timeout is ~20s — so a poll landing mid-teardown
    // blocks on a dead peer and freezes the window. Stop polling the instant the
    // app starts quitting to close that window from our side.
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this]() {
        if (m_pollTimer) {
            m_pollTimer->stop();
        }
    });

    // Kick an immediate poll so the view fills without waiting a full interval.
    pollTip();
}

bool ExplorerService::applyConfigJson(QString json) {
    const QString trimmed = json.trimmed();
    if (trimmed.isEmpty()) {
        emit error(QStringLiteral("Config is empty."));
        return false;
    }
    // Reject invalid JSON up front so we never start the sequencer from garbage.
    QJsonParseError parseError;
    QJsonDocument::fromJson(trimmed.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        emit error(QStringLiteral("Invalid JSON: %1").arg(parseError.errorString()));
        return false;
    }

    if (!writeConfigFile(json)) {
        emit error(QStringLiteral("Could not write config to %1").arg(configFilePath()));
        return false;
    }
    setConfigText(json);

    const bool ok = startSequencerFromFile();
    if (!ok) {
        emit error(m_lastStartError);
    }

    // Re-baseline the poller; a (re)started sequencer may ingest afresh — and the
    // edit may have pointed it at a different channel, whose store is separate
    // and possibly empty.
    resetPollBaseline();
    refreshBlocks();
    return ok;
}

bool ExplorerService::resetSequencerCache() {
    // A saved config is required: reset_storage reads the channel from it, and we
    // restart from it afterwards. Without one there's nothing to reset against, so
    // don't wipe-then-fail-to-restart.
    if (readConfigFile().trimmed().isEmpty()) {
        emit error(QStringLiteral("Save a sequencer config before deleting the cache."));
        return false;
    }

    // reset_storage stops the sequencer and deletes its RocksDB store; then we
    // restart from the saved config so it re-indexes the current chain from
    // scratch. The recovery path for a store left stale against a reset chain.
    const qlonglong code = m_modules->lez_core.reset_storage(configFilePath(), false);
    if (code != 0) {
        emit error(QStringLiteral("Failed to delete the sequencer cache (code %1).").arg(code));
        return false;
    }

    // Store is empty now; re-baseline the poller and restart ingestion.
    resetPollBaseline();
    const bool ok = startSequencerFromFile();
    if (!ok) {
        emit error(m_lastStartError);
    }
    refreshBlocks();
    return ok;
}

void ExplorerService::refreshBlocks() {
    const QString json = srcGetBlocks(QString(), 10);
    m_recentBlocks = parseBlockArrayJson(json);

    m_newestLoadedId = 0;
    m_oldestLoadedId = 0;
    for (const QVariant& entry : std::as_const(m_recentBlocks)) {
        const quint64 id = entry.toMap().value(QStringLiteral("blockId")).toULongLong();
        if (m_newestLoadedId == 0 || id > m_newestLoadedId) {
            m_newestLoadedId = id;
        }
        if (m_oldestLoadedId == 0 || id < m_oldestLoadedId) {
            m_oldestLoadedId = id;
        }
    }
    setRecentBlocks(m_recentBlocks);
}

void ExplorerService::loadMoreBlocks() {
    if (m_oldestLoadedId <= 1) {
        return; // already at genesis
    }
    const QString json =
        srcGetBlocks(QString::number(m_oldestLoadedId), 10);
    const QVariantList older = parseBlockArrayJson(json);
    if (older.isEmpty()) {
        return;
    }

    m_recentBlocks.append(older);
    for (const QVariant& entry : older) {
        const quint64 id = entry.toMap().value(QStringLiteral("blockId")).toULongLong();
        if (id != 0 && (m_oldestLoadedId == 0 || id < m_oldestLoadedId)) {
            m_oldestLoadedId = id;
        }
    }
    setRecentBlocks(m_recentBlocks);
}

QVariantMap ExplorerService::getBlockById(QString id) {
    return blockJsonToMap(srcGetBlockById(id));
}

QVariantMap ExplorerService::getBlockByHash(QString hash) {
    return blockJsonToMap(srcGetBlockByHash(hash));
}

QVariantMap ExplorerService::getTransaction(QString hash) {
    return txJsonToMap(srcGetTransaction(hash));
}

QVariantMap ExplorerService::getAccount(QString accountId) {
    return accountJsonToMap(accountId, srcGetAccount(accountId), [this](const QString& hex) {
        return m_modules->lez_core.account_id_to_base58(hex);
    });
}

QVariantList ExplorerService::getTransactionsByAccount(QString accountId, int offset, int limit) {
    const QString json = srcGetTransactionsByAccount(accountId, offset, limit);
    if (json.isEmpty()) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isArray()) {
        return {};
    }

    QVariantList result;
    const QJsonArray array = doc.array();
    result.reserve(array.size());
    for (const auto& item : array) {
        const QVariantMap tx = txObjectToMap(item.toObject());
        if (!tx.isEmpty()) {
            result.append(tx);
        }
    }
    return result;
}

QVariantMap ExplorerService::search(QString query) {
    QVariantList blocks;
    QVariantList transactions;
    QVariantList accounts;

    const QString trimmed = query.trimmed();
    if (!trimmed.isEmpty()) {
        static const QRegularExpression hashRegex(QStringLiteral("^[0-9a-fA-F]{64}$"));
        if (hashRegex.match(trimmed).hasMatch()) {
            const QVariantMap block = getBlockByHash(trimmed);
            if (!block.isEmpty()) {
                blocks.append(block);
            }
            const QVariantMap tx = getTransaction(trimmed);
            if (!tx.isEmpty()) {
                transactions.append(tx);
            }
        }

        // Account ids are Base58 only (a hex string is a block/tx hash, not an
        // account). getAccount injects the id, so a payload with only that one
        // field means "not found".
        const QString accountId = accountIdOrEmpty(trimmed);
        if (!accountId.isEmpty()) {
            const QVariantMap account = getAccount(accountId);
            if (account.size() > 1) {
                accounts.append(account);
            }
        }

        bool ok = false;
        const quint64 blockId = trimmed.toULongLong(&ok);
        if (ok) {
            const QVariantMap block = getBlockById(QString::number(blockId));
            if (!block.isEmpty()) {
                const bool duplicate = std::any_of(blocks.cbegin(), blocks.cend(), [blockId](const QVariant& e) {
                    return e.toMap().value(QStringLiteral("blockId")).toULongLong() == blockId;
                });
                if (!duplicate) {
                    blocks.append(block);
                }
            }
        }
    }

    QVariantMap results;
    results.insert(QStringLiteral("blocks"), blocks);
    results.insert(QStringLiteral("transactions"), transactions);
    results.insert(QStringLiteral("accounts"), accounts);
    return results;
}

bool ExplorerService::applySyncStatus(const QString& json) {
    const SyncStatus parsed = parseSyncStatus(json);

    // A start that fails after start_sequencer returned success is reported only here, so the
    // reason a failed call recorded is kept.
    if (parsed.startErrorCode != 0 && m_lastStartError.isEmpty()) {
        m_lastStartError = startErrorMessage(parsed.startErrorCode);
    }
    publishSyncStatus(parsed);
    return parsed.state == QLatin1String("CaughtUp");
}

quint64 ExplorerService::applyBlockIdStatus(const QString& json) {
    const SyncStatus parsed = parseSyncStatusFromLatestBlockId(json);
    publishSyncStatus(parsed);
    return parsed.blockId;
}

void ExplorerService::publishSyncStatus(const SyncStatus& parsed) {
    // A stopped sequencer reports no reason itself — carry the remembered start
    // error into the banner's status.
    QString errorMsg = parsed.error;
    if (parsed.state == QLatin1String("Stopped") && !m_lastStartError.isEmpty()) {
        errorMsg = m_lastStartError;
    }

    // While the launch auto-start is still retrying against a booting module,
    // an empty status is expected — present it as booting, not "not running".
    QString shownState = parsed.state;
    if (parsed.state == QLatin1String("Stopped") && m_autoStartRetriesLeft > 0 && errorMsg.isEmpty()) {
        shownState = QStringLiteral("Starting");
    }

    QVariantMap status;
    status.insert(QStringLiteral("state"), shownState);
    status.insert(QStringLiteral("blockId"), static_cast<qulonglong>(parsed.blockId));
    status.insert(QStringLiteral("replayedSlot"), static_cast<qulonglong>(parsed.replayedSlot));
    status.insert(QStringLiteral("targetSlot"), static_cast<qulonglong>(parsed.targetSlot));
    status.insert(QStringLiteral("error"), errorMsg);
    status.insert(QStringLiteral("nodeReachable"), m_nodeReachable);
    status.insert(QStringLiteral("nodeUrl"), m_nodeUrl);
    setSyncStatus(status);

    // Keep the legacy health indicator in step with the richer status. Stalled
    // means ingestion is parked on a bad block — unhealthy, even though the L1
    // connection itself is fine.
    if (parsed.state == QLatin1String("Error") || parsed.state == QLatin1String("Stalled")) {
        setConnectionStatus(QStringLiteral("Error"));
    } else if (parsed.state == QLatin1String("Syncing") || parsed.state == QLatin1String("CaughtUp")) {
        setConnectionStatus(QStringLiteral("Connected"));
    } else {
        setConnectionStatus(QStringLiteral("Connecting"));
    }
}

void ExplorerService::setLezBusy(bool busy) {
    m_lezBusy = busy;
    if (!busy)
        m_lezBusyUntilMs = QDateTime::currentMSecsSinceEpoch() + kLezBusyGraceMs;
}

void ExplorerService::pollTip() {
    quint64 tip = 0;
    QString statusJson;
    const bool lezBusy = m_lezBusy || QDateTime::currentMSecsSinceEpoch() < m_lezBusyUntilMs;
    if (m_indexerUrl.isEmpty()) {
        // lez_core 0.8 getStatus says whether the in-app sequencer runs (Starting,
        // Syncing, Online) even before it has a finalized block. State queries fail
        // until the executor is online, so only then ask for the tip the feed pages from.
        statusJson = m_modules->lez_core.getStatus();
        // lez_core is proving: no answer is not "stopped". Keep the status, height and
        // blocks shown until it answers again.
        if (statusJson.isEmpty() && lezBusy)
            return;
        const bool online = applySyncStatus(statusJson);
        tip = online ? m_modules->lez_core.getLastFinalizedBlockId().trimmed().toULongLong() : 0;
        if (++m_pollsSinceProbe >= kNodeProbePolls) {
            m_pollsSinceProbe = 0;
            probeNode();
        }
    } else {
        tip = applyBlockIdStatus(srcGetLastFinalizedBlockId());
        // An indexer says how it's doing (CaughtUp, Syncing, Stalled...): show that, not the
        // "syncing" a bare block id reads as.
        bool ok = false;
        const QJsonObject st = indexerCall(QStringLiteral("getStatus"), QJsonArray{}, &ok).toObject();
        if (ok) {
            QVariantMap status;
            const QString state = st.value(QStringLiteral("state")).toString();
            status.insert(QStringLiteral("state"), state.isEmpty() ? QStringLiteral("Syncing") : state);
            status.insert(QStringLiteral("blockId"),
                          static_cast<qulonglong>(st.value(QStringLiteral("indexed_block_id")).toDouble()));
            const QString err = st.value(QStringLiteral("last_error")).toString();
            const QString stall = st.value(QStringLiteral("stall_reason")).toString();
            status.insert(QStringLiteral("error"), !err.isEmpty() ? err : stall);
            setSyncStatus(status);
            setConnectionStatus(state == QLatin1String("Stalled") || !err.isEmpty()
                                ? QStringLiteral("Error") : QStringLiteral("Connected"));
        }
    }

    // Launch auto-start retry: an empty status means no sequencer is running —
    // either the module was still booting when onContextReady's start call
    // fired (the typed call silently no-ops then) or the start failed. Retry
    // on every poll while the module answers nothing; a failed start hands over
    // to the slower retry below, so a node that comes up later is picked up.
    if (m_indexerUrl.isEmpty()) {
        if (m_autoStartRetriesLeft > 0) {
            if (!statusJson.isEmpty()) {
                m_autoStartRetriesLeft = 0;
            } else if (--m_autoStartRetriesLeft > 0 && !startSequencerFromFile()) {
                m_autoStartRetriesLeft = 0;
            }
        } else if (parseSyncStatus(statusJson).state == QLatin1String("Stopped") && !m_lastStartError.isEmpty()) {
            // No sequencer runs and the last start failed, so start again until one succeeds.
            if (++m_pollsSinceFailedStart >= kFailedStartRetryPolls) {
                m_pollsSinceFailedStart = 0;
                startSequencerFromFile();
            }
        } else {
            m_pollsSinceFailedStart = 0;
        }
    }
    // Publish the tip on every poll, including 0. The sequencer namespaces its
    // store per channel, so pointing it at a different channel reports "nothing
    // indexed" — keeping the previous channel's height published would leave the
    // banner claiming a block the sequencer no longer has.
    setChainHeight(static_cast<qlonglong>(tip));

    if (tip == 0) {
        // No finalized block yet (starting / syncing from genesis, or stopped);
        // syncStatus already conveys which. Drop any feed left over from the
        // chain we were indexing before, so the list agrees with the height we
        // just published, and re-baseline so the next block refills it.
        if (m_polledOnce || !m_recentBlocks.isEmpty()) {
            m_lastPolledTip = 0;
            m_polledOnce = false;
            clearBlockFeed();
        }
        return;
    }

    // First successful poll: fill the feed and baseline without double-loading.
    if (!m_polledOnce) {
        m_polledOnce = true;
        m_lastPolledTip = tip;
        refreshBlocks();
        return;
    }

    if (tip == m_lastPolledTip) {
        return;
    }

    // Tip moved backwards: the store was wiped and re-indexed under us (chain
    // reset, or a restart onto another channel that we didn't drive). Rebuild
    // rather than wait for the new chain to grow past the old tip, which would
    // leave the feed showing blocks that no longer exist.
    if (tip < m_lastPolledTip) {
        m_lastPolledTip = tip;
        refreshBlocks();
        return;
    }

    // Large jump / gap: rebuild the recent list from the backend.
    if (tip - m_lastPolledTip > kGapRebuildThreshold) {
        m_lastPolledTip = tip;
        refreshBlocks();
        return;
    }

    // Contiguous growth: fetch the new heads and prepend (newest first).
    for (quint64 id = m_lastPolledTip + 1; id <= tip; ++id) {
        const QVariantMap block = fetchBlock(id);
        if (!block.isEmpty()) {
            m_recentBlocks.prepend(block);
            if (id > m_newestLoadedId) {
                m_newestLoadedId = id;
            }
            if (m_oldestLoadedId == 0) {
                m_oldestLoadedId = id;
            }
        }
    }
    m_lastPolledTip = tip;
    setRecentBlocks(m_recentBlocks);
}

void ExplorerService::resetPollBaseline() {
    m_lastPolledTip = 0;
    m_polledOnce = false;
    // The height is published, so it must be dropped here too — otherwise the
    // previous chain's tip stays on the banner until (and unless) a poll on the
    // new chain overwrites it.
    setChainHeight(0);
}

void ExplorerService::clearBlockFeed() {
    m_recentBlocks.clear();
    m_newestLoadedId = 0;
    m_oldestLoadedId = 0;
    setRecentBlocks(m_recentBlocks);
}

QVariantMap ExplorerService::fetchBlock(quint64 blockId) {
    return blockJsonToMap(srcGetBlockById(QString::number(blockId)));
}

QVariantList ExplorerService::parseBlockArrayJson(const QString& json) const {
    if (json.isEmpty()) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isArray()) {
        return {};
    }

    QVariantList blocks;
    const QJsonArray array = doc.array();
    blocks.reserve(array.size());
    for (const auto& item : array) {
        const QVariantMap block = blockObjectToMap(item.toObject());
        if (!block.isEmpty()) {
            blocks.append(block);
        }
    }
    return blocks;
}

namespace {
    // The writable path where the edited config JSON is persisted and the sequencer
    // is started from (so the UI never deals with paths). Same logic, shared by the
    // const and non-const accessors.
    QString resolveConfigFilePath() {
        QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if (dir.isEmpty()) {
            dir = QDir::tempPath();
        }
        return QDir(dir).filePath(QStringLiteral("sequencer_config.json"));
    }
} // namespace

QString ExplorerService::configFilePath() {
    if (m_configFilePath.isEmpty()) {
        m_configFilePath = resolveConfigFilePath();
    }
    return m_configFilePath;
}

bool ExplorerService::writeConfigFile(const QString& json) {
    const QString path = configFilePath();
    const QDir dir = QFileInfo(path).dir();
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        return false;
    }
    const QByteArray bytes = json.toUtf8();
    const bool ok = file.write(bytes) == bytes.size();
    file.close();
    return ok;
}

QString ExplorerService::readConfigFile() const {
    QFile file(m_configFilePath.isEmpty() ? resolveConfigFilePath() : m_configFilePath);
    if (!file.exists() || !file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    const QString content = QString::fromUtf8(file.readAll());
    file.close();
    return content;
}

// The v0.4 sequencer reads its config with deny_unknown_fields and requires
// retry_pending_blocks_timeout, so a config written for the old indexer, or by the
// old Settings page (allow_chain_reset, consensus_info_polling_interval), fails to load
// and start_sequencer returns null with nothing said. Bring the file to the shape this
// LEZ version takes before every start. Also keep this follower off fixed ports: no
// metrics exporter (default 0.0.0.0:9000) and gossip on a port the kernel picks, so
// two Basecamps (or the standalone Explorer) can each run one.
bool ExplorerService::normalizeConfigFile() {
    const QString text = readConfigFile();
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return false;
    QJsonObject obj = doc.object();
    const QJsonObject before = obj;

    static const QStringList top = {
        QStringLiteral("home"), QStringLiteral("max_num_tx_in_block"),
        QStringLiteral("mempool_max_size"), QStringLiteral("block_create_timeout"),
        QStringLiteral("retry_pending_blocks_timeout"), QStringLiteral("bedrock_config"),
        QStringLiteral("genesis"), QStringLiteral("cross_zone"),
        QStringLiteral("metrics_listen_address"), QStringLiteral("gossip") };
    static const QStringList bedrock = {
        QStringLiteral("channel_id"), QStringLiteral("node_url"), QStringLiteral("auth"),
        QStringLiteral("priority_fee_percent"), QStringLiteral("stale_refund_slots") };

    for (const QString& key : obj.keys())
        if (!top.contains(key)) obj.remove(key);

    QJsonObject bc = obj.value(QStringLiteral("bedrock_config")).toObject();
    // The old indexer shape: addr and a top-level channel_id.
    if (!bc.contains(QStringLiteral("node_url")) && bc.contains(QStringLiteral("addr")))
        bc.insert(QStringLiteral("node_url"), bc.value(QStringLiteral("addr")));
    if (!bc.contains(QStringLiteral("channel_id")) && before.contains(QStringLiteral("channel_id")))
        bc.insert(QStringLiteral("channel_id"), before.value(QStringLiteral("channel_id")));
    for (const QString& key : bc.keys())
        if (!bedrock.contains(key)) bc.remove(key);
    // Builds before the testnet default saved devnet's channel 01…01. On a testnet node that
    // channel holds no LEZ blocks: the follower logs "NotABlock" for every inscription and never
    // catches up. Move exactly that old default to testnet's LEZ channel 04…04.
    if (bc.value(QStringLiteral("channel_id")).toString()
        == QLatin1String("0101010101010101010101010101010101010101010101010101010101010101"))
        bc.insert(QStringLiteral("channel_id"), QStringLiteral("0404040404040404040404040404040404040404040404040404040404040404"));
    obj.insert(QStringLiteral("bedrock_config"), bc);

    if (!obj.contains(QStringLiteral("retry_pending_blocks_timeout")))
        obj.insert(QStringLiteral("retry_pending_blocks_timeout"), QStringLiteral("5s"));
    if (!obj.contains(QStringLiteral("metrics_listen_address")))
        obj.insert(QStringLiteral("metrics_listen_address"), QJsonValue::Null);
    QJsonObject gossip = obj.value(QStringLiteral("gossip")).toObject();
    if (!gossip.contains(QStringLiteral("listen_addr")))
        gossip.insert(QStringLiteral("listen_addr"), QStringLiteral("/ip4/127.0.0.1/udp/0/quic-v1"));
    if (!gossip.contains(QStringLiteral("bootstrap_peers")))
        gossip.insert(QStringLiteral("bootstrap_peers"), QJsonArray());
    obj.insert(QStringLiteral("gossip"), gossip);

    // The home's channel signing key and funding key come from setup_sequencer
    // (startSequencerFromFile). lez_core 0.8 runs the start on its own thread, so the
    // backfill no longer holds the wallet's calls to the same module.

    if (obj == before)
        return true;
    const QString out = QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    if (!writeConfigFile(out))
        return false;
    setConfigText(out);
    return true;
}

bool ExplorerService::startSequencerFromFile() {
    // stops the sequencer if it's already running, then starts it with the config
    // file path.
    //
    // this has the effect of "restarting" the sequencer with the new config.
    normalizeConfigFile();
    // The sequencer's own reasons (a config field, an unreachable node) are logged by
    // its Rust side, which is silent until a logger is set.
    if (!m_loggerInitialised) {
        m_modules->lez_core.init_logger(QStringLiteral("info"));
        m_loggerInitialised = true;
    }
    // lez_core 0.8 (as lez-explorer-ui #45): the sequencer runs out of lez_core's own home
    // (an empty home means its sequencer_dir(), where reset_storage looks too). Set that home
    // up once: it holds the channel signing key start_sequencer otherwise asks for.
    if (!m_modules->lez_core.is_sequencer_set_up(QString())) {
        const QJsonObject setupArgs{
            {QStringLiteral("config"), configFilePath()},
            {QStringLiteral("funding_public_key"), QString::fromLatin1(kUnusedFundingPublicKey)},
        };
        if (m_modules->lez_core.setup_sequencer(QString(), compactJson(setupArgs)).isEmpty()) {
            m_lastStartError = QStringLiteral(
                "Could not set up the sequencer's home. If the config is invalid, open Settings, press Reset to "
                "default, then Save & Start."
            );
            return false;
        }
    }

    // The config is passed every time, so Settings edits apply; any genesis in it is dropped,
    // as a follower doesn't create the channel. No wait_for_channel: a missing channel fails
    // fast, and pollTip starts again after a failed start.
    m_modules->lez_core.stop_sequencer();
    // The Explorer reads through lez_core, never through the follower's RPC server, so let
    // the kernel pick its port: the default 127.0.0.1:3040 is where a local LEZ sequencer
    // (the wallet's "Local" network) listens, and a second Basecamp's Explorer would clash.
    const QJsonObject overrides{
        {QStringLiteral("config"), configFilePath()},
        {QStringLiteral("rpc_listen_address"), QStringLiteral("127.0.0.1:0")},
    };
    const qlonglong code = m_modules->lez_core.start_sequencer(QString(), compactJson(overrides));
    if (code != 0) {
        // Code 4 covers a bad config and an unreachable node alike, so only a refused config gets its own message.
        m_lastStartError = code == 4 && !savedConfigAccepted()
                         ? QStringLiteral("The saved config is invalid. Open Settings, press Reset to default, then Save & Start.")
                         : startErrorMessage(code);
        return false;
    }
    m_lastStartError.clear();
    return true;
}

QString ExplorerService::nodeUrlFromConfig() const {
    const QJsonDocument doc = QJsonDocument::fromJson(readConfigFile().toUtf8());
    QString url = doc.object()
                      .value(QStringLiteral("bedrock_config")).toObject()
                      .value(QStringLiteral("node_url")).toString().trimmed();
    while (url.endsWith(QLatin1Char('/')))
        url.chop(1);
    return url;
}

void ExplorerService::probeNode() {
    if (m_probeInFlight)
        return;
    const QString url = nodeUrlFromConfig();
    if (url.isEmpty())
        return;
    m_nodeUrl = url;
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    QNetworkRequest req(QUrl(url + QStringLiteral("/cryptarchia/info")));
    req.setTransferTimeout(2000);
    m_probeInFlight = true;
    QNetworkReply* reply = m_net->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        m_probeInFlight = false;
        // Any HTTP answer means a node is listening there; only no answer at all is "offline".
        const bool reachable = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid();
        reply->deleteLater();
        if (reachable == m_nodeReachable && m_syncStatus.value(QStringLiteral("nodeUrl")).toString() == m_nodeUrl)
            return;
        m_nodeReachable = reachable;
        QVariantMap status = m_syncStatus;
        status.insert(QStringLiteral("nodeReachable"), reachable);
        status.insert(QStringLiteral("nodeUrl"), m_nodeUrl);
        setSyncStatus(status);
    });
}

bool ExplorerService::savedConfigAccepted() {
    // lez_core has no config check, so set up a throwaway home from the config, which parses it and starts nothing.
    QTemporaryDir scratch;
    if (!scratch.isValid()) {
        return true;
    }
    const QJsonObject setupArgs{
        {QStringLiteral("config"), configFilePath()},
        {QStringLiteral("funding_public_key"), QString::fromLatin1(kUnusedFundingPublicKey)},
    };
    return !m_modules->lez_core.setup_sequencer(scratch.filePath(QStringLiteral("home")), compactJson(setupArgs)).isEmpty();
}

// ---- Reading from a network's indexer --------------------------------------------------
//
// The indexer answers the same reads lez_core does (getBlocks, getBlockById, ...), as
// JSON-RPC over HTTP, but in the chain's own nested shape. These turn it into lez_core's
// flattened shape, so the parsers above and every page stay as they are.

namespace {

QString bytesToHex(const QJsonValue& v) {
    if (v.isString())
        return v.toString();
    QByteArray bytes;
    for (const auto& b : v.toArray())
        bytes.append(static_cast<char>(b.toInt()));
    return QString::fromLatin1(bytes.toHex());
}

// {"Public": {...}} / {"PrivacyPreserving": {...}} -> lez_core's tx object.
QJsonObject indexerTxToCore(const QJsonObject& wrapped) {
    QJsonObject out;
    if (wrapped.isEmpty())
        return out;
    const QString type = wrapped.keys().first();
    const QJsonObject o = wrapped.value(type).toObject();
    const QJsonObject msg = o.value(QStringLiteral("message")).toObject();
    const QJsonObject ctx = msg.value(QStringLiteral("public_context")).toObject();
    const QJsonObject witness = o.value(QStringLiteral("witness_set")).toObject();

    out.insert(QStringLiteral("hash"), o.value(QStringLiteral("hash")));
    out.insert(QStringLiteral("type"), type);

    QJsonArray accounts;
    for (const auto& a : ctx.value(QStringLiteral("actors")).toArray()) {
        const QJsonObject actor = a.toObject();
        QJsonObject ref;
        ref.insert(QStringLiteral("account_id"), actor.value(QStringLiteral("account_id")));
        ref.insert(QStringLiteral("program_account_id"), actor.value(QStringLiteral("program_account_id")));
        accounts.append(ref);
    }
    out.insert(QStringLiteral("accounts"), accounts);
    out.insert(QStringLiteral("signature_count"),
               witness.value(QStringLiteral("signatures_and_public_keys")).toArray().size());

    const QJsonValue fee = msg.value(QStringLiteral("fee"));
    if (fee.isObject())
        out.insert(QStringLiteral("fee"), fee);

    if (type == QLatin1String("Public")) {
        const QJsonObject root = msg.value(QStringLiteral("root")).toObject();
        out.insert(QStringLiteral("program_account_id"),
                   root.value(QStringLiteral("to")).toObject().value(QStringLiteral("program_account_id")));
        out.insert(QStringLiteral("message"), bytesToHex(root.value(QStringLiteral("message"))));
    } else {
        // Best effort until a private transaction is seen on a network: the proof's size,
        // and the private actions when the message lists them.
        const QJsonValue proof = witness.value(QStringLiteral("proof"));
        const int proofSize = proof.isArray() ? proof.toArray().size()
                            : proof.isString() ? proof.toString().size() / 2 : 0;
        out.insert(QStringLiteral("proof_size"), proofSize);
        out.insert(QStringLiteral("private_actions_count"),
                   msg.value(QStringLiteral("private_actions")).toArray().size());
    }
    return out;
}

QJsonObject indexerBlockToCore(const QJsonObject& b) {
    QJsonObject out;
    if (b.isEmpty())
        return out;
    const QJsonObject header = b.value(QStringLiteral("header")).toObject();
    out.insert(QStringLiteral("block_id"), header.value(QStringLiteral("block_id")));
    out.insert(QStringLiteral("hash"), header.value(QStringLiteral("hash")));
    out.insert(QStringLiteral("prev_block_hash"), header.value(QStringLiteral("prev_block_hash")));
    out.insert(QStringLiteral("timestamp"), header.value(QStringLiteral("timestamp")));
    if (b.contains(QStringLiteral("bedrock_status")))
        out.insert(QStringLiteral("bedrock_status"), b.value(QStringLiteral("bedrock_status")));
    QJsonArray txs;
    for (const auto& t : b.value(QStringLiteral("body")).toObject().value(QStringLiteral("transactions")).toArray())
        txs.append(indexerTxToCore(t.toObject()));
    out.insert(QStringLiteral("transactions"), txs);
    return out;
}

QString toJson(const QJsonObject& o) {
    return o.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}
QString toJson(const QJsonArray& a) {
    return QString::fromUtf8(QJsonDocument(a).toJson(QJsonDocument::Compact));
}

} // namespace

void ExplorerService::setIndexerUrl(const QString& url) {
    const QString trimmed = url.trimmed();
    if (trimmed == m_indexerUrl)
        return;
    m_indexerUrl = trimmed;
    if (!m_indexerUrl.isEmpty()) {
        // No local sequencer to wait for: stop the auto-start retries and read now.
        m_autoStartRetriesLeft = 0;
        m_lastStartError.clear();
        resetPollBaseline();
        refreshBlocks();
    }
    pollTip();
    emit stateChanged();
}

QJsonValue ExplorerService::indexerCall(const QString& method, const QJsonArray& params, bool* ok) {
    if (ok) *ok = false;
    if (m_indexerUrl.isEmpty())
        return {};
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(m_indexerUrl)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setTransferTimeout(8000);
    QJsonObject body;
    body.insert(QStringLiteral("jsonrpc"), QStringLiteral("2.0"));
    body.insert(QStringLiteral("id"), 1);
    body.insert(QStringLiteral("method"), method);
    body.insert(QStringLiteral("params"), params);
    QNetworkReply* reply = m_net->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    // Synchronous, like the lez_core calls it stands in for; bounded by the timeout.
    QEventLoop loop;
    connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError)
        return {};
    const QJsonObject resp = QJsonDocument::fromJson(reply->readAll()).object();
    if (resp.contains(QStringLiteral("error")))
        return {};
    if (ok) *ok = true;
    return resp.value(QStringLiteral("result"));
}

QString ExplorerService::srcGetBlocks(const QString& before, int limit) {
    if (m_indexerUrl.isEmpty())
        return m_modules->lez_core.getBlocks(before, QString::number(limit));
    QJsonArray params;
    params.append(before.isEmpty() ? QJsonValue() : QJsonValue(before.toLongLong()));
    params.append(limit);
    bool ok = false;
    const QJsonArray blocks = indexerCall(QStringLiteral("getBlocks"), params, &ok).toArray();
    if (!ok)
        return {};
    QJsonArray out;
    for (const auto& b : blocks)
        out.append(indexerBlockToCore(b.toObject()));
    return toJson(out);
}

QString ExplorerService::srcGetBlockById(const QString& id) {
    if (m_indexerUrl.isEmpty())
        return m_modules->lez_core.getBlockById(id);
    bool ok = false;
    return toJson(indexerBlockToCore(
        indexerCall(QStringLiteral("getBlockById"), QJsonArray{id.toLongLong()}, &ok).toObject()));
}

QString ExplorerService::srcGetBlockByHash(const QString& hash) {
    if (m_indexerUrl.isEmpty())
        return m_modules->lez_core.getBlockByHash(hash);
    bool ok = false;
    return toJson(indexerBlockToCore(
        indexerCall(QStringLiteral("getBlockByHash"), QJsonArray{hash}, &ok).toObject()));
}

QString ExplorerService::srcGetTransaction(const QString& hash) {
    if (m_indexerUrl.isEmpty())
        return m_modules->lez_core.getTransaction(hash);
    bool ok = false;
    return toJson(indexerTxToCore(
        indexerCall(QStringLiteral("getTransaction"), QJsonArray{hash}, &ok).toObject()));
}

QString ExplorerService::srcGetAccount(const QString& accountId) {
    if (m_indexerUrl.isEmpty())
        return m_modules->lez_core.getAccount(accountId);
    bool ok = false;
    const QJsonValue v = indexerCall(QStringLiteral("getAccountSummary"), QJsonArray{accountId}, &ok);
    if (!ok || !v.isObject())
        return {};
    const QJsonObject s = v.toObject();
    QJsonObject out;
    out.insert(QStringLiteral("balance"), s.value(QStringLiteral("balance")));
    out.insert(QStringLiteral("nonce"), s.value(QStringLiteral("nonce")));
    QJsonArray states;
    for (const auto& st : s.value(QStringLiteral("actor_states")).toArray()) {
        const QJsonObject o = st.toObject();
        QJsonObject m;
        m.insert(QStringLiteral("program_account_id"), o.value(QStringLiteral("program_account_id")));
        m.insert(QStringLiteral("data_size"), o.value(QStringLiteral("len")));
        states.append(m);
    }
    out.insert(QStringLiteral("actor_states"), states);
    return toJson(out);
}

QString ExplorerService::srcGetTransactionsByAccount(const QString& accountId, int offset, int limit) {
    if (m_indexerUrl.isEmpty())
        return m_modules->lez_core.getTransactionsByAccount(accountId, QString::number(offset), QString::number(limit));
    bool ok = false;
    const QJsonArray txs = indexerCall(QStringLiteral("getTransactionsByAccount"),
                                       QJsonArray{accountId, offset, limit}, &ok).toArray();
    if (!ok)
        return {};
    QJsonArray out;
    for (const auto& t : txs)
        out.append(indexerTxToCore(t.toObject()));
    return toJson(out);
}

QString ExplorerService::srcGetLastFinalizedBlockId() {
    if (m_indexerUrl.isEmpty())
        return m_modules->lez_core.getLastFinalizedBlockId();
    bool ok = false;
    const QJsonValue v = indexerCall(QStringLiteral("getLastFinalizedBlockId"), QJsonArray{}, &ok);
    if (!ok || v.isNull())
        return {};
    return QString::number(static_cast<qulonglong>(v.toDouble()));
}
