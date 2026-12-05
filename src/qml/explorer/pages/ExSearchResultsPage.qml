pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Logos.Controls
import Logos.Theme
import "../components"

// What a search found: blocks, transactions and accounts, each a list.
Item {
    id: page

    // --- inputs ---
    property var results: ({ blocks: [], transactions: [], accounts: [] })
    property string query: ""

    // --- outputs ---
    signal blockOpened(var blockId)
    signal txOpened(string hash)
    signal accountOpened(string accountId)

    QtObject {
        id: d
        readonly property var blocks: page.results && page.results.blocks ? page.results.blocks : []
        readonly property var transactions: page.results && page.results.transactions ? page.results.transactions : []
        readonly property var accounts: page.results && page.results.accounts ? page.results.accounts : []
        readonly property int total: d.blocks.length + d.transactions.length + d.accounts.length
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

            ExSectionHeader { title: qsTr("Search Results") }

            LogosText {
                objectName: "lezExplorerNoResults"
                visible: d.total === 0
                text: page.query.length > 0 ? qsTr("No results for \"%1\".").arg(page.query) : qsTr("No results.")
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }

            ExSectionHeader {
                visible: d.blocks.length > 0
                title: qsTr("Blocks (%1)").arg(d.blocks.length)
                font.pixelSize: Theme.typography.subtitleText
            }
            Repeater {
                model: d.blocks
                delegate: ExBlockRow {
                    id: blockRow
                    required property var modelData
                    Layout.fillWidth: true
                    block: blockRow.modelData
                    onClicked: page.blockOpened(blockRow.modelData.blockId)
                }
            }

            ExSectionHeader {
                visible: d.transactions.length > 0
                title: qsTr("Transactions (%1)").arg(d.transactions.length)
                font.pixelSize: Theme.typography.subtitleText
            }
            Repeater {
                model: d.transactions
                delegate: ExTxRow {
                    id: txRow
                    required property var modelData
                    Layout.fillWidth: true
                    tx: txRow.modelData
                    onClicked: page.txOpened(txRow.modelData.hash)
                }
            }

            ExSectionHeader {
                visible: d.accounts.length > 0
                title: qsTr("Accounts (%1)").arg(d.accounts.length)
                font.pixelSize: Theme.typography.subtitleText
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
