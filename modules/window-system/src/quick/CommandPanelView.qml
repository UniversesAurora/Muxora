// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The command palette and all other lists to choose from, after Spotlight:
// a bar to type in and below it, a piece of glass of its own, what matches.
// The window has `room` around both for their shadow.
Item {
    id: root
    required property CommandPanel panel
    readonly property real unit: GlassTheme.unit
    readonly property real room: Math.round(48 * unit)
    readonly property real barHeight: 52 * unit
    readonly property real gap: 10 * unit
    readonly property real tallestList: 410 * unit
    implicitWidth: Math.round(600 * unit) + 2 * room
    implicitHeight: barHeight + gap + tallestList + 2 * room
    // Whether something is drawn there.
    function covers(at: point): bool {
        return bar.contains(bar.mapFromItem(root, at)) || results.contains(results.mapFromItem(root, at))
    }

    // It comes a little too large and settles.
    SpringValue {
        id: arrival
        response: 0.28
        damping: 0.68
        tolerance: 0.001
        enabled: !GlassTheme.reduceMotion
        Component.onCompleted: {
            jump(0)
            target = Qt.binding(() => behind.ready ? 1 : 0)
        }
    }
    opacity: Math.max(0, Math.min(1, arrival.value))
    transform: Scale {
        origin.x: root.width / 2
        origin.y: root.room + root.barHeight / 2
        xScale: GlassTheme.reduceMotion ? 1 : 1.12 - 0.12 * arrival.value
        yScale: xScale
    }

    WindowBackdrop {
        id: behind
        anchors.fill: parent
    }

    GlassPanel {
        id: bar
        backdrop: behind.available ? behind : null
        x: root.room
        y: root.room
        width: root.width - 2 * root.room
        height: root.barHeight
        cornerRadius: height / 2

        PanelField {
            anchors.fill: parent
            panel: root.panel
        }
    }

    GlassPanel {
        id: results
        backdrop: bar.backdrop
        x: bar.x
        y: bar.y + bar.height + root.gap
        width: bar.width
        height: length.value
        cornerRadius: 26 * root.unit

        SpringValue {
            id: length
            response: 0.2
            damping: 0.95
            enabled: behind.ready && !GlassTheme.reduceMotion
            target: Math.min(root.height - results.y - root.room, matches.natural)
        }
        PanelRows {
            id: matches
            anchors.fill: parent
            panel: root.panel
            cornerRadius: results.cornerRadius
        }
    }
}
