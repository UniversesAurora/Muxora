// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Lies over what scrolls and lets the wheel scroll it. Shows while that moves or the pointer is in its
// strip, and takes the pointer only once that has been on the knob: then it gets
// wide, and stays so until it goes. The times are those of macOS 27.3.
T.ScrollBar {
    id: control
    readonly property real inset: 3 * GlassTheme.unit
    readonly property real thickness: Math.round(6 + 5 * grown) * GlassTheme.unit
    property bool showsMoves: true // comes into sight when something moves; else with show()
    // For a horizontal-only view: vertical wheel turns scroll it horizontally.
    property bool takesVertical: false
    property color knobColor: GlassTheme.ink(0.5)
    property bool wide: false
    property real grown: 0
    interactive: wide
    hoverEnabled: wide
    padding: inset
    leftPadding: orientation === Qt.Vertical ? width - inset - thickness : inset
    topPadding: orientation === Qt.Horizontal ? height - inset - thickness : inset
    implicitWidth: 17 * GlassTheme.unit
    implicitHeight: 17 * GlassTheme.unit
    minimumSize: 26 * GlassTheme.unit / Math.max(26 * GlassTheme.unit, orientation === Qt.Vertical ? availableHeight : availableWidth)
    visible: policy !== T.ScrollBar.AlwaysOff && size < 1
    Accessible.ignored: true
    // Keys scroll too, without a gesture.
    onPositionChanged: if (showsMoves) show()
    function show() { still.restart() }
    Timer { id: still; interval: 1 }
    WheelScroll {
        id: wheel
        view: control.policy === T.ScrollBar.AlwaysOff ? null : control.parent
        orientation: control.orientation
        takesVertical: control.takesVertical
        still: GlassTheme.reduceMotion
    }
    Connections {
        target: control.visible && control.vertical && control.position > 0.0001 ? wheel.view?.Accessible ?? null : null
        function onScrollUpAction() { wheel.step(-1) }
    }
    Connections {
        target: control.visible && control.vertical && control.position + control.size < 0.9999 ? wheel.view?.Accessible ?? null : null
        function onScrollDownAction() { wheel.step(1) }
    }
    Connections {
        target: control.visible && !control.vertical && control.position > 0.0001 ? wheel.view?.Accessible ?? null : null
        function onScrollLeftAction() { wheel.step(-1) }
    }
    Connections {
        target: control.visible && !control.vertical && control.position + control.size < 0.9999 ? wheel.view?.Accessible ?? null : null
        function onScrollRightAction() { wheel.step(1) }
    }

    // Watches from what the bar lies in: Qt tells of two siblings that lie over
    // each other only the upper one, and then the content would not be hovered.
    HoverHandler {
        id: pointer
        parent: control.parent
        readonly property bool inStrip: hovered && control.visible && over(control)
        readonly property bool onKnob: inStrip && knob.visible && over(knob)
        // Out to the edge as well, beside the knob. `position` would be in what
        // a Flickable scrolls.
        function over(item: Item): bool {
            const at = control.mapFromItem(null, point.scenePosition)
            const from = item === knob ? Qt.point(knob.x, knob.y) : Qt.point(0, 0)
            return at.x >= from.x && at.x < (control.orientation === Qt.Vertical ? control.width : from.x + item.width)
                && at.y >= from.y && at.y < (control.orientation === Qt.Vertical ? from.y + item.height : control.height)
        }
        onOnKnobChanged: if (onKnob) control.wide = true
    }

    SequentialAnimation {
        running: control.wide && control.grown < 1
        PauseAnimation { duration: 70 }
        PropertyAction { target: track; property: "visible"; value: true }
        NumberAnimation { target: control; property: "grown"; to: 1; duration: GlassTheme.reduceMotion ? 0 : 150; easing.type: Easing.InOutQuad }
    }

    background: Item {
        RoundRect {
            id: track
            x: control.leftPadding
            y: control.topPadding
            width: control.availableWidth
            height: control.availableHeight
            radius: control.thickness / 2
            color: GlassTheme.ink(0.047)
            opacity: knob.opacity
            visible: false
        }
    }
    contentItem: RoundRect {
        id: knob
        radius: control.thickness / 2
        color: control.knobColor
        opacity: 0
        visible: opacity > 0
        states: State {
            name: "shown"
            when: control.active || pointer.inStrip || still.running || control.policy === T.ScrollBar.AlwaysOn
            PropertyChanges { knob.opacity: 1 }
        }
        transitions: Transition {
            from: "shown"
            SequentialAnimation {
                PauseAnimation { duration: 500 }
                NumberAnimation { property: "opacity"; duration: GlassTheme.reduceMotion ? 0 : 250; easing.type: Easing.InOutQuad }
                ScriptAction {
                    script: {
                        control.wide = false
                        control.grown = 0
                        track.visible = false
                    }
                }
            }
        }
    }
}
