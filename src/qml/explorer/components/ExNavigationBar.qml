import QtQuick
import QtQuick.Layouts
import Logos.Controls
import Logos.Icons
import Logos.Theme

// The Explorer's navigation: back / forward / refresh / home, in a browser's order. No title:
// the LEZ app's frame names the app and its tab says Explorer. Search sits to the right.
RowLayout {
    id: root

    property bool canGoBack: false
    property bool canGoForward: false

    signal backClicked()
    signal forwardClicked()
    signal refreshClicked()
    signal homeClicked()

    spacing: Theme.spacing.small

    LogosIconButton {
        id: backButton
        objectName: "lezExplorerBack"
        iconSource: Qt.resolvedUrl("../icons/arrow-left.svg")
        enabled: root.canGoBack
        Accessible.name: qsTr("Back")
        onClicked: root.backClicked()
        LogosToolTip { text: qsTr("Back"); visible: backButton.hovered; delay: 400 }
    }
    LogosIconButton {
        id: forwardButton
        objectName: "lezExplorerForward"
        iconSource: Qt.resolvedUrl("../icons/arrow-right.svg")
        enabled: root.canGoForward
        Accessible.name: qsTr("Forward")
        onClicked: root.forwardClicked()
        LogosToolTip { text: qsTr("Forward"); visible: forwardButton.hovered; delay: 400 }
    }
    LogosIconButton {
        id: refreshButton
        objectName: "lezExplorerRefresh"
        iconSource: LogosIcons.refresh
        Accessible.name: qsTr("Refresh")
        onClicked: root.refreshClicked()
        LogosToolTip { text: qsTr("Refresh"); visible: refreshButton.hovered; delay: 400 }
    }
    LogosIconButton {
        id: homeButton
        objectName: "lezExplorerHome"
        iconSource: Qt.resolvedUrl("../icons/home.svg")
        Accessible.name: qsTr("Home")
        onClicked: root.homeClicked()
        LogosToolTip { text: qsTr("Home"); visible: homeButton.hovered; delay: 400 }
    }
}
