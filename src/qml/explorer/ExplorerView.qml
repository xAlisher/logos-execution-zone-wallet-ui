pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Logos.Controls
import Logos.Theme
import "components"
import "pages"

// The LEZ app's Explorer tab. Data in, signals out: the chain's state and the shown page's data
// come from the top view (ExecutionZoneWalletView), which makes every call. This view keeps
// only its navigation, a browser-style history of pages { key, type, param, query }, and asks
// for a page's data (pageDataWanted) each time it shows one. Works with no wallet open.
Rectangle {
    id: root
    color: Theme.palette.background

    // --- inputs ---
    // Recent blocks, newest first, and the chain's height, as the Explorer last read them.
    property var recentBlocks: []
    property var chainHeight: 0
    // "Connecting" / "Connected" / "Error": search waits for "Connected".
    property string connectionStatus: ""
    // { state, error, nodeReachable, replayedSlot, targetSlot, ... } (explorerSyncStatus).
    property var syncStatus: ({})
    // The shown page's data, as the top view answered pageDataWanted:
    // { key, loaded, value, txs, txsLoaded }. Ignored unless `key` is the shown page's.
    property var pageData: ({})

    // --- outputs ---
    // A block, transaction or account page is shown: its data is wanted. `quietly` when it
    // is asked again for a page already shown (a transaction waiting for a block), so the
    // page keeps what it shows meanwhile.
    signal pageDataWanted(var page, bool quietly)
    // Search for `query`; answer with searchAnswered(). `inPlace`: the results page reloads.
    signal searchRequested(string query, bool inPlace)
    signal loadMoreRequested()
    signal openBlockchainAppRequested()

    // --- navigation, for the top view ("View in explorer", "Explore the chain") ---
    function navigateBlock(id) { d.navigateTo({ type: "block", param: id }) }
    function navigateTx(hash) { d.navigateTo({ type: "tx", param: hash }) }
    function navigateAccount(id) { d.navigateTo({ type: "account", param: id }) }
    function goHome() { d.navigateTo({ type: "home" }) }

    // The answer to searchRequested. One hit opens it; several, or none, show the results.
    function searchAnswered(query, results, inPlace) {
        const r = {
            blocks: results && results.blocks ? results.blocks : [],
            transactions: results && results.transactions ? results.transactions : [],
            accounts: results && results.accounts ? results.accounts : []
        }
        const total = r.blocks.length + r.transactions.length + r.accounts.length
        if (inPlace) {
            // Only while those results are still the page shown.
            if (d.current.type !== "search" || d.current.query !== query)
                return
            const h = d.history.slice()
            h[d.histIndex] = { key: "search:" + query, type: "search", param: r, query: query }
            d.history = h
            d.render()
        } else if (total === 1) {
            if (r.blocks.length === 1)
                root.navigateBlock(r.blocks[0].blockId)
            else if (r.transactions.length === 1)
                root.navigateTx(r.transactions[0].hash)
            else
                root.navigateAccount(r.accounts[0].accountId)
        } else {
            d.navigateTo({ type: "search", param: r, query: query })
        }
    }

    Component.onCompleted: root.goHome()

    QtObject {
        id: d

        property var history: []
        property int histIndex: -1
        readonly property var current: d.histIndex >= 0 ? d.history[d.histIndex] : ({})
        // The page on screen: `current` as it was when last rendered, so a page on its way
        // out never sees the next page's parameters.
        property var shown: ({})
        // The shown page's data, once the top view has answered for this page.
        readonly property var answer: root.pageData && root.pageData.key === d.shown.key
                                    ? root.pageData : ({})

        readonly property string syncError: root.syncStatus && root.syncStatus.error ? root.syncStatus.error : ""
        readonly property string syncState: root.syncStatus && root.syncStatus.state ? root.syncStatus.state : ""
        readonly property bool errorLooksUnreachable: {
            const e = d.syncError.toLowerCase()
            if (e === "")
                return false
            return e.indexOf("error sending request") >= 0
                || e.indexOf("connection refused") >= 0
                || e.indexOf("cannot reach") >= 0
                || e.indexOf("tcp connect error") >= 0
                || e.indexOf("operation timed out") >= 0
        }
        // The backend asks the node itself (lez_core only logs a missing node); an error that
        // reads like a transport failure counts too.
        readonly property bool nodeUnreachable:
            !!(root.syncStatus && root.syncStatus.nodeReachable === false)
            || (d.errorLooksUnreachable && d.syncState !== "Syncing" && d.syncState !== "CaughtUp")

        function keyOf(page) {
            if (page.type === "home")
                return "home"
            if (page.type === "search")
                return "search:" + page.query
            return page.type + ":" + String(page.param)
        }

        function navigateTo(page) {
            page.key = d.keyOf(page)
            // Asked again for the page already shown (View in explorer pressed twice): load it
            // afresh, so a transaction that wasn't in a block a minute ago is looked up again.
            if (d.current.key === page.key) {
                d.reload()
                return
            }
            const h = d.history.slice(0, d.histIndex + 1)
            h.push(page)
            d.history = h
            d.histIndex = h.length - 1
            d.render()
        }

        // Load the page shown again, as a browser's reload: a block or transaction that wasn't
        // there a minute ago is looked up afresh. Search results run their query again in place.
        function reload() {
            if (d.histIndex < 0)
                return
            if (d.current.type === "search")
                root.searchRequested(d.current.query, true)
            else
                d.render()
        }

        function search(query) {
            if (query && query.trim().length > 0)
                root.searchRequested(query.trim(), false)
        }

        function goBack() {
            if (d.histIndex > 0) {
                d.histIndex--
                d.render()
            }
        }
        function goForward() {
            if (d.histIndex < d.history.length - 1) {
                d.histIndex++
                d.render()
            }
        }

        // A fresh page each time, so its own state (a transaction's retries) starts over.
        function render() {
            if (d.histIndex < 0)
                return
            const type = d.current.type
            pageLoader.active = false
            d.shown = d.current
            pageLoader.sourceComponent = type === "block" ? blockPage
                                       : type === "tx" ? txPage
                                       : type === "account" ? accountPage
                                       : type === "search" ? searchPage
                                       : homePage
            pageLoader.active = true
            if (type === "block" || type === "tx" || type === "account")
                root.pageDataWanted(d.shown, false)
        }
    }

    Component {
        id: homePage
        ExHomePage {
            recentBlocks: root.recentBlocks
            syncState: d.syncState
            syncError: d.syncError
            nodeUnreachable: d.nodeUnreachable
            onBlockOpened: (blockId) => root.navigateBlock(blockId)
            onLoadMoreRequested: root.loadMoreRequested()
        }
    }
    Component {
        id: blockPage
        ExBlockPage {
            blockId: d.shown.param
            loaded: d.answer.loaded === true
            block: d.answer.value || ({})
            onBlockOpened: (blockId) => root.navigateBlock(blockId)
            onTxOpened: (hash) => root.navigateTx(hash)
        }
    }
    Component {
        id: txPage
        ExTransactionPage {
            txHash: d.shown.param
            loaded: d.answer.loaded === true
            tx: d.answer.value || ({})
            onAccountOpened: (accountId) => root.navigateAccount(accountId)
            onRetryRequested: root.pageDataWanted(d.shown, true)
        }
    }
    Component {
        id: accountPage
        ExAccountPage {
            accountId: d.shown.param
            loaded: d.answer.loaded === true
            account: d.answer.value || ({})
            txsLoaded: d.answer.txsLoaded === true
            txs: d.answer.txs || []
            onTxOpened: (hash) => root.navigateTx(hash)
        }
    }
    Component {
        id: searchPage
        ExSearchResultsPage {
            results: d.shown.param || ({})
            query: d.shown.query || ""
            onBlockOpened: (blockId) => root.navigateBlock(blockId)
            onTxOpened: (hash) => root.navigateTx(hash)
            onAccountOpened: (accountId) => root.navigateAccount(accountId)
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.spacing.large
        spacing: Theme.spacing.medium

        // Back / forward / refresh / home, then search on the same row; search takes its own
        // row when the window is too narrow for both.
        GridLayout {
            Layout.fillWidth: true
            columns: width < Theme.breakpoints.tablet ? 1 : 2
            columnSpacing: Theme.spacing.medium
            rowSpacing: Theme.spacing.small

            ExNavigationBar {
                objectName: "lezExplorerNav"
                canGoBack: d.histIndex > 0
                canGoForward: d.histIndex < d.history.length - 1
                onBackClicked: d.goBack()
                onForwardClicked: d.goForward()
                onRefreshClicked: d.reload()
                onHomeClicked: root.goHome()
            }

            // The query and Search, stacked when there isn't room for both side by side.
            // Enter searches, as the button does.
            GridLayout {
                id: searchRow
                Layout.fillWidth: true
                columns: width < Theme.breakpoints.tablet / 2 ? 1 : 2
                columnSpacing: Theme.spacing.small
                rowSpacing: Theme.spacing.small
                // Only searchable once the sequencer is actually answering.
                enabled: root.connectionStatus === "Connected"

                LogosSearchBar {
                    id: searchBar
                    objectName: "lezExplorerSearchField"
                    Layout.fillWidth: true
                    placeholderText: searchRow.enabled
                        ? qsTr("Block number, block hash, tx hash or account")
                        : qsTr("Connect a sequencer to search…")
                    onSubmitted: (text) => d.search(text)
                }
                LogosButton {
                    objectName: "lezExplorerSearchButton"
                    Layout.fillWidth: searchRow.columns === 1
                    text: qsTr("Search")
                    enabled: searchBar.text.trim().length > 0
                    onClicked: d.search(searchBar.text)
                }
            }
        }

        ExSequencerStatusBar {
            syncState: d.syncState
            syncError: d.syncError
            chainHeight: root.chainHeight
            replayedSlot: root.syncStatus && root.syncStatus.replayedSlot ? root.syncStatus.replayedSlot : 0
            targetSlot: root.syncStatus && root.syncStatus.targetSlot ? root.syncStatus.targetSlot : 0
            nodeUnreachable: d.nodeUnreachable
            onOpenBlockchainAppRequested: root.openBlockchainAppRequested()
        }

        Loader {
            id: pageLoader
            objectName: "lezExplorerPage"
            Layout.fillWidth: true
            Layout.fillHeight: true
        }
    }
}
