// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Shows something about `parent`, below it or above where there is no room,
// with a pointer to its middle.
T.Popup {
    id: control
    property BackdropItem backdrop
    readonly property real arrowHeight: 9 * GlassTheme.unit
    readonly property bool above: {
        if (!parent || !visible) return false
        const space = T.Overlay.overlay
        const top = parent.mapToItem(space, 0, 0).y
        return top + parent.height + arrowHeight + height > space.height && top - arrowHeight - height >= 0
    }

    padding: 13 * GlassTheme.unit
    margins: 8 * GlassTheme.unit
    implicitWidth: contentWidth + 2 * padding
    implicitHeight: contentHeight + 2 * padding
    x: parent ? (parent.width - width) / 2 : 0
    y: !parent ? 0 : above ? -height - arrowHeight : parent.height + arrowHeight
    focus: true

    property bool leaving: false
    onLeavingChanged: {
        MenuOpener.setPopupPassThrough(control, leaving)
        if (leaving && !grow.moving) Qt.callLater(checkExit)
    }
    function checkExit() {
        if (leaving && !grow.moving) MenuOpener.finishExit(control)
    }

    // Grows out of the tip of the pointer and goes back into it.
    SpringValue {
        id: grow
        damping: 0.8
        tolerance: 0.001
        enabled: !GlassTheme.reduceMotion
        onMovingChanged: control.checkExit()
    }
    Scale {
        id: growth
        readonly property point tip: panel.arrowTip ?? Qt.point(0, 0)
        origin.x: tip.x
        origin.y: tip.y
        xScale: GlassTheme.reduceMotion ? 1 : Math.max(0.01, grow.value)
        yScale: xScale
    }
    // Not the `scale` of the popup: Qt places it for the size it has then.
    Component.onCompleted: background.parent.transform = [growth]
    opacity: Math.max(0, Math.min(1, grow.value))
    onAboutToShow: {
        const wasLeaving = leaving
        leaving = false
        grow.response = 0.32
        if (!wasLeaving) grow.jump(GlassTheme.reduceMotion ? 1 : 0)
        grow.target = 1
    }
    onAboutToHide: {
        leaving = true
        grow.response = 0.36
        grow.target = 0
    }
    // Ended when the spring settles; the transition only keeps the popup alive until then.
    Transition { id: exitHold; PauseAnimation { duration: 10000 } }
    exit: GlassTheme.reduceMotion ? null : exitHold
    background: GlassPanel {
        id: panel
        backdrop: control.backdrop
        material: GlassMaterial.Menu
        cornerRadius: 20 * GlassTheme.unit
        // The popup may have been moved to stay in the window; the pointer
        // still goes to the middle of what it belongs to.
        arrowTip: {
            if (!control.parent) return null
            const middle = control.parent.width / 2 - control.x
            const x = Math.max(cornerRadius + arrowHeight, Math.min(width - cornerRadius - arrowHeight, middle))
            return Qt.point(x, control.above ? height + control.arrowHeight : -control.arrowHeight)
        }
    }
}
