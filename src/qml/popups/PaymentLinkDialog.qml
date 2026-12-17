import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import Logos.Layouts

import "../Base58.js" as Base58
import "../Format.js" as Format
import "../Units.js" as Units

// Request payment: a basecamp:// link asking to be paid into one of the person's own accounts,
// to share on the web or in any messenger. The person fills in an optional amount and note and a
// preferred type; the backend builds the link and checks it with the request side's own rules
// (paymentLink), so it never makes a link a receiver would refuse. A public account is paid at its
// id, and gets a link only once the chain has admitted it (lez_core can't make a first public
// transfer to it yet); a private one is paid at its receiving keys. Data in (the account, `link`,
// `wrong`, `checking`, the private account to offer), signals out (`linkWanted`).
LogosDialog {
    id: root

    property string accountId: ""
    property bool isPublic: true
    // The account's name, "" for none.
    property string accountName: ""
    // The link for what is filled in; "" while it is refused, `wrong` then naming why: a field
    // ("amount", "label"), "to" (the account can't be paid at all), "unadmitted" (a public
    // account the chain hasn't admitted) or "unchecked" (whether it has is unknown).
    property string link: ""
    property string wrong: ""
    // An answer for the latest values is still to come.
    property bool checking: false
    // The person's private account to request to instead, "" for none.
    property string privateAccountId: ""
    property string privateAccountName: ""

    // The link for these values is wanted: `amount` with "." for decimals, "" for none; `prefer`
    // "", "public" or "private".
    signal linkWanted(string amount, string label, string prefer)

    // Opened on an account, empty: the link to the account alone.
    function openFor(accountIdHex, publicAccount, name) {
        root.accountId = accountIdHex;
        root.isPublic = publicAccount;
        root.accountName = name || "";
        root.link = "";
        root.wrong = "";
        amountField.text = "";
        noteField.text = "";
        preferBox.currentIndex = 0;
        root.open();
        d.want();
    }

    // Another account, keeping what is filled in.
    function switchTo(accountIdHex, publicAccount, name) {
        root.accountId = accountIdHex;
        root.isPublic = publicAccount;
        root.accountName = name || "";
        root.link = "";
        root.wrong = "";
        d.want();
    }

    QtObject {
        id: d
        // The picker's options, as `prefer` writes them.
        readonly property var prefers: ["", "public", "private"]
        function want() {
            if (!root.visible)
                return;
            root.linkWanted(amountField.text.trim().replace(Qt.locale().decimalPoint, "."), noteField.text, d.prefers[Math.max(0, preferBox.currentIndex)]);
        }
    }

    modal: true
    dim: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    preferredWidth: 480
    title: qsTr("Request payment")

    body: ColumnLayout {
        objectName: "paymentLinkDialog"
        spacing: Theme.spacing.medium

        // Which account it pays into.
        LogosText {
            objectName: "lezPayLinkAccount"
            Layout.fillWidth: true
            wrapMode: Text.WrapAnywhere
            textFormat: Text.PlainText
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: {
                const address = Base58.encode(root.accountId);
                const name = root.accountName || qsTr("Account %1").arg(Format.shortenHead(address));
                return root.isPublic ? qsTr("Paid into %1  ·  %2").arg(name).arg(Format.shortenMiddle(address)) : qsTr("Paid into %1, privately, at its receiving keys").arg(name);
            }
        }

        LogosFormField {
            objectName: "lezPayLinkAmountForm"
            Layout.fillWidth: true
            label: qsTr("Amount (optional)")
            error: root.wrong === "amount" ? qsTr("An amount over zero, with at most 9 decimals.") : ""

            LogosTextField {
                id: amountField
                objectName: "lezPayLinkAmount"
                Layout.fillWidth: true
                placeholderText: qsTr("Any amount, in TestToken")
                // As Send's Amount: digits and the locale's decimal point, at most 9 decimals.
                validator: RegularExpressionValidator {
                    regularExpression: Units.inputRegExp()
                }
                onTextChanged: d.want()
            }
        }

        LogosFormField {
            objectName: "lezPayLinkNoteForm"
            Layout.fillWidth: true
            label: qsTr("Note (optional)")
            error: root.wrong === "label" ? qsTr("Up to 64 characters, without control or text-direction characters.") : ""

            LogosTextField {
                id: noteField
                objectName: "lezPayLinkNote"
                Layout.fillWidth: true
                placeholderText: qsTr("What it is for")
                onTextChanged: d.want()
            }
        }

        LogosFormField {
            Layout.fillWidth: true
            label: qsTr("Preferred type")

            LogosComboBox {
                id: preferBox
                objectName: "lezPayLinkPrefer"
                Layout.fillWidth: true
                model: [qsTr("No preference"), qsTr("Public"), qsTr("Private")]
                onCurrentIndexChanged: d.want()
            }
        }

        // The link: read only, copied from the button at its end.
        LogosFormField {
            objectName: "lezPayLinkFieldForm"
            Layout.fillWidth: true
            label: qsTr("Link")
            error: root.wrong === "to" ? qsTr("This account can't be paid with a link.") : root.wrong === "unadmitted" ? qsTr("This account can't take a first public payment yet. Request to your private account instead, or bring funds in first (a bridge deposit).") : root.wrong === "unchecked" ? qsTr("Couldn't check this account with the network, so there's no link yet. Check your connection and try again.") : ""

            LogosTextField {
                id: linkField
                objectName: "lezPayLinkField"
                Layout.fillWidth: true
                readOnly: true
                text: root.link
                placeholderText: root.checking ? qsTr("Checking this account…") : root.wrong === "amount" || root.wrong === "label" ? qsTr("Fix the fields above to get a link") : qsTr("No link for this account yet")
                rightPadding: copyButton.width + Theme.spacing.medium

                LogosCopyButton {
                    id: copyButton
                    objectName: "lezPayLinkCopy"
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.spacing.small
                    anchors.verticalCenter: parent.verticalCenter
                    enabled: root.link.length > 0
                    value: root.link
                    Accessible.name: qsTr("Copy link")
                }
            }
        }

        // The way on when there is no link for this account.
        LogosButton {
            objectName: "lezPayLinkUsePrivate"
            Layout.fillWidth: true
            visible: root.wrong === "unadmitted" && root.privateAccountId.length > 0
            text: qsTr("Use private account")
            onClicked: root.switchTo(root.privateAccountId, false, root.privateAccountName)
        }
        LogosButton {
            objectName: "lezPayLinkRetry"
            Layout.fillWidth: true
            visible: root.wrong === "unchecked"
            text: qsTr("Check again")
            onClicked: {
                root.wrong = "";
                d.want();
            }
        }

        LogosQrCode {
            id: qr
            objectName: "lezPayLinkQr"
            Layout.alignment: Qt.AlignHCenter
            visible: root.link.length > 0 && qr.valid
            size: Math.min(Theme.controls.qrCode.size, parent.width)
            text: root.link
            Accessible.name: qsTr("The payment link as a QR code")
        }
        // A private account's link carries its keys: longer than a QR code holds.
        LogosText {
            objectName: "lezPayLinkQrNote"
            Layout.fillWidth: true
            visible: root.link.length > 0 && !qr.valid
            wrapMode: Text.Wrap
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: qsTr("Too long for a QR code: share the link.")
        }

        LogosText {
            objectName: "lezPayLinkSafety"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
            text: qsTr("Anyone with this link can ask you to be paid this amount. It can't take money from you.")
        }
    }

    rightActions: [
        LogosButton {
            objectName: "lezPayLinkDone"
            text: qsTr("Done")
            onClicked: root.close()
        }
    ]
}
