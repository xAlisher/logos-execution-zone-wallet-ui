import QtQuick
import QtQuick.Layouts
import Logos.Controls
import Logos.Layouts
import Logos.Theme

// One "label  value" line of a detail card, as a form field: the label beside the value, or
// above it on a narrow page. The value can be monospace, and copyable. For a value that isn't
// text (a badge, a link) use a LogosFormField with the same labelBeside.
LogosFormField {
    id: root

    property string value: ""
    property bool mono: false
    property bool copyable: false
    property color valueColor: Theme.palette.text

    Layout.fillWidth: true
    labelBeside: width >= Theme.breakpoints.tablet

    RowLayout {
        spacing: Theme.spacing.small

        LogosText {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            text: root.value
            textFormat: Text.PlainText
            wrapMode: Text.WrapAnywhere
            color: root.valueColor
            font.family: root.mono ? Theme.typography.mono : Theme.typography.publicSans
            font.pixelSize: Theme.typography.secondaryText
        }
        LogosCopyButton {
            Layout.alignment: Qt.AlignVCenter
            visible: root.copyable && root.value.length > 0
            value: root.value
            Accessible.name: qsTr("Copy %1").arg(root.label)
        }
    }
}
