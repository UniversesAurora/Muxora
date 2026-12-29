// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// What a tab and the head of a folder have in common in a TabBar: they can be
// dragged, and lie on the ground of the folder.
TabItem {
    id: shell
    required property TabBar bar
    readonly property bool column: bar.arrangement === TabFlow.Column
    readonly property bool naming: bar.naming === tabId
    property bool draggable: true
    default property alias content: content.data

    // In a column the tabs of a folder stand back below its head, in a line a
    // capsule lies around them and the head, within the one of the bar.
    readonly property real indent: indentation.value
    SpringValue {
        id: indentation
        target: shell.column && shell.inFolder && !shell.head && shell.width > 60 * GlassTheme.unit ? 18 * GlassTheme.unit : 0
        enabled: !GlassTheme.reduceMotion
        response: 0.344
        tolerance: 0.002
    }
    Item {
        // Of each its part, across the gaps between them.
        id: ground
        readonly property real round: 12 * GlassTheme.unit
        readonly property real before: shell.folderBegins ? 0 : 0.5 * GlassTheme.unit
        readonly property real after: shell.folderEnds ? 0 : 0.5 * GlassTheme.unit
        visible: shell.inFolder && !shell.column
        x: -before
        width: shell.width + before + after
        height: shell.height
        clip: !(shell.folderBegins && shell.folderEnds)
        RoundRect {
            // The rounding of the ends that it does not have lies outside.
            x: shell.folderBegins ? 0 : -ground.round
            width: ground.width - x + (shell.folderEnds ? 0 : ground.round)
            height: ground.height
            radius: Math.min(width, height) / 2
            color: GlassTheme.ink(GlassTheme.dark ? 0.08 : 0.06)
        }
    }
    Item {
        id: content
        anchors.fill: parent
    }

    HoverHandler { id: hover; enabled: !shell.buried }
    hovered: hover.hovered
    // Not a TapHandler: what lies below would open its menu as well.
    ContextMenu.onRequested: (globalPos, anchorRect, byKeyboard) =>
        shell.bar.menuWanted(shell.buried ? 0 : shell.tabId, byKeyboard ? anchorRect : Qt.rect(globalPos.x, globalPos.y, 0, 0))
    DragHandler {
        target: null
        dragThreshold: 4
        enabled: shell.held || (shell.draggable && !shell.buried && !shell.naming)
        function place(): point { return shell.bar.flow.mapFromItem(null, centroid.scenePosition) }
        onActiveChanged: if (active) shell.bar.flow.take(shell, place())
        // Qt emits activeChanged(false) before canceled, so distinguish drop
        // from grab cancellation by the grab transition.
        onGrabChanged: (transition, point) => {
            if (transition === PointerDevice.UngrabExclusive) shell.bar.flow.drop()
            else if (transition === PointerDevice.CancelGrabExclusive) shell.bar.flow.cancel()
        }
        onCentroidChanged: if (active) shell.bar.flow.carry(place())
    }
}
