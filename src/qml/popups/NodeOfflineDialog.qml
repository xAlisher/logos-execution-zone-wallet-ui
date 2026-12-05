import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls

// Why the Explorer has nothing to show while the Blockchain node is down, and the way
// to fix it: open the Blockchain app, where the node is started. Opened from the
// Explorer's status chip when the node doesn't answer; never on its own.
LogosDialog {
    id: root

    // The node URL the Explorer reads from (its config's bedrock_config.node_url).
    property string nodeUrl: ""

    signal openBlockchainAppRequested()

    // Text never wider than 400, nor than the app leaves on a phone (where the dialog is a
    // bottom sheet as wide as the content asks for).
    readonly property bool compact: parent ? parent.width < 480 : false
    readonly property real maxTextWidth: Math.min(400, (parent ? parent.width : 440) - 4 * Theme.spacing.large)

    modal: true
    dim: true
    padding: Theme.spacing.large
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    anchors.centerIn: parent

    contentItem: ColumnLayout {
        spacing: Theme.spacing.large

        LogosText {
            objectName: "lezNodeOfflineTitle"
            Layout.fillWidth: true
            Layout.maximumWidth: root.maxTextWidth
            wrapMode: Text.WordWrap
            text: qsTr("Blockchain node is offline")
            font.pixelSize: Theme.typography.titleText
            font.weight: Theme.typography.weightBold
            color: Theme.palette.text
        }

        LogosText {
            Layout.fillWidth: true
            Layout.maximumWidth: root.maxTextWidth
            wrapMode: Text.WordWrap
            color: Theme.palette.textSecondary
            text: qsTr("The Explorer reads the LEZ chain through the Blockchain node on this computer, "
                       + "and the node isn't answering%1. Start it in the Blockchain app: the Explorer "
                       + "picks it up within a few seconds.")
                  .arg(root.nodeUrl.length > 0 ? qsTr(" at %1").arg(root.nodeUrl) : "")
        }

        LogosText {
            Layout.fillWidth: true
            Layout.maximumWidth: root.maxTextWidth
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.typography.secondaryText
            color: Theme.palette.textSubtle
            text: qsTr("Your wallet doesn't need the node: your accounts and sends keep working.")
        }

        // Side by side, right-aligned; on a phone stacked full width, the main action last.
        GridLayout {
            Layout.topMargin: Theme.spacing.medium
            Layout.fillWidth: true
            Layout.maximumWidth: root.compact ? root.maxTextWidth : Number.POSITIVE_INFINITY
            columns: root.compact ? 1 : 3
            columnSpacing: Theme.spacing.medium
            rowSpacing: Theme.spacing.small
            Item { Layout.fillWidth: true; visible: !root.compact }
            LogosButton {
                objectName: "lezNodeOfflineNotNow"
                Layout.fillWidth: root.compact
                text: qsTr("Not now")
                onClicked: root.close()
            }
            LogosButton {
                objectName: "lezNodeOfflineOpenBlockchainApp"
                Layout.fillWidth: root.compact
                text: qsTr("Open Blockchain app")
                variant: LogosButton.Variant.Primary
                onClicked: {
                    root.openBlockchainAppRequested()
                    root.close()
                }
            }
        }
    }
}
