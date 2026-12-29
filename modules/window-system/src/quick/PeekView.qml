// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
import QtQuick.Templates as T
import GlassUi
import WindowSystem.Internal

// One sheet of glass from the entry of a panel to where that lies open, with
// its name, by which it is dragged, and its page. All edges can be pulled.
Item {
    id: root
    required property PeekItem panel
    readonly property real unit: GlassTheme.unit
    readonly property alias pagePlace: pagePlace
    readonly property bool lands: panel.way === PeekItem.Landing
    property Item resizingEdge: null
    anchors.fill: parent

    function apply() {
        for (const [slide, target] of [[slideX, panel.place.x], [slideY, panel.place.y],
                                       [slideWidth, panel.place.width], [slideHeight, panel.place.height]]) {
            if (panel.leaps) slide.jump(target)
            else slide.target = target
        }
    }
    function checkFolded() { if (panel.way === PeekItem.Folding && !sheet.moving) panel.gone() }
    Connections {
        target: root.panel
        function onWayChanged() { Qt.callLater(root.checkFolded) } // It may not have to move at all.
        function onPlaced() { root.apply() }
        function onResizeCanceled() { root.resizingEdge = null }
    }
    component Slide: SpringValue { response: 0.4; damping: 0.9; tolerance: 0.05; enabled: !GlassTheme.reduceMotion }
    Slide { id: slideX }
    Slide { id: slideY }
    Slide { id: slideWidth }
    Slide { id: slideHeight }

    // Pinned, the page is in its new place at once, and the glass follows it.
    Slide {
        id: landed
        damping: 1
        tolerance: 0.004
        target: root.lands ? 1 : 0
        onValueChanged: if (root.lands && value === 1) root.panel.gone()
    }
    function mix(from: real, to: real): real { return from + (to - from) * landed.value }

    WindowContents {
        id: behind
        readonly property real reach: 60 * root.unit
        readonly property rect all: {
            const place = sheet.place, from = root.panel.entry
            const x = Math.min(place.x, from.x), y = Math.min(place.y, from.y)
            return Qt.rect(x, y, Math.max(place.x + place.width, from.x + from.width) - x,
                           Math.max(place.y + place.height, from.y + from.height) - y)
        }
        readonly property Item over: root.panel.parent
        user: root
        inPopup: false
        x: (over?.x ?? 0) + all.x - reach
        y: (over?.y ?? 0) + all.y - reach
        width: all.width + 2 * reach
        height: all.height + 2 * reach
    }
    DropContent {
        id: sheet
        open: root.panel.way === PeekItem.Open || root.lands
        from: root.panel.entry
        place: Qt.rect(root.mix(slideX.value, root.panel.entry.x), root.mix(slideY.value, root.panel.entry.y),
                       Math.max(1, root.mix(slideWidth.value, root.panel.entry.width)),
                       Math.max(1, root.mix(slideHeight.value, root.panel.entry.height)))
        backdrop: behind
        // Its entry has stayed as it was: it fades on the way there, or a drop
        // would be left to vanish at once.
        opacity: root.lands ? 1 - landed.value : open ? 1
            : Math.max(0, Math.min(1, 2 * (rect.height - from.height) / Math.max(1, place.height - from.height)))
        onMovingChanged: root.checkFolded()

        Item {
            id: head
            objectName: "PeekHead"
            width: parent.width
            height: 40 * root.unit
            T.ContextMenu.onRequested: at => root.panel.menuWanted(mapToItem(null, at))
            TapHandler {
                gesturePolicy: TapHandler.DragThreshold
                onDoubleTapped: root.panel.pinWanted()
            }
            DragHandler {
                target: null
                // Later: this item goes with the panel that is torn out.
                onActiveChanged: if (active) Qt.callLater(root.panel.dragged, centroid.scenePosition)
            }
            Symbol {
                id: symbol
                x: 14 * root.unit
                y: (parent.height - height) / 2
                size: 16 * root.unit
                name: root.panel.symbol
                shaded: true
                visible: name !== ""
            }
            Text {
                x: symbol.visible ? 37 * root.unit : 14 * root.unit
                width: buttons.x - x - 6 * root.unit
                height: parent.height
                verticalAlignment: Text.AlignVCenter
                text: root.panel.title
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: GlassTheme.label
                font: {
                    const font = GlassTheme.fontOf(GlassTheme.Regular)
                    font.weight = Font.DemiBold
                    return font
                }
            }
            Row {
                id: buttons
                x: parent.width - width - 6 * root.unit
                y: 6 * root.unit
                component HeadButton: ToolButton {
                    implicitWidth: 28 * root.unit
                    implicitHeight: 28 * root.unit
                    horizontalPadding: 0
                    focusPolicy: Qt.NoFocus
                }
                HeadButton {
                    objectName: "PeekPinButton"
                    icon.name: "pin"
                    tip: qsTranslate("WindowSystem", "Pin and reserve layout space")
                    onClicked: root.panel.pinWanted()
                }
                HeadButton {
                    objectName: "PeekCloseButton"
                    icon.name: "close"
                    tip: qsTranslate("WindowSystem", "Close tab")
                    onClicked: root.panel.closeWanted()
                }
            }
        }
        // Concentric with the glass around it.
        Item {
            id: pageArea
            readonly property real inset: 6 * root.unit
            x: inset
            y: head.height
            width: Math.max(0, parent.width - 2 * inset)
            height: Math.max(0, parent.height - y - inset)
            Item {
                id: pagePlace
                anchors.fill: parent
            }
            LiveLayer {
                id: picture
                anchors.fill: parent
                sourceItem: pagePlace
                hideSource: true
                visible: false
            }
            Item {
                id: corners
                anchors.fill: parent
                layer.enabled: true
                visible: false
                RoundRect { anchors.fill: parent; radius: sheet.cornerRadius - pageArea.inset }
            }
            MultiEffect {
                anchors.fill: parent
                source: picture
                maskEnabled: true
                maskSource: corners
                maskThresholdMin: 0.5
                maskSpreadAtMin: 1
            }
        }

        component Edge: MouseArea {
            property int across: 0
            property int along: 0
            readonly property real band: 5 * root.unit
            property point from
            property rect before
            enabled: root.panel.way === PeekItem.Open && !sheet.moving
            x: across > 0 ? parent.width - band : across < 0 ? 0 : band
            y: along > 0 ? parent.height - band : along < 0 ? 0 : band
            width: across ? band : parent.width - 2 * band
            height: along ? band : parent.height - 2 * band
            cursorShape: across && along ? across * along > 0 ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
                : across ? Qt.SizeHorCursor : Qt.SizeVerCursor
            preventStealing: true
            onPressed: event => {
                root.resizingEdge = this
                from = mapToItem(null, event.x, event.y)
                before = root.panel.place
            }
            onPositionChanged: event => {
                if (root.resizingEdge !== this) return
                const at = mapToItem(null, event.x, event.y)
                const width = Math.max(root.panel.least.width, before.width + across * (at.x - from.x))
                const height = Math.max(root.panel.least.height, before.height + along * (at.y - from.y))
                root.panel.resized(Qt.rect(across < 0 ? before.x + before.width - width : before.x,
                                           along < 0 ? before.y + before.height - height : before.y, width, height))
            }
            onReleased: {
                if (root.resizingEdge !== this) return
                root.resizingEdge = null
                root.panel.resizeFinished(true)
            }
            onCanceled: {
                if (root.resizingEdge !== this) return
                root.resizingEdge = null
                root.panel.resizeFinished(false)
            }
            onDoubleClicked: {
                root.resizingEdge = null
                root.panel.usualSizeWanted()
            }
        }
        Edge { across: 1; objectName: "PeekRightEdge" }
        Edge { across: -1; objectName: "PeekLeftEdge" }
        Edge { along: 1; objectName: "PeekBottomEdge" }
        Edge { along: -1; objectName: "PeekTopEdge" }
        Edge { across: 1; along: 1; objectName: "PeekBottomRightCorner" }
        Edge { across: -1; along: 1; objectName: "PeekBottomLeftCorner" }
        Edge { across: 1; along: -1; objectName: "PeekTopRightCorner" }
        Edge { across: -1; along: -1; objectName: "PeekTopLeftCorner" }
    }
}
