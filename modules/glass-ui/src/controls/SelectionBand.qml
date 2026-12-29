// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// Draws the rubber-band box over a Flickable and scrolls the view while the
// pointer is held near or beyond its edges.
Item {
    id: band
    required property Flickable view
    property bool vertical: true
    property bool horizontal: !vertical
    property bool active: false
    property point origin // in content coordinates
    property point current // in content coordinates
    property point pointer // in view coordinates
    signal updated()
    // Only when it is not the same as before: what follows may take long.
    signal touches(ranges: list<int>, modifiers: int, start: bool, current: int)
    signal canceled()
    property string told

    readonly property real unit: GlassTheme.unit
    readonly property real edge: 24 * unit
    readonly property real bandLeft: Math.min(origin.x, current.x)
    readonly property real bandTop: Math.min(origin.y, current.y)
    readonly property real bandRight: Math.max(origin.x, current.x)
    readonly property real bandBottom: Math.max(origin.y, current.y)

    anchors.fill: view
    clip: true
    z: 2
    visible: active

    function clampContent(pos: point): point {
        const minX = view.originX - view.leftMargin
        const maxX = Math.max(minX + view.width, view.originX + view.contentWidth + view.rightMargin)
        const minY = view.originY - view.topMargin
        const maxY = Math.max(minY + view.height, view.originY + view.contentHeight + view.bottomMargin)
        return Qt.point(Math.max(minX, Math.min(maxX, pos.x)), Math.max(minY, Math.min(maxY, pos.y)))
    }
    function start(at: point) {
        pointer = at
        origin = clampContent(Qt.point(at.x + view.contentX, at.y + view.contentY))
        current = origin
        active = true
    }
    function moveTo(at: point) {
        pointer = at
        current = clampContent(Qt.point(at.x + view.contentX, at.y + view.contentY))
    }
    function stop() {
        if (!active) return
        // Resets Qt's index-tracking state before highlightFollowsCurrentItem turns back on.
        if (vertical) view.contentY = view.contentY
        else view.contentX = view.contentX
        active = false
        told = ""
    }
    function cancel() {
        if (!active) return
        canceled()
        stop()
    }
    function tell(ranges: var, modifiers: int, start: bool, current: int) {
        const now = ranges.join() + ":" + current
        if (!start && now === told) return
        told = now
        touches(ranges, modifiers, start, current)
    }

    function scrollStep(pos: real, extent: real): real {
        if (pos < edge) return -Math.min(36 * unit, Math.max(4 * unit, (edge - pos) * 0.45))
        if (pos > extent - edge) return Math.min(36 * unit, Math.max(4 * unit, (pos - (extent - edge)) * 0.45))
        return 0
    }

    Timer {
        interval: 16
        repeat: true
        running: band.active
        onTriggered: {
            let moved = false
            if (band.vertical) {
                const delta = band.scrollStep(band.pointer.y, band.view.height)
                if (delta !== 0) {
                    const minY = band.view.originY - band.view.topMargin
                    const maxY = Math.max(minY, band.view.originY + band.view.contentHeight + band.view.bottomMargin - band.view.height)
                    const next = Math.max(minY, Math.min(maxY, band.view.contentY + delta))
                    if (next !== band.view.contentY) {
                        band.view.contentY = next
                        moved = true
                    }
                }
            }
            if (band.horizontal) {
                const delta = band.scrollStep(band.pointer.x, band.view.width)
                if (delta !== 0) {
                    const minX = band.view.originX - band.view.leftMargin
                    const maxX = Math.max(minX, band.view.originX + band.view.contentWidth + band.view.rightMargin - band.view.width)
                    const next = Math.max(minX, Math.min(maxX, band.view.contentX + delta))
                    if (next !== band.view.contentX) {
                        band.view.contentX = next
                        moved = true
                    }
                }
            }
            if (!moved) return
            band.moveTo(band.pointer)
            band.updated()
        }
    }

    RoundRect {
        objectName: "SelectionBandBox"
        x: band.bandLeft - band.view.contentX
        y: band.bandTop - band.view.contentY
        width: Math.max(1, band.bandRight - band.bandLeft)
        height: Math.max(1, band.bandBottom - band.bandTop)
        radius: 2 * band.unit
        color: Qt.alpha(GlassTheme.accent, GlassTheme.dark ? 0.22 : 0.14)
        borderWidth: 1
        borderColor: Qt.alpha(GlassTheme.accent, 0.7)
    }
}
