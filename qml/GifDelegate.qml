import QtQuick

Item {
    id: root

    required property string fileName
    required property url fileUrl
    required property url thumbnailUrl
    required property bool thumbnailReady
    property real thumbWidth: 200
    property real thumbHeight: 160
    property real viewTop: 0
    property real viewBottom: 0
    property real prefetchTop: 0
    property real prefetchBottom: 0
    property bool scrolling: false
    property real cellWidth: thumbWidth
    property real cellHeight: thumbHeight

    // Keep the frame's aspect ratio when the cell is narrower than the
    // configured thumbnail. The grid uses the same calculation for cellHeight.
    readonly property real frameWidth: Math.min(root.thumbWidth, root.width)
    readonly property real frameHeight: Math.min(root.thumbHeight,
                                                 Math.round(root.frameWidth
                                                            * root.thumbHeight
                                                            / Math.max(1, root.thumbWidth)))
    readonly property bool hasVisibleImage: (root.thumbnailReady && !root.mutating)
                                             || (root.animatedPreviewEnabled
                                                 && animation.status === AnimatedImage.Ready)

    readonly property bool onScreen: visible
                                      && (y + height > viewTop)
                                      && (y < viewBottom)
    // Thumbnail prefetch is independent of animation visibility, so cached
    // delegates just outside the viewport still request their static image.
    readonly property bool inPrefetchRange: (y + height > prefetchTop)
                                            && (y < prefetchBottom)
    readonly property bool mutating: GifController.mutatingUrl.toString()
                                     === root.fileUrl.toString()
    // Decoding and animating GIFs is too expensive on Android, so the grid
    // stays on the static first-frame thumbnail there. The full-size viewer
    // keeps animating normally.
    readonly property bool animatedPreviewEnabled: Qt.platform.os !== "android"

    signal openRequested()
    signal contextMenuRequested(real sceneX, real sceneY)
    signal hoverChanged(bool hovered)

    function requestThumbnailIfNeeded() {
        if (!root.inPrefetchRange || root.thumbnailReady || root.mutating)
            return
        if (root.fileUrl.toString() === "")
            return
        // On-screen cells jump ahead of the next screen's prefetch jobs.
        GifController.requestThumbnail(root.fileUrl, root.onScreen)
    }

    Component.onCompleted: requestThumbnailIfNeeded()
    // Release the decoded image and any pending decode when the grid drops this
    // delegate; scrolling back re-requests it from the persistent cache.
    Component.onDestruction: GifController.releaseThumbnail(root.fileUrl)
    onFileUrlChanged: requestThumbnailIfNeeded()
    onInPrefetchRangeChanged: requestThumbnailIfNeeded()
    onOnScreenChanged: requestThumbnailIfNeeded()
    onThumbnailReadyChanged: requestThumbnailIfNeeded()
    onMutatingChanged: requestThumbnailIfNeeded()

    width: cellWidth
    height: cellHeight

    Rectangle {
        id: frame
        width: root.frameWidth
        height: root.frameHeight
        anchors.centerIn: parent
        // Gray is only a placeholder while nothing is loaded. Once a thumbnail
        // or animation is visible, remove the gray block so transparent GIF
        // pixels show the window background.
        color: root.hasVisibleImage ? "transparent" : "#999999"
        border.color: "#444444"
        border.width: 1

        Image {
            anchors.fill: parent
            anchors.margins: 1
            source: (root.thumbnailReady && !root.mutating)
                    ? root.thumbnailUrl
                    : ""
            // Fill the tile; non-matching aspect ratios are center-cropped
            // instead of leaving a letterboxed background.
            fillMode: Image.PreserveAspectCrop
            clip: true
            asynchronous: true
            // The provider already owns the decoded QImage; caching the pixmap
            // here would keep a second copy alive on memory-constrained phones.
            cache: false
            // Hide the static thumbnail once the animation is showing frames;
            // otherwise its first frame shows through transparent pixels.
            visible: root.thumbnailReady && !root.mutating
                     && (!root.animatedPreviewEnabled
                         || animation.status !== AnimatedImage.Ready)
        }

        AnimatedImage {
            id: animation
            anchors.fill: parent
            anchors.margins: 1
            // playbackUrl() maps content:// URIs to a cached file:// copy on
            // Android; on desktop it returns the URL unchanged. Android keeps
            // the grid static, so the GIF is only decoded in the viewer.
            source: (root.animatedPreviewEnabled && root.onScreen
                     && !root.mutating)
                    ? GifController.playbackUrl(root.fileUrl)
                    : ""
            // Pause instead of stopping: QMovie::stop() resets playback to the
            // first frame, while setPaused() resumes from the current frame.
            playing: root.animatedPreviewEnabled && root.onScreen
                     && !root.mutating
            paused: root.scrolling
            fillMode: AnimatedImage.PreserveAspectCrop
            clip: true
            asynchronous: true
            cache: false
            sourceSize: Qt.size(Math.max(1, width), Math.max(1, height))
            visible: root.animatedPreviewEnabled
                     && status === AnimatedImage.Ready
        }
    }

    MouseArea {
        id: interaction
        anchors.fill: frame
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        hoverEnabled: true
        // Touch events arrive here as synthesized mouse clicks on Android,
        // so the desktop mouse behavior doubles as touch: tap opens,
        // long-press opens the context menu.
        property bool longPress: false

        onClicked: function(mouse) {
            if (interaction.longPress) {
                interaction.longPress = false
                return
            }
            if (mouse.button === Qt.LeftButton) {
                root.openRequested()
            } else {
                const p = mapToItem(null, mouse.x, mouse.y)
                root.contextMenuRequested(p.x, p.y)
            }
        }

        onPressAndHold: function(mouse) {
            interaction.longPress = true
            const p = mapToItem(null, mouse.x, mouse.y)
            root.contextMenuRequested(p.x, p.y)
        }

        onCanceled: interaction.longPress = false

        onEntered: root.hoverChanged(true)
        onExited: root.hoverChanged(false)
    }
}
