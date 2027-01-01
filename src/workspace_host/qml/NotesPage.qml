import QtQuick
import QtQuick.Templates as T
import GlassUi

// Text to try the workspace with.
Page {
    id: root
    required property string notes
    required property font monoFont

    Flickable {
        id: flick
        readonly property real margin: 10 * GlassTheme.unit
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: edit.contentHeight + 2 * margin
        boundsBehavior: Flickable.StopAtBounds
        acceptedButtons: Qt.NoButton // The mouse selects text.
        T.ScrollBar.vertical: ScrollBar {}
        TextEdit {
            id: edit
            Accessible.role: Accessible.Document
            Accessible.name: qsTranslate("Muxora", "Notes")
            x: flick.margin
            y: flick.margin
            width: flick.width - 2 * flick.margin
            focus: true
            font: root.monoFont
            color: GlassTheme.label
            selectionColor: GlassTheme.selectedText
            selectedTextColor: color
            wrapMode: TextEdit.Wrap
            selectByMouse: true
            persistentSelection: true
            Component.onCompleted: text = root.notes
            onCursorRectangleChanged: {
                const top = y + cursorRectangle.y, bottom = top + cursorRectangle.height
                if (top < flick.contentY) flick.contentY = top
                else if (bottom > flick.contentY + flick.height) flick.contentY = bottom - flick.height
            }
        }
    }
}
