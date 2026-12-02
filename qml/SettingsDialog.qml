import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

Dialog {
    id: root

    signal settingsApplied()

    title: qsTr("Settings")
    modal: true

    // Android phones need a nearly full-width dialog and a single-column form;
    // the two-column layout only fits when there is enough room.
    readonly property bool compact: Qt.platform.os === "android"
                                    || (parent ? parent.width < 520 : false)

    width: parent
           ? (compact ? Math.min(480, Math.max(0, parent.width - 16))
                      : Math.min(480, Math.max(0, parent.width - 32)))
           : 480
    height: parent
            ? (compact ? Math.min(720, Math.max(0, parent.height - 16))
                       : Math.min(560, Math.max(0, parent.height - 32)))
            : 560
    padding: compact ? 8 : 12
    anchors.centerIn: parent

    onOpened: loadFromSettings()

    function loadFromSettings() {
        widthSpin.value = AppSettings.thumbnailWidth
        heightSpin.value = AppSettings.thumbnailHeight
        columnsSpin.value = AppSettings.columns
        scrollSpeedSpin.value = AppSettings.gridScrollSpeed
        defaultFolderField.text = PathUtils.toLocalPath(AppSettings.defaultFolderUrl)

        viewerWidthSpin.value = AppSettings.viewerWidth
        viewerHeightSpin.value = AppSettings.viewerHeight

        searchDebounceSpin.value = AppSettings.searchDebounceMs
        visibilityDebounceSpin.value = AppSettings.visibilityDebounceMs
        gridHSpacingSpin.value = AppSettings.gridHorizontalSpacing
        gridVSpacingSpin.value = AppSettings.gridVerticalSpacing
    }

    function applyValues() {
        AppSettings.beginUpdate()
        AppSettings.thumbnailWidth = widthSpin.value
        AppSettings.thumbnailHeight = heightSpin.value
        AppSettings.columns = columnsSpin.value
        AppSettings.gridScrollSpeed = scrollSpeedSpin.value
        AppSettings.defaultFolderUrl = PathUtils.fromUserInput(
            defaultFolderField.text.trim())
        AppSettings.searchDebounceMs = searchDebounceSpin.value
        AppSettings.visibilityDebounceMs = visibilityDebounceSpin.value
        AppSettings.viewerWidth = viewerWidthSpin.value
        AppSettings.viewerHeight = viewerHeightSpin.value
        AppSettings.gridHorizontalSpacing = gridHSpacingSpin.value
        AppSettings.gridVerticalSpacing = gridVSpacingSpin.value
        AppSettings.endUpdate()
        root.settingsApplied()
    }

    contentItem: ColumnLayout {
        spacing: root.compact ? 8 : 12

        TabBar {
            id: tabs
            Layout.fillWidth: true
            TabButton { text: qsTr("Base") }
            TabButton { text: qsTr("Extended") }
        }

        Flickable {
            id: settingsFlickable
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: width
            contentHeight: pages.height
            interactive: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { }

            StackLayout {
                id: pages
                width: settingsFlickable.width
                height: Math.max(pages.implicitHeight, settingsFlickable.height)
                currentIndex: tabs.currentIndex

                GridLayout {
                    columns: root.compact ? 1 : 2
                    columnSpacing: root.compact ? 8 : 12
                    rowSpacing: root.compact ? 6 : 10
                    Layout.fillWidth: true

                    Label {
                        text: qsTr("Thumbnail width:")
                        wrapMode: Text.Wrap
                        Layout.fillWidth: root.compact
                    }
                    SpinBox {
                        id: widthSpin
                        from: 32
                        to: 512
                        editable: true
                        Layout.fillWidth: root.compact
                    }

                    Label {
                        text: qsTr("Thumbnail height:")
                        wrapMode: Text.Wrap
                        Layout.fillWidth: root.compact
                    }
                    SpinBox {
                        id: heightSpin
                        from: 32
                        to: 512
                        editable: true
                        Layout.fillWidth: root.compact
                    }

                    Label {
                        text: qsTr("Columns:")
                        wrapMode: Text.Wrap
                        Layout.fillWidth: root.compact
                    }
                    SpinBox {
                        id: columnsSpin
                        from: 1
                        to: 8
                        editable: true
                        Layout.fillWidth: root.compact
                    }

                    Label {
                        text: qsTr("Scroll speed (px per wheel notch):")
                        wrapMode: Text.Wrap
                        Layout.fillWidth: root.compact
                    }
                    SpinBox {
                        id: scrollSpeedSpin
                        from: 24
                        to: 264
                        stepSize: 12
                        editable: true
                        Layout.fillWidth: root.compact
                    }

                    Label {
                        text: qsTr("Default folder:")
                        wrapMode: Text.Wrap
                        Layout.alignment: Qt.AlignTop
                        Layout.fillWidth: root.compact
                    }
                    GridLayout {
                        columns: root.compact ? 1 : 2
                        columnSpacing: 8
                        rowSpacing: 6
                        Layout.fillWidth: true

                        TextField {
                            id: defaultFolderField
                            Layout.fillWidth: true
                        }
                        Button {
                            text: qsTr("Browse...")
                            Layout.fillWidth: root.compact
                            onClicked: browseDialog.open()
                        }
                    }

                    Item {
                        Layout.fillHeight: true
                        Layout.fillWidth: root.compact
                    }
                }

                GridLayout {
                    columns: root.compact ? 1 : 2
                    columnSpacing: root.compact ? 8 : 12
                    rowSpacing: root.compact ? 6 : 10
                    Layout.fillWidth: true

                    Label {
                        text: qsTr("Search debounce (ms):")
                        wrapMode: Text.Wrap
                        Layout.fillWidth: root.compact
                    }
                    SpinBox {
                        id: searchDebounceSpin
                        from: 50
                        to: 1000
                        editable: true
                        Layout.fillWidth: root.compact
                    }

                    Label {
                        text: qsTr("Visibility debounce (ms):")
                        wrapMode: Text.Wrap
                        Layout.fillWidth: root.compact
                    }
                    SpinBox {
                        id: visibilityDebounceSpin
                        from: 30
                        to: 500
                        editable: true
                        Layout.fillWidth: root.compact
                    }

                    Label {
                        text: qsTr("Viewer width:")
                        wrapMode: Text.Wrap
                        Layout.fillWidth: root.compact
                    }
                    SpinBox {
                        id: viewerWidthSpin
                        from: 400
                        to: 1920
                        editable: true
                        Layout.fillWidth: root.compact
                    }

                    Label {
                        text: qsTr("Viewer height:")
                        wrapMode: Text.Wrap
                        Layout.fillWidth: root.compact
                    }
                    SpinBox {
                        id: viewerHeightSpin
                        from: 400
                        to: 1920
                        editable: true
                        Layout.fillWidth: root.compact
                    }

                    Label {
                        text: qsTr("Grid horizontal spacing:")
                        wrapMode: Text.Wrap
                        Layout.fillWidth: root.compact
                    }
                    SpinBox {
                        id: gridHSpacingSpin
                        from: 0
                        to: 20
                        editable: true
                        Layout.fillWidth: root.compact
                    }

                    Label {
                        text: qsTr("Grid vertical spacing:")
                        wrapMode: Text.Wrap
                        Layout.fillWidth: root.compact
                    }
                    SpinBox {
                        id: gridVSpacingSpin
                        from: 0
                        to: 20
                        editable: true
                        Layout.fillWidth: root.compact
                    }

                    Item {
                        Layout.fillHeight: true
                        Layout.fillWidth: root.compact
                    }
                }
            }
        }
    }

    footer: GridLayout {
        columns: root.compact ? 3 : 5
        columnSpacing: 8
        rowSpacing: 8

        Button {
            text: qsTr("Reset to Defaults")
            Layout.columnSpan: root.compact ? 3 : 1
            Layout.fillWidth: root.compact
            onClicked: {
                AppSettings.resetToDefaults()
                root.loadFromSettings()
                root.settingsApplied()
            }
        }

        Item {
            Layout.fillWidth: true
            visible: !root.compact
        }

        Button {
            text: qsTr("Cancel")
            Layout.fillWidth: root.compact
            onClicked: root.close()
        }

        Button {
            text: qsTr("Apply")
            Layout.fillWidth: root.compact
            onClicked: root.applyValues()
        }

        Button {
            text: qsTr("OK")
            Layout.fillWidth: root.compact
            onClicked: {
                root.applyValues()
                root.close()
            }
        }
    }

    FolderDialog {
        id: browseDialog
        title: qsTr("Select Default Folder")
        currentFolder: Qt.platform.os === "android"
                       ? "" : AppSettings.defaultFolderUrl
        onAccepted: defaultFolderField.text = PathUtils.toLocalPath(selectedFolder)
    }
}
