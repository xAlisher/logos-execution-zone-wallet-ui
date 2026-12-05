import QtQuick
import QtQuick.Controls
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

    // A Stopped state with an error means auto-start failed; plain Stopped means the
    // sequencer simply isn't running.
    readonly property bool startFailed: syncState === "Stopped" && syncError !== ""

    // Message for the empty block list, tailored to the current phase. Settings
    // lives only in the top-right gear, so we point there rather than add a button.
    function emptyStateText() {
        // "Open Settings" is the wrong instruction when the config is fine and
        // the node simply isn't up.
        if (page.nodeUnreachable)
            return "Waiting for the blockchain node.\nStart it and indexing resumes on its own.";
        if (page.syncState === "Error")
            return (page.syncError !== "" ? "Sequencer error: " + page.syncError : "Sequencer error.")
                 + "\nOpen Settings to reconfigure and restart.";
        if (page.syncState === "Stalled")
            return (page.syncError !== "" ? "Sequencer stalled: " + page.syncError : "Sequencer stalled on an invalid block.")
                 + "\nIndexed blocks up to the stall are still browsable.";
        if (page.startFailed)
            return "Sequencer failed to start: " + page.syncError
                 + "\nOpen Settings to fix the configuration.";
        if (page.syncState === "Syncing" || page.syncState === "Starting" || page.syncState === "")
            return "Reading the LEZ chain from your node.\nBlocks appear when it catches up; the first time takes a few minutes.";
        if (page.syncState === "CaughtUp")
            return "No blocks indexed yet.";
        return "No sequencer running.\nOpen Settings to configure and start it.";
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.spacing.medium

        ExSectionHeader { title: "Recent Blocks" }

        ListView {
            id: blockList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: Theme.spacing.small
            model: page.recentBlocks

            delegate: ExBlockRow {
                width: ListView.view.width
                block: modelData
                onClicked: page.blockOpened(modelData.blockId)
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

            // Empty state — phase-aware message; Settings lives in the top-right gear.
            LogosText {
                anchors.centerIn: parent
                visible: blockList.count === 0
                width: parent.width * 0.8
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: page.emptyStateText()
                color: Theme.palette.textMuted
                font.pixelSize: Theme.typography.secondaryText
            }
        }
    }
}
