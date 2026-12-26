import QtQuick
import QtQuick.Templates as T
import GlassUi

// Lies over the right edge of a terminal's view, and stays while that shows
// something else than its end.
ScrollBar {
    id: bar
    required property QtObject view
    readonly property bool scrollable: view?.scrollable ?? false

    objectName: "TerminalScrollBar"
    anchors.top: parent ? parent.top : undefined
    anchors.bottom: parent ? parent.bottom : undefined
    anchors.right: parent ? parent.right : undefined
    orientation: Qt.Vertical
    visible: scrollable
    kept: scrollable && !view.atEnd
    showsMoves: false // New output moves it all the time.
    knobColor: "#7f7f7f" // On dark and light terminals, whatever the interface looks like.
    onPositionChanged: if (pressed) view.scrollTo(position)

    // Not while it is out of sight, for the same reason.
    Binding on position {
        when: bar.contentItem.visible && !bar.pressed
        value: bar.view?.scrollPosition ?? 0
        restoreMode: Binding.RestoreNone
    }
    Binding on size {
        when: bar.contentItem.visible
        value: bar.view?.scrollSize ?? 1
        restoreMode: Binding.RestoreNone
    }
}
