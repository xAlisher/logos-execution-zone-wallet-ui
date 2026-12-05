#ifndef LEZ_WALLET_BACKEND_H
#define LEZ_WALLET_BACKEND_H

#include <QObject>
#include <QTimer>
#include <QString>

#include "rep_LEZWalletBackend_source.h"

#include "LEZAccountFilterModel.h"
#include "explorer/ExplorerService.h"
#include "LEZWalletAccountModel.h"

class LogosAPI;
struct LogosModules;

// Source-side implementation of the LEZWalletBackend .rep interface.
// Inheriting from LEZWalletBackendSimpleSource gives us the generated PROPs
// and SLOTs from LEZWalletBackend.rep — all the simple ones flow over QtRO.
class LEZWalletBackend : public LEZWalletBackendSimpleSource {
    Q_OBJECT
    Q_PROPERTY(LEZWalletAccountModel* accountModel READ accountModel CONSTANT)
    Q_PROPERTY(LEZAccountFilterModel* filteredAccountModel READ filteredAccountModel CONSTANT)
    Q_PROPERTY(LEZAccountFilterModel* privateAccountModel READ privateAccountModel CONSTANT)

public:
    explicit LEZWalletBackend(LogosAPI* logosAPI = nullptr, QObject* parent = nullptr);
    ~LEZWalletBackend() override;

    LEZWalletAccountModel* accountModel() const { return m_accountModel; }
    LEZAccountFilterModel* filteredAccountModel() const { return m_filteredAccountModel; }
    LEZAccountFilterModel* privateAccountModel() const { return m_privateAccountModel; }

public slots:
    // Overrides of the pure-virtual slots generated from the .rep.
    QString createAccountPublic() override;
    QString createAccountPrivate() override;
    void refreshAccounts() override;
    QString getBalance(QString accountIdHex, bool isPublic) override;
    void refreshBalances() override;
    QString getPublicAccountKey(QString accountIdHex) override;
    QString publicAccountOnChain(QString accountIdHex) override;
    QString getPrivateAccountKeys(QString accountIdHex) override;
    bool syncToBlock(quint64 blockId) override;
    QString transferPublic(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun) override;
    QString transferPrivate(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun) override;
    QString transferPrivateOwned(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun) override;
    QString transferShielded(QString fromHex, QString toKeysJson, QString amountStr, QString feeParamsJson, bool dryRun) override;
    QString transferShieldedOwned(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun) override;
    QString transferDeshielded(QString fromHex, QString toHex, QString amountStr, QString feeParamsJson, bool dryRun) override;
    QString bridgeWithdraw(QString fromHex, QString bedrockAccountPkHex, QString amountStr, QString feeParamsJson, bool dryRun) override;
    QString createNew(QString password, QString sequencerAddr) override;
    QString openExisting(QString configPath, QString storagePath, QString password) override;
    QString unlockSaved(QString password) override;
    QStringList defaultWalletFiles() override;
    void copyToClipboard(QString text) override;
    bool checkLabelAvailable(QString label) override;
    QString addLabel(QString label, QString accountIdHex, bool isPublic) override;

    // Explorer tab: forwarded to m_explorer.
    bool explorerApplyConfigJson(QString json) override;
    bool explorerResetSequencerCache() override;
    void explorerRefreshBlocks() override;
    void explorerLoadMoreBlocks() override;
    QVariantMap explorerGetBlockById(QString id) override;
    QVariantMap explorerGetBlockByHash(QString hash) override;
    QVariantMap explorerGetTransaction(QString hash) override;
    QVariantMap explorerGetAccount(QString accountId) override;
    QVariantList explorerGetTransactionsByAccount(QString accountId, int offset, int limit) override;
    QVariantMap explorerSearch(QString query) override;

private slots:
    void syncNextChunk();

private:
    void persistConfigPath(const QString& path);
    void persistStoragePath(const QString& path);
    void forwardExplorerState();
    ExplorerService* m_explorer = nullptr;
    void resolveStartup(int attempt);
    void lookForDefaultWallet();
    void clearSavedPaths();
    void reportNotice(const QString& message);
    QString openErrorText(qint64 err);
    bool isAnotherWalletOpen(qint64 err);
    void forgetUnreadableWallet(qint64 err);
    bool isIgnoredDefaultWallet(const QString& storage) const;
    QString defaultWalletDir();
    void applySequencerAddrToConfig(const QString& configPath, const QString& sequencerAddr);
    qint64 openWalletAt(const QString& localConfigPath, const QString& localStoragePath, const QString& password);
    void fetchAndUpdateBlockHeights();
    void startChunkedSync();
    QVariantList buildEnrichedAccountList();

    void updateBalances();
    void refreshSequencerAddr();
    void saveWallet();
    void finishOpeningWallet();

    bool m_syncing = false;
    // Re-reads heights and balances while a wallet is open, so the Balance tab and the network
    // badge keep up without a Refresh button (incoming deposits, transfers to us).
    QTimer* m_pollTimer = nullptr;
    class QNetworkAccessManager* m_net = nullptr;
    void fetchChannelId();
    quint64 m_syncTarget = 0;
    static constexpr quint64 SYNC_CHUNK_SIZE = 100;

    LEZWalletAccountModel* m_accountModel;
    LEZAccountFilterModel* m_filteredAccountModel;
    LEZAccountFilterModel* m_privateAccountModel;

    LogosAPI* m_logosAPI;
    LogosModules* m_logos;
};

#endif // LEZ_WALLET_BACKEND_H
