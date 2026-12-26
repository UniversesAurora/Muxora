// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The tabs at a side of the window, on a sheet of glass as in Safari of macOS
// 27. Folded up it has only the symbols, and comes out over what is beside it
// while the pointer is in it. What else is in it lies in the room below the
// tabs, `foot` high.
//
// Apple has nothing that unfolds by itself. It has to keep up with the
// pointer: on its way at once and slower at the end, not by the spring of the
// tabs, whose slow start and long end feel late here.
Glass {
    id: root
    readonly property alias bar: bar
    property bool folded: false
    property real fullWidth: 240 * GlassTheme.unit
    property real leastWidth: 210 * GlassTheme.unit
    property real greatestWidth: 400 * GlassTheme.unit
    property real foot: 48 * GlassTheme.unit
    property bool onRight: false
    // Something that belongs to it, such as a menu, is open.
    property bool busy: false
    // What is beside it leaves this much free; it does not follow the pointer.
    property real takenWidth: folded ? foldedWidth : fullWidth
    readonly property real foldedWidth: 52 * GlassTheme.unit
    readonly property bool narrow: folded && !comesOut
    signal widthChosen(width: real)

    property bool comesOut: false
    readonly property bool wanted: within.hovered || edge.pressed || bar.dragging || busy
    onWantedChanged: {
        delay.stop()
        if (!wanted) comesOut = false
        else if (folded) delay.start()
    }
    // Under the pointer it stays until that leaves.
    onFoldedChanged: comesOut = folded && wanted

    component Unfold: NumberAnimation { duration: 200; easing.type: Easing.OutCubic }
    Behavior on takenWidth { enabled: !edge.pressed && !GlassTheme.reduceMotion; Unfold {} }
    width: narrow ? foldedWidth : fullWidth
    Behavior on width { enabled: !edge.pressed && !GlassTheme.reduceMotion; Unfold {} }

    material: GlassMaterial.Sidebar
    radius: 26 * GlassTheme.unit
    dark: GlassTheme.dark
    opaqueness: GlassTheme.opaqueness

    // Also beside it, where its edge is taken to change the width.
    HoverHandler { id: within; margin: edge.width }
    // Not for a pointer that only passes.
    Timer { id: delay; interval: 120; onTriggered: root.comesOut = true }

    TabBar {
        id: bar
        width: root.width
        restWidth: root.narrow ? root.foldedWidth : root.fullWidth
        height: root.height - root.foot
        arrangement: TabFlow.Column
        stacked: root.folded
        slim: root.narrow
    }
    MouseArea {
        id: edge
        property real from: 0
        property real before: 0
        function along(event: MouseEvent): real { return mapToItem(null, event.x, 0).x * (root.onRight ? -1 : 1) }
        visible: !root.narrow
        x: (root.onRight ? 0 : root.width) - width / 2
        width: 8 * GlassTheme.unit
        height: root.height
        cursorShape: Qt.SizeHorCursor
        onPressed: event => { from = along(event); before = root.fullWidth }
        onPositionChanged: event => root.widthChosen(Math.max(root.leastWidth, Math.min(root.greatestWidth, before + along(event) - from)))
    }
}
