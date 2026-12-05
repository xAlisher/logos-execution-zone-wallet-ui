import QtQuick
import QtQuick.Controls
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

    readonly property var blocks: results && results.blocks ? results.blocks : []
    readonly property var transactions: results && results.transactions ? results.transactions : []
    readonly property var accounts: results && results.accounts ? results.accounts : []
    readonly property int total: blocks.length + transactions.length + accounts.length

    Flickable {
        anchors.fill: parent
        contentWidth: width
        contentHeight: col.implicitHeight
        clip: true

        ColumnLayout {
            id: col
            width: parent.width
            spacing: Theme.spacing.medium

            ExSectionHeader { title: "Search Results" }

            LogosText {
                visible: page.total === 0
                text: page.query.length > 0
                      ? "No results for \"" + page.query + "\"."
                      : "No results."
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }

            ExSectionHeader {
                visible: page.blocks.length > 0
                title: "Blocks (" + page.blocks.length + ")"
                font.pixelSize: Theme.typography.subtitleText
            }
            Repeater {
                model: page.blocks
                delegate: ExBlockRow {
                    Layout.fillWidth: true
                    block: modelData
                    onClicked: page.blockOpened(modelData.blockId)
                }
            }

            ExSectionHeader {
                visible: page.transactions.length > 0
                title: "Transactions (" + page.transactions.length + ")"
                font.pixelSize: Theme.typography.subtitleText
            }
            Repeater {
                model: page.transactions
                delegate: ExTxRow {
                    Layout.fillWidth: true
                    tx: modelData
                    onClicked: page.txOpened(modelData.hash)
                }
            }

            ExSectionHeader {
                visible: page.accounts.length > 0
                title: "Accounts (" + page.accounts.length + ")"
                font.pixelSize: Theme.typography.subtitleText
            }
            Repeater {
                model: page.accounts
                delegate: ExAccountRow {
                    Layout.fillWidth: true
                    account: modelData
                    onClicked: page.accountOpened(modelData.accountId)
                }
            }

            Item { Layout.preferredHeight: Theme.spacing.large }
        }
    }
}
