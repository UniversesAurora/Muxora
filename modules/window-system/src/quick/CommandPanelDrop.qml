// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
import GlassUi

// A command panel in the window: the capsule that it was asked for from, such
// as the title, turns into the bar to type in, and what matches drops out of
// that. On the way back the bar takes the list along, which fades, and turns
// into the capsule again.
Item {
    id: root
    required property CommandPanel panel
    required property ToolGroup button
    required property real before
    required property real after
    required property bool modal
    // It starts from that `progress` of another one.
    required property real begin
    readonly property alias progress: grown.value
    // Where the bar may lie.
    readonly property rect room: Qt.rect(before, 0, Math.max(0, width - before - after), height)
    readonly property real unit: GlassTheme.unit
    readonly property real wide: Math.min(600 * unit, room.width)
    readonly property real high: 52 * unit
    readonly property real gap: 10 * unit

    property bool leaving: false
    function leave() {
        if (leaving) return
        measure()
        leaving = true
        later.stop()
        if (GlassTheme.reduceMotion) panel.gone()
    }
    property rect from
    function measure() { from = button.mapToItem(root, Qt.rect(0, 0, button.width, button.height)) }
    readonly property bool upwards: from.y > height / 2
    readonly property rect place: Qt.rect(Math.max(room.x, Math.min(room.x + room.width - wide, from.x + (from.width - wide) / 2)),
                                          upwards ? from.y + from.height - high : from.y, wide, high)
    // Whether something is drawn there.
    function covers(at: point): bool {
        return [bar.rect, list.rect].some(rect => at.x >= rect.x && at.y >= rect.y && at.x < rect.x + rect.width && at.y < rect.y + rect.height)
    }

    anchors.fill: parent
    Accessible.role: Accessible.Dialog
    Accessible.name: panel.title
    z: 900
    Component.onCompleted: {
        measure()
        grown.jump(begin)
        grown.target = Qt.binding(() => leaving ? 0 : 1)
    }
    Component.onDestruction: if (button) button.opacity = 1
    onWidthChanged: Qt.callLater(measure)
    onHeightChanged: Qt.callLater(measure)

    MouseArea {
        anchors.fill: parent
        enabled: root.modal && !root.leaving
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
        onWheel: wheel => wheel.accepted = true
    }

    SpringValue {
        id: grown
        response: root.leaving ? 0.32 : 0.35
        damping: root.leaving ? 1 : 0.76
        tolerance: 0.001
        enabled: !GlassTheme.reduceMotion
        onValueChanged: {
            if (value > 0) root.begun = true
            if (root.leaving && value === 0) root.panel.gone()
        }
    }
    // The picture of what the capsule shows is only there after a first frame.
    property bool begun: false
    // The capsule itself takes over where the bar has its shape.
    readonly property real solid: Math.max(0, Math.min(1, grown.value / 0.1))
    Binding {
        target: root.button
        property: "opacity"
        value: root.leaving ? 1 - root.solid : root.begun ? 0 : 1
    }

    WindowContents {
        id: behind
        readonly property real reach: 120 * root.unit
        readonly property real tallest: root.high + root.gap + list.most
        user: root
        inPopup: false
        x: Math.min(root.place.x, root.from.x) - reach
        width: Math.max(root.place.x + root.wide, root.from.x + root.from.width) + reach - x
        y: (root.upwards ? root.place.y + root.high - tallest : root.place.y) - reach
        height: tallest + 2 * reach
    }

    Timer {
        id: later
        interval: 70
        running: true
        onTriggered: list.open = true
    }
    DropContent {
        id: list
        readonly property real most: Math.max(0, (root.upwards ? root.place.y : root.height - root.place.y - root.high) - root.gap - 20 * root.unit)
        readonly property real back: root.leaving ? Math.max(0, Math.min(1, grown.value)) : 1
        readonly property real tall: length.value * (0.3 + 0.7 * back)
        opacity: root.leaving ? Math.max(0, (back - 0.3) / 0.7) : 1
        backdrop: behind
        cornerRadius: 26 * root.unit
        beside: bar.rect
        besideShown: root.begun && !root.leaving
        from: {
            const size = 44 * root.unit
            return Qt.rect(root.place.x + (root.wide - size) / 2, root.place.y + (root.high - size) / 2, size, size)
        }
        place: {
            const by = root.leaving ? bar.rect : root.place
            return Qt.rect(by.x, root.upwards ? by.y - root.gap - tall : by.y + by.height + root.gap, by.width, tall)
        }
        SpringValue {
            id: length
            response: 0.2
            damping: 0.95
            enabled: !GlassTheme.reduceMotion
            target: Math.min(list.most, matches.natural)
        }
        PanelRows {
            id: matches
            width: root.wide
            height: parent.height / scale
            transformOrigin: Item.TopLeft
            scale: parent.width / width
            panel: root.panel
            cornerRadius: list.cornerRadius
        }
    }

    Glass {
        visible: root.leaving
        x: bar.x
        y: bar.y
        width: bar.width
        height: bar.height
        radius: Math.min(width, height) / 2
        opacity: root.solid
        backdrop: behind
        material: GlassMaterial.Menu
        dark: GlassTheme.dark
        opaqueness: GlassTheme.opaqueness
        unit: root.unit
    }
    Item {
        id: bar
        readonly property real t: grown.value
        function mix(from: real, to: real): real { return from + (to - from) * t }
        readonly property rect rect: Qt.rect(mix(root.from.x, root.place.x), mix(root.from.y, root.place.y),
                                             mix(root.from.width, root.place.width), mix(root.from.height, root.place.height))
        x: rect.x
        y: rect.y
        width: rect.width
        height: rect.height
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
        }

        LiveLayer {
            id: was
            sourceItem: Window.window && bar.t < 0.99 ? root.button.face : null
            anchors.centerIn: parent
            width: root.from.width
            height: root.from.height
            visible: false
        }
        MultiEffect {
            visible: was.sourceItem !== null
            source: was
            anchors.fill: was
            blurEnabled: true
            blurMax: 16
            blur: Math.max(0, Math.min(1, 2 * bar.t))
            opacity: Math.max(0, 1 - 2.2 * bar.t) * (root.leaving ? root.solid : 1)
        }
        PanelField {
            // The keys are for it, not for the shortcuts of the window.
            property bool windowSystemKeyCapture: true
            panel: root.panel
            width: root.wide
            height: root.high
            anchors.verticalCenter: parent.verticalCenter
            transformOrigin: Item.Left
            opacity: Math.max(0, Math.min(1, root.leaving ? 3 * bar.t - 2 : 2 * bar.t - 0.7))
            scale: 0.85 + 0.15 * Math.min(1.02, bar.t)
        }
    }
}
