pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Logos.Controls
import Logos.Theme
import "../components"

// The Explorer's home: the recent blocks, newest first, and Load more.
Item {
    id: page

    // --- inputs ---
    property var recentBlocks: []
    // The ingestion phase and error (explorerSyncStatus): the status strip itself is the
    // Explorer's; this is only what the empty list needs to word itself.
    property string syncState: ""
    property string syncError: ""
    property bool nodeUnreachable: false

    // --- outputs ---
    signal blockOpened(var blockId)
    signal loadMoreRequested()

    QtObject {
        id: d

        // A Stopped state with an error means auto-start failed; plain Stopped means the
        // sequencer simply isn't running.
        readonly property bool startFailed: page.syncState === "Stopped" && page.syncError !== ""

        // The empty list's message, for the phase it is in.
        readonly property string emptyText: {
            // "Open Settings" is the wrong instruction when the config is fine and the node
            // simply isn't up.
            if (page.nodeUnreachable)
                return qsTr("Waiting for the blockchain node.\nStart it and indexing resumes on its own.")
            if (page.syncState === "Error")
                return (page.syncError !== "" ? qsTr("Sequencer error: %1").arg(page.syncError) : qsTr("Sequencer error."))
                     + "\n" + qsTr("Open Settings to reconfigure and restart.")
            if (page.syncState === "Stalled")
                return (page.syncError !== "" ? qsTr("Sequencer stalled: %1").arg(page.syncError)
                                              : qsTr("Sequencer stalled on an invalid block."))
                     + "\n" + qsTr("Indexed blocks up to the stall are still browsable.")
            if (d.startFailed)
                return qsTr("Sequencer failed to start: %1").arg(page.syncError)
                     + "\n" + qsTr("Open Settings to fix the configuration.")
            if (page.syncState === "Syncing" || page.syncState === "Starting" || page.syncState === "")
                return qsTr("Reading the LEZ chain from your node.\nBlocks appear when it catches up; the first time takes a few minutes.")
            if (page.syncState === "CaughtUp")
                return qsTr("No blocks indexed yet.")
            return qsTr("No sequencer running.\nOpen Settings to configure and start it.")
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.spacing.medium

        ExSectionHeader { title: qsTr("Recent Blocks") }

        ListView {
            id: blockList
            objectName: "lezExplorerRecentBlocks"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: Theme.spacing.small
            model: page.recentBlocks

            delegate: ExBlockRow {
                id: blockRow
                required property var modelData
                required property int index
                objectName: "lezExplorerBlockRow" + blockRow.index
                width: ListView.view.width
                block: blockRow.modelData
                onClicked: page.blockOpened(blockRow.modelData.blockId)
            }

            footer: Item {
                width: blockList.width
                height: loadMore.visible ? loadMore.implicitHeight + Theme.spacing.large : 0

                LogosButton {
                    id: loadMore
                    objectName: "lezExplorerLoadMore"
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.top: parent.top
                    anchors.topMargin: Theme.spacing.medium
                    visible: blockList.count > 0
                    text: qsTr("Load more")
                    onClicked: page.loadMoreRequested()
                }
            }

            LogosText {
                objectName: "lezExplorerEmpty"
                anchors.centerIn: parent
                visible: blockList.count === 0
                width: parent.width * 0.8
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: d.emptyText
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }
        }
    }
}
