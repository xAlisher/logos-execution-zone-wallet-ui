pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Logos.Controls
import Logos.Theme
import "../components"

// One account: its balance and nonce, its actor states, then its latest transactions.
Item {
    id: page

    // --- inputs ---
    property string accountId: ""
    // The account as the Explorer answered, once `loaded`; its transactions once `txsLoaded`.
    property var account: ({})
    property bool loaded: false
    property var txs: []
    property bool txsLoaded: false

    // --- outputs ---
    signal txOpened(string hash)

    QtObject {
        id: d
        // The Explorer answers an unknown account with its id alone.
        readonly property bool found: Object.keys(page.account).length > 1
        // Per-program actor states; the native balance lives in the native token program's.
        readonly property var actorStates: page.account && page.account.actorStates ? page.account.actorStates : []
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

            ExSectionHeader { title: qsTr("Account Details") }

            LogosText {
                visible: !page.loaded
                text: qsTr("Loading…")
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }
            LogosText {
                visible: page.loaded && !d.found
                text: qsTr("Account not found.")
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }

            LogosGroupBox {
                objectName: "lezExplorerAccountDetails"
                Layout.fillWidth: true
                visible: page.loaded && d.found

                ColumnLayout {
                    width: parent.width
                    spacing: Theme.spacing.medium

                    ExInfoRow { label: qsTr("Account ID"); value: page.account.accountId || ""; mono: true; copyable: true }
                    ExInfoRow {
                        label: qsTr("Balance")
                        value: page.account.balanceValid === false ? qsTr("Invalid encoding") : (page.account.balance || "0")
                        valueColor: page.account.balanceValid === false ? Theme.palette.textMuted : Theme.palette.success
                    }
                    ExInfoRow { label: qsTr("Nonce"); value: page.account.nonce || "0" }
                }
            }

            ExSectionHeader {
                visible: page.loaded && d.found
                title: qsTr("Actor States (%1)").arg(d.actorStates.length)
            }

            LogosText {
                visible: page.loaded && d.found && d.actorStates.length === 0
                text: qsTr("No actor states.")
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }

            Repeater {
                model: d.actorStates
                delegate: LogosGroupBox {
                    id: actorState
                    required property var modelData
                    Layout.fillWidth: true

                    ColumnLayout {
                        width: parent.width
                        spacing: Theme.spacing.medium
                        ExInfoRow { label: qsTr("Program Account"); value: actorState.modelData.programAccountId || ""; mono: true; copyable: true }
                        ExInfoRow {
                            label: qsTr("Data Size")
                            value: qsTr("%1 bytes").arg(actorState.modelData.dataSizeBytes !== undefined ? actorState.modelData.dataSizeBytes : 0)
                        }
                    }
                }
            }

            ExSectionHeader {
                visible: page.loaded && d.found
                title: qsTr("Transaction History")
            }

            LogosText {
                visible: page.txsLoaded && page.txs.length === 0 && d.found
                text: qsTr("No transactions found.")
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }

            Repeater {
                model: page.txs
                delegate: ExTxRow {
                    id: txRow
                    required property var modelData
                    Layout.fillWidth: true
                    tx: txRow.modelData
                    onClicked: page.txOpened(txRow.modelData.hash)
                }
            }
        }
    }
}
