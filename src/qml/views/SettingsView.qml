pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import Logos.Layouts

import "../explorer"

// Settings, as form fields like Send and Bridge: the wallet's network and file (set when it
// was created, shown so they can be checked), how to use another wallet or network, and the
// Explorer's settings.
ColumnLayout {
    id: root

    property string networkName: ""
    property string sequencerAddr: ""
    property string storagePath: ""
    // The Explorer's: the network indexer it reads from ("" when it runs its own sequencer),
    // its sequencer's config in effect and the default, and how the last save or cache
    // delete went ({ text, isError, savedJson }).
    property string explorerIndexerUrl: ""
    property string explorerConfigText: ""
    property string explorerDefaultConfig: ""
    property var explorerSettingsReply: ({})

    signal explorerSaveRequested(string json)
    signal explorerResetCacheRequested()

    spacing: Theme.spacing.large

    // A value to check or copy: in an input-like box, the middle elided when it's long.
    component Value: Rectangle {
        id: valueBox
        property string value: ""
        Layout.fillWidth: true
        implicitHeight: Theme.size.controlLarge
        radius: Theme.spacing.radiusSmall
        color: Theme.palette.backgroundSecondary
        border.width: Theme.size.borderWidth
        border.color: Theme.palette.backgroundElevated
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: Theme.spacing.medium
            anchors.rightMargin: Theme.spacing.small
            spacing: Theme.spacing.small
            LogosText {
                Layout.fillWidth: true
                elide: Text.ElideMiddle
                text: valueBox.value.length > 0 ? valueBox.value : qsTr("Unknown")
                color: valueBox.value.length > 0 ? Theme.palette.text : Theme.palette.textTertiary
                font.family: Theme.typography.mono
                font.pixelSize: Theme.typography.secondaryText
            }
            LogosCopyButton {
                visible: valueBox.value.length > 0
                value: valueBox.value
            }
        }
    }

    LogosFormField {
        objectName: "lezSettingsNetwork"
        Layout.fillWidth: true
        label: root.networkName.length ? qsTr("Network: %1").arg(root.networkName) : qsTr("Network")
        help: qsTr("The sequencer this wallet talks to.")
        Value {
            value: root.sequencerAddr
        }
    }

    LogosFormField {
        objectName: "lezSettingsFile"
        Layout.fillWidth: true
        label: qsTr("Wallet file")
        help: qsTr("Where this wallet is kept on this computer.")
        Value {
            value: root.storagePath
        }
    }

    // No button yet: the wallet core can't close an open wallet, so opening or creating
    // another one from here would fail. Once it can, this becomes a button to the start screen.
    LogosFormField {
        objectName: "lezSettingsSwitch"
        Layout.fillWidth: true
        label: qsTr("Another wallet or network")
        LogosText {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            textFormat: Text.StyledText
            text: qsTr("A wallet stays open until you quit Basecamp. To use another wallet, or " + "a wallet on another network: quit Basecamp, open it again, open LEZ and " + "choose <b>Create new or unlock other wallet</b>.")
        }
    }

    // The Explorer's settings. The form reads its config once, as it is created: so only once
    // there is one to give.
    LogosFormField {
        id: explorerField
        objectName: "lezSettingsExplorer"
        Layout.fillWidth: true
        label: qsTr("Explorer")
        // On a network with a known indexer the Explorer reads from it, and the settings
        // below (its own sequencer) aren't used.
        readonly property string indexer: root.explorerIndexerUrl
        ColumnLayout {
            spacing: Theme.spacing.small
            LogosText {
                Layout.fillWidth: true
                visible: explorerField.indexer.length > 0
                wrapMode: Text.WordWrap
                color: Theme.palette.textSecondary
                font.pixelSize: Theme.typography.secondaryText
                text: qsTr("Reading from this network's indexer:")
            }
            Value {
                visible: explorerField.indexer.length > 0
                value: explorerField.indexer
            }
            LogosText {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                color: Theme.palette.textSecondary
                font.pixelSize: Theme.typography.secondaryText
                text: explorerField.indexer.length > 0
                      ? qsTr("Without an indexer the Explorer rebuilds LEZ blocks itself from a Logos "
                             + "Blockchain node, with these settings:")
                      : qsTr("The Explorer rebuilds LEZ blocks from a Logos Blockchain node and the LEZ "
                             + "channel on it. It starts with these settings; Save restarts it.")
            }
            Loader {
                Layout.fillWidth: true
                active: root.explorerDefaultConfig.length > 0
                sourceComponent: ExSettingsForm {
                    configText: root.explorerConfigText
                    defaultConfig: root.explorerDefaultConfig
                    reply: root.explorerSettingsReply
                    onSaveRequested: (json) => root.explorerSaveRequested(json)
                    onResetCacheRequested: root.explorerResetCacheRequested()
                }
            }
        }
    }
}
