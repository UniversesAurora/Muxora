import QtQuick
import QtQuick.Controls.Basic as Basic

// Lies over the right edge of a terminal's view. Shown while the pointer is in
// the terminal, and while that shows something else than its end.
Basic.ScrollBar {
    id: bar
    required property QtObject view
    required property var colors
    required property font bodyFont
    required property font titleFont
    required property font subtitleFont
    required property font monoFont
    required property real scale
    readonly property bool wanted: view.scrollable && (pressed || hovered || view.pointerInside || !view.atEnd)
    property bool shown: wanted

    objectName: "TerminalScrollBar"
    anchors.top: parent ? parent.top : undefined
    anchors.bottom: parent ? parent.bottom : undefined
    anchors.right: parent ? parent.right : undefined
    orientation: Qt.Vertical
    padding: 2 * scale
    minimumSize: Math.min(1, 24 * scale / Math.max(1, availableHeight)) // Long histories need something to grab.
    opacity: shown ? 1 : 0
    visible: opacity > 0
    onWantedChanged: {
        if (wanted) {
            hiding.stop()
            shown = true
        } else {
            hiding.restart()
        }
    }
    onPositionChanged: if (pressed) view.scrollTo(position)
    contentItem: Rectangle {
        implicitWidth: 6 * bar.scale
        radius: width / 2
        // On dark and light terminals, whatever the interface looks like.
        color: "#7f7f7f"
        opacity: bar.pressed ? 0.9 : bar.hovered ? 0.75 : 0.55
    }

    // Not while it is out of sight, as output changes both all the time.
    Binding on position {
        when: bar.visible && !bar.pressed
        value: bar.view.scrollPosition
        restoreMode: Binding.RestoreNone
    }
    Binding on size {
        when: bar.visible
        value: bar.view.scrollSize
        restoreMode: Binding.RestoreNone
    }
    Behavior on opacity { NumberAnimation { duration: 150; easing.type: Easing.OutCubic } }
    Timer { id: hiding; interval: 1000; onTriggered: bar.shown = false }
    HoverHandler { cursorShape: Qt.ArrowCursor }
}
