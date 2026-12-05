pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Logos.Controls
import Logos.Layouts
import Logos.Theme
import "../components"

// One transaction, by type: public (program, message, fee caps) or privacy-preserving
// (private actions, proof, fee paid in the proof); then the accounts it touches.
Item {
    id: page

    // --- inputs ---
    property string txHash: ""
    // The transaction as the Explorer answered ({} when it has none), once `loaded`.
    property var tx: ({})
    property bool loaded: false

    // --- outputs ---
    signal accountOpened(string accountId)
    // Ask for the transaction again: it is in no block yet.
    signal retryRequested()

    QtObject {
        id: d

        readonly property string txType: page.tx.type || ""
        readonly property bool found: Object.keys(page.tx).length > 0
        readonly property bool isPublic: d.txType === "Public"
        readonly property bool isPrivate: d.txType === "PrivacyPreserving"
        readonly property bool hasFee: page.tx.fee !== undefined
        readonly property var accounts: page.tx.accounts !== undefined ? page.tx.accounts : []

        // One field of the fee, as text ("" when the transaction doesn't declare it).
        function fee(name) {
            return page.tx.fee && page.tx.fee[name] !== undefined ? String(page.tx.fee[name]) : ""
        }

        // A transaction just sent ("View in explorer" right after Send) is in no block yet:
        // LEZ makes one about once a minute. Ask again every 5 s for 3 minutes, so it shows
        // up without a manual retry. A new page (another transaction, or a reload) starts over.
        property int tries: 0
        readonly property int maxTries: 36
        readonly property bool waitingForBlock: page.loaded && !d.found && d.tries < d.maxTries
    }

    Timer {
        interval: 5000
        repeat: true
        running: d.waitingForBlock
        onTriggered: {
            d.tries++
            page.retryRequested()
        }
    }

    LogosScrollView {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth
        contentHeight: col.implicitHeight + Theme.spacing.large

        ColumnLayout {
            id: col
            width: scroll.availableWidth
            spacing: Theme.spacing.medium

            ExSectionHeader { title: qsTr("Transaction Details") }

            LogosText {
                visible: !page.loaded
                text: qsTr("Loading…")
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }
            // The Explorer can't tell a transaction no block has included yet from one that
            // doesn't exist, so it says both; it keeps asking (see the Timer above).
            LogosText {
                objectName: "explorerTxNotFound"
                Layout.fillWidth: true
                visible: page.loaded && !d.found
                text: qsTr("Not in a block yet, or doesn't exist. Try again in a couple of minutes.")
                wrapMode: Text.WordWrap
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }

            LogosGroupBox {
                objectName: "lezExplorerTxDetails"
                Layout.fillWidth: true
                visible: page.loaded && d.found

                ColumnLayout {
                    width: parent.width
                    spacing: Theme.spacing.medium

                    ExInfoRow { label: qsTr("Hash"); value: page.tx.hash || ""; mono: true; copyable: true }
                    LogosFormField {
                        Layout.fillWidth: true
                        label: qsTr("Type")
                        labelBeside: width >= Theme.breakpoints.tablet
                        RowLayout {
                            ExTxTypeBadge { type: d.txType || "Public" }
                            Item { Layout.fillWidth: true }
                        }
                    }

                    // Public.
                    ExInfoRow {
                        visible: d.isPublic
                        label: qsTr("Program Account"); value: page.tx.programAccountId || ""; mono: true; copyable: true
                    }
                    ExInfoRow {
                        visible: d.isPublic
                        label: qsTr("Message")
                        value: page.tx.message ? page.tx.message : qsTr("(empty)")
                        mono: !!page.tx.message
                        copyable: !!page.tx.message
                    }
                    ExInfoRow {
                        visible: d.isPublic || d.isPrivate
                        label: qsTr("Signatures")
                        value: String(page.tx.signatureCount !== undefined ? page.tx.signatureCount : 0)
                    }

                    // Privacy-preserving. Each private action bundles a nullifier, root,
                    // commitment and encrypted post-state.
                    ExInfoRow {
                        visible: d.isPrivate
                        label: qsTr("Private Actions")
                        value: String(page.tx.privateActionsCount !== undefined ? page.tx.privateActionsCount : 0)
                    }
                    ExInfoRow {
                        visible: d.isPrivate
                        label: qsTr("Proof Size")
                        value: qsTr("%1 bytes").arg(page.tx.proofSizeBytes !== undefined ? page.tx.proofSizeBytes : 0)
                    }
                    ExInfoRow {
                        visible: d.isPrivate
                        label: qsTr("Validity Window")
                        value: "[" + (page.tx.validityWindowStart !== undefined ? page.tx.validityWindowStart : 0)
                               + ", " + (page.tx.validityWindowEnd !== undefined ? page.tx.validityWindowEnd : 0) + ")"
                    }
                }
            }

            // Fee declaration (public transactions only). These are the declared caps, not
            // the amount actually charged; absent for fee-exempt (system) transactions.
            LogosGroupBox {
                objectName: "lezExplorerTxFee"
                Layout.fillWidth: true
                visible: page.loaded && d.isPublic
                title: qsTr("Fee Declaration")

                ColumnLayout {
                    width: parent.width
                    spacing: Theme.spacing.medium

                    LogosText {
                        visible: !d.hasFee
                        text: qsTr("Fee-exempt (system transaction)")
                        color: Theme.palette.textMuted
                        font.pixelSize: Theme.typography.secondaryText
                    }
                    ExInfoRow {
                        visible: d.hasFee
                        label: qsTr("Payer"); value: d.fee("payer"); mono: true; copyable: true
                    }
                    ExInfoRow {
                        visible: d.hasFee
                        label: qsTr("Gas Limit"); value: d.fee("gasLimit")
                    }
                    ExInfoRow {
                        visible: d.hasFee
                        label: qsTr("Tip"); value: d.fee("tip")
                    }
                    ExInfoRow {
                        visible: d.hasFee
                        label: qsTr("Max Fee"); value: d.fee("maxFee")
                    }
                }
            }

            // A privacy-preserving fee is paid inside the proof, so the amount and payer stay
            // private; only the refund target is public.
            LogosGroupBox {
                objectName: "lezExplorerTxPrivateFee"
                Layout.fillWidth: true
                visible: page.loaded && d.isPrivate
                title: qsTr("Fee")

                ColumnLayout {
                    width: parent.width
                    spacing: Theme.spacing.medium

                    LogosText {
                        visible: !d.hasFee
                        text: qsTr("No fee declared")
                        color: Theme.palette.textMuted
                        font.pixelSize: Theme.typography.secondaryText
                    }
                    ExInfoRow {
                        visible: d.hasFee
                        label: qsTr("Paid"); value: qsTr("In proof (private)")
                    }
                    ExInfoRow {
                        visible: d.fee("refundTo").length > 0
                        label: qsTr("Refund To"); value: d.fee("refundTo"); mono: true; copyable: true
                    }
                    ExInfoRow {
                        visible: d.hasFee
                        label: qsTr("Fallback Action")
                        value: page.tx.fee && page.tx.fee.hasFallback ? qsTr("Yes") : qsTr("No")
                    }
                }
            }

            ExSectionHeader {
                visible: page.loaded && d.accounts.length > 0
                title: qsTr("Accounts (%1)").arg(d.accounts.length)
            }

            Repeater {
                model: d.accounts
                delegate: ExAccountRow {
                    id: accountRow
                    required property var modelData
                    Layout.fillWidth: true
                    account: accountRow.modelData
                    onClicked: page.accountOpened(accountRow.modelData.accountId)
                }
            }
        }
    }
}
