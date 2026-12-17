import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window

Window {
    id: root

    property url fileUrl
    property string fileName: ""
    // Local/playable URL prepared by the backend (Android copies the SAF
    // document into the playback cache on a worker thread).
    property url playbackSource: ""

    signal closeRequested()
    signal deleteRequested()
    signal renameRequested()
    signal navigateRequested(int delta)

    readonly property bool swipeNavigationEnabled: Qt.platform.os === "android"
    readonly property real swipeThreshold: Math.max(48, Math.min(96, width * 0.12))

    width: Math.max(400, AppSettings.viewerWidth)
    height: Math.max(400, AppSettings.viewerHeight)
    title: fileName.length > 0 ? fileName : qsTr("GIF Viewer")
    color: "#000000"

    onClosing: root.closeRequested()

    function preparePlayback() {
        root.playbackSource = ""
        if (root.fileUrl.toString().length > 0)
            GifController.preparePlayback(root.fileUrl)
    }

    onFileUrlChanged: preparePlayback()

    onVisibleChanged: {
        if (visible) {
            width = Math.max(400, AppSettings.viewerWidth)
            height = Math.max(400, AppSettings.viewerHeight)
            preparePlayback()
        }
    }

    Connections {
        target: GifController
        function onPlaybackReady(url, source) {
            if (url.toString() === root.fileUrl.toString())
                root.playbackSource = source
        }
    }

    Rectangle {
        anchors.fill: parent
        color: "#000000"

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            Label {
                text: root.fileName
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideMiddle
                color: "#ffffff"
                padding: 4
                background: Rectangle { color: "#333333" }
            }

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                AnimatedImage {
                    id: viewerImage
                    anchors.fill: parent
                    // Prepared asynchronously by GifController: content://
                    // documents become cached file:// copies on Android, while
                    // desktop returns the source URL unchanged.
                    source: root.playbackSource
                    playing: true
                    paused: !root.visible
                    fillMode: AnimatedImage.PreserveAspectFit
                    asynchronous: true
                    // Bound decoding memory to the display size and avoid
                    // keeping every frame of a large GIF in the QML cache.
                    cache: false
                    sourceSize: Qt.size(
                        Math.max(1, Math.round(root.width * Screen.devicePixelRatio)),
                        Math.max(1, Math.round(root.height * Screen.devicePixelRatio)))
                    visible: status === AnimatedImage.Ready
                }

                Label {
                    anchors.centerIn: parent
                    text: qsTr("Loading GIF...")
                    color: "#dddddd"
                    visible: root.fileUrl.toString().length > 0
                             && viewerImage.status !== AnimatedImage.Ready
                             && viewerImage.status !== AnimatedImage.Error
                }

                Label {
                    anchors.centerIn: parent
                    text: qsTr("Failed to load GIF")
                    color: "#dddddd"
                    visible: root.fileUrl.toString().length > 0
                             && viewerImage.status === AnimatedImage.Error
                }
            }
        }

        MouseArea {
            id: closeArea
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            // Touch events arrive here as synthesized mouse clicks on
            // Android: tap closes the viewer, long-press opens the menu and a
            // horizontal drag changes to the previous/next GIF.
            property bool longPress: false
            property point pressPoint
            property bool swipeEligible: false
            property bool swipeActive: false
            property bool gestureHandled: false

            onPressed: function(mouse) {
                pressPoint = Qt.point(mouse.x, mouse.y)
                swipeEligible = root.swipeNavigationEnabled
                                && mouse.button === Qt.LeftButton
                swipeActive = false
                gestureHandled = false
                longPress = false
            }

            onPositionChanged: function(mouse) {
                if (!pressed || !swipeEligible || longPress)
                    return

                const dx = mouse.x - pressPoint.x
                const dy = mouse.y - pressPoint.y

                // A small drag must not turn into a tap-to-close on release.
                if (Math.abs(dx) > 12 || Math.abs(dy) > 12)
                    gestureHandled = true

                if (!swipeActive
                        && Math.abs(dx) >= root.swipeThreshold
                        && Math.abs(dx) > Math.abs(dy) * 1.5) {
                    swipeActive = true
                    gestureHandled = true
                }
            }

            onReleased: function(mouse) {
                if (swipeEligible && !longPress) {
                    const dx = mouse.x - pressPoint.x
                    const dy = mouse.y - pressPoint.y
                    if (Math.abs(dx) > 12 || Math.abs(dy) > 12)
                        gestureHandled = true
                    // Swipe left advances, swipe right goes back. Check the
                    // release distance too, in case the platform coalesced the
                    // intermediate move events.
                    if (Math.abs(dx) >= root.swipeThreshold
                            && Math.abs(dx) > Math.abs(dy) * 1.5) {
                        gestureHandled = true
                        if (dx < 0)
                            root.navigateRequested(1)
                        else
                            root.navigateRequested(-1)
                    }
                }

                swipeEligible = false
                swipeActive = false
            }

            onClicked: function(mouse) {
                if (gestureHandled) {
                    gestureHandled = false
                    return
                }
                if (closeArea.longPress) {
                    closeArea.longPress = false
                    return
                }
                if (mouse.button === Qt.LeftButton)
                    root.closeRequested()
                else
                    viewerMenu.popup()
            }

            onPressAndHold: function(mouse) {
                if (swipeActive || gestureHandled)
                    return
                closeArea.longPress = true
                viewerMenu.popup(mouse.x, mouse.y)
            }

            onCanceled: {
                closeArea.longPress = false
                closeArea.swipeEligible = false
                closeArea.swipeActive = false
                closeArea.gestureHandled = false
            }
        }

        // Android back button closes the viewer before it can pause the app.
        focus: true
        Keys.onBackPressed: root.closeRequested()

        GifMenu {
            id: viewerMenu
            gifUrl: root.fileUrl
            onDeleteRequested: {
                root.deleteRequested()
                root.closeRequested()
            }
            onRenameRequested: {
                root.renameRequested()
                root.closeRequested()
            }
        }
    }
}
