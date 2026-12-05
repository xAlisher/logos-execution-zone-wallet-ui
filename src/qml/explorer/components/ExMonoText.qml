import QtQuick
import Logos.Controls
import Logos.Theme

// Monospace text for hashes and ids, wrapped anywhere.
LogosText {
    font.family: Theme.typography.mono
    font.pixelSize: Theme.typography.secondaryText
    color: Theme.palette.text
    textFormat: Text.PlainText
    wrapMode: Text.WrapAnywhere
}
