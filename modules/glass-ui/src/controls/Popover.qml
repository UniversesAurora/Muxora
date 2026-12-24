// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Shows something about `parent`, below it or above where there is no room,
// with a pointer to its middle.
T.Popup {
    id: control
    property BackdropItem backdrop
    readonly property real arrowHeight: 9
    readonly property bool above: {
        if (!parent || !visible) return false
        const space = T.Overlay.overlay
        const top = parent.mapToItem(space, 0, 0).y
        return top + parent.height + arrowHeight + height > space.height && top - arrowHeight - height >= 0
    }

    padding: 13
    margins: 8
    implicitWidth: contentWidth + 2 * padding
    implicitHeight: contentHeight + 2 * padding
    x: parent ? (parent.width - width) / 2 : 0
    y: !parent ? 0 : above ? -height - arrowHeight : parent.height + arrowHeight
    focus: true
    transformOrigin: above ? T.Popup.Bottom : T.Popup.Top

    SpringValue {
        id: grow
        target: 1
        response: 0.25
        damping: 0.9
    }
    // Qt finds the place for the size it has just before.
    onOpened: {
        if (GlassTheme.reduceMotion) return
        grow.jump(0.125)
        grow.target = 1
    }
    scale: grow.value
    enter: Transition { PropertyAction { property: "opacity"; value: 1 } }
    exit: Transition {
        NumberAnimation {
            property: "opacity"
            from: 1
            to: 0
            duration: 128
            easing.type: Easing.BezierSpline
            easing.bezierCurve: [0.25, 0.1, 0.25, 1, 1, 1]
        }
    }
    background: GlassPanel {
        backdrop: control.backdrop
        material: GlassMaterial.Menu
        cornerRadius: 20
        // The popup may have been moved to stay in the window; the pointer
        // still goes to the middle of what it belongs to.
        arrowTip: {
            if (!control.parent) return null
            const middle = control.parent.width / 2 - control.x
            const x = Math.max(cornerRadius + 9, Math.min(width - cornerRadius - 9, middle))
            return Qt.point(x, control.above ? height + control.arrowHeight : -control.arrowHeight)
        }
    }
}
