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
    // The list stands above it, like a menu, and not over it.
    property bool opensAbove: false

    font: GlassTheme.fontOf(controlSize)
    implicitHeight: GlassTheme.heightOf(controlSize)
    readonly property real widestText: {
        void control.model
        void control.textRole
        let widest = 0
        for (let index = 0; index < count; ++index) widest = Math.max(widest, metrics.advanceWidth(textAt(index)))
        return Math.ceil(widest)
    }
    implicitWidth: widestText + leftPadding + rightPadding
    FontMetrics { id: metrics; font: control.font }
    padding: 0
    leftPadding: GlassTheme.bySize(controlSize, 8, 10, 12, 14)
    rightPadding: (flat ? 35.5 : 24) * GlassTheme.unit
    hoverEnabled: true
    readonly property bool lit: enabled && (popup.visible || mouse.pressed || hovered)
    Accessible.description: displayText
    Accessible.expandable: true
    Accessible.expanded: popup.opened
    Accessible.onPressAction: if (enabled) { if (popup.opened) popup.close(); else popup.open() }

    // The press that opened the list may go straight on to an entry, which the
    // release then takes. A click leaves the list open, and so does one by a
    // hand that is not quite still: too short to have read the list, or
    // hardly moved.
    QtObject {
        id: stroke
        property bool held: false
        property bool goesOn: false
        property int row: -1 // under the pointer
        property point start
        property double begun

        function begin(at: point) {
            held = true
            goesOn = false
            row = -1
            start = at
            begun = Date.now()
        }
        function move(at: point) {
            if (!held) return
            if (Math.hypot(at.x - start.x, at.y - start.y) >= Application.styleHints.startDragDistance) goesOn = true
            const inside = list.contentItem.mapFromGlobal(at)
            row = list.indexAt(inside.x, inside.y)
        }
        function end() {
            if (!held) return
            held = false
            if (!goesOn || Date.now() - begun < 200 || !control.popup.visible) return
            if (row >= 0) control.choose(row)
            control.popup.close()
        }
    }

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
        anchors.fill: parent
        onPressed: event => {
            control.forceActiveFocus(Qt.MouseFocusReason)
            if (control.popup.opened) {
                control.popup.close()
            } else {
                stroke.begin(mapToGlobal(event.x, event.y))
                control.popup.open()
            }
        }
        // A list in a window of its own gets the pointer, and Qt then tells
        // this window the place in that one.
        readonly property bool follows: control.popup.popupType === T.Popup.Item
        onPositionChanged: event => { if (pressed && follows) stroke.move(mapToGlobal(event.x, event.y)) }
        onReleased: if (follows) stroke.end()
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
            : (stroke.held && stroke.goesOn ? stroke.row : control.highlightedIndex) === index)
        onClicked: control.chosen = entry
        text: model[control.textRole] ?? model.modelData
        width: ListView.view?.width ?? 0
        implicitWidth: title.implicitWidth
        implicitHeight: 24 * GlassTheme.unit
        hoverEnabled: true
        Accessible.ignored: !control.popup.opened
        Accessible.selected: control.currentIndex === entry.index
        Accessible.onPressAction: click()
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
            color: entry.lit ? GlassTheme.accentLabel : GlassTheme.label
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }
    popup: T.Popup {
        id: popupList
        Binding { target: list.parent?.Accessible ?? null; property: "role"; value: Accessible.PopupMenu }
        Binding { target: list.parent?.Accessible ?? null; property: "ignored"; value: !popupList.opened }
        popupType: control.backdrop ? T.Popup.Item : T.Popup.Window
        // The choice that lies over the button. It stays there when another one
        // is made, while the list goes away.
        property int anchorRow: 0
        x: control.opensAbove ? 0 : control.flat ? -12.5 * GlassTheme.unit : -(25 * GlassTheme.unit - control.leftPadding) - padding
        y: control.opensAbove ? -2 * GlassTheme.unit - (panel.inWindow ? 0 : height) : -padding - anchorRow * 24 * GlassTheme.unit + (control.height - 24 * GlassTheme.unit) / 2
        // Whole pixels, as its window has, or the list could be scrolled by a part of one.
        implicitHeight: Math.ceil(contentItem.implicitHeight + 2 * padding)
        width: Math.min(Math.max(control.width - x, Math.ceil(control.widestText + 37 * GlassTheme.unit + 2 * padding)), panel.available.width)
        height: Math.min(implicitHeight, panel.available.height)
        padding: 5 * GlassTheme.unit
        margins: 4 * GlassTheme.unit
        contentItem: MenuList {
            id: list
            open: control.popup.opened
            opacity: panel.ready ? 1 : 0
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
            above: control.opensAbove
            onHeldMoved: at => stroke.move(at)
            onLetGo: stroke.end()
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
