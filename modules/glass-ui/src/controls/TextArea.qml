// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Several lines of text, which scroll when there are more than fit.
T.Control {
    id: control
    property alias editor: edit
    property alias text: edit.text
    property alias placeholderText: edit.placeholderText
    property alias readOnly: edit.readOnly
    property alias wrapMode: edit.wrapMode
    signal textEdited()

    font: GlassTheme.fontOf(GlassTheme.Regular)
    implicitWidth: 240 * GlassTheme.unit
    implicitHeight: 96 * GlassTheme.unit
    background: FieldFrame {
        field: edit
        cornerRadius: 6 * GlassTheme.unit
    }
    // The editor follows its cursor before its margins are in place, which
    // leaves the text scrolled by them.
    Component.onCompleted: {
        flick.contentX = 0
        flick.contentY = 0
    }
    contentItem: Flickable {
        id: flick
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        T.ScrollBar.vertical: ScrollBar {}
        T.ScrollBar.horizontal: ScrollBar {}
        T.TextArea.flickable: T.TextArea {
            id: edit
            implicitWidth: contentWidth + leftPadding + rightPadding
            implicitHeight: contentHeight + topPadding + bottomPadding
            font: control.font
            padding: 5 * GlassTheme.unit
            leftPadding: 7 * GlassTheme.unit
            rightPadding: 7 * GlassTheme.unit
            wrapMode: TextEdit.Wrap
            textFormat: TextEdit.PlainText
            color: enabled ? GlassTheme.label : GlassTheme.disabledLabel
            selectionColor: activeFocus ? GlassTheme.selectedText : GlassTheme.inactiveSelection
            selectedTextColor: color
            cursorDelegate: Caret { editor: edit }
            ContextMenu.menu: TextMenu { editor: edit }
            Keys.onPressed: event => {
                if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                    const next = edit.nextItemInFocusChain(event.key === Qt.Key_Tab)
                    next.forceActiveFocus(Qt.TabFocusReason)
                    event.accepted = true
                }
            }
            onTextEdited: control.textEdited()
            TextPointer { editor: edit }
            Text {
                x: edit.leftPadding
                y: edit.topPadding
                width: edit.width - 2 * x
                visible: !edit.length && !edit.preeditText
                text: edit.placeholderText
                font: edit.font
                color: GlassTheme.secondaryLabel
                wrapMode: Text.Wrap
            }
        }
    }
}
