import QtQuick
import QtQuick.Controls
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

    readonly property var actorStates: account && account.actorStates ? account.actorStates : []

    Flickable {
        anchors.fill: parent
        contentWidth: width
        contentHeight: col.implicitHeight
        clip: true

        ColumnLayout {
            id: col
            width: parent.width
            spacing: Theme.spacing.medium

            ExSectionHeader { title: "Account Details" }

            LogosText {
                visible: !page.loaded
                text: "Loading…"
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }
            LogosText {
                visible: page.loaded && Object.keys(page.account).length <= 1
                text: "Account not found."
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }

            ExCard {
                Layout.fillWidth: true
                visible: page.loaded && Object.keys(page.account).length > 1

                ExInfoRow { label: "Account ID"; value: page.account.accountId || ""; mono: true; copyable: true }
                ExInfoRow {
                    label: "Balance"
                    value: page.account.balanceValid === false ? "Invalid encoding" : (page.account.balance || "0")
                    valueColor: page.account.balanceValid === false ? Theme.palette.textMuted : Theme.palette.success
                }
                ExInfoRow { label: "Nonce"; value: page.account.nonce || "0" }
            }

            // Per-program actor states; the native balance lives in the native
            // token program's actor state.
            ExSectionHeader {
                visible: page.loaded && Object.keys(page.account).length > 1
                title: "Actor States (" + page.actorStates.length + ")"
            }

            LogosText {
                visible: page.loaded && Object.keys(page.account).length > 1 && page.actorStates.length === 0
                text: "No actor states."
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }

            Repeater {
                model: page.actorStates
                delegate: ExCard {
                    Layout.fillWidth: true

                    ExInfoRow { label: "Program Account"; value: modelData.programAccountId || ""; mono: true; copyable: true }
                    ExInfoRow {
                        label: "Data Size"
                        value: (modelData.dataSizeBytes !== undefined ? modelData.dataSizeBytes : 0) + " bytes"
                    }
                }
            }

            ExSectionHeader {
                visible: page.loaded && Object.keys(page.account).length > 1
                title: "Transaction History"
            }

            LogosText {
                visible: page.txsLoaded && page.txs.length === 0 && Object.keys(page.account).length > 1
                text: "No transactions found."
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }

            Repeater {
                model: page.txs
                delegate: ExTxRow {
                    Layout.fillWidth: true
                    tx: modelData
                    onClicked: page.txOpened(modelData.hash)
                }
            }

            Item { Layout.preferredHeight: Theme.spacing.large }
        }
    }

}
