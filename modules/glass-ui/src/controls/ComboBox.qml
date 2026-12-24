// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// A pop-up button: its list opens on the press, with the current choice over
// the button, and the pointer may go straight on to another one. A `flat` one,
// for the rows of a card, shows only its choice and a round mark until the
// pointer is on it.
T.ComboBox {
    id: control
    property int controlSize: GlassTheme.Regular
    property BackdropItem backdrop // of the list, as in Menu

    font: GlassTheme.fontOf(controlSize)
    implicitHeight: GlassTheme.heightOf(controlSize)
    implicitWidth: {
        let widest = 0
        for (let index = 0; index < count; ++index) widest = Math.max(widest, metrics.advanceWidth(textAt(index)))
        return Math.ceil(widest) + leftPadding + rightPadding
    }
    FontMetrics { id: metrics; font: control.font }
    padding: 0
    leftPadding: GlassTheme.bySize(controlSize, 8, 10, 12, 14)
    rightPadding: (flat ? 35.5 : 24) * GlassTheme.unit
    hoverEnabled: true
    readonly property bool lit: enabled && (popup.visible || mouse.pressed || hovered)

    contentItem: Text {
        text: control.displayText
        font: control.font
        color: control.enabled ? GlassTheme.label : GlassTheme.disabledLabel
        horizontalAlignment: control.flat ? Text.AlignRight : Text.AlignLeft
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    indicator: Mark {
        x: control.width - width - (control.flat ? 9.75 : 10) * GlassTheme.unit
        y: (control.height - height) / 2
        width: 7.5 * GlassTheme.unit
        height: 10.5 * GlassTheme.unit
        color: control.enabled ? GlassTheme.label : GlassTheme.disabledLabel
        path: "M 0 0.34 L 0.5 0 L 1 0.34 M 0 0.66 L 0.5 1 L 1 0.66"
    }
    background: RoundRect {
        id: shape
        radius: Math.min(height / 2, GlassTheme.radiusOf(control.controlSize))
        opacity: control.enabled ? 1 : GlassTheme.disabledFill
        color: control.flat && !control.lit ? "transparent" : GlassTheme.fill
        RoundRect {
            x: parent.width - width - 3.5 * GlassTheme.unit
            y: (parent.height - height) / 2
            width: 20 * GlassTheme.unit
            height: width
            radius: width / 2
            visible: control.flat && !control.lit
            color: GlassTheme.fill
        }
        RoundRect {
            anchors.fill: parent
            visible: control.popup.visible || mouse.pressed
            radius: parent.radius
            color: GlassTheme.pressed
        }
        FocusRing {
            shown: control.visualFocus
            cornerRadius: shape.radius
        }
    }

    MouseArea {
        id: mouse
        property int row: -1 // under the pointer that opened the list
        property bool dragged: false
        anchors.fill: parent
        onPressed: event => {
            control.forceActiveFocus(Qt.MouseFocusReason)
            dragged = false
            row = -1
            if (control.popup.opened) control.popup.close()
            else control.popup.open()
        }
        onPositionChanged: event => {
            if (!pressed) return
            if (Math.abs(event.x - mouse.pressX) + Math.abs(event.y - mouse.pressY) > 3) dragged = true
            const at = list.contentItem.mapFromGlobal(mapToGlobal(event.x, event.y))
            if (dragged) row = list.indexAt(at.x, at.y)
        }
        property real pressX
        property real pressY
        onPressedChanged: if (pressed) { pressX = mouseX; pressY = mouseY }
        onReleased: {
            if (!dragged || !control.popup.visible) return
            if (row >= 0) control.choose(row)
            control.popup.close()
        }
        onCanceled: dragged = false
    }
    // The entry just chosen, which blinks before the list fades.
    property Item chosen: null
    function choose(index: int) {
        chosen = list.itemAtIndex(index)
        ControlValue.set(control, "currentIndex", index)
        activated(index)
    }

    delegate: T.ItemDelegate {
        id: entry
        required property int index
        required property var model
        property bool blinking: false
        readonly property bool lit: !blinking && (control.chosen ? control.chosen === entry
            : (mouse.pressed && mouse.dragged ? mouse.row : control.highlightedIndex) === index)
        onClicked: control.chosen = entry
        text: model[control.textRole] ?? model.modelData
        width: ListView.view?.width ?? 0
        implicitWidth: 25 * GlassTheme.unit + title.implicitWidth + 12 * GlassTheme.unit
        implicitHeight: 24 * GlassTheme.unit
        hoverEnabled: true
        background: MenuRow {
            lit: entry.lit
            checked: control.currentIndex === entry.index
        }
        contentItem: Text {
            id: title
            leftPadding: 25 * GlassTheme.unit
            rightPadding: 12 * GlassTheme.unit
            text: entry.text
            font: control.font
            color: entry.lit ? "white" : GlassTheme.label
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }
    popup: T.Popup {
        popupType: control.backdrop ? T.Popup.Item : T.Popup.Window
        // The choice that lies over the button. It stays there when another one
        // is made, while the list goes away.
        property int anchorRow: 0
        x: control.flat ? -12.5 * GlassTheme.unit : -(25 * GlassTheme.unit - control.leftPadding) - padding
        y: -padding - anchorRow * 24 * GlassTheme.unit + (control.height - 24 * GlassTheme.unit) / 2
        width: Math.max(control.width - x, list.widest + 2 * padding)
        height: Math.min(list.contentHeight + 2 * padding, 420 * GlassTheme.unit, panel.available.height)
        padding: 5 * GlassTheme.unit
        margins: 4 * GlassTheme.unit
        contentItem: MenuList {
            id: list
            open: control.popup.opened
            opacity: panel.ready ? 1 : 0
            readonly property real widest: {
                let result = 0
                for (const row of contentItem.children) result = Math.max(result, row.implicitWidth)
                return result
            }
            model: control.popup.visible ? control.delegateModel : null
            currentIndex: control.highlightedIndex
        }
        topInset: -panel.room
        bottomInset: -panel.room
        leftInset: -panel.room
        rightInset: -panel.room
        background: GlassPanel {
            id: panel
            backdrop: control.backdrop
            inWindow: control.popup.popupType === T.Popup.Window
            popup: control.popup
        }
        enter: Transition { PropertyAction { property: "opacity"; value: 1 } }
        exit: MenuFade { chosen: control.chosen }
        onAboutToShow: {
            if (control.chosen) control.chosen.blinking = false // it was still going away
            control.chosen = null
            anchorRow = Math.max(0, control.currentIndex)
        }
    }
}
