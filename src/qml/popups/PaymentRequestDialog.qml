import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls

import "../Format.js" as Format
import "../Units.js" as Units

// A payment request on screen (lez.transfers.request: a payment link, or another app asking the
// person to pay): where it came from, every detail it asks, and the person's choice. It only
// suggests: Prepare payment fills Send in, where the person picks the account to pay from and
// presses Send; Dismiss fills in nothing. Untrusted: the note is the requester's words, shown as
// plain text, never as who asked. Data in (`request`), signals out.
LogosDialog {
    id: root

    // The request shown, as the backend's paymentRequest gives it: {id, replaced, fromLink,
    // requester, kind, to, amount, label}.
    property var request: ({})
    // The wallet is open and the app shown. Else Prepare payment goes through the unlock (a saved
    // wallet waits for its password: walletLocked) or the wallet's setup first.
    property bool walletOpen: false
    property bool walletLocked: false

    // The person pressed Prepare payment for request `id`.
    signal prepareRequested(string id)
    // Closed without it (Dismiss, Escape, a press outside, a sheet dragged down).
    signal dismissed(string id)

    // The primary button's words, in one place: still being chosen between "Prepare payment",
    // "Use these details", "Continue to Send" and "Fill in payment".
    readonly property string prepareText: qsTr("Prepare payment")

    readonly property bool isPrivate: root.request.kind === "private"
    readonly property var keys: {
        if (!root.isPrivate)
            return ({});
        try {
            return JSON.parse(root.request.to);
        } catch (e) {
            return ({});
        }
    }

    QtObject {
        id: d
        // Set when Prepare payment closes it, so that close isn't also a dismiss.
        property bool prepared: false
        // The private recipient's keys, in full.
        property bool showKeys: false
        property string shownId: ""
    }

    // A newer request shown in its place starts with its keys shortened.
    onRequestChanged: {
        if ((root.request.id || "") === d.shownId)
            return;
        d.shownId = root.request.id || "";
        d.showKeys = false;
    }

    modal: true
    dim: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    preferredWidth: 480
    title: qsTr("Payment request")

    onAboutToShow: {
        d.prepared = false;
        d.showKeys = false;
    }
    // Dismissed as the close starts, not once it has finished: a newer request that comes
    // meanwhile is not the one dismissed.
    onAboutToHide: {
        if (!d.prepared)
            root.dismissed(root.request.id || "");
    }

    body: ColumnLayout {
        objectName: "paymentRequestDialog"
        spacing: Theme.spacing.medium

        // Where it came from, on top: a link names nobody; an app is named by Basecamp.
        LogosText {
            objectName: "lezPayReqFrom"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: root.request.fromLink ? qsTr("From a link. Basecamp can't tell who made it.") : qsTr("From %1").arg(root.request.requester || qsTr("an app"))
        }

        LogosText {
            objectName: "lezPayReqReplaced"
            Layout.fillWidth: true
            visible: root.request.replaced === true
            wrapMode: Text.Wrap
            color: Theme.palette.warning
            font.pixelSize: Theme.typography.secondaryText
            text: qsTr("A newer request replaced the previous one.")
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing.tiny

            LogosText {
                color: Theme.palette.textTertiary
                font.pixelSize: Theme.typography.secondaryText
                text: qsTr("To")
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacing.small

                // A public account id, in full: it wraps, never runs past the edge.
                LogosSelectableText {
                    objectName: "lezPayReqTo"
                    Layout.fillWidth: true
                    visible: !root.isPrivate
                    wrapMode: TextEdit.WrapAnywhere
                    text: root.isPrivate ? "" : (root.request.to || "")
                }
                // A private recipient's keys, shortened.
                LogosText {
                    objectName: "lezPayReqKeys"
                    Layout.fillWidth: true
                    visible: root.isPrivate
                    wrapMode: Text.WrapAnywhere
                    textFormat: Text.PlainText
                    text: root.isPrivate ? qsTr("Nullifier key %1").arg(Format.shortenMiddle(root.keys.nullifier_public_key || "", 8, 8)) + "\n" + qsTr("Viewing key %1").arg(Format.shortenMiddle(root.keys.viewing_public_key || "", 8, 8)) : ""
                }
                LogosCopyButton {
                    objectName: "lezPayReqCopy"
                    Layout.alignment: Qt.AlignTop
                    value: root.request.to || ""
                    Accessible.name: root.isPrivate ? qsTr("Copy keys") : qsTr("Copy address")
                }
            }

            LogosText {
                objectName: "lezPayReqKind"
                Layout.fillWidth: true
                color: Theme.palette.textSecondary
                font.pixelSize: Theme.typography.secondaryText
                text: root.isPrivate ? qsTr("Private account") : qsTr("Public account")
            }

            LogosButton {
                objectName: "lezPayReqShowKeys"
                visible: root.isPrivate
                compact: true
                text: d.showKeys ? qsTr("Hide full keys") : qsTr("Show full keys")
                onClicked: d.showKeys = !d.showKeys
            }

            LogosSelectableText {
                objectName: "lezPayReqKeysFull"
                Layout.fillWidth: true
                visible: root.isPrivate && d.showKeys
                wrapMode: TextEdit.WrapAnywhere
                font.pixelSize: Theme.typography.secondaryText
                text: visible ? root.request.to : ""
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing.tiny

            LogosText {
                color: Theme.palette.textTertiary
                font.pixelSize: Theme.typography.secondaryText
                text: qsTr("Amount")
            }
            LogosText {
                objectName: "lezPayReqAmount"
                Layout.fillWidth: true
                wrapMode: Text.WrapAnywhere
                color: (root.request.amount || "").length > 0 ? Theme.palette.text : Theme.palette.textSecondary
                text: (root.request.amount || "").length > 0 ? root.request.amount.replace(".", Qt.locale().decimalPoint) + " " + Units.SYMBOL : qsTr("Not set, you'll enter it")
            }
        }

        // The requester's own words: plain text, so markup in it shows as written.
        ColumnLayout {
            Layout.fillWidth: true
            visible: (root.request.label || "").length > 0
            spacing: Theme.spacing.tiny

            LogosText {
                color: Theme.palette.textTertiary
                font.pixelSize: Theme.typography.secondaryText
                text: qsTr("Note")
            }
            LogosText {
                objectName: "lezPayReqNote"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: "“" + (root.request.label || "") + "”"
            }
        }

        LogosText {
            objectName: "lezPayReqNothingSent"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: qsTr("Nothing is sent until you press Send on the next screen.")
        }

        LogosText {
            objectName: "lezPayReqWalletFirst"
            Layout.fillWidth: true
            visible: !root.walletOpen
            wrapMode: Text.Wrap
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: root.walletLocked ? qsTr("Your wallet is locked: you'll unlock it first.") : qsTr("You'll set up your wallet first.")
        }
    }

    rightActions: [
        LogosButton {
            objectName: "lezPayReqDismiss"
            text: qsTr("Dismiss")
            onClicked: root.close()
        },
        LogosButton {
            objectName: "lezPayReqPrepare"
            variant: LogosButton.Variant.Primary
            text: root.prepareText
            onClicked: {
                // Answered before the close: the close's own re-sync then knows it is settled.
                const id = root.request.id || "";
                d.prepared = true;
                root.prepareRequested(id);
                root.close();
            }
        }
    ]
}
