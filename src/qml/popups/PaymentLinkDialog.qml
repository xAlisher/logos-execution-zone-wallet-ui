import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import Logos.Layouts

import "../Base58.js" as Base58
import "../Format.js" as Format

// Request payment: a basecamp:// link asking to be paid into one of the person's own accounts,
// to share on the web or in any messenger. The person fills in an optional amount and note and a
// preferred type; the backend builds the link and checks it with the request side's own rules
// (paymentLink), so it never makes a link a receiver would refuse. A public account is paid at its
// id, a private one at its receiving keys. Data in (the account, `link`, `wrong`), signals out
// (`linkWanted`).
LogosDialog {
    id: root

    property string accountId: ""
    property bool isPublic: true
    // The account's name, "" for none.
    property string accountName: ""
    // The link for what is filled in; "" while it is refused, `wrong` then naming the part
    // ("amount", "label", or "to" when the account can't be paid at all).
    property string link: ""
    property string wrong: ""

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
                inputMethodHints: Qt.ImhFormattedNumbersOnly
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
            Layout.fillWidth: true
            label: qsTr("Link")
            error: root.wrong === "to" ? qsTr("This account can't be paid with a link.") : ""

            LogosTextField {
                id: linkField
                objectName: "lezPayLinkField"
                Layout.fillWidth: true
                readOnly: true
                text: root.link
                placeholderText: qsTr("Fix the fields above to get a link")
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
