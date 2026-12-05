import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Logos.Controls
import Logos.Theme

// Search input + button. Emits searchRequested(query) on Enter or button click.
// Bind the built-in `enabled` (e.g. to the sequencer connection state) to block
// searching when there's nothing to query; it dims and goes non-interactive.
// The field and its button are the app's own (as To and My accounts on Send), stacked
// when there isn't room for both side by side.
GridLayout {
    id: root

    signal searchRequested(string query)

    columns: width < 380 ? 1 : 2
    columnSpacing: Theme.spacing.small
    rowSpacing: Theme.spacing.small

    LogosTextField {
        id: field
        objectName: "lezExplorerSearchField"
        Layout.fillWidth: true
        Layout.preferredHeight: searchButton.implicitHeight
        leftPadding: 12 + 18 + Theme.spacing.small
        placeholderText: root.enabled
            ? qsTr("Block number, block hash, tx hash or account")
            : qsTr("Connect a sequencer to search…")
        Component.onCompleted: backgroundItem.color = Theme.palette.backgroundInset
        // Enter searches, as the button does.
        Connections {
            target: field.textInput
            function onAccepted() { root.searchRequested(field.text) }
        }

        Image {
            anchors.left: parent.left
            anchors.leftMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            source: Qt.resolvedUrl("../icons/search.svg")
            sourceSize.width: 18
            sourceSize.height: 18
            width: 18
            height: 18
            opacity: 0.7
            fillMode: Image.PreserveAspectFit
        }
    }

    LogosButton {
        id: searchButton
        objectName: "lezExplorerSearchButton"
        Layout.fillWidth: root.columns === 1
        text: qsTr("Search")
        enabled: field.text.trim().length > 0
        onClicked: root.searchRequested(field.text)
    }
}
