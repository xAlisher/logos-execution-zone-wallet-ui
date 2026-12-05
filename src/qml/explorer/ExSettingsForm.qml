import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Logos.Controls
import Logos.Theme
import "components"

// The Explorer's own sequencer: the node and channel it reads, the raw config behind them,
// Save & restart, and Delete cache. Data in, signals out: the top view saves and deletes,
// and says how it went in `reply`. Shown in Settings.
ColumnLayout {
    id: page

    spacing: Theme.spacing.medium

    // --- inputs ---
    // The config in effect ("" before the first save) and the built-in default. Read once,
    // as the form is created.
    property string configText: ""
    property string defaultConfig: ""
    // How the last save or cache delete went: { text, isError, savedJson }.
    property var reply: ({})

    // --- outputs ---
    signal saveRequested(string json)
    signal resetCacheRequested()

    property bool statusIsError: false
    // Armed by the first "Delete Cache" tap; a second tap actually wipes.
    property bool confirmingReset: false
    // True once the user edits the raw JSON; their text then becomes the base
    // document that Save merges the form fields into.
    property bool jsonDirty: false
    property bool advancedOpen: false
    property bool seedingEditor: false

    Component.onCompleted: {
        var base = page.configText.length > 0 ? page.configText : page.defaultConfig;
        page.populateFrom(base);
        page.seedEditor(base);
    }

    onReplyChanged: {
        if (page.reply.text !== undefined)
            page.setStatus(page.reply.text, page.reply.isError === true);
        if (page.reply.savedJson)
            page.seedEditor(page.reply.savedJson);
    }


    ExFormField {
        id: addrField
        Layout.fillWidth: true
        label: "Logos Blockchain node"
        placeholder: "http://localhost:8080"
        errorText: text.trim() === "" || /^https?:\/\/.+/.test(text.trim())
                   ? "" : "Must start with http:// or https://"
    }

    ExFormField {
        id: channelField
        Layout.fillWidth: true
        label: "Channel ID"
        mono: true
        placeholder: "64 hex characters"
        errorText: text.trim() === "" || /^[0-9a-fA-F]{64}$/.test(text.trim())
                   ? "" : "Must be exactly 64 hex characters"
    }

    // Advanced ▸ raw JSON — escape hatch for auth / cross_zone /
    // bridge_lock_holdings. Collapsed by default.
    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.spacing.small

        LogosText {
            text: (page.advancedOpen ? "▾ " : "▸ ") + "Advanced: raw config JSON"
            color: Theme.palette.textSecondary
            font.pixelSize: Theme.typography.secondaryText
        }
        TapHandler { onTapped: page.advancedOpen = !page.advancedOpen }
    }

    Rectangle {
        visible: page.advancedOpen
        Layout.fillWidth: true
        Layout.preferredHeight: 240
        radius: Theme.spacing.radiusLarge
        color: Theme.palette.backgroundInset
        border.width: 1
        border.color: editor.activeFocus ? Theme.palette.borderInteractive
                                         : Theme.palette.borderSubtle
        clip: true

        TextArea {
            id: editor
            anchors.fill: parent
            anchors.margins: Theme.spacing.medium
            font.family: "Menlo, Monaco, Courier New, monospace"
            font.pixelSize: Theme.typography.secondaryText
            color: Theme.palette.text
            wrapMode: TextArea.Wrap
            background: Item {}
            onTextChanged: if (!page.seedingEditor) page.jsonDirty = true
        }
    }

    // Actions right under the fields: save first, the destructive one last and apart.
    RowLayout {
        Layout.fillWidth: true
        Layout.topMargin: Theme.spacing.small
        spacing: Theme.spacing.small

        LogosButton {
            objectName: "lezExplorerSave"
            variant: LogosButton.Variant.Primary
            text: "Save & restart"
            onClicked: page.save()
        }
        LogosButton {
            objectName: "lezExplorerReset"
            text: "Reset to default"
            onClicked: page.resetToDefault()
        }
        Item { Layout.fillWidth: true }
        // Delete the sequencer's cache and re-sync (two-tap confirm).
        LogosButton {
            objectName: "lezExplorerDeleteCache"
            text: page.confirmingReset ? "Confirm delete" : "Delete cache"
            labelItem.color: Theme.palette.error
            onClicked: page.resetCache()
        }
    }

    LogosText {
        id: statusLabel
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.WordWrap
        color: page.statusIsError ? Theme.palette.error : Theme.palette.success
        font.pixelSize: Theme.typography.secondaryText
    }

    function setStatus(message, isError) {
        page.statusIsError = isError;
        statusLabel.text = message;
    }

    // Set editor text without tripping the user-edit dirty flag.
    function seedEditor(text) {
        page.seedingEditor = true;
        editor.text = text;
        page.seedingEditor = false;
        page.jsonDirty = false;
    }

    // Fill the form fields from a config JSON string (missing keys => empty).
    function populateFrom(json) {
        var obj = {};
        try { obj = JSON.parse(json); } catch (e) { obj = {}; }
        // The sequencer's config (since lez-explorer-ui#35): bedrock_config.node_url and
        // bedrock_config.channel_id. The old indexer's addr / top-level channel_id still read.
        var bc = obj.bedrock_config || {};
        addrField.text = bc.node_url || bc.addr || "";
        channelField.text = bc.channel_id || obj.channel_id || "";
    }

    // "" when all form fields are valid, else the first problem.
    function validateFields() {
        if (!/^https?:\/\/.+/.test(addrField.text.trim()))
            return "Bedrock address must start with http:// or https://.";
        if (!/^[0-9a-fA-F]{64}$/.test(channelField.text.trim()))
            return "Channel ID must be exactly 64 hex characters.";
        return "";
    }

    function resetToDefault() {
        page.confirmingReset = false;
        page.populateFrom(page.defaultConfig);
        page.seedEditor(page.defaultConfig);
        page.setStatus("", false);
    }

    // Delete the sequencer's RocksDB cache and re-sync. First tap arms; a second
    // tap confirms (it's destructive — wipes the local index).
    function resetCache() {
        // Nothing to reset to until a config has been saved; don't arm the
        // destructive confirm — point the user at Save first.
        if (page.configText.length === 0) {
            page.confirmingReset = false;
            page.setStatus("Save a sequencer config first, then you can delete the cache.", true);
            return;
        }
        if (!page.confirmingReset) {
            page.confirmingReset = true;
            page.setStatus("Click “Confirm delete” to wipe the local index and re-sync from scratch.", true);
            return;
        }
        page.confirmingReset = false;
        page.resetCacheRequested();
    }

    // Merge the form-managed keys into the base JSON (the user-edited raw
    // JSON if dirty, else the saved config) and save+restart. Unknown keys
    // (auth, cross_zone, bridge_lock_holdings, ...) are preserved.
    function save() {
        // A save cancels a pending cache-delete confirmation.
        page.confirmingReset = false;

        var problem = page.validateFields();
        if (problem !== "") {
            page.setStatus(problem, true);
            return;
        }

        var base = page.jsonDirty ? editor.text
                 : (page.configText.length > 0 ? page.configText : page.defaultConfig);
        var obj;
        try {
            obj = JSON.parse(base);
        } catch (e) {
            page.setStatus("Invalid JSON in the advanced editor: " + e, true);
            return;
        }
        if (typeof obj !== "object" || obj === null || Array.isArray(obj)) {
            page.setStatus("Config must be a JSON object.", true);
            return;
        }

        if (typeof obj.bedrock_config !== "object" || obj.bedrock_config === null || Array.isArray(obj.bedrock_config))
            obj.bedrock_config = {};
        obj.bedrock_config.node_url = addrField.text.trim();
        obj.bedrock_config.channel_id = channelField.text.trim().toLowerCase();
        delete obj.bedrock_config.addr;
        delete obj.channel_id;
        // Old indexer options: the v0.4 sequencer rejects unknown fields, so a config
        // carrying them doesn't load at all.
        delete obj.allow_chain_reset;
        delete obj.consensus_info_polling_interval;

        var out = JSON.stringify(obj, null, 4);

        // Edits that cancel out (or a Save with nothing touched) shouldn't
        // bounce the sequencer — compare semantically so formatting differences
        // with the stored JSON don't force a restart.
        var current = page.configText;
        if (current && current.length > 0) {
            try {
                if (JSON.stringify(JSON.parse(current)) === JSON.stringify(obj)) {
                    page.seedEditor(out);
                    page.setStatus("", false);
                    return;
                }
            } catch (e) {
                // Unparseable stored config — treat as changed and save normally.
            }
        }

        page.saveRequested(out);
    }
}
