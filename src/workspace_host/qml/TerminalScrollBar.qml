import QtQuick
import QtQuick.Templates as T
import GlassUi

// Lies over the right edge of a terminal's view. Shown while the pointer is in
// the terminal, and while that shows something else than its end.
T.ScrollBar {
    id: bar
    required property QtObject view
    readonly property real unit: GlassTheme.unit
    readonly property bool wanted: (view?.scrollable ?? false) && (pressed || hovered || view.pointerInside || !view.atEnd)
    property bool shown: wanted

    objectName: "TerminalScrollBar"
    anchors.top: parent ? parent.top : undefined
    anchors.bottom: parent ? parent.bottom : undefined
    anchors.right: parent ? parent.right : undefined
    orientation: Qt.Vertical
    implicitWidth: 12 * unit
    padding: 3 * unit
    minimumSize: Math.min(1, 26 * unit / Math.max(1, availableHeight)) // Long histories need something to grab.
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
    contentItem: RoundRect {
        implicitWidth: 6 * bar.unit
        radius: 3 * bar.unit
        // On dark and light terminals, whatever the interface looks like.
        color: "#7f7f7f"
        opacity: bar.pressed ? 0.9 : bar.hovered ? 0.75 : 0.55
    }

    // Not while it is out of sight, as output changes both all the time.
    Binding on position {
        when: bar.visible && !bar.pressed
        value: bar.view?.scrollPosition ?? 0
        restoreMode: Binding.RestoreNone
    }
    Binding on size {
        when: bar.visible
        value: bar.view?.scrollSize ?? 1
        restoreMode: Binding.RestoreNone
    }
    Behavior on opacity { NumberAnimation { duration: 150; easing.type: Easing.OutCubic } }
    Timer { id: hiding; interval: 1000; onTriggered: bar.shown = false }
    HoverHandler { cursorShape: Qt.ArrowCursor }
}
