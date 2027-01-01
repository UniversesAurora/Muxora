// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// A dialog in a window of its own that is larger than its card by `room` on
// every side, for the shadow. A question is an alert of glass; anything with
// more to read or to fill in is a sheet, whose fields are the rows of a card.
Item {
    id: root
    required property DialogWindow dialog
    Accessible.role: Accessible.Dialog
    Accessible.name: dialog.title
    readonly property real unit: GlassTheme.unit
    readonly property real room: alert.active ? glass.room : sheet.room
    readonly property Item body: alert.active ? alert : form
    implicitWidth: body.implicitWidth + body.anchors.leftMargin + body.anchors.rightMargin
    implicitHeight: body.implicitHeight + body.anchors.topMargin + body.anchors.bottomMargin

    // It comes as attached alerts and sheets do.
    property real shown: GlassTheme.reduceMotion ? 1 : 0
    NumberAnimation on shown {
        running: !GlassTheme.reduceMotion && glass.ready
        from: 0
        to: 1
        duration: Arrival.duration
    }
    opacity: GlassTheme.reduceMotion ? (glass.ready ? 1 : 0) : Math.min(1, shown * Arrival.duration / Arrival.fadeDuration)
    transform: [
        Scale {
            readonly property real size: alert.active ? Arrival.alertScale(root.shown) : 1
            origin.x: root.width / 2
            origin.y: root.height / 2
            xScale: size
            yScale: size
        },
        Translate {
            y: alert.active ? 0 : Arrival.sheetOffset(root.shown)
        }
    ]

    // Typing starts in the first field, with its text selected.
    readonly property string firstId: dialog.fields.find(field => field.kind !== "info" && !field.readOnly)?.id ?? ""
    function takeFocus(control: Item) {
        if (control.objectName !== firstId) return
        const target = control.editor ?? control
        target.forceActiveFocus(Qt.PopupFocusReason)
        if (target.selectAll) target.selectAll()
    }

    GlassPanel {
        id: glass
        anchors.fill: parent
        visible: alert.active
        inWindow: alert.active
        material: GlassMaterial.Dialog
        cornerRadius: 26 * root.unit
    }
    SheetPanel {
        id: sheet
        anchors.fill: parent
        anchors.margins: room
        visible: form.active
    }
    // The dialog moves by any place without a control on it, and one with
    // lines of text also changes its size.
    MouseArea {
        id: frame
        readonly property real edge: root.dialog.resizable ? 5 * root.unit : 0
        anchors.fill: parent
        anchors.margins: root.room - edge
        hoverEnabled: edge > 0
        function edgesAt(x: real, y: real): int {
            if (!edge) return 0
            return (x < 2 * edge ? Qt.LeftEdge : x > width - 2 * edge ? Qt.RightEdge : 0)
                | (y < 2 * edge ? Qt.TopEdge : y > height - 2 * edge ? Qt.BottomEdge : 0)
        }
        cursorShape: {
            const edges = edgesAt(mouseX, mouseY)
            if (edges === (Qt.LeftEdge | Qt.TopEdge) || edges === (Qt.RightEdge | Qt.BottomEdge)) return Qt.SizeFDiagCursor
            if (edges === (Qt.RightEdge | Qt.TopEdge) || edges === (Qt.LeftEdge | Qt.BottomEdge)) return Qt.SizeBDiagCursor
            if (edges & (Qt.LeftEdge | Qt.RightEdge)) return Qt.SizeHorCursor
            return edges ? Qt.SizeVerCursor : Qt.ArrowCursor
        }
        onPressed: mouse => {
            const edges = edgesAt(mouse.x, mouse.y)
            if (edges) Window.window.startSystemResize(edges)
            else Window.window.startSystemMove()
        }
    }

    Loader {
        id: alert
        anchors.fill: parent
        anchors.margins: root.room + 16 * root.unit
        anchors.topMargin: root.room + 20 * root.unit
        active: root.dialog.question
        focus: active
        sourceComponent: AlertBody {
            implicitWidth: 228 * root.unit
            focus: true
            title: root.dialog.title
            message: root.dialog.text
            acceptable: root.dialog.acceptable
            destructive: root.dialog.destructive
            buttons: {
                const items = [{ name: "DialogAccept", text: root.dialog.acceptText }]
                if (root.dialog.discardText.length > 0)
                    items.push({ name: "DialogDiscard", text: root.dialog.discardText, destructive: root.dialog.discardDestructive })
                if (root.dialog.cancellable)
                    items.push({ name: "DialogCancel", text: root.dialog.cancelText, cancel: true })
                return items
            }
            onChosen: index => {
                const chosen = buttons[index]?.name
                if (chosen === "DialogAccept") root.dialog.accept()
                else if (chosen === "DialogDiscard") root.dialog.discard()
                else root.dialog.reject()
            }
            Repeater {
                model: root.dialog.fields
                delegate: Column {
                    id: entry
                    required property var modelData
                    width: parent.width
                    spacing: 4 * root.unit
                    Label {
                        width: parent.width
                        visible: entry.modelData.kind !== "check"
                        text: entry.modelData.label
                        wrapMode: Text.Wrap
                    }
                    DialogField { dialog: root.dialog; field: entry.modelData; width: parent.width; onReady: control => root.takeFocus(control) }
                }
            }
        }
    }
    Loader {
        id: form
        anchors.fill: parent
        anchors.margins: root.room
        active: !root.dialog.question
        focus: active
        sourceComponent: DialogForm {
            dialog: root.dialog
            focus: true
            onReady: control => root.takeFocus(control)
        }
    }
}
