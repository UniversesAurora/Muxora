// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi
import WindowSystem.Internal

// The panels put away at the left or right. They take no room: there is only a
// handle in the margin of the window, out of which a capsule with their symbols
// and names comes over the content while the pointer is there. While one of them
// is open, the capsule with the symbols stays.
Item {
    id: root
    required property EdgeBarItem owner
    readonly property real unit: GlassTheme.unit
    readonly property bool onRight: owner.onRight
    readonly property real size: 32 * unit
    readonly property real margin: 8 * unit
    property alias bar: bar
    anchors.fill: parent
    z: 1

    readonly property bool open: owner.current !== 0
    property bool out: false
    property bool lingers: false // until the panel is back in it
    onOpenChanged: if (!open) { lingers = true; late.restart() }
    Timer { id: late; interval: 450; onTriggered: root.lingers = false }
    readonly property bool asked: owner.busy || bar.dragging || bar.activeFocus
    readonly property bool pointed: hover.hovered || zone.hovered
    readonly property bool named: asked || (out && pointed)
    readonly property bool tucked: !named && !open && !lingers
    onPointedChanged: if (!pointed && !asked) out = false
    onAskedChanged: if (asked) out = true; else if (!pointed) out = false

    // It comes to a pointer that rests there, not to one that passes.
    Timer {
        property point from
        readonly property point at: zone.hovered ? zone.point.scenePosition : hover.point.scenePosition
        running: root.pointed && !root.out
        interval: 40
        repeat: true
        onRunningChanged: from = at
        onTriggered: {
            if (Math.abs(at.x - from.x) < 6 * root.unit) root.out = true
            from = at
        }
    }

    readonly property real tall: Math.max(size, Math.min(owner.count * size, height - 2 * margin))
    readonly property real restY: Math.round((height - tall) / 2)
    readonly property real restWidth: named ? Math.max(size, bar.flow.neededWidth) : size
    readonly property real handleHeight: 48 * unit
    Binding { root.owner.room: root.margin + root.restWidth }
    Binding { root.owner.view: root }
    Binding { root.owner.area: ground }

    function entry(tab: int): rect {
        bar.flow.ensurePolished()
        const place = bar.flow.placeOf(tab)
        return mapToItem(null, Qt.rect(onRight ? width - margin - size : margin, restY + place.y, size, size))
    }

    component Slide: SpringValue {
        response: root.named ? 0.32 : 0.28
        damping: root.named ? 0.8 : 1
        tolerance: 0.05
        enabled: !GlassTheme.reduceMotion
    }
    Slide { id: wide; target: root.tucked ? 4 * root.unit : root.restWidth }
    Slide { id: high; target: root.tucked ? root.handleHeight : root.tall }
    Slide { id: top; target: root.tucked ? (root.height - root.handleHeight) / 2 : root.restY }
    Slide { id: off; target: root.tucked ? 2 * root.unit : root.margin }
    Slide { id: presence; response: 0.35; damping: 0.86; tolerance: 0.002; target: root.owner.shown ? 1 : 0 }
    onHeightChanged: { top.jump(top.target); high.jump(high.target) }

    // The margin beside the handle is enough to point at.
    Item {
        id: reach
        enabled: root.owner.shown
        x: root.onRight ? root.width - width : 0
        y: root.restY - 20 * root.unit
        width: 10 * root.unit
        height: root.tall + 40 * root.unit
        HoverHandler { id: zone }
    }
    // Where tabs carried by the pointer are for it. The margin goes on being so
    // when the capsule is out, or it would come and go under them.
    Item {
        id: ground
        x: root.onRight ? root.width - width : 0
        y: reach.y
        width: root.tucked ? reach.width : root.margin + capsule.width
        height: reach.height
    }

    WindowContents {
        id: behind
        readonly property real far: 40 * root.unit
        user: root
        inPopup: false
        x: (root.parent?.x ?? 0) + capsule.x - far
        y: (root.parent?.y ?? 0) + capsule.y - far
        width: capsule.width + 2 * far
        height: capsule.height + 2 * far
    }
    Item {
        id: capsule
        // Of the handle nothing is left where the glass is seen.
        readonly property real solid: Math.max(0, Math.min(1, (width / root.unit - 10) / 18))
        x: root.onRight ? root.width - off.value - width : off.value
        y: top.value
        width: Math.max(1, wide.value)
        height: Math.max(1, high.value)
        opacity: Math.max(0, Math.min(1, presence.value))
        visible: opacity > 0.01
        enabled: root.owner.shown
        HoverHandler { id: hover; margin: 4 * root.unit }
        RoundRect {
            anchors.fill: parent
            radius: width / 2
            color: GlassTheme.ink(0.35)
            opacity: 1 - capsule.solid
            visible: opacity > 0
        }
        Glass {
            anchors.fill: parent
            radius: Math.min(root.size, width) / 2
            opacity: capsule.solid
            visible: opacity > 0
            backdrop: behind
            material: GlassMaterial.Menu
            dark: GlassTheme.dark
            opaqueness: GlassTheme.opaqueness
            unit: root.unit
        }
        // A press is not for what lies below. After one that a MouseArea takes
        // there would be no menu.
        T.Pane { anchors.fill: parent }
        Item {
            anchors.fill: parent
            clip: capsule.height < root.tall - 0.5
            opacity: capsule.solid
            TabBar {
                id: bar
                objectName: "EdgeTabs"
                x: root.onRight ? parent.width - width : 0
                width: Math.max(root.size, capsule.width)
                height: root.tall
                arrangement: TabFlow.Column
                snug: true
                onRight: root.onRight
                model: root.owner.tabs
                current: root.owner.current
                Binding on greatestNameWidth { value: root.owner.greatestNameWidth; when: value > 0 }
                TabAnswers { owner: root.owner; bar: bar }
            }
        }
        // Of the handle there is no entry to press. They stay enabled, for the
        // keyboard to reach them.
        MouseArea {
            anchors.fill: parent
            enabled: root.tucked
            acceptedButtons: Qt.AllButtons
            onPressed: root.out = true
        }
    }
}
