// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi
import WindowSystem.Internal

// A strip on its way between its places, dragged and pulled, and its menu.
StripItem {
    id: root
    readonly property ToolGroup capsule: content.item as ToolGroup
    readonly property real unit: GlassTheme.unit
    least: content.item?.least ?? (kind === StripItem.Tabs ? 260 * unit : 0)
    natural: content.item?.natural ?? (kind === StripItem.Tabs ? 260 * unit : 0)
    most: content.item?.most ?? 0
    steps: content.item?.steps ?? []
    keep: content.item?.keep ?? 1
    stretch: kind === StripItem.Tabs ? StripItem.StretchAll : kind === StripItem.Title || kind === StripItem.Hosted ? StripItem.StretchFirst : StripItem.StretchNone
    implicitHeight: kind === StripItem.Tabs ? tabs.childrenRect.height
        : kind === StripItem.Hosted ? Math.max(28 * unit, content.item?.implicitHeight ?? 0) : 28 * unit
    tabPlace: tabs

    x: held ? heldAt.x : slideX.value
    y: held ? heldAt.y : slideY.value
    width: slideWidth.value
    height: slideHeight.value
    z: held ? 2 : 1
    enabled: shown
    opacity: Math.max(0, Math.min(1, presence.value))
    visible: opacity > 0.01
    scale: (0.9 + 0.1 * presence.value) * (1 + 0.04 * lifted.value)

    component Slide: SpringValue { response: 0.38; damping: 0.86; tolerance: 0.05; enabled: !GlassTheme.reduceMotion }
    Slide { id: slideX }
    Slide { id: slideY }
    Slide { id: slideWidth }
    Slide { id: slideHeight }
    Slide { id: presence; tolerance: 0.002 }
    Slide { id: lifted; tolerance: 0.002; damping: 0.7; target: root.held ? 1 : 0 }
    property bool seen: false // since it was shown again
    function settle() {
        if (leaps) presence.jump(shown ? 1 : 0)
        else presence.target = shown ? 1 : 0
        if (shown) {
            for (const [slide, target] of [[slideX, place.x], [slideY, place.y], [slideWidth, place.width], [slideHeight, place.height]]) {
                if (leaps || !seen) slide.jump(target)
                else slide.target = target
            }
        }
        seen = shown
    }
    onPlaceChanged: settle()
    onHeldChanged: {
        if (held) return
        slideX.jump(heldAt.x)
        slideY.jump(heldAt.y)
        settle()
    }

    // Where a blank is, while that matters.
    RoundRect {
        anchors.fill: parent
        radius: Math.min(width, height) / 2
        visible: opacity > 0
        opacity: root.kind === StripItem.Blank && !root.locked && (root.arranging || hover.hovered) ? 1 : 0
        Behavior on opacity { enabled: !GlassTheme.reduceMotion; NumberAnimation { duration: 180 } }
        color: GlassTheme.ink(0.05)
        borderWidth: 1
        borderColor: GlassTheme.ink(0.08)
    }
    HoverHandler { id: hover }

    GlassBackdrop {
        id: plain
        anchors.fill: parent
        Rectangle { anchors.fill: parent; color: root.ground }
    }
    // Dragged, it lies over the others.
    Loader {
        id: beneath
        active: (root.capsule !== null || root.kind === StripItem.Hosted) && (root.held || lifted.value > 0.01)
        sourceComponent: WindowContents {
            readonly property real reach: 60 * root.unit
            user: root
            inPopup: false
            x: root.x - reach
            y: root.y - reach
            width: root.width + 2 * reach
            height: root.height + 2 * reach
        }
    }
    Item { id: tabs; anchors.fill: parent }
    Loader {
        id: content
        anchors.fill: parent
        sourceComponent: root.kind === StripItem.Menu ? menuContent : root.kind === StripItem.Title ? titleContent
            : root.kind === StripItem.Tools ? toolContent : root.kind === StripItem.Panels ? panelContent
            : root.kind === StripItem.Status ? statusContent : root.kind === StripItem.Hosted ? hostedContent : null
    }
    readonly property BackdropItem backdrop: beneath.item as BackdropItem ?? plain
    Component { id: menuContent; StripMenu { strip: root; backdrop: root.backdrop; onOpensHeld: root.leads = true } }
    Component { id: titleContent; StripTitle { strip: root; backdrop: root.backdrop } }
    Component { id: toolContent; StripTools { strip: root; backdrop: root.backdrop; onMenuWanted: at => root.openMenu(at); onOpensHeld: root.leads = true } }
    Component { id: panelContent; StripPanels { strip: root; backdrop: root.backdrop } }
    Component { id: statusContent; StripStatus { strip: root; backdrop: root.backdrop } }
    Component { id: hostedContent; StripHosted { strip: root; backdrop: root.backdrop } }

    // The press opened a menu and goes on into that.
    property bool leads: false
    Connections {
        target: root.capsule?.hold ?? null
        function onHeldChanged() { root.leads = false }
    }
    DragHandler {
        target: null
        dragThreshold: 6
        enabled: root.kind !== StripItem.Tabs && root.kind !== StripItem.Panels && !root.filling && !root.leads
        grabPermissions: PointerHandler.CanTakeOverFromItems | PointerHandler.CanTakeOverFromHandlersOfDifferentType
        onActiveChanged: if (active) root.lift(centroid.scenePressPosition, centroid.scenePosition)
        // Qt emits activeChanged(false) before canceled, so distinguish drop
        // from grab cancellation by the grab transition.
        onGrabChanged: (transition, point) => {
            if (transition === PointerDevice.UngrabExclusive) root.drop()
            else if (transition === PointerDevice.CancelGrabExclusive) root.putBack()
        }
        onCentroidChanged: if (active) root.carry(centroid.scenePosition)
    }

    // Beside the pointer, for a menu that does not come out of its own glass.
    Item { id: spot; width: 28 * root.unit; height: root.height }
    function openMenu(at: real) {
        spot.x = Math.max(0, Math.min(width - spot.width, at - spot.width / 2))
        showMenu(capsule ?? spot, capsule?.face ?? null)
    }
    T.ContextMenu.onRequested: at => { if (kind !== StripItem.Tabs) openMenu(at.x) }

    // Pulled, it gets narrower or wider.
    component End: MouseArea {
        id: end
        property int side: 1
        property real from
        property real before
        visible: root.kind !== StripItem.Menu && root.kind !== StripItem.Tabs && root.place.width > 0 && !root.locked && !root.held
        x: side > 0 ? root.width - 4 * root.unit : -3 * root.unit
        width: 7 * root.unit
        height: root.height
        cursorShape: Qt.SizeHorCursor
        hoverEnabled: true
        preventStealing: true
        onPressed: event => {
            from = mapToItem(null, event.x, 0).x
            before = root.place.width
        }
        onPositionChanged: event => {
            const by = (mapToItem(null, event.x, 0).x - from) * side
            if (pressed && by !== 0) root.pull(before + by)
        }
        onReleased: root.letGo()
        onCanceled: root.cancelPull()
        onDoubleClicked: root.resetWidth()
        RoundRect {
            x: 2 * root.unit
            y: (parent.height - height) / 2
            width: 3 * root.unit
            height: 14 * root.unit
            radius: width / 2
            color: GlassTheme.ink(0.35)
            visible: opacity > 0
            opacity: end.containsMouse || end.pressed ? 1 : 0
            Behavior on opacity { enabled: !GlassTheme.reduceMotion; NumberAnimation { duration: GlassTheme.hoverFade } }
        }
    }
    End { objectName: "StripRightEnd" }
    End { objectName: "StripLeftEnd"; side: -1 }
}
