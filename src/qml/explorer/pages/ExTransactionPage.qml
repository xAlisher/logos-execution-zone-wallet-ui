import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Logos.Controls
import Logos.Theme
import "../components"

Item {
    id: page

    property var explorer
    readonly property var backend: explorer ? explorer.backend : null
    property string txHash: ""

    property var tx: ({})
    property bool loaded: false
    readonly property string txType: tx.type || ""
    readonly property bool found: Object.keys(page.tx).length > 0

    // A transaction just sent ("View in explorer" right after Send) is in no block yet: LEZ
    // makes one about once a minute. Ask again every 5 s for 3 minutes, so it shows up
    // without a manual retry.
    property int tries: 0
    readonly property int maxTries: 36
    readonly property bool waitingForBlock: page.loaded && !page.found && page.tries < page.maxTries

    Timer {
        interval: 5000
        repeat: true
        running: page.waitingForBlock
        onTriggered: { page.tries++; page.fetch() }
    }

    Component.onCompleted: page.fetch()

    Flickable {
        anchors.fill: parent
        contentWidth: width
        contentHeight: col.implicitHeight
        clip: true

        ColumnLayout {
            id: col
            width: parent.width
            spacing: Theme.spacing.medium

            ExSectionHeader { title: "Transaction Details" }

            LogosText {
                visible: !page.loaded
                text: "Loading…"
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }
            // The Explorer can't tell a transaction no block has included yet from one that
            // doesn't exist, so it says both; it keeps asking (see the Timer above).
            LogosText {
                objectName: "explorerTxNotFound"
                Layout.fillWidth: true
                visible: page.loaded && !page.found
                text: "Not in a block yet, or doesn't exist. Try again in a couple of minutes."
                wrapMode: Text.WordWrap
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }

            ExCard {
                Layout.fillWidth: true
                visible: page.loaded && page.found

                ExInfoRow { label: "Hash"; value: page.tx.hash || ""; mono: true; copyable: true }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacing.medium
                    ExFieldLabel { text: "Type" }
                    ExTxTypeBadge { type: page.txType || "Public"; Layout.alignment: Qt.AlignTop }
                    Item { Layout.fillWidth: true }
                }

                // Public.
                ExInfoRow {
                    visible: page.txType === "Public"
                    label: "Program Account"; value: page.tx.programAccountId || ""; mono: true; copyable: true
                }
                ExInfoRow {
                    visible: page.txType === "Public"
                    label: "Message"
                    value: page.tx.message ? page.tx.message : "(empty)"
                    mono: !!page.tx.message
                    copyable: !!page.tx.message
                }
                ExInfoRow {
                    visible: page.txType === "Public" || page.txType === "PrivacyPreserving"
                    label: "Signatures"
                    value: String(page.tx.signatureCount !== undefined ? page.tx.signatureCount : 0)
                }

                // Privacy-preserving. Each private action bundles a nullifier,
                // root, commitment and encrypted post-state.
                ExInfoRow {
                    visible: page.txType === "PrivacyPreserving"
                    label: "Private Actions"
                    value: String(page.tx.privateActionsCount !== undefined ? page.tx.privateActionsCount : 0)
                }
                ExInfoRow {
                    visible: page.txType === "PrivacyPreserving"
                    label: "Proof Size"
                    value: (page.tx.proofSizeBytes !== undefined ? page.tx.proofSizeBytes : 0) + " bytes"
                }
                ExInfoRow {
                    visible: page.txType === "PrivacyPreserving"
                    label: "Validity Window"
                    value: "[" + (page.tx.validityWindowStart !== undefined ? page.tx.validityWindowStart : 0)
                           + ", " + (page.tx.validityWindowEnd !== undefined ? page.tx.validityWindowEnd : 0) + ")"
                }
            }

            // Fee declaration (public txs only). These are the declared caps,
            // not the amount actually charged; absent for fee-exempt/system txs.
            ExSectionHeader {
                visible: page.loaded && page.txType === "Public"
                title: "Fee Declaration"
            }
            ExCard {
                Layout.fillWidth: true
                visible: page.loaded && page.txType === "Public"

                LogosText {
                    visible: page.tx.fee === undefined
                    text: "Fee-exempt (system transaction)"
                    color: Theme.palette.textMuted
                    font.pixelSize: Theme.typography.secondaryText
                }
                ExInfoRow {
                    visible: page.tx.fee !== undefined
                    label: "Payer"; value: page.tx.fee ? page.tx.fee.payer : ""; mono: true; copyable: true
                }
                ExInfoRow {
                    visible: page.tx.fee !== undefined
                    label: "Gas Limit"; value: page.tx.fee ? page.tx.fee.gasLimit : ""
                }
                ExInfoRow {
                    visible: page.tx.fee !== undefined
                    label: "Tip"; value: page.tx.fee ? page.tx.fee.tip : ""
                }
                ExInfoRow {
                    visible: page.tx.fee !== undefined
                    label: "Max Fee"; value: page.tx.fee ? page.tx.fee.maxFee : ""
                }
            }

            // Privacy-preserving fee: paid inside the proof, so the amount and
            // payer stay private; only the refund target is public.
            ExSectionHeader {
                visible: page.loaded && page.txType === "PrivacyPreserving"
                title: "Fee"
            }
            ExCard {
                Layout.fillWidth: true
                visible: page.loaded && page.txType === "PrivacyPreserving"

                LogosText {
                    visible: page.tx.fee === undefined
                    text: "No fee declared"
                    color: Theme.palette.textMuted
                    font.pixelSize: Theme.typography.secondaryText
                }
                ExInfoRow {
                    visible: page.tx.fee !== undefined
                    label: "Paid"; value: "In proof (private)"
                }
                ExInfoRow {
                    visible: page.tx.fee !== undefined && !!page.tx.fee.refundTo
                    label: "Refund To"; value: page.tx.fee ? page.tx.fee.refundTo : ""; mono: true; copyable: true
                }
                ExInfoRow {
                    visible: page.tx.fee !== undefined
                    label: "Fallback Action"; value: page.tx.fee && page.tx.fee.hasFallback ? "Yes" : "No"
                }
            }

            ExSectionHeader {
                visible: page.loaded && page.tx.accounts !== undefined && page.tx.accounts.length > 0
                title: "Accounts (" + (page.tx.accounts ? page.tx.accounts.length : 0) + ")"
            }

            Repeater {
                model: page.tx.accounts !== undefined ? page.tx.accounts : []
                delegate: ExAccountRow {
                    Layout.fillWidth: true
                    account: modelData
                    onClicked: page.explorer.navigateAccount(modelData.accountId)
                }
            }

            Item { Layout.preferredHeight: Theme.spacing.large }
        }
    }

    function fetch() {
        if (!page.backend)
            return;
        logos.watch(page.backend.getTransaction(page.txHash),
            function (result) {
                page.tx = result || ({});
                page.loaded = true;
            },
            function (err) {
                page.tx = ({});
                page.loaded = true;
            });
    }
}
