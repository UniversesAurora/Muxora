// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// One of `WindowButtons`. All times and springs are those of macOS 27.3.
Item {
    id: button

    enum Kind { Close, Minimize, Zoom }

    required property int kind
    property bool expanded: false
    property bool colored: true
    property real signOpacity: 0
    property real unit: GlassTheme.unit

    // The native frame of a window may handle the pointer over a button, and
    // tells it here. Positions are in the button.
    property bool hovered: false
    readonly property bool held: state.held
    readonly property bool pressed: state.held && state.inside
    signal clicked()

    function press(x: real, y: real) {
        // In a window behind others it is large at once.
        state.springs = colored && Window.active && !GlassTheme.reduceMotion
        state.start = state.position = Qt.point(x, y)
        state.held = true
        idle.restart()
    }
    function drag(x: real, y: real) {
        // Windows also tells of the pointer while it rests.
        if (!state.held || (x === state.position.x && y === state.position.y)) return
        state.springs = !GlassTheme.reduceMotion
        state.position = Qt.point(x, y)
        idle.restart()
    }
    function release() {
        if (!state.held) return
        const click = pressed
        cancel()
        if (click) clicked()
    }
    function cancel() {
        idle.stop()
        state.springs = !GlassTheme.reduceMotion
        state.held = state.tired = false
    }

    implicitWidth: 14 * unit
    implicitHeight: 16 * unit
    Accessible.role: Accessible.Button
    Accessible.onPressAction: clicked()

    QtObject {
        id: state
        property bool held: false
        property bool tired: false // held without a movement for long
        property bool springs: true
        property point start
        property point position
        readonly property point pointer: Qt.point(clamp(position.x, button.width), clamp(position.y, button.height))
        readonly property bool inside: pointer.x === position.x && pointer.y === position.y
        readonly property bool lifted: held && !tired
        readonly property real pullX: lifted ? pull(position.x - start.x, pointer.x - start.x) : 0
        readonly property real pullY: lifted ? pull(position.y - start.y, pointer.y - start.y) : 0
        function clamp(value: real, size: real): real { return Math.max(0, Math.min(value, size)) }
        // How much longer it gets towards the pointer: less for the part of
        // the way that is over the button.
        function pull(way: real, within: real): real {
            const inner = Math.abs(within)
            return (Math.abs(way) - 0.75 * inner) / (3825.649 * button.unit)
        }
    }
    Timer { id: idle; interval: 2000; onTriggered: state.tired = true }

    component Swing: SpringValue { response: 0.355; damping: 0.4; tolerance: 0.0005; enabled: state.springs }
    Swing { id: wide; target: state.lifted ? 16 / 14 + state.pullX - state.pullY : 1 }
    Swing { id: high; target: state.lifted ? 16 / 14 + state.pullY - state.pullX : 1 }
    Swing { id: right; target: Math.sign(state.position.x - state.start.x) * button.width * state.pullX; tolerance: 0.01 }
    Swing { id: down; target: Math.sign(state.position.y - state.start.y) * button.width * state.pullY; tolerance: 0.01 }

    // Bright at once, and back only slowly if the pointer leaves it.
    SpringValue { id: bright; target: 0; enabled: !GlassTheme.reduceMotion }
    Timer { id: cooling; interval: 80; onTriggered: bright.target = 0 }
    onPressedChanged: {
        cooling.stop()
        if (pressed) bright.jump(1)
        else if (held) cooling.start()
        else bright.jump(0)
    }

    MouseArea {
        anchors.fill: parent
        onPressed: mouse => button.press(mouse.x, mouse.y)
        onPositionChanged: mouse => button.drag(mouse.x, mouse.y)
        onReleased: button.release()
        onCanceled: button.cancel()
    }

    ShaderEffect {
        // With room for its shadow.
        width: 22 / 14 * parent.width
        height: width
        x: (parent.width - width) / 2 + right.value
        y: (parent.height - height) / 2 + down.value
        transform: Scale {
            origin.x: 11 / 14 * button.width
            origin.y: 11 / 14 * button.width
            xScale: wide.value
            yScale: high.value
        }
        fragmentShader: "qrc:/glass-ui/shaders/window_button.frag.qsb"
        readonly property real extent: 22
        readonly property int look: (GlassTheme.dark ? 4 : 0) + (button.enabled && button.colored ? button.kind : 3)
        readonly property int sign: button.kind + (button.kind === WindowButton.Zoom && button.expanded ? 1 : 0)
        readonly property real inked: button.enabled ? button.signOpacity : 0
        readonly property real pressed: button.enabled ? bright.value : 0
    }
}
