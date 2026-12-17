import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls

import "../Base58.js" as Base58
import "../Format.js" as Format
import "../Units.js" as Units

// A payment request on screen (lez.transfers.request: a payment link, or another app asking the
// person to pay), with the wallet open: where it came from, every detail it asks, the account it
// would be paid from, and the person's choice. It only suggests: Prepare payment fills Send in,
// where the person can still change the account and presses Send; Dismiss fills in nothing.
// Prepare payment waits until that account's balance is read and covers the amount (G2, G8).
// Untrusted: the note is the requester's words, shown as plain text, never as who asked.
// Data in (`request`, `funds`), signals out.
LogosDialog {
    id: root

    // The request shown, as the backend's paymentRequest gives it: {id, replaced, fromLink,
    // requester, kind, to, amount, label}.
    property var request: ({})
    // What pays it, as the backend's paymentFunds gives it: {request, state, accountId, name,
    // balance}. Only read for the request shown.
    property var funds: ({})

    // The person pressed Prepare payment for request `id`.
    signal prepareRequested(string id)
    // Closed without it (Dismiss, Escape, a press outside, a sheet dragged down).
    signal dismissed(string id)

    // The primary button's words, in one place: still being chosen between "Prepare payment",
    // "Use these details", "Continue to Send" and "Fill in payment".
    readonly property string prepareText: qsTr("Prepare payment")

    readonly property var payer: root.funds.request !== undefined && root.funds.request === root.request.id ? root.funds : ({})
    // Prepare payment: once the balance covers the amount, or no amount is asked.
    readonly property bool canPrepare: root.payer.state === "enough" || root.payer.state === "any"

    // Closes it without answering anything: the request went (prepared, or no longer held), or the
    // wallet closed under it (it shows again once the wallet is open).
    function withdraw() {
        d.answered = true;
        root.close();
    }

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
        // Set when it closes for another reason than the person's (withdraw): no dismiss then.
        property bool answered: false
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
        d.answered = false;
        d.showKeys = false;
    }
    // Dismissed as the close starts, not once it has finished: a newer request that comes
    // meanwhile is not the one dismissed.
    onAboutToHide: {
        if (!d.answered)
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

        // How the requester would like to be paid. It only steers the paying side: Pays from below
        // follows it when it can, and the person can switch on Send (G1).
        LogosText {
            objectName: "lezPayReqPrefer"
            Layout.fillWidth: true
            visible: root.request.prefer === "public" || root.request.prefer === "private"
            wrapMode: Text.Wrap
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: {
                if (root.request.prefer === "public")
                    return qsTr("Asks for a public payment");
                if (root.payer.preferUnmet === "short")
                    return qsTr("Asks for a private payment: your private account can't cover it");
                if (root.payer.preferUnmet === "none")
                    return qsTr("Asks for a private payment: you have no private account");
                return qsTr("Asks for a private payment");
            }
        }

        // The account Send starts on, and whether it can pay: the person can change it there.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing.tiny

            LogosText {
                color: Theme.palette.textTertiary
                font.pixelSize: Theme.typography.secondaryText
                text: qsTr("Pays from")
            }
            LogosText {
                objectName: "lezPayReqPayer"
                Layout.fillWidth: true
                wrapMode: Text.WrapAnywhere
                textFormat: Text.PlainText
                text: {
                    if (root.payer.state === "none")
                        return qsTr("No public account to pay from");
                    if (!root.payer.accountId)
                        return "";
                    const address = Base58.encode(root.payer.accountId);
                    const name = root.payer.name || qsTr("Account %1").arg(Format.shortenHead(address));
                    const line = name + "  ·  " + Format.shortenMiddle(address);
                    return root.payer.fromPrivate ? qsTr("%1 (private)").arg(line) : line;
                }
            }
            LogosText {
                objectName: "lezPayReqBalance"
                Layout.fillWidth: true
                visible: root.payer.state !== undefined && root.payer.state !== "none"
                wrapMode: Text.Wrap
                color: root.payer.state === "short" ? Theme.palette.error : Theme.palette.textSecondary
                font.pixelSize: Theme.typography.secondaryText
                text: {
                    const balance = root.payer.balance || "";
                    if (balance.length === 0)
                        return qsTr("Checking balance…");
                    if (root.payer.state === "short")
                        return qsTr("Not enough %1 (you have %2)").arg(Units.SYMBOL).arg(Units.format(balance));
                    return qsTr("%1 available").arg(Units.format(balance));
                }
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
            enabled: root.canPrepare
            text: root.prepareText
            // The backend prepares it (or refuses, as its own funds say); the request then goes
            // from the screen, and the view withdraws the dialog.
            onClicked: {
                if (root.canPrepare)
                    root.prepareRequested(root.request.id || "");
            }
        }
    ]
}
