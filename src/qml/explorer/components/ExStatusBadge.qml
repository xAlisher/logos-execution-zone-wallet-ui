import QtQuick
import Logos.Controls
import Logos.Theme

// A block's Bedrock status: Finalized (success), Safe (warning), Pending (muted).
LogosBadge {
    property string status: "Pending"
    text: status
    color: status === "Finalized" ? Theme.palette.success
         : status === "Safe" ? Theme.palette.warning
         : Theme.palette.textMuted
}
