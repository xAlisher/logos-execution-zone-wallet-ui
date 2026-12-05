import QtQuick
import QtQuick.Layouts
import Logos.Controls
import Logos.Theme

// The single status surface for ingestion: phase, height, and — when the node
// is unreachable — a way to act on it.
RowLayout {
    id: root

    // Sequencer state, verbatim from the backend's syncStatus.
    property string syncState: ""
    property string syncError: ""
    property int chainHeight: 0
    // Bootstrap progress in Bedrock slots while Syncing; 0 when not reported.
    property real replayedSlot: 0
    property real targetSlot: 0
    // Set by the owner: syncError names a transport failure AND the sequencer is
    // not currently making progress.
    property bool nodeUnreachable: false

    signal openBlockchainAppRequested()

    objectName: "explorerSequencerStatus"
    Layout.fillWidth: true
    // Up to date needs no bar: the EXPLORER pill in the header says so. It shows while
    // catching up, starting, or when something is wrong.
    visible: !(root.syncState === "CaughtUp" && !root.failed)
    spacing: Theme.spacing.medium

    readonly property string heightText: root.chainHeight > 0 ? root.chainHeight : "—"
    readonly property bool startFailed: root.syncState === "Stopped" && root.syncError !== ""
    readonly property bool failed:
        root.nodeUnreachable || root.syncState === "Error" || root.syncState === "Stalled"
        || root.startFailed

    function statusLine() {
        if (root.nodeUnreachable)
            return "The explorer can't index new blocks until it's running.";
        if (root.syncState === "Error")
            return root.syncError !== "" ? root.syncError : "Sequencer error";
        if (root.syncState === "Stalled")
            return "Sequencer stalled" + (root.syncError !== "" ? ": " + root.syncError : "")
                 + " · block " + root.heightText;
        if (root.syncState === "CaughtUp")
            return root.chainHeight > 0 ? "Up to date · block " + root.heightText
                                        : "Up to date · no blocks indexed";
        if (root.syncState === "Syncing")
            return root.targetSlot > 0
                ? "Catching up with the chain · " + root.percent + "%"
                : "Catching up with the chain · block " + root.heightText;
        if (root.syncState === "Stopped")
            return root.startFailed ? "Sequencer failed to start: " + root.syncError
                                    : "Sequencer not running";
        return "Starting the explorer…";
    }

    // Replay progress, kept under 100 while still syncing.
    readonly property int percent: root.targetSlot > 0
        ? Math.min(99, Math.floor(100 * root.replayedSlot / root.targetSlot)) : 0

    LogosNotice {
        Layout.fillWidth: true
        shown: true
        severity: root.failed ? LogosNotice.Error
                : root.syncState === "CaughtUp" ? LogosNotice.Success
                : LogosNotice.Info
        title: root.nodeUnreachable ? qsTr("Can't reach the blockchain node") : ""
        message: root.statusLine()
        // The app's greys, not the notice's blue-black.
        Component.onCompleted: backgroundItem.color = Theme.palette.backgroundSecondary
    }

    LogosButton {
        objectName: "explorerOpenBlockchainAppButton"
        visible: root.nodeUnreachable
        text: qsTr("Open Blockchain app")
        variant: LogosButton.Variant.Primary
        Layout.alignment: Qt.AlignVCenter
        onClicked: root.openBlockchainAppRequested()
    }
}
