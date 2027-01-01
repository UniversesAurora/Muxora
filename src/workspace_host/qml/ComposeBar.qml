import QtQuick
import QtQuick.Templates as T
import GlassUi

// A text to write in peace and then send, to one terminal or several at once.
// Its left end says where it goes. It grows with its lines.
FocusScope {
    id: root
    required property QtObject bar
    property string fontFamily // that of the terminals
    readonly property real unit: GlassTheme.unit
    readonly property real gap: 2 * unit
    readonly property real endHeight: 24 * unit
    // Its keys are not for the program in the terminal.
    readonly property var windowSystemContextKeys: ({contentCapturesKeys: false, terminalFocus: false})
    readonly property var targets: [
        {name: qsTranslate("Muxora", "Current terminal"), symbol: "terminal"},
        {name: qsTranslate("Muxora", "Terminals in this group"), symbol: "tabs"},
        {name: qsTranslate("Muxora", "All SSH terminals"), symbol: "server"},
        {name: qsTranslate("Muxora", "All terminals"), symbol: "window"}
    ]

    function edit() { text.editor.forceActiveFocus(Qt.ShortcutFocusReason) }
    function send() {
        if (!bar.send(text.text)) return
        text.editor.clear()
    }
    function recall(next: string) {
        text.text = next
        text.editor.cursorPosition = text.editor.length
    }

    clip: true
    implicitWidth: 260 * unit
    implicitHeight: Math.min(120 * unit, text.editor.contentHeight + 12 * unit)

    component End: T.AbstractButton {
        id: end
        property color fill: GlassTheme.ink(down ? 0.18 : hovered ? 0.12 : 0.07)
        y: root.height - height - root.gap
        height: root.endHeight
        focusPolicy: Qt.TabFocus
        background: RoundRect {
            radius: height / 2
            color: end.fill
            FocusRing {
                shown: end.visualFocus
                cornerRadius: height / 2
            }
        }
    }
    End {
        id: target
        objectName: "ComposeTarget"
        x: root.gap
        width: row.implicitWidth + 18 * root.unit
        text: qsTranslate("Muxora", "%1 (%2)").arg(root.targets[root.bar.target].name).arg(root.bar.receiverCount)
        Accessible.description: qsTranslate("Muxora", "Where the text is sent")
        onClicked: menu.show()
        contentItem: Item {
            Row {
                id: row
                x: 9 * root.unit
                height: parent.height
                spacing: 5 * root.unit
                Symbol {
                    anchors.verticalCenter: parent.verticalCenter
                    name: root.targets[root.bar.target].symbol
                    size: 14 * root.unit
                    color: GlassTheme.glassLabel
                }
                Text {
                    height: parent.height
                    verticalAlignment: Text.AlignVCenter
                    text: target.text
                    font: GlassTheme.fontOf(GlassTheme.Small)
                    color: GlassTheme.glassLabel
                }
                Symbol {
                    anchors.verticalCenter: parent.verticalCenter
                    name: "down"
                    size: 9 * root.unit
                    color: GlassTheme.secondaryLabel
                }
            }
        }
        DropMenu {
            id: menu
            button: target
            keepsButton: true
            backdrop: behind
            onAboutToShow: {
                for (let row = 0; row < count; ++row) (itemAt(row) as Target).number = root.bar.count(row)
            }
            Target { row: 0 }
            Target { row: 1 }
            Target { row: 2 }
            Target { row: 3 }
        }
    }
    component Target: DropMenuItem {
        required property int row
        property int number: 0
        objectName: "ComposeTarget/" + row
        icon.name: root.targets[row].symbol
        text: qsTranslate("Muxora", "%1 (%2)").arg(root.targets[row].name).arg(number)
        checkable: true
        checked: root.bar.target === row
        enabled: row === 0 || number > 0
        onTriggered: root.bar.target = row
    }
    WindowContents {
        id: behind
        readonly property Item menuItem: menu.contentItem.parent
        readonly property real reach: 140 * root.unit
        user: root
        x: menu.visible ? menuItem.x + menu.span.x - reach : 0
        y: menu.visible ? menuItem.y + menu.span.y - reach : 0
        width: menu.span.width + 2 * reach
        height: menu.span.height + 2 * reach
    }

    TextArea {
        id: text
        objectName: "ComposeText"
        x: target.x + target.width + 4 * root.unit
        width: Math.max(0, sender.x - x - 4 * root.unit)
        // At once as high as it will be: it would scroll as the glass follows.
        y: root.height - height
        height: root.implicitHeight
        focus: true
        background: null
        font.family: root.fontFamily
        font.pixelSize: GlassTheme.fontOf(GlassTheme.Regular).pixelSize
        editor.topPadding: 6 * root.unit
        editor.bottomPadding: 6 * root.unit
        placeholderText: qsTranslate("Muxora", "Write, then send with Enter")
        editor.Accessible.name: placeholderText
        Component.onCompleted: editor.Keys.forwardTo = [keys]
    }
    // Before the editor takes them.
    Item {
        id: keys
        function onLine(first: bool): bool {
            const line = text.editor.cursorRectangle, room = text.editor
            return first ? line.y < room.topPadding + line.height / 2
                         : line.y + line.height * 1.5 > room.topPadding + room.contentHeight
        }
        Keys.onPressed: event => {
            const plain = !(event.modifiers & ~Qt.KeypadModifier)
            event.accepted = true
            if (plain && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)) root.send()
            else if (plain && event.key === Qt.Key_Up && onLine(true)) root.recall(root.bar.older(text.text))
            else if (plain && event.key === Qt.Key_Down && onLine(false)) root.recall(root.bar.newer(text.text))
            else if (plain && event.key === Qt.Key_Escape) root.bar.leave()
            else event.accepted = false
        }
    }
    End {
        id: sender
        objectName: "ComposeSend"
        readonly property bool ready: text.text !== "" && root.bar.receiverCount > 0
        x: root.width - width - root.gap
        width: 30 * root.unit
        text: qsTranslate("Muxora", "Send")
        enabled: ready
        fill: !ready ? GlassTheme.ink(0.07) : down ? Qt.darker(GlassTheme.accentFill, 1.15) : GlassTheme.accentFill
        onClicked: {
            root.send()
            root.edit()
        }
        ToolTip {
            visible: sender.hovered
            text: sender.text
        }
        contentItem: Item {
            Symbol {
                anchors.centerIn: parent
                name: "upward"
                size: 14 * root.unit
                color: sender.ready ? GlassTheme.accentLabel : GlassTheme.secondaryLabel
            }
        }
    }
}
