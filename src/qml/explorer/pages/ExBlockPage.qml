pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Logos.Controls
import Logos.Layouts
import Logos.Theme
import "../components"

// One block: its header, then its transactions.
Item {
    id: page

    // --- inputs ---
    property var blockId: 0
    // The block as the Explorer answered ({} when it has none), once `loaded`.
    property var block: ({})
    property bool loaded: false

    // --- outputs ---
    signal blockOpened(var blockId)
    signal txOpened(string hash)

    QtObject {
        id: d
        readonly property bool found: Object.keys(page.block).length > 0
        // The previous block is a link, except before the first one.
        readonly property bool hasPrevious: Number(page.blockId) > 1
        readonly property var transactions: page.block.transactions !== undefined ? page.block.transactions : []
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

            ExSectionHeader { title: qsTr("Block #%1").arg(page.blockId) }

            LogosText {
                visible: !page.loaded
                text: qsTr("Loading…")
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }

            LogosText {
                visible: page.loaded && !d.found
                text: qsTr("Block not found.")
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }

            LogosGroupBox {
                objectName: "lezExplorerBlockDetails"
                Layout.fillWidth: true
                visible: page.loaded && d.found

                ColumnLayout {
                    width: parent.width
                    spacing: Theme.spacing.medium

                    ExInfoRow { label: qsTr("Block ID"); value: String(page.block.blockId !== undefined ? page.block.blockId : "") }
                    ExInfoRow { label: qsTr("Hash"); value: page.block.hash || ""; mono: true; copyable: true }

                    // The previous hash links to the previous block.
                    LogosFormField {
                        id: previousField
                        Layout.fillWidth: true
                        label: qsTr("Previous Hash")
                        labelBeside: width >= Theme.breakpoints.tablet
                        RowLayout {
                            spacing: Theme.spacing.small
                            ExMonoText {
                                objectName: "lezExplorerPreviousBlock"
                                Layout.fillWidth: true
                                Layout.alignment: Qt.AlignTop
                                text: page.block.prevBlockHash || ""
                                color: d.hasPrevious ? Theme.palette.primary : Theme.palette.text
                                font.underline: d.hasPrevious && prevHover.hovered
                                HoverHandler { id: prevHover; enabled: d.hasPrevious; cursorShape: Qt.PointingHandCursor }
                                TapHandler {
                                    enabled: d.hasPrevious
                                    onTapped: page.blockOpened(Number(page.blockId) - 1)
                                }
                            }
                            LogosCopyButton {
                                Layout.alignment: Qt.AlignTop
                                visible: (page.block.prevBlockHash || "").length > 0
                                value: page.block.prevBlockHash || ""
                                Accessible.name: qsTr("Copy %1").arg(previousField.label)
                            }
                        }
                    }

                    ExInfoRow { label: qsTr("Timestamp"); value: page.block.timestampText || "" }

                    LogosFormField {
                        Layout.fillWidth: true
                        label: qsTr("Status")
                        labelBeside: width >= Theme.breakpoints.tablet
                        RowLayout {
                            ExStatusBadge { status: page.block.status || "Pending" }
                            Item { Layout.fillWidth: true }
                        }
                    }

                    ExInfoRow { label: qsTr("Transactions"); value: String(page.block.txCount !== undefined ? page.block.txCount : 0) }
                }
            }

            ExSectionHeader {
                visible: page.loaded && d.transactions.length > 0
                title: qsTr("Transactions (%1)").arg(d.transactions.length)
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
        }
    }
}
