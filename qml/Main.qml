import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQuick.Window

ApplicationWindow {
    id: root
    width: 800
    height: 600
    minimumWidth: 480
    minimumHeight: 360
    visible: true
    title: qsTr("Gif Manager")

    property url viewerUrl
    property string viewerFileName: ""
    property url hoveredUrl
    property url pendingDeleteUrl
    property string pendingDeleteFileName: ""
    property url pendingRenameUrl
    property string pendingRenameFileName: ""
    property url contextMenuUrl
    property string contextMenuFileName: ""
    // Message of the last failed folder listing; shown in the empty grid so a
    // broken folder is not reported as an empty one once the dialog is closed.
    property string loadError: ""

    // Wrap the folder actions onto two rows when the window is too narrow for
    // the full button labels.
    readonly property bool compactToolbar: width < 560

    Component.onCompleted: {
        if (AppSettings.hasWindowGeometry) {
            const geometry = AppSettings.windowGeometry
            x = geometry.x
            y = geometry.y
            width = geometry.width
            height = geometry.height
        }
    }

    // Decode thumbnails for physical pixels so cells stay sharp on HiDPI
    // phones; reapplied automatically when the window moves between screens.
    Binding {
        target: GifController
        property: "thumbnailPixelRatio"
        value: root.screen ? root.screen.devicePixelRatio : 1.0
    }

    onClosing: {
        AppSettings.saveWindowGeometry(x, y, width, height)
        closeViewer()
    }

    header: ColumnLayout {
        spacing: 0

        ToolBar {
            Layout.fillWidth: true
            GridLayout {
                anchors.fill: parent
                columns: root.compactToolbar ? 3 : 4
                columnSpacing: 8
                rowSpacing: 8

                Button {
                    text: qsTr("Choose folder with GIFs")
                    Layout.columnSpan: root.compactToolbar ? 3 : 1
                    Layout.fillWidth: root.compactToolbar
                    onClicked: folderDialog.open()
                }
                Button {
                    text: qsTr("Settings")
                    Layout.fillWidth: root.compactToolbar
                    onClicked: settingsDialog.open()
                }
                Button {
                    text: qsTr("Go to default folder")
                    Layout.columnSpan: root.compactToolbar ? 2 : 1
                    Layout.fillWidth: root.compactToolbar
                    onClicked: {
                        const error = GifController.loadDefaultFolder()
                        if (error.length > 0)
                            root.showError(error)
                    }
                }
                Item {
                    Layout.fillWidth: true
                    visible: !root.compactToolbar
                }
            }
        }

        ToolBar {
            Layout.fillWidth: true
            RowLayout {
                anchors.fill: parent
                TextField {
                    id: searchField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Search GIFs by name...")
                    onTextChanged: searchTimer.restart()
                }
            }
        }
    }

    GridView {
        id: grid
        anchors.fill: parent
        clip: true
        focus: true
        model: GifController.proxyModel
        cellWidth: Math.max(1, Math.floor((width
                       - (AppSettings.columns - 1) * AppSettings.gridHorizontalSpacing)
                       / Math.max(1, AppSettings.columns)))
        // Keep the frame's aspect ratio when the window narrows. Otherwise a
        // phone cell becomes tall and narrow and crops landscape GIFs too much.
        cellHeight: Math.max(1,
            Math.round(Math.min(cellWidth, AppSettings.thumbnailWidth)
                       * AppSettings.thumbnailHeight
                       / Math.max(1, AppSettings.thumbnailWidth))
            + AppSettings.gridVerticalSpacing)
        // Keep the delegates for the prefetch range instantiated so their
        // thumbnails can be decoded before they scroll into view.
        cacheBuffer: Math.max(1, height + cellHeight)
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { }

        // Android back button: dismiss the grid context menu; with the viewer
        // open, GifViewerWindow handles the key itself. Otherwise let the
        // event fall through so the app moves to the background.
        Keys.onBackPressed: function(event) {
            if (gridContextMenu.opened) {
                gridContextMenu.dismiss()
                event.accepted = true
            }
        }

        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            blocking: true

            onWheel: function(event) {
                const pixels_per_notch = AppSettings.gridScrollSpeed
                const delta = event.pixelDelta.y !== 0
                      ? event.pixelDelta.y * pixels_per_notch / 72
                      : event.angleDelta.y / 120 * pixels_per_notch
                if (delta === 0)
                    return

                const max_y = Math.max(0, grid.contentHeight - grid.height)
                grid.contentY = Math.max(0, Math.min(max_y, grid.contentY - delta))
            }
        }

        property bool scrolling: false
        property real viewTop: 0
        property real viewBottom: 0
        property real prefetchTop: 0
        property real prefetchBottom: 0

        function refreshViewport() {
            viewTop = contentY
            viewBottom = contentY + height
        }

        // Load thumbnails one full screen above and below the viewport.
        // Unlike the animation viewport this updates during scrolling, so the
        // next screen is ready before it becomes visible.
        function refreshPrefetchViewport() {
            prefetchTop = Math.max(0, contentY - height)
            prefetchBottom = contentY + height * 2
        }

        Timer {
            id: viewportTimer
            interval: Math.max(30, AppSettings.visibilityDebounceMs)
            repeat: false
            onTriggered: {
                grid.refreshViewport()
                // Refresh prefetch once the scroll settles instead of on every
                // frame, so a fling does not queue decodes for cells that only
                // fly past.
                grid.refreshPrefetchViewport()
                grid.scrolling = false
            }
        }

        onContentYChanged: {
            scrolling = true
            viewportTimer.restart()
        }
        onHeightChanged: {
            refreshPrefetchViewport()
            viewportTimer.restart()
        }
        onCountChanged: refreshPrefetchViewport()
        Component.onCompleted: {
            refreshViewport()
            refreshPrefetchViewport()
            viewportTimer.restart()
        }

        delegate: GifDelegate {
            viewTop: grid.viewTop
            viewBottom: grid.viewBottom
            prefetchTop: grid.prefetchTop
            prefetchBottom: grid.prefetchBottom
            scrolling: grid.scrolling
            cellWidth: grid.cellWidth
            cellHeight: grid.cellHeight
            thumbWidth: AppSettings.thumbnailWidth
            thumbHeight: AppSettings.thumbnailHeight

            onOpenRequested: root.toggleViewer(fileUrl, fileName)
            onContextMenuRequested: function(sceneX, sceneY) {
                root.contextMenuUrl = fileUrl
                root.contextMenuFileName = fileName
                const p = grid.mapFromItem(null, sceneX, sceneY)
                gridContextMenu.popup(grid, p.x, p.y)
            }
            onHoverChanged: function(hovered) {
                if (hovered) {
                    root.hoveredUrl = fileUrl
                } else if (root.hoveredUrl.toString() === fileUrl.toString()) {
                    root.hoveredUrl = ""
                }
            }
        }
    }

    GifMenu {
        id: gridContextMenu
        gifUrl: root.contextMenuUrl
        onDeleteRequested: root.requestDelete(root.contextMenuUrl,
                                             root.contextMenuFileName)
        onRenameRequested: root.requestRename(root.contextMenuUrl,
                                             root.contextMenuFileName)
    }

    Label {
        anchors.centerIn: parent
        visible: grid.count === 0 && !GifController.loading
        text: !GifController.hasFolder
              ? qsTr("Choose a folder with GIFs")
              : (root.loadError.length > 0
                 ? qsTr("Folder could not be read")
                 : qsTr("No GIFs found"))
        color: "#777777"
    }

    footer: ToolBar {
        RowLayout {
            anchors.fill: parent
            Label {
                Layout.fillWidth: true
                text: GifController.loading
                      ? qsTr("Loading: %1/%2")
                        .arg(GifController.progressCurrent)
                        .arg(GifController.progressTotal)
                      : qsTr("Ready")
            }
            ProgressBar {
                visible: GifController.loading
                from: 0
                to: Math.max(1, GifController.progressTotal)
                value: GifController.progressCurrent
                Layout.preferredWidth: 220
            }
        }
    }

    Timer {
        id: searchTimer
        interval: AppSettings.searchDebounceMs
        repeat: false
        onTriggered: {
            root.hoveredUrl = ""
            GifController.setFilterQuery(searchField.text)
            grid.positionViewAtBeginning()
            viewportTimer.restart()
        }
    }

    Shortcut {
        sequences: ["Ctrl+C"]
        enabled: root.hoveredUrl.toString().length > 0 && !searchField.activeFocus
        onActivated: ClipboardService.copyFile(root.hoveredUrl)
    }

    Shortcut {
        sequences: ["Ctrl+F"]
        onActivated: {
            searchField.forceActiveFocus()
            searchField.selectAll()
        }
    }

    function toggleViewer(url, name) {
        if (root.viewerUrl.toString() === url.toString()) {
            closeViewer()
        } else {
            root.viewerUrl = url
            root.viewerFileName = name
            viewerWindow.show()
        }
    }

    function closeViewer() {
        root.viewerUrl = ""
        root.viewerFileName = ""
        viewerWindow.hide()
    }

    function navigateViewer(delta) {
        const gif = GifController.neighborGif(root.viewerUrl, delta)
        if (!gif.fileUrl || gif.fileUrl.toString().length === 0)
            return
        root.viewerUrl = gif.fileUrl
        root.viewerFileName = gif.fileName
    }

    function requestDelete(url, name) {
        root.pendingDeleteUrl = url
        root.pendingDeleteFileName = name
        deleteDialog.open()
    }

    function requestRename(url, name) {
        root.pendingRenameUrl = url
        root.pendingRenameFileName = name
        renameDialog.open()
    }

    function showError(message) {
        errorDialog.message = message
        errorDialog.open()
    }

    Connections {
        target: GifController

        function onFilterCleared() {
            searchField.text = ""
            searchTimer.stop()
            root.hoveredUrl = ""
        }

        function onLoadFailed(message) {
            root.loadError = message
            root.showError(message)
        }

        function onLoadingChanged() {
            // A new load clears the previous failure; if this one fails too,
            // onLoadFailed sets the message again.
            if (GifController.loading)
                root.loadError = ""
        }

        function onFileAboutToChange(url) {
            if (root.hoveredUrl.toString() === url.toString())
                root.hoveredUrl = ""
            if (root.viewerUrl.toString() === url.toString())
                root.closeViewer()
        }
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Select GIF Folder")
        currentFolder: Qt.platform.os === "android"
                       ? "" : GifController.currentFolderUrl
        onAccepted: {
            const error = GifController.loadFolderUrl(selectedFolder)
            if (error.length > 0)
                root.showError(error)
        }
    }

    SettingsDialog {
        id: settingsDialog
        onSettingsApplied: GifController.applySettings()
    }

    GifViewerWindow {
        id: viewerWindow
        transientParent: root
        fileUrl: root.viewerUrl
        fileName: root.viewerFileName

        onCloseRequested: root.closeViewer()
        onNavigateRequested: function(delta) { root.navigateViewer(delta) }
        onDeleteRequested: root.requestDelete(root.viewerUrl, root.viewerFileName)
        onRenameRequested: root.requestRename(root.viewerUrl, root.viewerFileName)
    }

    ConfirmDeleteDialog {
        id: deleteDialog
        fileName: root.pendingDeleteFileName

        onDeleteConfirmed: {
            const error = GifController.deleteFile(root.pendingDeleteUrl)
            if (error.length > 0)
                root.showError(error)
        }
    }

    RenameGifDialog {
        id: renameDialog
        currentName: PathUtils.baseName(root.pendingRenameFileName)

        onRenameSubmitted: function(new_name) {
            const error = GifController.renameFile(root.pendingRenameUrl, new_name)
            if (error.length > 0)
                renameDialog.errorText = error
            else
                renameDialog.close()
        }
    }

    ErrorDialog {
        id: errorDialog
    }
}
