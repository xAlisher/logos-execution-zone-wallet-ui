import QtQuick
import Logos.Controls
import Logos.Theme

// A transaction's type, in words: Public or Privacy-Preserving.
LogosBadge {
    property string type: "Public"
    text: type === "PrivacyPreserving" ? qsTr("Privacy-Preserving") : type
    color: type === "PrivacyPreserving" ? Theme.palette.primary : Theme.palette.textSecondary
}
