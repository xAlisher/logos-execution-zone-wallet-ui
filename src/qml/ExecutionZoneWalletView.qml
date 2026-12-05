import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import "views"
import "popups"
import "Base58.js" as Base58
import "Format.js" as Format
import "explorer"

Rectangle {
    id: root

    readonly property var backend: logos.module("lez_wallet_ui")
    readonly property var accountModel: logos.model("lez_wallet_ui", "accountModel")
    readonly property var publicAccountModel: logos.model("lez_wallet_ui", "filteredAccountModel")
    readonly property var privateAccountModel: logos.model("lez_wallet_ui", "privateAccountModel")
    property bool ready: false

    Connections {
        target: logos
        function onViewModuleReadyChanged(moduleName, isReady) {
            if (moduleName === "lez_wallet_ui")
                root.ready = isReady && root.backend !== null
        }
    }

    // Map wallet FFI error codes to user-facing strings. Matches lssa/core-ffi FfiOperationError enum.
    QtObject {
        id: ffiErrors
        readonly property var codeToMessage: ({
            0: qsTr("Success"),
            1: qsTr("Invalid argument (null pointer)"),
            2: qsTr("Invalid UTF-8 string"),
            3: qsTr("Invalid argument (malformed or unappiable)"),
            4: qsTr("Sequencer not initialized"),
            5: qsTr("Wallet not initialized"),
            6: qsTr("Configuration error"),
            7: qsTr("Storage or persistence error"),
            8: qsTr("Network or RPC error"),
            9: qsTr("Query failed"),
            10: qsTr("Account not found"),
            11: qsTr("Key not found for account"),
            12: qsTr("Insufficient funds"),
            13: qsTr("Invalid account ID format"),
            14: qsTr("Runtime error"),
            15: qsTr("Password required but not provided"),
            16: qsTr("Block synchronization error"),
            17: qsTr("Serialization error"),
            18: qsTr("Invalid type conversion"),
            19: qsTr("Invalid key value"),
            20: qsTr("Invalid program bytecode"),
            // Fee-admission refusal: distinct from 9, which is the transfer amount check.
            21: qsTr("Insufficient balance to cover the transaction fee"),
            22: qsTr("Not supported"),
            23: qsTr("Response too big"),
            24: qsTr("Message not found"),
            25: qsTr("Wrong password, does not open the wallet storage, or the storage is corrupted"),
            26: qsTr("Would revert"),
            99: qsTr("Internal error")
        })
        function format(errorMessage) {
            if (!errorMessage || typeof errorMessage !== "string")
                return errorMessage || ""
            var match = errorMessage.match(/wallet FFI error (\d+)/)
            if (match) {
                var code = match[1]
                var msg = codeToMessage[code]
                if (msg)
                    return msg
                return qsTr("Wallet error (code %1)").arg(code)
            }
            return errorMessage
        }

        // Parse a transfer result JSON string and write to dashboardView.
        function applyTransferResult(dashboardView, raw) {
            var msg = raw || ""
            var isError = false
            try {
                var obj = JSON.parse(raw)
                if (obj.success) {
                    msg = obj.tx_hash ? qsTr("Success. Tx: %1").arg(obj.tx_hash) : qsTr("Success.")
                } else if (obj.error) {
                    msg = ffiErrors.format(obj.error)
                    isError = true
                }
            } catch (e) {
                if (msg.length > 0) isError = true
            }
            dashboardView.transferResult = msg
            dashboardView.transferResultIsError = isError
            dashboardView.transferTxHash = (obj && obj.tx_hash) ? obj.tx_hash : ""
        }
    }

    QtObject {
        id: d
        readonly property bool isWalletOpen: backend && backend.isWalletOpen
        // Until this is true the backend has not finished deciding whether there
        // is a wallet to open, so "not open" carries no information yet.
        readonly property bool isStartupResolved: backend !== null && backend.isStartupResolved
        // A saved wallet waits for its password before it can open.
        readonly property bool needsPassword: backend !== null && backend.needsPassword

        onIsStartupResolvedChanged: if (root.ready) updateStack(isWalletOpen)
        onNeedsPasswordChanged: if (root.ready) updateStack(isWalletOpen)

        property var currentComponent: null

        function updateStack(walletOpen) {
            const target = !isStartupResolved ? loadingView
                         : (walletOpen ? mainView : onboardingView)
            if (currentComponent === target)
                return
            currentComponent = target
            stackView.replace(target)
        }

        property string noticeMessage: ""
        property int noticeSeverity: LogosNotice.Error
        function showNotice(severity, message) {
            if (!message || message.length === 0) {
                noticeMessage = ""
                bottomNotice.shown = false
                return
            }
            noticeSeverity = severity
            noticeMessage = message
            bottomNotice.show()
        }
    }

    // A notice raised at startup (saved files gone, a wallet that can't be read) can come before
    // the view is connected: show what the backend holds once it is ready.
    onReadyChanged: {
        depositTarget.show()
        if (!ready) return
        d.updateStack(d.isWalletOpen)
        d.showNotice(LogosNotice.Error, root.backend.notice)
    }

    Component.onCompleted: {
        root.ready = root.backend !== null
            && logos.isViewModuleReady("lez_wallet_ui")
        if (root.ready) d.updateStack(d.isWalletOpen)
        if (root.backend)
            d.showNotice(LogosNotice.Error, root.backend.notice)
    }

    Connections {
        target: backend
        enabled: backend !== null
        function onNoticeChanged() {
            d.showNotice(LogosNotice.Error, backend.notice)
        }
    }

    color: Theme.palette.background

    // Dry runs for the Send form's inline fee: the same backend slot a send would use, with
    // dryRun set. A newer estimate drops an older one's late answer.
    QtObject {
        id: estimator
        property int generation: 0

        function run(slotName, slotArgs, feeParamsJson, onResult) {
            if (!backend || typeof backend[slotName] !== "function") {
                onResult({ ok: false, error: "", report: null })
                return
            }
            var gen = ++generation
            logos.watch(backend[slotName](slotArgs[0], slotArgs[1], slotArgs[2], feeParamsJson, true),
                function(raw) {
                    if (gen !== generation) return
                    var obj = null
                    try { obj = JSON.parse(raw) } catch (e) {}
                    if (obj && obj.success && obj.is_dry_run) {
                        onResult({ ok: true, report: obj, error: "", code: 0 })
                    } else {
                        var message = obj && obj.error ? obj.error : raw
                        var m = String(message || "").match(/wallet FFI error (\d+)/)
                        // detail: the wallet's own words, which the code alone loses.
                        onResult({ ok: false, report: null, error: ffiErrors.format(message),
                                   code: m ? parseInt(m[1]) : -1, detail: String(message || "") })
                    }
                },
                function(error) {
                    if (gen !== generation) return
                    onResult({ ok: false, report: null, error: qsTr("Error: %1").arg(error) })
                })
        }
    }

    // One send at a time: simulate it, let the user review and adjust the fee,
    // then send it with exactly the overrides that were reviewed.
    QtObject {
        id: sendFlow

        property var dashboard: null
        // The backend slot and its (from, to, amount) arguments.
        property string slot: ""
        property var args: []
        // Whether the real send generates a proof, which takes a while.
        property bool proves: false
        // Bumped per send, so a late result of an earlier one is dropped.
        property int generation: 0

        function begin(dashboardView, slotName, slotArgs, generatesProof) {
            if (!backend) return
            dashboard = dashboardView
            slot = slotName
            args = slotArgs
            proves = generatesProof
            generation += 1
            // The fee choice on the Send form (Low / Market / Fast), as fee params.
            var tierParams = dashboardView.feeParams || ""
            if (!dashboardView.previewFee) {
                send(tierParams)
                return
            }
            feeDialog.resetFields()
            feeDialog.gasLimitEditable = !generatesProof
            feeDialog.prefill(tierParams)
            feeDialog.summaryFrom = describeAccount(slotArgs[0])
            feeDialog.summaryTo = describeAccount(slotArgs[1])
            feeDialog.summaryAmount = slotArgs[2]
            feeDialog.open()
            simulate(tierParams)
        }

        // An account id (hex) as its short Base58 address; private keys (JSON) as words.
        function describeAccount(value) {
            var v = String(value || "")
            if (/^[0-9a-fA-F]{64}$/.test(v)) return Format.shortenMiddle(Base58.encode(v))
            return v.indexOf("{") === 0 ? qsTr("Private recipient (keys)") : Format.shortenMiddle(v)
        }

        function call(feeParamsJson, dryRun, onResult) {
            logos.watch(backend[slot](args[0], args[1], args[2], feeParamsJson, dryRun),
                onResult,
                function(error) { onResult(JSON.stringify({ success: false, error: qsTr("Error: %1").arg(error) })) })
        }

        function simulate(feeParamsJson) {
            feeDialog.busy = true
            feeDialog.errorText = ""
            const asked = generation
            call(feeParamsJson, true, function(raw) {
                if (asked !== generation) return
                feeDialog.busy = false
                var obj = null
                try { obj = JSON.parse(raw) } catch (e) {}
                if (obj && obj.success && obj.is_dry_run) {
                    feeDialog.simulatedParams = feeParamsJson
                    feeDialog.report = obj
                } else {
                    feeDialog.report = null
                    feeDialog.errorText = ffiErrors.format(obj && obj.error ? obj.error : raw)
                }
            })
        }

        function send(feeParamsJson) {
            feeDialog.close()
            // Pending for every send, so the button is off and the page says so until the
            // result: a public send makes no proof but still takes a few seconds.
            dashboard.transferPending = true
            dashboard.transferProving = proves
            root.walletProving = proves
            call(feeParamsJson, false, function(raw) {
                root.walletProving = false
                dashboard.transferPending = false
                ffiErrors.applyTransferResult(dashboard, raw)
            })
        }
    }

    // What the views show about a public account, keyed by its account id (hex): its initial key,
    // and whether the chain has it yet. Views ask with accountInfoWanted; answers land here.
    //   commitment: the 32-byte key commitment (64 hex), "" until known
    //   initialKey: what the LEZ command-line wallet's --to-initial-key takes: borsh SigningKeyState,
    //               00 (Schnorr, the only kind this wallet makes) + commitment; "" until known
    //   onChain:    "yes" once the sequencer returns the account; "unknown" otherwise (lez_core
    //               can't tell "not on chain" from "unreachable"); "" while the first check runs
    QtObject {
        id: accountInfoStore

        property var entries: ({})

        function put(accountIdHex, fields) {
            const next = Object.assign({}, accountInfoStore.entries)
            next[accountIdHex] = Object.assign({ commitment: "", initialKey: "", onChain: "" },
                                               next[accountIdHex] || {}, fields)
            accountInfoStore.entries = next
        }

        function want(accountIdHex) {
            const id = String(accountIdHex || "")
            if (!root.backend || !/^[0-9a-fA-F]{64}$/.test(id)) return
            const known = accountInfoStore.entries[id]
            if (!known) accountInfoStore.put(id, {})
            if (!known || known.commitment.length === 0) {
                logos.watch(root.backend.getPublicAccountKey(id),
                    function (key) {
                        const commitment = String(key || "").trim().toLowerCase()
                        if (/^[0-9a-f]{64}$/.test(commitment))
                            accountInfoStore.put(id, { commitment: commitment, initialKey: "00" + commitment })
                    },
                    function (err) { console.warn("getPublicAccountKey failed:", err) })
            }
            if (!known || known.onChain !== "yes") accountInfoStore.checkOnChain(id)
        }

        function checkOnChain(id) {
            logos.watch(root.backend.publicAccountOnChain(id),
                function (answer) { accountInfoStore.put(id, { onChain: answer === "yes" ? "yes" : "unknown" }) },
                function (err) { accountInfoStore.put(id, { onChain: "unknown" }) })
        }

        // A sync can bring an account its first credit: ask again for the ones not seen yet.
        function refresh() {
            if (!root.backend) return
            for (const id in accountInfoStore.entries)
                if (accountInfoStore.entries[id].onChain !== "yes") accountInfoStore.checkOnChain(id)
        }
    }

    Connections {
        target: root.backend
        enabled: root.backend !== null
        function onLastSyncedBlockChanged() { accountInfoStore.refresh() }
    }

    // The deposit code and where it goes, for a public account: the answer to
    // lez.choose_deposit_account and the request blockchain.bridge carries, one shape both ways.
    // null when the commitment or the channel isn't known yet.
    function depositTargetOf(accountIdHex, commitment) {
        const channel = root.backend ? (root.backend.channelId || "") : ""
        if (!/^[0-9a-f]{64}$/.test(commitment) || channel.length === 0) return null
        return {
            account_id: Base58.encode(accountIdHex),
            account_id_hex: accountIdHex,
            key_commitment_hex: commitment,
            deposit_code: Base58.encode("010000" + commitment),
            channel_id: channel,
            sequencer: root.backend.sequencerAddr
        }
    }

    // L1 → LEZ from the Bridge tab: opens the Blockchain app's Bridge with this account as the
    // recipient. The outcome goes back to the tab as a note.
    QtObject {
        id: bridgeIn

        property string note: ""
        property bool noteIsError: false

        function setNote(text, isError) {
            bridgeIn.note = text
            bridgeIn.noteIsError = isError
        }

        function request(accountIdHex) {
            bridgeIn.setNote("", false)
            if (typeof logos.request !== "function") {
                bridgeIn.setNote(qsTr("This Basecamp can't ask other apps."), true)
                return
            }
            const entry = accountInfoStore.entries[accountIdHex]
            const target = root.depositTargetOf(accountIdHex, entry ? entry.commitment : "")
            if (!target) {
                bridgeIn.setNote(qsTr("Couldn't read this account's key or the deposit channel yet. Try again in a moment."), true)
                return
            }
            logos.request("blockchain.bridge", target, function (res) {
                if (res && res.ok)
                    bridgeIn.setNote(qsTr("Opened in the Blockchain app: choose the amount there and confirm."), false)
                else if (res && res.error === "cancelled")
                    bridgeIn.setNote(qsTr("Cancelled."), false)
                else if (res && res.error === "unavailable")
                    bridgeIn.setNote(qsTr("The Blockchain app isn't installed. Install it from Package Manager, then try again."), true)
                else
                    bridgeIn.setNote(qsTr("The Blockchain app didn't open: %1").arg(res && res.error ? res.error : qsTr("no answer")), true)
            })
        }
    }

    // Another app asks where a deposit from the Logos Blockchain should land (lez.choose_deposit_account).
    // The user picks a public account here; the answer carries its deposit code (the bridge
    // metadata: base58 of 01 00 00 + the account's 32-byte key commitment) and the channel this
    // wallet's sequencer reads, so the requester never builds either. A request that arrives before
    // the wallet is open waits until it is.
    QtObject {
        id: depositTarget

        property string requestId: ""
        property string requester: ""

        function receive(reqId, requesterName) {
            if (requestId.length > 0)               // one at a time: a newer request replaces it
                logos.respond(requestId, false, undefined, "cancelled")
            requestId = reqId
            requester = requesterName || ""
            show()
        }

        function show() {
            if (requestId.length === 0 || !root.ready || !d.isWalletOpen || depositTargetDialog.opened)
                return
            depositTargetDialog.requesterName = requester
            depositTargetDialog.open()
        }

        function finish(ok, data, error) {
            if (requestId.length === 0) return
            logos.respond(requestId, ok, data, error)
            requestId = ""
        }

        function answer(accountIdHex) {
            if (!backend) { depositTargetDialog.fail(qsTr("Wallet backend unavailable.")); return }
            logos.watch(backend.getPublicAccountKey(accountIdHex),
                function (key) {
                    const commitment = (key || "").trim().toLowerCase()
                    if (!/^[0-9a-f]{64}$/.test(commitment)) {
                        depositTargetDialog.fail(qsTr("Couldn't read this account's key. Is the account synced?"))
                        return
                    }
                    const target = root.depositTargetOf(accountIdHex, commitment)
                    if (!target) {
                        depositTargetDialog.fail(qsTr("Couldn't reach the LEZ sequencer to look up its deposit channel. Check the network and try again."))
                        return
                    }
                    finish(true, target, "")
                    depositTargetDialog.finish()
                },
                function (err) { depositTargetDialog.fail(qsTr("Error: %1").arg(err)) })
        }
    }

    Connections {
        target: logos
        function onIntentRequested(requestId, intent, params, requesterName) {
            if (intent === "lez.choose_deposit_account")
                depositTarget.receive(requestId, requesterName)
        }
    }

    // A request waiting for the wallet to open is shown once it is.
    Connections {
        target: d
        function onIsWalletOpenChanged() { depositTarget.show() }
    }

    DepositTargetDialog {
        id: depositTargetDialog
        publicAccountModel: root.publicAccountModel
        onAccountChosen: (accountIdHex) => depositTarget.answer(accountIdHex)
        onDeclined: depositTarget.finish(false, undefined, "cancelled")
    }

    FeeConfirmDialog {
        id: feeDialog
        onSimulateRequested: (feeParamsJson) => sendFlow.simulate(feeParamsJson)
        onSendRequested: (feeParamsJson) => sendFlow.send(feeParamsJson)
    }

    SetLabelDialog {
        id: setLabelDialog

        onCheckAvailabilityRequested: (label) => {
            if (!backend) return
            logos.watch(backend.checkLabelAvailable(label),
                function(available) {
                    // The user may have kept typing while this round-trip was in
                    // flight — only apply the result if it still matches the
                    // current text, otherwise it's stale.
                    if (label === setLabelDialog.trimmedText) {
                        setLabelDialog.checkingAvailability = false
                        setLabelDialog.labelAvailable = available
                    }
                },
                function(error) {
                    console.warn("checkLabelAvailable failed:", error)
                    if (label === setLabelDialog.trimmedText) {
                        setLabelDialog.checkingAvailability = false
                        // Fail open — addLabel() itself still validates on submit.
                        setLabelDialog.labelAvailable = true
                    }
                })
        }

        onSaveRequested: (accountId, isPublic, label) => {
            if (!backend) {
                setLabelDialog.reportSaveError(qsTr("Wallet backend unavailable."))
                return
            }
            logos.watch(backend.addLabel(label, accountId, isPublic),
                function(errorMessage) {
                    // The dialog may have been reopened for a different account while
                    // this round-trip was in flight — only apply the result if it's
                    // still about the same account, otherwise it's stale.
                    if (setLabelDialog.accountId !== accountId || setLabelDialog.isPublic !== isPublic)
                        return
                    if (errorMessage)
                        setLabelDialog.reportSaveError(ffiErrors.format(errorMessage))
                    else
                        setLabelDialog.closeOnSaveSuccess()
                },
                function(error) {
                    if (setLabelDialog.accountId !== accountId || setLabelDialog.isPublic !== isPublic)
                        return
                    setLabelDialog.reportSaveError(error)
                })
        }
    }

    LogosToast {
        id: bottomNotice
        objectName: "lezNotice"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.spacing.large
        z: 10
        severity: d.noticeSeverity
        message: d.noticeMessage
        duration: 8000
        onDismissed: d.noticeMessage = ""
    }

    // ---- The LEZ app's frame: title, network chip, Wallet / Explorer -------

    // The network the open wallet talks to, by preset name.
    function networkNameOf(addr) {
        var a = String(addr || "").replace(/\/+$/, "")
        if (!root.backend || a.length === 0) return ""
        var presets = [[qsTr("Testnet"), root.backend.testnetUrl], [qsTr("Devnet"), root.backend.devnetUrl],
                       [qsTr("Local"), root.backend.localhostUrl]]
        for (var i = 0; i < presets.length; ++i)
            if (String(presets[i][1] || "").replace(/\/+$/, "") === a) return presets[i][0]
        return qsTr("Custom")
    }
    // ---- Tabs, by key. Unlocked: the app's six; on the way in: back to the wallet, or Explorer.
    property string currentTab: "wallet"
    // The header's chips: the network, then the wallet and the Explorer, which sync
    // separately (the wallet against the network, the Explorer through the local Blockchain
    // node). Beside the title, or under the subtitle when the window is too narrow for all three.
    readonly property bool narrow: width < 760
    readonly property var explorerStatus: root.backend && root.backend.explorerSyncStatus
                                          ? root.backend.explorerSyncStatus : ({})
    readonly property bool explorerNodeOffline: explorerStatus.nodeReachable === false

    component NetworkChip: LogosBadge {
        readonly property string name: root.networkNameOf(root.backend ? root.backend.sequencerAddr : "")
        Layout.alignment: Qt.AlignVCenter
        visible: d.isWalletOpen && name.length > 0
        text: name
        color: Theme.palette.accentOrange
        HoverHandler { id: networkChipHover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: root.currentTab = "settings" }
        LogosToolTip {
            visible: networkChipHover.hovered
            delay: 400
            placement: LogosToolTip.Bottom
            text: root.backend ? root.backend.sequencerAddr : ""
        }
    }

    // A private send's proof keeps lez_core busy for minutes. It doesn't answer the height
    // poll meanwhile, which the backend reads as "can't reach the sequencer": not a fault. While
    // the proof runs, and for a short while after (the next poll clears it), no sync problem
    // shows and the wallet chip says Proving.
    property bool walletProving: false
    property bool proofGrace: false
    onWalletProvingChanged: {
        if (walletProving) proofGrace = true
        else proofGraceTimer.restart()
    }
    Timer {
        id: proofGraceTimer
        interval: 30000
        onTriggered: root.proofGrace = false
    }
    readonly property string syncProblemShown: root.proofGrace || !root.backend ? "" : root.backend.syncProblem

    component WalletChip: LogosBadge {
        readonly property bool problem: root.syncProblemShown.length > 0
        // A few blocks behind is normal between polls: only a real catch-up reads as syncing.
        readonly property bool syncing: root.backend !== null && root.backend.currentBlockHeight > 0
                                        && root.backend.currentBlockHeight - root.backend.lastSyncedBlock > 10
        readonly property int percent: root.backend && root.backend.currentBlockHeight > 0
            ? Math.min(99, Math.floor(100 * root.backend.lastSyncedBlock / root.backend.currentBlockHeight)) : 0
        Layout.alignment: Qt.AlignVCenter
        visible: d.isWalletOpen
        text: qsTr("Wallet") + " · " + (problem ? qsTr("Not syncing")
                                        : root.walletProving ? qsTr("Proving…")
                                        : syncing ? qsTr("Syncing %1%").arg(percent) : qsTr("Synced"))
        color: problem ? Theme.palette.error
             : root.walletProving || syncing ? Theme.palette.warning : Theme.palette.success
        HoverHandler { id: walletChipHover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: root.currentTab = "balance" }
        LogosToolTip {
            visible: walletChipHover.hovered
            delay: 400
            placement: LogosToolTip.Bottom
            text: problem ? root.syncProblemShown
                : root.walletProving ? qsTr("Making the proof for your private send. The wallet syncs again when it's done.")
                : qsTr("Scanned block %1 of %2").arg(root.backend ? root.backend.lastSyncedBlock : 0)
                                                .arg(root.backend ? root.backend.currentBlockHeight : 0)
        }
    }

    component ExplorerChip: LogosBadge {
        readonly property string phase: root.explorerStatus.state || "Starting"
        readonly property bool offline: root.explorerNodeOffline
        readonly property bool failed: !offline && (phase === "Error" || phase === "Stalled"
                                                    || (phase === "Stopped" && !!root.explorerStatus.error))
        readonly property real target: Number(root.explorerStatus.targetSlot || 0)
        readonly property int percent: target > 0
            ? Math.min(99, Math.floor(100 * Number(root.explorerStatus.replayedSlot || 0) / target)) : 0
        Layout.alignment: Qt.AlignVCenter
        text: qsTr("Explorer") + " · " + (offline ? qsTr("Node offline")
                                          : failed ? qsTr("Not running")
                                          : phase === "CaughtUp" ? qsTr("Up to date")
                                          : phase === "Syncing" ? (target > 0 ? qsTr("Syncing %1%").arg(percent)
                                                                               : qsTr("Syncing"))
                                          : phase === "Stopped" ? qsTr("Not running")
                                          : qsTr("Starting"))
        color: offline || failed ? Theme.palette.error
             : phase === "CaughtUp" ? Theme.palette.success : Theme.palette.warning
        HoverHandler { id: explorerChipHover; cursorShape: Qt.PointingHandCursor }
        TapHandler {
            onTapped: {
                if (root.explorerNodeOffline) {
                    nodeOfflineDialog.open()
                } else {
                    root.currentTab = "explorer"
                }
            }
        }
        LogosToolTip {
            visible: explorerChipHover.hovered
            delay: 400
            placement: LogosToolTip.Bottom
            text: offline ? qsTr("The Blockchain node isn't answering. Click for help.")
                          : qsTr("The Explorer reads the chain through your Blockchain node.")
        }
    }

    // The three chips in a row beside the title, or wrapping under it on a narrow window.
    component StatusChips: RowLayout {
        property string tag: ""
        spacing: Theme.spacing.small
        NetworkChip { objectName: "lezNetworkChip" + parent.tag }
        WalletChip { objectName: "lezWalletChip" + parent.tag }
        ExplorerChip { objectName: "lezExplorerChip" + parent.tag }
    }
    component StatusChipsFlow: Flow {
        property string tag: ""
        spacing: Theme.spacing.small
        NetworkChip { objectName: "lezNetworkChip" + parent.tag }
        WalletChip { objectName: "lezWalletChip" + parent.tag }
        ExplorerChip { objectName: "lezExplorerChip" + parent.tag }
    }

    // ---- The Explorer's calls ----------------------------------------------
    // The Explorer tab (ExplorerView) and its block in Settings take data and send signals;
    // every backend call and intent they need is made here, and the answers go back as data:
    //   page:          the shown Explorer page's data, { key, loaded, value, txs, txsLoaded },
    //                  for the page ExplorerView last asked for (pageDataWanted)
    //   settingsReply: how the last Settings save or cache delete went,
    //                  { text, isError, savedJson }
    QtObject {
        id: explorerStore

        property var page: ({})
        property var settingsReply: ({})

        // An answer for a page counts only while that page is still the one asked for.
        function put(key, fields) {
            if (explorerStore.page.key === key)
                explorerStore.page = Object.assign({}, explorerStore.page, fields)
        }

        function load(page, quietly) {
            if (!root.backend || !page)
                return
            const key = page.key
            // Asked again for the page shown: keep what it shows until the answer comes.
            if (!quietly || explorerStore.page.key !== key)
                explorerStore.page = { key: key, loaded: false, value: ({}), txs: [], txsLoaded: false }
            const found = (value) => explorerStore.put(key, { loaded: true, value: value || ({}) })
            const none = () => explorerStore.put(key, { loaded: true, value: ({}) })
            if (page.type === "block") {
                logos.watch(root.backend.explorerGetBlockById(String(page.param)), found, none)
            } else if (page.type === "tx") {
                logos.watch(root.backend.explorerGetTransaction(page.param), found, none)
            } else if (page.type === "account") {
                logos.watch(root.backend.explorerGetAccount(page.param), found, none)
                logos.watch(root.backend.explorerGetTransactionsByAccount(page.param, 0, 10),
                    (txs) => explorerStore.put(key, { txsLoaded: true, txs: txs || [] }),
                    () => explorerStore.put(key, { txsLoaded: true, txs: [] }))
            }
        }

        function search(query, inPlace) {
            if (!root.backend)
                return
            const answer = (results) => {
                if (explorerLoader.item)
                    explorerLoader.item.searchAnswered(query, results, inPlace)
            }
            logos.watch(root.backend.explorerSearch(query), answer, () => answer(null))
        }

        function loadMore() {
            if (root.backend)
                root.backend.explorerLoadMoreBlocks()  // void slot: the blocks arrive in the PROP
        }

        // Raise whoever can manage the node.
        function launchBlockchainApp() {
            if (typeof logos === "undefined" || typeof logos.request !== "function")
                return
            // Declared under `uses` in metadata.json: Basecamp refuses an undeclared intent
            // (not_declared) and the button then does nothing.
            logos.request("basecamp.apps.launch", { app: "blockchain_ui" }, function (res) {
                console.log("[lez] basecamp.apps.launch blockchain_ui:", JSON.stringify(res))
            })
        }

        function reply(text, isError, savedJson) {
            explorerStore.settingsReply = { text: text, isError: isError, savedJson: savedJson || "" }
        }

        // On failure the backend also emits explorerError with the reason (below).
        function saveSettings(json) {
            if (!root.backend)
                return
            explorerStore.reply(qsTr("Saving…"), false)
            logos.watch(root.backend.explorerApplyConfigJson(json),
                (ok) => { if (ok) explorerStore.reply(qsTr("Saved. Sequencer starting…"), false, json) },
                (err) => explorerStore.reply(qsTr("Error: %1").arg(err), true))
        }

        function resetCache() {
            if (!root.backend)
                return
            explorerStore.reply(qsTr("Deleting cache…"), false)
            logos.watch(root.backend.explorerResetSequencerCache(),
                (ok) => { if (ok) explorerStore.reply(qsTr("Cache deleted. Sequencer restarting…"), false) },
                (err) => explorerStore.reply(qsTr("Error: %1").arg(err), true))
        }
    }
    Connections {
        target: root.backend
        ignoreUnknownSignals: true
        function onExplorerError(message) { explorerStore.reply(message, true) }
    }

    NodeOfflineDialog {
        id: nodeOfflineDialog
        nodeUrl: root.explorerStatus.nodeUrl || ""
        onOpenBlockchainAppRequested: explorerStore.launchBlockchainApp()
    }

    signal tabReselected(string key)
    readonly property var tabKeys: d.isWalletOpen
        ? ["balance", "send", "bridge", "explorer", "settings"]
        : ["wallet", "explorer"]
    readonly property var tabTitles: ({ balance: qsTr("Accounts"), send: qsTr("Send"), bridge: qsTr("Bridge"),
                                        explorer: qsTr("Explorer"),
                                        settings: qsTr("Settings"), wallet: qsTr("Wallet") })
    // A tab that isn't on the bar any more (the wallet opened or closed) falls back to the first.
    onTabKeysChanged: if (tabKeys.indexOf(currentTab) < 0) currentTab = tabKeys[0]
    onCurrentTabChanged: if (currentTab === "explorer") explorerLoader.active = true

    // The Explorer, at a page: it loads on its first visit.
    function showInExplorer(open) {
        root.currentTab = "explorer"
        explorerLoader.active = true
        Qt.callLater(function () { if (explorerLoader.item) open(explorerLoader.item) })
    }

    // The frame belongs to the app, not to the way in: the welcome, unlock and setup screens
    // stay full screen (their card offers the Explorer instead).
    readonly property bool frameShown: d.isWalletOpen || currentTab === "explorer"

    ColumnLayout {
        id: frameHeader
        visible: root.frameShown
        height: visible ? implicitHeight : 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: Theme.spacing.xlarge
        anchors.rightMargin: Theme.spacing.xlarge
        anchors.topMargin: Theme.spacing.large
        spacing: Theme.spacing.medium

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing.medium

            // Title row as in the other wallet apps: the name and its help, a line under it.
            ColumnLayout {
                spacing: Theme.spacing.tiny
                RowLayout {
                    spacing: Theme.spacing.small
                    LogosText {
                        objectName: "lezAppTitle"
                        text: qsTr("LEZ")
                        color: Theme.palette.text
                        font.pixelSize: Theme.typography.titleText
                        font.weight: Theme.typography.weightBold
                    }
                    LogosInfoButton {
                        objectName: "lezAppHelp"
                        title: qsTr("LEZ")
                        Accessible.name: qsTr("Help: LEZ")
                        text: qsTr("Your wallet on the Logos Execution Zone and an explorer for it. "
                                   + "Public accounts are visible on chain; private ones are known only "
                                   + "to you, and transfers between them are proved on this computer. "
                                   + "The Explorer needs no wallet: it reads the chain from your node.")
                    }
                }
                LogosText {
                    objectName: "lezAppSubtitle"
                    text: qsTr("Your LEZ accounts, transfers and the chain.")
                    color: Theme.palette.textSecondary
                    font.pixelSize: Theme.typography.secondaryText
                }
            }

            Item { Layout.fillWidth: true }

            // The chips, as in the other wallet apps: beside the title, or under the
            // subtitle on a narrow window.
            StatusChips {
                Layout.alignment: Qt.AlignVCenter
                visible: !root.narrow
            }
        }

        // On a narrow window the chips get their own row under the title, and wrap.
        StatusChipsFlow {
            tag: "Narrow"
            Layout.fillWidth: true
            visible: root.narrow
        }

        LogosTabBar {
            id: appTabs
            objectName: "lezAppTabs"
            Layout.fillWidth: true
            currentIndex: Math.max(0, root.tabKeys.indexOf(root.currentTab))
            Repeater {
                model: root.tabKeys
                LogosTabButton {
                    required property string modelData
                    objectName: "lezTab_" + modelData
                    text: root.tabTitles[modelData]
                    // At least its label's width; on a narrow window the bar scrolls sideways.
                    width: Math.max(implicitWidth + Theme.spacing.large,
                                    appTabs.availableWidth / Math.max(1, root.tabKeys.length))
                    // Clicking the tab you're on goes to its start (an account's page back to
                    // the list), as a tab does in the other wallets.
                    onClicked: {
                        if (root.currentTab === modelData) root.tabReselected(modelData)
                        root.currentTab = modelData
                    }
                }
            }
        }
    }

    // The Explorer tab: works with no wallet open; loaded on its first visit.
    Loader {
        id: explorerLoader
        objectName: "lezExplorerLoader"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: frameHeader.bottom
        anchors.bottom: parent.bottom
        visible: root.currentTab === "explorer"
        active: false
        sourceComponent: ExplorerView {
            recentBlocks: root.backend ? root.backend.explorerRecentBlocks : []
            chainHeight: root.backend ? root.backend.explorerChainHeight : 0
            connectionStatus: root.backend ? root.backend.explorerConnectionStatus : ""
            syncStatus: root.explorerStatus
            pageData: explorerStore.page
            onPageDataWanted: (page, quietly) => explorerStore.load(page, quietly)
            onSearchRequested: (query, inPlace) => explorerStore.search(query, inPlace)
            onLoadMoreRequested: explorerStore.loadMore()
            onOpenBlockchainAppRequested: explorerStore.launchBlockchainApp()
        }
    }

    StackView {
        id: stackView
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: root.frameShown ? frameHeader.bottom : parent.top
        anchors.topMargin: root.frameShown ? Theme.spacing.small : 0
        anchors.bottom: parent.bottom
        visible: root.currentTab !== "explorer"

        Component {
            id: loadingView
            LoadingView {}
        }

        Component {
            id: onboardingView
            OnboardingView {
                id: onboarding

                devnetUrl: backend ? backend.devnetUrl : ""
                testnetUrl: backend ? backend.testnetUrl : ""
                localhostUrl: backend ? backend.localhostUrl : ""
                // A saved wallet: the home screen asks for its password; "I already have a
                // wallet" starts from its paths.
                savedWallet: d.needsPassword
                savedConfigPath: backend ? backend.configPath : ""
                savedStoragePath: backend ? backend.storagePath : ""

                onUnlockWallet: function(password) {
                    if (!backend) return
                    onboarding.unlockBusy = true
                    // "" on success, the reason otherwise; a wrong password stays on the home screen.
                    logos.watch(backend.unlockSaved(password),
                        function(errorMessage) {
                            onboarding.unlockBusy = false
                            if (errorMessage) onboarding.unlockFailed(errorMessage)
                            else d.updateStack(d.isWalletOpen)
                        },
                        function(error) {
                            onboarding.unlockBusy = false
                            onboarding.unlockFailed(qsTr("Error opening wallet: %1").arg(error))
                        }
                    )
                }
                onExploreRequested: root.showInExplorer(function (ex) { ex.goHome() })
                onDefaultPathsWanted: {
                    if (!backend) return
                    logos.watch(backend.defaultWalletFiles(),
                        function(files) {
                            if (files && files.length === 2) onboarding.offerDefaultPaths(files[0], files[1])
                        },
                        function(error) {})
                }

                onCreateWallet: function(password, sequencerUrl) {
                    if (!backend) return
                    onboarding.createError = ""
                    onboarding.busyMessage = qsTr("Creating your wallet…")
                    onboarding.busy = true
                    logos.watch(backend.createNew(password, sequencerUrl),
                        function(raw) {
                            onboarding.busy = false
                            var result = {}
                            try {
                                result = JSON.parse(raw)
                            } catch (e) {
                                onboarding.createError = qsTr("Unexpected response while creating wallet.")
                                d.updateStack(d.isWalletOpen)
                                return
                            }
                            if (!result.success) {
                                onboarding.createError = result.error || qsTr("Failed to create wallet.")
                                d.updateStack(d.isWalletOpen)
                                return
                            }
                            onboarding.showRecoveryPhrase(result.mnemonic || "")
                        },
                        function(error) {
                            onboarding.busy = false
                            onboarding.createError = qsTr("Error creating wallet: %1").arg(error)
                            d.updateStack(d.isWalletOpen)
                        }
                    )
                }

                onOpenWallet: function(configPath, storagePath, password) {
                    if (!backend) return
                    onboarding.openError = ""
                    onboarding.busyMessage = qsTr("Opening your wallet…")
                    onboarding.busy = true
                    // Empty string on success, human-readable message otherwise.
                    logos.watch(backend.openExisting(configPath, storagePath, password),
                        function(errorMessage) {
                            onboarding.busy = false
                            if (errorMessage)
                                onboarding.openError = errorMessage
                            else
                                d.updateStack(d.isWalletOpen)
                        },
                        function(error) {
                            onboarding.busy = false
                            onboarding.openError = qsTr("Error opening wallet: %1").arg(error)
                        }
                    )
                }

                onMnemonicAcknowledged: d.updateStack(d.isWalletOpen)
            }
        }

        Component {
            id: mainView
            AppView {
                id: dashboardView
                estimateFee: function (slotName, slotArgs, feeParamsJson, onResult) {
                    estimator.run(slotName, slotArgs, feeParamsJson, onResult)
                }
                page: root.currentTab
                networkName: root.networkNameOf(backend ? backend.sequencerAddr : "")
                storagePath: backend ? backend.storagePath : ""
                accountModel: root.accountModel
                publicAccountModel: root.publicAccountModel
                privateAccountModel: root.privateAccountModel
                lastSyncedBlock: backend ? backend.lastSyncedBlock : 0
                currentBlockHeight: backend ? backend.currentBlockHeight : 0
                onTabRequested: (key) => root.currentTab = key
                Connections {
                    target: root
                    function onTabReselected(key) { if (key === "balance") dashboardView.openAccountId = "" }
                }
                onViewTxInExplorerRequested: (txHash) => root.showInExplorer(function (ex) { ex.navigateTx(txHash) })
                onViewAccountInExplorerRequested: (id) => root.showInExplorer(function (ex) { ex.navigateAccount(id) })
                sequencerAddr: backend ? backend.sequencerAddr : ""
                channelId: root.backend ? root.backend.channelId : ""
                accountInfo: accountInfoStore.entries
                explorerIndexerUrl: root.backend ? root.backend.explorerIndexerUrl : ""
                explorerConfigText: root.backend ? root.backend.explorerConfigText : ""
                explorerDefaultConfig: root.backend ? root.backend.explorerDefaultConfig : ""
                explorerSettingsReply: explorerStore.settingsReply
                onExplorerSaveRequested: (json) => explorerStore.saveSettings(json)
                onExplorerResetCacheRequested: explorerStore.resetCache()
                bridgeInNote: bridgeIn.note
                bridgeInNoteIsError: bridgeIn.noteIsError
                onAccountInfoWanted: (accountIdHex) => accountInfoStore.want(accountIdHex)
                onBridgeInRequested: (accountIdHex) => bridgeIn.request(accountIdHex)
                syncProblem: root.syncProblemShown
                networkPresets: backend ? [{ name: "Devnet", url: backend.devnetUrl },
                                           { name: "Testnet", url: backend.testnetUrl },
                                           { name: "Localhost", url: backend.localhostUrl }] : []

                onCreatePublicAccountRequested: {
                    if (!backend) { console.warn("backend is null"); return }
                    // accountModel updates via NOTIFY when the backend's refreshAccounts()
                    // runs after creation.
                    logos.watch(backend.createAccountPublic(),
                        null,
                        function(error) { console.warn("createAccountPublic failed:", error) })
                }
                onCreatePrivateAccountRequested: {
                    if (!backend) { console.warn("backend is null"); return }
                    logos.watch(backend.createAccountPrivate(),
                        null,
                        function(error) { console.warn("createAccountPrivate failed:", error) })
                }
                onFetchBalancesRequested: {
                    if (!backend) { console.warn("backend is null"); return }
                    backend.refreshBalances()  // void slot, fire-and-forget
                }
                onTransferPublicRequested: (fromId, toAddress, amount) =>
                    sendFlow.begin(dashboardView, "transferPublic", [fromId, toAddress, amount], false)
                onTransferPrivateRequested: (fromId, toKeysJsonOrAddress, amount) =>
                    sendFlow.begin(dashboardView, "transferPrivate", [fromId, toKeysJsonOrAddress, amount], true)
                onTransferPrivateOwnedRequested: (fromId, toAccountId, amount) =>
                    sendFlow.begin(dashboardView, "transferPrivateOwned", [fromId, toAccountId, amount], true)
                onTransferShieldedRequested: (fromId, toKeysJsonOrAddress, amount) =>
                    sendFlow.begin(dashboardView, "transferShielded", [fromId, toKeysJsonOrAddress, amount], true)
                onTransferShieldedOwnedRequested: (fromId, toAccountId, amount) =>
                    sendFlow.begin(dashboardView, "transferShieldedOwned", [fromId, toAccountId, amount], true)
                onTransferDeshieldedRequested: (fromId, toAccountId, amount) =>
                    sendFlow.begin(dashboardView, "transferDeshielded", [fromId, toAccountId, amount], true)
                onBridgeWithdrawRequested: (fromId, bedrockAccountPkHex, amount) =>
                    sendFlow.begin(dashboardView, "bridgeWithdraw", [fromId, bedrockAccountPkHex, amount], false)
                onLabelRequested: (accountId, isPublic) => {
                    setLabelDialog.accountId = accountId
                    setLabelDialog.isPublic = isPublic
                    setLabelDialog.open()
                }
            }
        }
    }
}
