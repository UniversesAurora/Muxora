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
    // Available width inside the group before squeezing content; negative for unlimited.
    property real roomWidth: -1
    readonly property real maxDragWidth: roomWidth >= 0 ? Math.min(greatestWidth, Math.max(leastWidth, roomWidth)) : greatestWidth
    // False when the group cannot fit leastWidth beside its content, so
    // dragging the folded edge cannot unfold it.
    property bool canUnfold: true
    property real head: 0
    property real foot: 48 * GlassTheme.unit
    property bool onRight: false
    // Something that belongs to it, such as a menu, is open.
    property bool busy: false
    // What is beside it leaves this much free; it does not follow the pointer.
    property real takenWidth: folded ? foldedWidth : fullWidth
    readonly property real foldedWidth: 52 * GlassTheme.unit
    // Fraction of the span between foldedWidth and leastWidth where dragging
    // crosses between the minimum width and icon-only mode (as in macOS
    // NSSplitView's midpoint collapse rule). Keeps a safety zone inside
    // leastWidth so stopping at the narrowest width does not collapse by mistake.
    readonly property real foldThresholdRatio: 0.5
    readonly property real foldThreshold: foldedWidth + foldThresholdRatio * (leastWidth - foldedWidth)
    readonly property bool narrow: folded && !comesOut
    // Right now, from 0 to 1, for what is only there beside the symbols.
    readonly property real unfolded: Math.max(0, Math.min(1, (width - foldedWidth) / Math.max(1, fullWidth - foldedWidth)))
    readonly property bool dragging: edge.dragging
    // By its edge: also folded, when that is moved far in, and out again.
    signal widthChosen(width: real, folded: bool)
    signal dragEnded(commit: bool)
    signal usualWidthChosen()

    property bool comesOut: false
    readonly property bool wanted: within.hovered || edge.dragging || bar.dragging || bar.naming !== 0 || busy
    onWantedChanged: {
        if (!wanted) comesOut = false
        else if (folded && !within.hovered) comesOut = true
    }
    // Under the pointer it stays until that leaves.
    onFoldedChanged: comesOut = folded && wanted && !edge.dragging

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
        ContextMenu.onRequested: (globalPos, anchorRect, byKeyboard) =>
            bar.menuWanted(0, byKeyboard ? anchorRect : Qt.rect(globalPos.x, globalPos.y, 0, 0))
    }
    // Not for a pointer that only passes: it has to be slow across the bar, and
    // right at the edge to stay longer.
    Timer {
        property real from
        property double since
        running: root.folded && !root.comesOut && within.hovered && !edge.dragging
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
        property real before: 0 // Visual width when the drag began.
        property real remembered: 0 // Expanded width before the drag began.
        // Started while temporarily hovered open from icon-only mode: keeps it
        // folded and only resizes the remembered width.
        property bool wasOverlay: false
        property bool dragging: false
        // The width is where the pointer is, except while it folds or unfolds.
        readonly property bool leads: dragging && !folding.running
        function along(event: MouseEvent): real { return mapToItem(null, event.x, 0).x * (root.onRight ? -1 : 1) }
        function cancel() {
            if (!dragging) return
            folding.stop()
            dragging = false
            root.dragEnded(false)
        }
        visible: root.canUnfold || dragging
        x: (root.onRight ? 0 : root.width) - width / 2
        width: 8 * GlassTheme.unit
        height: root.height
        cursorShape: Qt.SizeHorCursor
        onPressed: event => {
            from = along(event)
            remembered = root.fullWidth
            wasOverlay = root.folded && !root.narrow
            before = root.narrow ? root.foldedWidth : root.fullWidth
            dragging = true
        }
        onPositionChanged: event => {
            if (!dragging) return
            const raw = before + along(event) - from
            if (wasOverlay) {
                root.widthChosen(Math.max(root.leastWidth, Math.min(root.maxDragWidth, raw)), true)
                return
            }
            const folds = !root.canUnfold || raw < root.foldThreshold
            if (folds !== root.folded) {
                folding.interval = folds ? 200 : 400
                folding.restart()
            } else if (!folds && folding.running && raw >= root.leastWidth
                       && Math.abs(root.width - Math.min(root.maxDragWidth, raw)) < 1) {
                folding.stop()
            }
            if (folds && root.folded) return
            // Folded it keeps the width from before, to have it again.
            root.widthChosen(folds ? remembered : Math.max(root.leastWidth, Math.min(root.maxDragWidth, raw)), folds)
        }
        onReleased: {
            if (!dragging) return
            dragging = false
            root.dragEnded(true)
        }
        onCanceled: cancel()
        onDoubleClicked: {
            if (dragging) {
                dragging = false
                root.dragEnded(true)
            }
            if (!root.narrow) root.usualWidthChosen()
        }
        Timer { id: folding; interval: 400 }
    }
    Shortcut {
        sequence: "Escape"
        enabled: edge.dragging
        onActivated: edge.cancel()
    }
}
