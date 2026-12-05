#include "LEZWalletBackend.h"

#include <algorithm>
#include <QAbstractItemModel>
#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QRegularExpression>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QNetworkAccessManager>
#include <QUrl>

#include "logos_api.h"
#include "logos_api_client.h"
#include "logos_sdk.h"

namespace {
constexpr int POLL_INTERVAL_MS = 15000;
    const char SETTINGS_ORG[] = "Logos";
    const char SETTINGS_APP[] = "ExecutionZoneWalletUI";
    const char CONFIG_PATH_KEY[] = "configPath";
    const char STORAGE_PATH_KEY[] = "storagePath";
    const char LEZ_MODULE[] = "lez_core";
    const char TESTNET_URL[] = "https://testnet.lez.logos.co";
    const char LOCALHOST_URL[] = "http://127.0.0.1:3040";
    // The developers' pre-release network: seq-0 of the v0.4.0-rc3 devnet deployment, until it
    // has a DNS name. Users get testnet by default.
    const char DEVNET_URL[] = "http://46.225.45.199:3040";
    // The devnet's indexer, on the sequencers' host (LEZ v0.4.0-rc3 devnet announcement).
    constexpr int DEVNET_INDEXER_PORT = 8779;
    const int WALLET_FFI_SUCCESS = 0;
    // wallet_ffi_open: the storage did not decrypt (wrong password, or a damaged file).
    const int WALLET_FFI_WRONG_PASSWORD = 25;
    // lez_core's open(): an internal error, which is also its answer when it already has a
    // wallet open (it can't close one). get_sequencer_addr() tells the two apart.
    const int WALLET_FFI_INTERNAL_ERROR = 99;
    // A wallet in the default folder that lez_core couldn't read, and the file's modification
    // time then: it isn't offered again at startup until the file changes.
    const char IGNORED_STORAGE_KEY[] = "ignoredStoragePath";
    const char IGNORED_STORAGE_MTIME_KEY[] = "ignoredStorageModified";
    // Finding the default wallet at startup waits for lez_core: 50 ms x up to 100 tries.
    const int DEFAULT_WALLET_LOOKUP_RETRY_MS = 50;
    const int DEFAULT_WALLET_LOOKUP_ATTEMPTS = 100;
    // Proof generation time is unbounded on commodity hardware.
    // Timeout(-1) means "wait indefinitely", matching Qt's own convention
    // for infinite waits (e.g. QRemoteObjectPendingCall::waitForFinished(-1)).
    const Timeout NO_TIMEOUT{-1};

    // One token is 10^9 lepta. The chain deals only in lepta; the UI shows and
    // accepts only tokens. Kept in step with DECIMALS in qml/Units.js, which
    // converts the other way — if these two ever disagree, every amount in the
    // app is wrong by the difference.
    constexpr int kTokenDecimals = 9;

    // Canonical tokens ("1.5", as Units.normalizeInput leaves it) to lepta digits.
    // String arithmetic, not toDouble(): a u128 lepta figure runs far past the
    // 2^53 where a double starts dropping the digits that matter. Returns empty
    // for anything it cannot represent EXACTLY — including more decimal places
    // than the chain has, which is a refusal rather than a silent truncation of
    // someone's transfer.
    QString leptaFromToken(const QString& canonical) {
        const QString t = canonical.trimmed();
        if (t.isEmpty()) return QString();
        const int dot = t.indexOf(QLatin1Char('.'));
        const QString whole = dot < 0 ? t : t.left(dot);
        QString frac = dot < 0 ? QString() : t.mid(dot + 1);
        if (whole.isEmpty() && frac.isEmpty()) return QString();
        for (const QChar c : whole) if (!c.isDigit()) return QString();
        for (const QChar c : frac)  if (!c.isDigit()) return QString();
        if (frac.size() > kTokenDecimals) return QString();
        frac += QString(kTokenDecimals - frac.size(), QLatin1Char('0'));
        QString out = (whole.isEmpty() ? QStringLiteral("0") : whole) + frac;
        int firstSignificant = 0;
        while (firstSignificant < out.size() - 1 && out.at(firstSignificant) == QLatin1Char('0'))
            ++firstSignificant;
        return out.mid(firstSignificant);
    }

    // Convert a canonical token amount to 32-char hex (16 bytes little-endian)
    // for transfer_public/transfer_private/transfer_private_owned.
    QString amountToLe16Hex(const QString& amountStr) {
        const QString lepta = leptaFromToken(amountStr);
        if (lepta.isEmpty()) return QString();
        // Decimal string -> u128, rejecting anything that will not fit rather
        // than wrapping. The module requires __uint128_t for the same reason.
        __uint128_t value = 0;
        for (const QChar c : lepta) {
            const __uint128_t next = value * 10 + static_cast<unsigned>(c.digitValue());
            if (next < value) return QString();   // overflowed u128
            value = next;
        }
        uint8_t bytes[16] = {0};
        for (int i = 0; i < 16; ++i)
            bytes[i] = static_cast<uint8_t>((value >> (i * 8)) & 0xff);
        return QByteArray(reinterpret_cast<const char*>(bytes), 16).toHex();
    }

    // Normalise file:// URLs and OS paths to a plain local path.
    QString toLocalPath(const QString& path) {
        QString p = path.trimmed();
        if (p.startsWith(QLatin1Char('~')))
            return QDir::homePath() + p.mid(1);
        if (p.startsWith(QLatin1String("file://")))
            return QUrl(p).toLocalFile();
        return p;
    }

    // Last resort when lez_core reports no persistence directory -- see
    // LEZWalletBackend::defaultWalletDir()
    QString fallbackWalletDir() {
        QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if (base.isEmpty())
            base = QDir::tempPath();
        return QDir(base).filePath(QStringLiteral("lez_wallet"));
    }

    // createNew()'s reply shape (see the .rep): the recovery phrase has to reach
    // the view, so success cannot be signalled by an empty string the way the
    // other slots do.
    QString createResult(bool success, const QString& key, const QString& value) {
        QJsonObject obj;
        obj[QStringLiteral("success")] = success;
        obj[key] = value;
        return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }
    QString createFailed(const QString& error)    { return createResult(false, QStringLiteral("error"), error); }
    QString createSucceeded(const QString& words) { return createResult(true, QStringLiteral("mnemonic"), words); }
}

LEZWalletBackend::LEZWalletBackend(LogosAPI* logosAPI, QObject* parent)
    : LEZWalletBackendSimpleSource(parent),
      m_accountModel(new LEZWalletAccountModel(this)),
      m_filteredAccountModel(new LEZAccountFilterModel(this)),
      m_privateAccountModel(new LEZAccountFilterModel(this)),
      m_logosAPI(logosAPI ? logosAPI : new LogosAPI("lez_wallet_ui", this)),
      m_logos(new LogosModules(m_logosAPI))
{
    // Feed the transfer/withdraw "from"/"to" account-picker combo boxes.
    m_filteredAccountModel->setSourceModel(m_accountModel);
    m_privateAccountModel->setFilterByPublic(false);
    m_privateAccountModel->setSourceModel(m_accountModel);

    // Initialise PROP defaults via the generated setters.
    setIsWalletOpen(false);
    setLastSyncedBlock(0);
    setCurrentBlockHeight(0);
    setTestnetUrl(QString::fromLatin1(TESTNET_URL));
    setLocalhostUrl(QString::fromLatin1(LOCALHOST_URL));
    setDevnetUrl(QString::fromLatin1(DEVNET_URL));
    setSyncProblem(QString());

    // Load persisted config/storage paths.
    QSettings s(SETTINGS_ORG, SETTINGS_APP);
    setConfigPath(s.value(CONFIG_PATH_KEY).toString());
    setStoragePath(s.value(STORAGE_PATH_KEY).toString());
    // A wallet here opens with its password (lez_core 0.6 encrypts the storage), so the home
    // screen asks for it. "Here" is the last wallet used, else the files in lez_core's default
    // wallet folder: a lost setting must not hide a wallet that is still on disk.
    setNeedsPassword(false);
    setIsStartupResolved(false);
    QTimer::singleShot(0, this, [this]() { resolveStartup(0); });

    // The Explorer tab: works with no wallet open; owns the read-only sequencer.
    m_explorer = new ExplorerService(m_logos, this);
    connect(m_explorer, &ExplorerService::stateChanged, this, &LEZWalletBackend::forwardExplorerState);
    connect(m_explorer, &ExplorerService::error, this, &LEZWalletBackend::explorerError);
    forwardExplorerState();
    QTimer::singleShot(0, this, [this]() { m_explorer->start(); });

    // Save wallet when app quits; host may not call destructors so this is best-effort.
    connect(qApp, &QCoreApplication::aboutToQuit, this,
            [this]() { saveWallet(); }, Qt::DirectConnection);
}

LEZWalletBackend::~LEZWalletBackend()
{
    saveWallet();
    delete m_logos;
}

void LEZWalletBackend::saveWallet()
{
    if (!isWalletOpen())
        return;

    const qint64 err = m_logos->lez_core.save();
    if (err == WALLET_FFI_SUCCESS)
        return;

    qWarning() << "LEZWalletBackend: failed to save wallet, error" << err
               << "storage:" << storagePath();
    reportNotice(tr("Could not save your wallet to %1 (error %2). Recent changes "
                         "may be lost if you quit.")
                          .arg(storagePath(), QString::number(err)));
}

void LEZWalletBackend::persistConfigPath(const QString& path)
{
    const QString localPath = toLocalPath(path);
    setConfigPath(localPath);
    QSettings(SETTINGS_ORG, SETTINGS_APP).setValue(CONFIG_PATH_KEY, localPath);
}

void LEZWalletBackend::persistStoragePath(const QString& path)
{
    const QString localPath = toLocalPath(path);
    setStoragePath(localPath);
    QSettings(SETTINGS_ORG, SETTINGS_APP).setValue(STORAGE_PATH_KEY, localPath);
}

QString LEZWalletBackend::defaultWalletDir()
{
    const QString fromModule = m_logos->lez_core.wallet_dir();

    if (fromModule.isEmpty()) {
        qWarning() << "LEZWalletBackend: lez_core did not answer wallet_dir();"
                   << "not guessing a wallet location.";
        return QString();
    }

    // Reachable, but running without host-provisioned persistence -- a bare
    // logoscore, say. The fallback is unmanaged, so say so loudly.
    if (fromModule == QLatin1String("-")) {
        qWarning() << "LEZWalletBackend: lez_core has no persistence directory;"
                   << "falling back to" << fallbackWalletDir();
        return fallbackWalletDir();
    }

    return fromModule;
}

// Blank the value first so a failure that repeats verbatim still emits a change.
// Without this a second identical save failure would set the same string, QtRO
// would see no change, and the notice would never reach the view -- which is the
// only reason this ever needed a clear-from-the-view slot.
void LEZWalletBackend::reportNotice(const QString& message)
{
    setNotice(QString());
    setNotice(message);
}

void LEZWalletBackend::clearSavedPaths()
{
    QSettings s(SETTINGS_ORG, SETTINGS_APP);
    s.remove(CONFIG_PATH_KEY);
    s.remove(STORAGE_PATH_KEY);
    setConfigPath(QString());
    setStoragePath(QString());
}

qint64 LEZWalletBackend::openWalletAt(const QString& localConfigPath, const QString& localStoragePath, const QString& password)
{
    return m_logos->lez_core.open(localConfigPath, localStoragePath, password, true);
}

// Tags each private account with the NPK of the key group it belongs to (plus that
// group's {nullifier_public_key, viewing_public_key} JSON), so the model can section
// accounts by key group instead of listing them flat. Public accounts are untouched.
QVariantList LEZWalletBackend::buildEnrichedAccountList()
{
    QVariantList raw = m_logos->lez_core.list_accounts();
    QVariantList enriched;
    enriched.reserve(raw.size());
    for (const QVariant& v : raw) {
        QVariantMap map = v.toMap();
        const QString accountId = map.value(QStringLiteral("account_id")).toString();
        const bool isPublic = map.value(QStringLiteral("is_public"), true).toBool();
        if (!isPublic) {
            const QString keysJson = getPrivateAccountKeys(accountId);
            const QJsonDocument doc = QJsonDocument::fromJson(keysJson.toUtf8());
            if (doc.isObject()) {
                map[QStringLiteral("npk")] = doc.object().value(QStringLiteral("nullifier_public_key")).toString();
                map[QStringLiteral("keys_json")] = keysJson;
            }
        }
        const QStringList labels = m_logos->lez_core.get_all_labels_for_account(accountId, !isPublic);
        if (!labels.isEmpty())
            map[QStringLiteral("name")] = labels.join(QStringLiteral(", "));
        enriched.append(map);
    }
    return enriched;
}

void LEZWalletBackend::finishOpeningWallet()
{
    setNeedsPassword(false);
    setIsWalletOpen(true);
    if (!m_pollTimer) {
        m_pollTimer = new QTimer(this);
        m_pollTimer->setInterval(POLL_INTERVAL_MS);
        connect(m_pollTimer, &QTimer::timeout, this, [this]() {
            if (isWalletOpen() && !m_syncing)
                refreshBalances();
        });
    }
    m_pollTimer->start();
    QTimer::singleShot(0, this, [this]() {
        m_accountModel->replaceFromVariantList(buildEnrichedAccountList());
        fetchAndUpdateBlockHeights();
        startChunkedSync();
        refreshSequencerAddr();
    });
}

void LEZWalletBackend::refreshAccounts()
{
    m_accountModel->replaceFromVariantList(buildEnrichedAccountList());
    fetchAndUpdateBlockHeights();
    if (!m_syncing)
        startChunkedSync();
}

void LEZWalletBackend::refreshBalances()
{
    fetchAndUpdateBlockHeights();
    if (!m_syncing)
        startChunkedSync();
}

void LEZWalletBackend::startChunkedSync()
{
    m_syncTarget = static_cast<quint64>(currentBlockHeight());
    if (m_syncTarget == 0 || static_cast<quint64>(lastSyncedBlock()) >= m_syncTarget) {
        updateBalances();
        return;
    }
    m_syncing = true;
    syncNextChunk();
}

void LEZWalletBackend::syncNextChunk()
{
    const quint64 synced = static_cast<quint64>(lastSyncedBlock());
    if (synced >= m_syncTarget) {
        m_syncing = false;
        // Sync may have discovered new private accounts (e.g. shielded transfers to a
        // foreign NPK/VPK); re-list so the model picks them up without a restart.
        m_accountModel->replaceFromVariantList(buildEnrichedAccountList());
        fetchAndUpdateBlockHeights();
        updateBalances();
        return;
    }
    const quint64 next = qMin(synced + SYNC_CHUNK_SIZE, m_syncTarget);
    m_logos->lez_core.sync_to_block(next);
    // Only read lastSyncedBlock between chunks — avoids a sequencer network
    // call (get_current_block_height) on every iteration.
    const int lastVal = m_logos->lez_core.get_last_synced_block();

    if (static_cast<quint64>(lastVal) <= synced) {
        qWarning() << "LEZWalletBackend: sync made no progress at block" << synced
                   << "(target" << m_syncTarget << "), stopping.";
        // lez_core logs the cause (often a parse error: a sequencer on another LEZ version)
        // but returns no text, so say what the person can check.
        setSyncProblem(tr("Sync stopped at block %1 of %2. The sequencer's blocks don't read "
                          "as this wallet's LEZ version: check the network.")
                           .arg(synced).arg(m_syncTarget));
        m_syncing = false;
        updateBalances();
        return;
    }

    setLastSyncedBlock(lastVal);
    setSyncProblem(QString());
    QTimer::singleShot(0, this, &LEZWalletBackend::syncNextChunk);
}

void LEZWalletBackend::updateBalances()
{
    if (!m_accountModel) return;
    bool anyFailed = false;
    for (int i = 0; i < m_accountModel->count(); ++i) {
        const QModelIndex idx = m_accountModel->index(i, 0);
        const QString addr = m_accountModel->data(idx, LEZWalletAccountModel::AccountIdRole).toString();
        const bool isPub = m_accountModel->data(idx, LEZWalletAccountModel::IsPublicRole).toBool();
        const QString bal = getBalance(addr, isPub);
        if (!bal.isEmpty())
            m_accountModel->setBalanceByAccountId(addr, bal);
        else
            anyFailed = true;
    }
    if (anyFailed)
        QTimer::singleShot(3000, this, &LEZWalletBackend::updateBalances);
    else
        saveWallet();
}

void LEZWalletBackend::fetchAndUpdateBlockHeights()
{
    const int lastVal = m_logos->lez_core.get_last_synced_block();
    const int currentVal = m_logos->lez_core.get_current_block_height();
    if (lastSyncedBlock() != lastVal)
        setLastSyncedBlock(lastVal);
    if (currentBlockHeight() != currentVal)
        setCurrentBlockHeight(currentVal);
    // Height 0 from an open wallet: the sequencer didn't answer.
    if (isWalletOpen() && currentVal <= 0)
        setSyncProblem(tr("Can't reach the sequencer at %1. Balances may be out of date.")
                           .arg(m_logos->lez_core.get_sequencer_addr()));
    else if (currentVal > 0 && syncProblem().startsWith(tr("Can't reach")))
        setSyncProblem(QString());
}


void LEZWalletBackend::refreshSequencerAddr()
{
    const QString addr = m_logos->lez_core.get_sequencer_addr();
    if (sequencerAddr() != addr) {
        setSequencerAddr(addr);
        setChannelId(QString());
    }
    if (!addr.isEmpty() && channelId().isEmpty())
        fetchChannelId();

    // The Explorer reads from the network's indexer when it has one we know of; the
    // in-app sequencer can't start yet (logos-execution-zone-module#80). Devnet only for
    // now: testnet's indexer address comes with the v0.4 launch.
    QString indexer;
    const QUrl seq(addr), devnet(QString::fromLatin1(DEVNET_URL));
    if (!addr.isEmpty() && seq.host() == devnet.host()) {
        QUrl idx;
        idx.setScheme(seq.scheme());
        idx.setHost(seq.host());
        idx.setPort(DEVNET_INDEXER_PORT);
        indexer = idx.toString();
    }
    m_explorer->setIndexerUrl(indexer);
}

// The channel a deposit has to name: asked of the sequencer itself (getChannelId), since
// lez_core has no call for it and each network (testnet, devnet, a local one) has its own.
void LEZWalletBackend::fetchChannelId()
{
    const QUrl url(sequencerAddr());
    if (!url.isValid() || url.scheme().isEmpty())
        return;
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setTransferTimeout(8000);
    QNetworkReply* reply = m_net->post(
        req, QByteArrayLiteral(R"({"jsonrpc":"2.0","id":1,"method":"getChannelId","params":[]})"));
    const QString askedOf = sequencerAddr();
    connect(reply, &QNetworkReply::finished, this, [this, reply, askedOf]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError || sequencerAddr() != askedOf)
            return;
        const QString id = QJsonDocument::fromJson(reply->readAll()).object()
                               .value(QStringLiteral("result")).toString();
        static const QRegularExpression hex64(QStringLiteral("^[0-9a-fA-F]{64}$"));
        if (hex64.match(id).hasMatch())
            setChannelId(id.toLower());
    });
}

QString LEZWalletBackend::createAccountPublic()
{
    QString result = m_logos->lez_core.create_account_public();
    if (!result.isEmpty())
        refreshAccounts();
    return result;
}

QString LEZWalletBackend::createAccountPrivate()
{
    QString result = m_logos->lez_core.create_account_private();
    if (!result.isEmpty())
        refreshAccounts();
    return result;
}

QString LEZWalletBackend::getBalance(QString accountIdHex, bool isPublic)
{
    return m_logos->lez_core.get_balance(accountIdHex, isPublic);
}

QString LEZWalletBackend::getPublicAccountKey(QString accountIdHex)
{
    return m_logos->lez_core.get_public_account_initial_key(accountIdHex);
}

QString LEZWalletBackend::publicAccountOnChain(QString accountIdHex)
{
    // get_account_public asks the sequencer for the account: JSON when the chain has it. It
    // can't say "no": lez_core 0.8.0 maps both AccountNotFound and NetworkError to "", so an
    // empty answer may only mean the sequencer is unreachable.
    const QString json = m_logos->lez_core.get_account_public(accountIdHex).trimmed();
    return json.startsWith(QLatin1Char('{')) ? QStringLiteral("yes") : QStringLiteral("unknown");
}

QString LEZWalletBackend::getPrivateAccountKeys(QString accountIdHex)
{
    return m_logos->lez_core.get_private_account_keys(accountIdHex);
}

bool LEZWalletBackend::syncToBlock(quint64 blockId)
{
    int err = m_logos->lez_core.sync_to_block(blockId);
    return err == WALLET_FFI_SUCCESS;
}

QString LEZWalletBackend::transferPublic(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun)
{
    const QString amountHex = amountToLe16Hex(amountStr);
    if (amountHex.isEmpty()) return QStringLiteral("Error: Invalid amount.");
    return m_logos->lez_core.transfer_public(fromHex, toHex, amountHex, feeParamsJson, dryRun);
}

namespace {
// Marks lez_core busy for the Explorer while a send makes its proof (not for a dry run,
// which proves nothing), so its polls don't read the silence as "sequencer not running".
class LezBusyGuard {
public:
    LezBusyGuard(ExplorerService* explorer, bool proving) : m_explorer(proving ? explorer : nullptr)
    {
        if (m_explorer) m_explorer->setLezBusy(true);
    }
    ~LezBusyGuard() { if (m_explorer) m_explorer->setLezBusy(false); }
private:
    ExplorerService* m_explorer;
};
} // namespace

QString LEZWalletBackend::transferPrivate(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun)
{
    const QString amountHex = amountToLe16Hex(amountStr);
    if (amountHex.isEmpty()) return QStringLiteral("Error: Invalid amount.");

    QString keysPayload = toHex.trimmed();
    if (!keysPayload.startsWith(QLatin1Char('{'))) {
        qDebug() << "LEZWalletBackend::transferPrivate: resolving keys via get_private_account_keys";
        const QString resolved = getPrivateAccountKeys(keysPayload);
        if (!resolved.isEmpty())
            keysPayload = resolved;
    }

    const LezBusyGuard busy(m_explorer, !dryRun);
    return m_logosAPI->getClient(LEZ_MODULE)->invokeRemoteMethod(
        LEZ_MODULE, "transfer_private",
        QVariantList{fromHex.trimmed(), keysPayload, amountHex, feeParamsJson, dryRun},
        NO_TIMEOUT).toString();
}

QString LEZWalletBackend::transferPrivateOwned(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun)
{
    const QString amountHex = amountToLe16Hex(amountStr);
    if (amountHex.isEmpty()) return QStringLiteral("Error: Invalid amount.");
    const LezBusyGuard busy(m_explorer, !dryRun);
    return m_logosAPI->getClient(LEZ_MODULE)->invokeRemoteMethod(
        LEZ_MODULE, "transfer_private_owned",
        QVariantList{fromHex.trimmed(), toHex.trimmed(), amountHex, feeParamsJson, dryRun},
        NO_TIMEOUT).toString();
}

QString LEZWalletBackend::transferShielded(QString fromHex, QString toKeysJson, QString amountStr, QString feeParamsJson, bool dryRun)
{
    const QString amountHex = amountToLe16Hex(amountStr);
    if (amountHex.isEmpty()) return QStringLiteral("Error: Invalid amount.");

    QString keysPayload = toKeysJson.trimmed();
    if (!keysPayload.startsWith(QLatin1Char('{'))) {
        qDebug() << "LEZWalletBackend::transferShielded: resolving keys via get_private_account_keys";
        const QString resolved = getPrivateAccountKeys(keysPayload);
        if (!resolved.isEmpty())
            keysPayload = resolved;
    }

    const LezBusyGuard busy(m_explorer, !dryRun);
    return m_logosAPI->getClient(LEZ_MODULE)->invokeRemoteMethod(
        LEZ_MODULE, "transfer_shielded",
        QVariantList{fromHex.trimmed(), keysPayload, amountHex, feeParamsJson, dryRun},
        NO_TIMEOUT).toString();
}

QString LEZWalletBackend::transferShieldedOwned(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun)
{
    const QString amountHex = amountToLe16Hex(amountStr);
    if (amountHex.isEmpty()) return QStringLiteral("Error: Invalid amount.");
    const LezBusyGuard busy(m_explorer, !dryRun);
    return m_logosAPI->getClient(LEZ_MODULE)->invokeRemoteMethod(
        LEZ_MODULE, "transfer_shielded_owned",
        QVariantList{fromHex.trimmed(), toHex.trimmed(), amountHex, feeParamsJson, dryRun},
        NO_TIMEOUT).toString();
}

QString LEZWalletBackend::transferDeshielded(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun)
{
    const QString amountHex = amountToLe16Hex(amountStr);
    if (amountHex.isEmpty()) return QStringLiteral("Error: Invalid amount.");
    const LezBusyGuard busy(m_explorer, !dryRun);
    return m_logosAPI->getClient(LEZ_MODULE)->invokeRemoteMethod(
        LEZ_MODULE, "transfer_deshielded",
        QVariantList{fromHex.trimmed(), toHex.trimmed(), amountHex, feeParamsJson, dryRun},
        NO_TIMEOUT).toString();
}

QString LEZWalletBackend::bridgeWithdraw(QString fromHex, QString bedrockAccountPkHex, QString amountStr, QString feeParamsJson, bool dryRun)
{
    // Canonical tokens from the view; bridge_withdraw takes lepta, and as a u64
    // rather than the u128 the transfers use — so an amount the chain could
    // express is still refused here rather than wrapped.
    const QString lepta = leptaFromToken(amountStr);
    bool ok = false;
    const quint64 amount = lepta.isEmpty() ? 0 : lepta.toULongLong(&ok);
    if (!ok || amount == 0)
        return QStringLiteral("Error: Invalid amount.");
    return m_logos->lez_core.bridge_withdraw(fromHex, bedrockAccountPkHex, amount, feeParamsJson, dryRun);
}

void LEZWalletBackend::applySequencerAddrToConfig(const QString& configPath, const QString& sequencerAddr)
{
    QJsonObject obj;
    QFile file(configPath);
    if (file.open(QIODevice::ReadOnly)) {
        obj = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
    }

    if (obj.isEmpty()) {
        obj[QStringLiteral("seq_poll_timeout")]          = QStringLiteral("30s");
        obj[QStringLiteral("seq_tx_poll_max_blocks")]    = 15;
        obj[QStringLiteral("seq_poll_max_retries")]      = 10;
        obj[QStringLiteral("seq_block_poll_max_amount")] = 100;
    }

    QJsonObject sequencerEntry;
    sequencerEntry[QStringLiteral("sequencer_addr")] = sequencerAddr;
    sequencerEntry[QStringLiteral("basic_auth")]     = QJsonValue::Null;
    obj[QStringLiteral("sequencer")] = sequencerEntry;

    QDir().mkpath(QFileInfo(configPath).absolutePath());
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        file.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
}

QString LEZWalletBackend::createNew(QString password, QString sequencerAddr)
{
    const QString defaultDir = defaultWalletDir();
    if (defaultDir.isEmpty())
        return createFailed(tr("Could not reach the wallet module. Please try again."));

    // A second wallet (another network, say) goes next to the first, in wallet-2,
    // wallet-3, ...: never over an existing one. The first stays where it is, and
    // "I already have a wallet" still finds it in the default folder.
    QString walletDir = defaultDir;
    for (int n = 2; QFile::exists(QDir(walletDir).filePath(QStringLiteral("storage.json"))); ++n) {
        if (n > 99)
            return createFailed(tr("Too many wallets next to %1. Move some away and try again.")
                                    .arg(defaultDir));
        walletDir = defaultDir + QStringLiteral("-%1").arg(n);
    }
    if (walletDir != defaultDir)
        qInfo() << "LEZWalletBackend: a wallet already exists at" << defaultDir
                << "-- creating the new one at" << walletDir;

    const QString localConfigPath = QDir(walletDir).filePath(QStringLiteral("config.json"));
    const QString localStoragePath = QDir(walletDir).filePath(QStringLiteral("storage.json"));

    if (QFile::exists(localStoragePath)) {
        qWarning() << "LEZWalletBackend: refusing to create over existing storage at"
                   << localStoragePath;
        return createFailed(tr("A wallet already exists at %1. Move or remove those "
                               "files before creating a new wallet here, or choose "
                               "\"I already have a wallet\" to open it.")
                                .arg(localStoragePath));
    }

    if (!QDir().mkpath(walletDir))
        return createFailed(tr("Could not create the wallet folder at %1.").arg(walletDir));

    // create_new reads the sequencer out of this file, so it has to exist first.
    const bool configExisted = QFile::exists(localConfigPath);
    if (!sequencerAddr.isEmpty())
        applySequencerAddrToConfig(localConfigPath, sequencerAddr);

    const QString mnemonic = m_logos->lez_core.create_new(
        localConfigPath, localStoragePath, password, true);
    if (mnemonic.isEmpty()) {
        qWarning() << "LEZWalletBackend: create_new returned no mnemonic. config:"
                   << localConfigPath << "storage:" << localStoragePath;
        if (!configExisted)
            QFile::remove(localConfigPath);
        return createFailed(tr("Failed to create the wallet at %1.").arg(walletDir));
    }

    const qint64 saveErr = m_logos->lez_core.save();
    if (saveErr != WALLET_FFI_SUCCESS || !QFile::exists(localStoragePath)) {
        qWarning() << "LEZWalletBackend: wallet created but not persisted. save error"
                   << saveErr << "storage:" << localStoragePath;
        return createFailed(tr("The wallet was created but could not be written to %1. "
                               "Nothing has been saved -- try again.")
                                .arg(localStoragePath));
    }

    persistConfigPath(localConfigPath);
    persistStoragePath(localStoragePath);
    finishOpeningWallet();
    return createSucceeded(mnemonic);
}

QString LEZWalletBackend::openExisting(QString configPath, QString storagePath, QString password)
{
    const QString localConfigPath = toLocalPath(configPath);
    const QString localStoragePath = toLocalPath(storagePath);

    if (localConfigPath.isEmpty() || localStoragePath.isEmpty())
        return tr("Select both a config file and a storage file.");

    if (!QFile::exists(localConfigPath))
        return tr("No config file at %1.").arg(localConfigPath);
    if (!QFile::exists(localStoragePath))
        return tr("No storage file at %1.").arg(localStoragePath);

    const qint64 err = openWalletAt(localConfigPath, localStoragePath, password);
    if (err != WALLET_FFI_SUCCESS) {
        qWarning() << "LEZWalletBackend: openExisting failed, error" << err
                   << "config:" << localConfigPath << "storage:" << localStoragePath;
        return openErrorText(err);
    }

    persistConfigPath(localConfigPath);
    persistStoragePath(localStoragePath);
    finishOpeningWallet();
    return QString();
}

void LEZWalletBackend::copyToClipboard(QString text)
{
    if (QGuiApplication::clipboard())
        QGuiApplication::clipboard()->setText(text);
}

bool LEZWalletBackend::checkLabelAvailable(QString label)
{
    return m_logos->lez_core.check_label_available(label.trimmed());
}

QString LEZWalletBackend::addLabel(QString label, QString accountIdHex, bool isPublic)
{
    const QString trimmedLabel = label.trimmed();
    if (trimmedLabel.isEmpty())
        return QStringLiteral("Error: Label cannot be empty.");

    const int err = m_logos->lez_core.add_label(trimmedLabel, accountIdHex.trimmed(), !isPublic);
    if (err != WALLET_FFI_SUCCESS)
        return QStringLiteral("Error: wallet FFI error %1").arg(err);

    refreshAccounts();
    return QString();
}

QString LEZWalletBackend::unlockSaved(QString password)
{
    if (!needsPassword())
        return QString();
    // An empty password is passed on: lez_core still keeps a wallet created without one
    // unencrypted, and only it can say whether this one is.
    // The first call to lez_core can race the capability handshake and come back as a default
    // 0, which reads as success for open(). version() is "" on that same rejection: ask it first.
    if (m_logos->lez_core.version().isEmpty())
        return tr("The wallet module isn't ready yet. Try again in a moment.");

    const qint64 err = openWalletAt(configPath(), storagePath(), password);
    if (err == WALLET_FFI_SUCCESS) {
        persistConfigPath(configPath());
        persistStoragePath(storagePath());
        finishOpeningWallet();
        return QString();
    }
    qWarning() << "LEZWalletBackend: could not open the saved wallet, error" << err
               << "storage:" << storagePath();
    // A password can fix only 25, and a wallet already open in lez_core needs a restart: the
    // rest is about the files, so this card would come back on every launch. Say why, forget the
    // location, go on to setup.
    if (err != WALLET_FFI_WRONG_PASSWORD && !isAnotherWalletOpen(err)) {
        forgetUnreadableWallet(err);
        return QString();
    }
    return openErrorText(err);
}

bool LEZWalletBackend::isAnotherWalletOpen(qint64 err)
{
    return err == WALLET_FFI_INTERNAL_ERROR && !m_logos->lez_core.get_sequencer_addr().isEmpty();
}

QString LEZWalletBackend::openErrorText(qint64 err)
{
    // 25: the storage didn't decrypt. lez_core can't tell a wrong password from a damaged file.
    if (err == WALLET_FFI_WRONG_PASSWORD)
        return tr("Wrong password, or the wallet file is damaged.");
    if (isAnotherWalletOpen(err))
        return tr("Another wallet is already open. Quit Basecamp and open it again to use this one.");
    return tr("Could not open the wallet (error %1).").arg(err);
}

void LEZWalletBackend::forgetUnreadableWallet(qint64 err)
{
    reportNotice(tr("Your saved wallet could not be opened (error %1), so the saved "
                    "location has been forgotten.\nConfig: %2\nStorage: %3")
                     .arg(QString::number(err), configPath(), storagePath()));
    // The default folder's wallet would be offered again at the next launch: skip it until
    // the file changes.
    QSettings s(SETTINGS_ORG, SETTINGS_APP);
    s.setValue(IGNORED_STORAGE_KEY, storagePath());
    s.setValue(IGNORED_STORAGE_MTIME_KEY, QFileInfo(storagePath()).lastModified());
    clearSavedPaths();
    setNeedsPassword(false);
}

bool LEZWalletBackend::isIgnoredDefaultWallet(const QString& storage) const
{
    QSettings s(SETTINGS_ORG, SETTINGS_APP);
    return s.value(IGNORED_STORAGE_KEY).toString() == storage
           && s.value(IGNORED_STORAGE_MTIME_KEY).toDateTime() == QFileInfo(storage).lastModified();
}

QStringList LEZWalletBackend::defaultWalletFiles()
{
    const QString dir = defaultWalletDir();
    if (dir.isEmpty())
        return {};
    const QString config = QDir(dir).filePath(QStringLiteral("config.json"));
    const QString storage = QDir(dir).filePath(QStringLiteral("storage.json"));
    if (!QFile::exists(config) || !QFile::exists(storage))
        return {};
    return {config, storage};
}

void LEZWalletBackend::resolveStartup(int attempt)
{
    // The first call to lez_core can race the capability handshake: version() is "" until it
    // has settled, so ask that first and try again shortly.
    if (m_logos->lez_core.version().isEmpty()) {
        if (attempt < DEFAULT_WALLET_LOOKUP_ATTEMPTS) {
            QTimer::singleShot(DEFAULT_WALLET_LOOKUP_RETRY_MS, this,
                               [this, attempt]() { resolveStartup(attempt + 1); });
            return;
        }
        // Still no answer: lez_core can't say whether a wallet is open, and its default folder
        // can't be asked for. A saved wallet whose files are here is still offered (Unlock asks
        // the module again); anything else says so rather than passing for a first run.
        qWarning() << "LEZWalletBackend: lez_core did not answer at startup.";
        if (!configPath().isEmpty() && !storagePath().isEmpty()
            && QFile::exists(configPath()) && QFile::exists(storagePath())) {
            setNeedsPassword(true);
        } else {
            reportNotice(tr("The wallet module didn't answer, so this app can't tell whether "
                            "there is a wallet here yet. Close the app and open it again."));
        }
        setIsStartupResolved(true);
        return;
    }
    // lez_core outlives this view: closing the app's tab unloads only the UI, so the wallet can
    // still be open (and unlocked) in the core. Then there is nothing to ask: show it.
    // get_sequencer_addr() is "" with no wallet open.
    if (!m_logos->lez_core.get_sequencer_addr().isEmpty()) {
        finishOpeningWallet();
        setIsStartupResolved(true);
        return;
    }
    if (!configPath().isEmpty() && !storagePath().isEmpty()) {
        if (QFile::exists(configPath()) && QFile::exists(storagePath())) {
            setNeedsPassword(true);
            setIsStartupResolved(true);
            return;
        }
        qWarning() << "LEZWalletBackend: saved wallet files missing, clearing saved paths."
                   << "config:" << configPath() << "storage:" << storagePath();
        reportNotice(tr("Your saved wallet files were not found, so they have been "
                        "forgotten.\nConfig: %1\nStorage: %2")
                         .arg(configPath(), storagePath()));
        clearSavedPaths();
    }
    lookForDefaultWallet();
}

void LEZWalletBackend::lookForDefaultWallet()
{
    const QStringList files = defaultWalletFiles();
    if (files.size() == 2 && !isIgnoredDefaultWallet(files.at(1))) {
        const QString& config = files.at(0);
        const QString& storage = files.at(1);
        // Offered, not remembered: it becomes the last used once it opens.
        setConfigPath(config);
        setStoragePath(storage);
        setNeedsPassword(true);
    }
    setIsStartupResolved(true);
}

// ---- Explorer tab ----------------------------------------------------------

void LEZWalletBackend::forwardExplorerState()
{
    setExplorerRecentBlocks(m_explorer->recentBlocks());
    setExplorerChainHeight(m_explorer->chainHeight());
    setExplorerConnectionStatus(m_explorer->connectionStatus());
    setExplorerSyncStatus(m_explorer->syncStatus());
    setExplorerConfigText(m_explorer->configText());
    setExplorerDefaultConfig(m_explorer->defaultConfig());
    setExplorerIndexerUrl(m_explorer->indexerUrl());
}

bool LEZWalletBackend::explorerApplyConfigJson(QString json) { return m_explorer->applyConfigJson(json); }
bool LEZWalletBackend::explorerResetSequencerCache() { return m_explorer->resetSequencerCache(); }
void LEZWalletBackend::explorerRefreshBlocks() { m_explorer->refreshBlocks(); }
void LEZWalletBackend::explorerLoadMoreBlocks() { m_explorer->loadMoreBlocks(); }
QVariantMap LEZWalletBackend::explorerGetBlockById(QString id) { return m_explorer->getBlockById(id); }
QVariantMap LEZWalletBackend::explorerGetBlockByHash(QString hash) { return m_explorer->getBlockByHash(hash); }
QVariantMap LEZWalletBackend::explorerGetTransaction(QString hash) { return m_explorer->getTransaction(hash); }
QVariantMap LEZWalletBackend::explorerGetAccount(QString accountId) { return m_explorer->getAccount(accountId); }
QVariantList LEZWalletBackend::explorerGetTransactionsByAccount(QString accountId, int offset, int limit)
{
    return m_explorer->getTransactionsByAccount(accountId, offset, limit);
}
QVariantMap LEZWalletBackend::explorerSearch(QString query) { return m_explorer->search(query); }
