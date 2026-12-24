// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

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
    implicitWidth: 240
    implicitHeight: 96
    background: FieldFrame {
        field: edit
        cornerRadius: 6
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
            padding: 5
            leftPadding: 7
            rightPadding: 7
            wrapMode: TextEdit.Wrap
            textFormat: TextEdit.PlainText
            color: enabled ? GlassTheme.label : GlassTheme.disabledLabel
            selectionColor: activeFocus ? GlassTheme.selectedText : GlassTheme.inactiveSelection
            selectedTextColor: color
            T.ContextMenu.menu: TextMenu { editor: edit }
            Keys.onPressed: event => {
                if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                    const next = edit.nextItemInFocusChain(event.key === Qt.Key_Tab)
                    next.forceActiveFocus(Qt.TabFocusReason)
                    event.accepted = true
                }
            }
            onTextEdited: control.textEdited()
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
