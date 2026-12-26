// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// The tabs at a side of the window, on a sheet of glass as in Safari of macOS
// 27. Folded up it has only the symbols, and comes out over what is beside it
// while the pointer is in it. What else is in it lies in the room below the
// tabs, `foot` high, and above them, `head` high.
//
// Apple has nothing that unfolds by itself. This is as Chrome does it: most of
// the way within a few pictures, and then long to the end. It waits for a
// pointer that has slowed down, not for a fixed time.
Glass {
    id: root
    readonly property alias bar: bar
    property bool folded: false
    property real fullWidth: 240 * GlassTheme.unit
    property real leastWidth: 210 * GlassTheme.unit
    property real greatestWidth: 400 * GlassTheme.unit
    property real head: 0
    property real foot: 48 * GlassTheme.unit
    property bool onRight: false
    // Something that belongs to it, such as a menu, is open.
    property bool busy: false
    // What is beside it leaves this much free; it does not follow the pointer.
    property real takenWidth: folded ? foldedWidth : fullWidth
    readonly property real foldedWidth: 52 * GlassTheme.unit
    readonly property bool narrow: folded && !comesOut
    // Right now, from 0 to 1, for what is only there beside the symbols.
    readonly property real unfolded: Math.max(0, Math.min(1, (width - foldedWidth) / (fullWidth - foldedWidth)))
    // By its edge: also folded, when that is moved far in, and out again.
    signal widthChosen(width: real, folded: bool)
    signal usualWidthChosen()

    property bool comesOut: false
    readonly property bool wanted: within.hovered || edge.pressed || bar.dragging || bar.naming !== 0 || busy
    onWantedChanged: {
        if (!wanted) comesOut = false
        else if (folded && !within.hovered) comesOut = true
    }
    // Under the pointer it stays until that leaves.
    onFoldedChanged: comesOut = folded && wanted && !edge.pressed

    // Longer where the page moves as well, and shorter on the way in.
    component Unfold: NumberAnimation {
        duration: (root.folded ? 250 : 400) - (root.narrow ? 50 : 0)
        easing.type: Easing.BezierSpline
        easing.bezierCurve: [0.05, 0, 0.133333, 0.06, 0.166666, 0.4, 0.208333, 0.82, 0.25, 1, 1, 1]
    }
    Behavior on takenWidth { enabled: !edge.leads && !GlassTheme.reduceMotion; Unfold {} }
    width: narrow ? foldedWidth : fullWidth
    Behavior on width { enabled: !edge.leads && !GlassTheme.reduceMotion; Unfold {} }

    material: GlassMaterial.Sidebar
    radius: 26 * GlassTheme.unit
    dark: GlassTheme.dark
    opaqueness: GlassTheme.opaqueness

    // Also beside it, where its edge is taken to change the width. What it lies
    // over gets neither the pointer nor to say how that looks.
    HoverHandler { id: within; margin: edge.width; blocking: true; cursorShape: Qt.ArrowCursor }
    // Takes the buttons and the wheel. Where a MouseArea has the right button,
    // Qt asks nothing for a menu, neither the tabs.
    T.Pane {
        anchors.fill: parent
        wheelEnabled: true
        T.ContextMenu.onRequested: at => bar.menuWanted(0, mapToItem(bar, at))
    }
    // Not for a pointer that only passes: it has to be slow across the bar, and
    // right at the edge to stay longer.
    Timer {
        property real from
        property double since
        running: root.folded && !root.comesOut && within.hovered && !edge.pressed
        interval: 10
        repeat: true
        onRunningChanged: { from = within.point.position.x; since = Date.now() }
        onTriggered: {
            const at = within.point.position.x
            const time = Date.now() - since
            const inside = root.onRight ? at : root.width - at
            if (time > (inside > 8 * GlassTheme.unit ? 50 : 200) && Math.abs(at - from) < 0.25 * time * GlassTheme.unit) root.comesOut = true
        }
    }

    TabBar {
        id: bar
        y: root.head
        width: root.width
        restWidth: root.narrow ? root.foldedWidth : root.fullWidth
        height: root.height - root.head - root.foot
        arrangement: TabFlow.Column
        stacked: root.folded
        onRight: root.onRight
        slim: root.narrow
    }
    MouseArea {
        id: edge
        property real from: 0
        property real before: 0
        property bool wasFolded: false
        // The width is where the pointer is, except while it folds or unfolds.
        readonly property bool leads: pressed && !folding.running
        function along(event: MouseEvent): real { return mapToItem(null, event.x, 0).x * (root.onRight ? -1 : 1) }
        visible: !root.narrow || pressed
        x: (root.onRight ? 0 : root.width) - width / 2
        width: 8 * GlassTheme.unit
        height: root.height
        cursorShape: Qt.SizeHorCursor
        onPressed: event => { from = along(event); before = root.fullWidth; wasFolded = root.folded }
        onPositionChanged: event => {
            const width = before + along(event) - from
            const folds = !wasFolded && width < (root.leastWidth + root.foldedWidth) / 2
            if (!wasFolded && folds !== root.folded) folding.restart()
            // Folded it keeps the width from before, to have it again.
            root.widthChosen(folds ? before : Math.max(root.leastWidth, Math.min(root.greatestWidth, width)), folds || wasFolded)
        }
        onDoubleClicked: root.usualWidthChosen()
        Timer { id: folding; interval: 200 }
    }
}
