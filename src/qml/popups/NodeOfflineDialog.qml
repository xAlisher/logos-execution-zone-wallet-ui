import QtQuick
import QtQuick.Controls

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

    modal: true
    dim: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    preferredWidth: 440

    title: qsTr("Blockchain node is offline")
    message: qsTr("The Explorer reads the LEZ chain through the Blockchain node on this computer, "
                  + "and the node isn't answering%1. Start it in the Blockchain app: the Explorer "
                  + "picks it up within a few seconds.")
             .arg(root.nodeUrl.length > 0 ? qsTr(" at %1").arg(root.nodeUrl) : "")

    body: LogosText {
        objectName: "lezNodeOfflineNote"
        wrapMode: Text.WordWrap
        font.pixelSize: Theme.typography.secondaryText
        color: Theme.palette.textSubtle
        text: qsTr("Your wallet doesn't need the node: your accounts and sends keep working.")
    }

    // The main action last: on the right, or at the bottom on a phone.
    rightActions: [
        LogosButton {
            objectName: "lezNodeOfflineNotNow"
            text: qsTr("Not now")
            onClicked: root.close()
        },
        LogosButton {
            objectName: "lezNodeOfflineOpenBlockchainApp"
            text: qsTr("Open Blockchain app")
            variant: LogosButton.Variant.Primary
            onClicked: {
                root.openBlockchainAppRequested()
                root.close()
            }
        }
    ]
}
