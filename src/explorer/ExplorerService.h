#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QJsonArray>
#include <QJsonValue>

class QTimer;
struct LogosModules;
struct SyncStatus;

/**
 * @brief The LEZ block explorer's backend logic, inside the LEZ app's module.
 *
 * Ported from lez-explorer-ui's LezExplorerUiBackend (main @ release/0.4.0 merge).
 * A Basecamp module has one .rep backend, so the explorer can't come in as its own
 * module: the wallet backend owns one of these, forwards its state to `explorer*`
 * PROPs and its lookups to `explorer*` SLOTs. The logic is unchanged; only the
 * PROP setters became plain members (stateChanged() tells the wallet to forward).
 *
 * It owns the read-only sequencer's lifecycle in lez_core (start / stop / reset its
 * cache): one owner in one app, so the wallet and the explorer no longer race over
 * it (lez-explorer-ui#36).
 */
class ExplorerService : public QObject {
    Q_OBJECT
public:
    explicit ExplorerService(LogosModules* modules, QObject* parent = nullptr);
    ~ExplorerService() override;

    // Load the saved (or default) sequencer config, start it, start the tip poll.
    void start();

    // A network's indexer (JSON-RPC over HTTP), e.g. devnet's :8779. When set, the
    // explorer reads blocks, transactions and accounts from it and starts no sequencer of
    // its own.
    void setIndexerUrl(const QString& url);
    QString indexerUrl() const { return m_indexerUrl; }

    // A private send's proof keeps lez_core busy for minutes and its status call returns
    // nothing meanwhile. While busy (and a short while after, for the calls queued behind
    // the proof), an empty answer keeps what is shown instead of reading as "not running".
    void setLezBusy(bool busy);

    bool applyConfigJson(QString json);
    bool resetSequencerCache();
    void refreshBlocks();
    void loadMoreBlocks();
    QVariantMap getBlockById(QString id);
    QVariantMap getBlockByHash(QString hash);
    QVariantMap getTransaction(QString hash);
    QVariantMap getAccount(QString accountId);
    QVariantList getTransactionsByAccount(QString accountId, int offset, int limit);
    QVariantMap search(QString query);

    QVariantList recentBlocks() const { return m_recentBlocksProp; }
    qlonglong chainHeight() const { return m_chainHeight; }
    QString connectionStatus() const { return m_connectionStatus; }
    QVariantMap syncStatus() const { return m_syncStatus; }
    QString configText() const { return m_configText; }
    QString defaultConfig() const { return m_defaultConfig; }

signals:
    void stateChanged();
    void error(QString message);

private:
    // The PROP setters the ported code calls.
    void setRecentBlocks(const QVariantList& v) { m_recentBlocksProp = v; emit stateChanged(); }
    void setChainHeight(qlonglong v) { if (m_chainHeight != v) { m_chainHeight = v; emit stateChanged(); } }
    void setConnectionStatus(const QString& v) { if (m_connectionStatus != v) { m_connectionStatus = v; emit stateChanged(); } }
    void setSyncStatus(const QVariantMap& v) { if (m_syncStatus != v) { m_syncStatus = v; emit stateChanged(); } }
    void setConfigText(const QString& v) { if (m_configText != v) { m_configText = v; emit stateChanged(); } }
    void setDefaultConfig(const QString& v) { m_defaultConfig = v; emit stateChanged(); }

    void pollTip();
    bool applySyncStatus(const QString& json);
    quint64 applyBlockIdStatus(const QString& json);
    void publishSyncStatus(const SyncStatus& parsed);
    void resetPollBaseline();
    void clearBlockFeed();
    QVariantMap fetchBlock(quint64 blockId);
    QVariantList parseBlockArrayJson(const QString& json) const;

    QString configFilePath();
    bool writeConfigFile(const QString& json);
    bool normalizeConfigFile();
    QString readConfigFile() const;
    bool startSequencerFromFile();
    bool savedConfigAccepted();
    // lez_core reports a missing Blockchain node only in its log (getStatus stays "Starting"),
    // so ask the node ourselves and publish the answer as syncStatus.nodeReachable.
    void probeNode();
    QString nodeUrlFromConfig() const;

    // The indexer call, and the reads in lez_core's JSON shape from either source.
    QJsonValue indexerCall(const QString& method, const QJsonArray& params, bool* ok);
    QString srcGetBlocks(const QString& before, int limit);
    QString srcGetBlockById(const QString& id);
    QString srcGetBlockByHash(const QString& hash);
    QString srcGetTransaction(const QString& hash);
    QString srcGetAccount(const QString& accountId);
    QString srcGetTransactionsByAccount(const QString& accountId, int offset, int limit);
    QString srcGetLastFinalizedBlockId();

    LogosModules* m_modules = nullptr;

    QVariantList m_recentBlocksProp;
    qlonglong m_chainHeight = 0;
    QString m_connectionStatus;
    QVariantMap m_syncStatus;
    QString m_configText;
    QString m_defaultConfig;

    QString m_configFilePath;
    QString m_lastStartError;
    int m_autoStartRetriesLeft = 0;
    bool m_lezBusy = false;
    qint64 m_lezBusyUntilMs = 0;
    int m_pollsSinceFailedStart = 0;
    bool m_nodeReachable = true;
    bool m_probeInFlight = false;
    int m_pollsSinceProbe = 1000; // probe on the first poll
    QString m_nodeUrl;
    QVariantList m_recentBlocks;
    quint64 m_newestLoadedId = 0;
    quint64 m_oldestLoadedId = 0;
    quint64 m_lastPolledTip = 0;
    bool m_polledOnce = false;
    QTimer* m_pollTimer = nullptr;
    bool m_loggerInitialised = false;
    QString m_indexerUrl;
    class QNetworkAccessManager* m_net = nullptr;
};
