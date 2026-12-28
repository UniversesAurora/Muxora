import QtQuick
import GlassUi

// Finds a text in the terminal that it lies over.
FocusScope {
    id: root
    required property QtObject find
    required property Item terminal
    readonly property real unit: GlassTheme.unit
    readonly property real room: (parent?.width ?? 0) - 20 * unit
    // First how much was found goes, then how to search, as in VS Code.
    readonly property bool narrow: room < 360 * unit
    readonly property bool narrowest: room < 285 * unit
    // Its keys are not for the program in the terminal.
    readonly property var windowSystemContextKeys: ({contentCapturesKeys: false, terminalFocus: false})

    function edit(text: string) {
        if (text !== "")
            field.text = text
        field.forceActiveFocus()
        field.selectAll()
    }

    function show(text: string) {
        field.text = text
    }

    objectName: "TerminalFindBar"
    width: Math.min(row.implicitWidth + 16 * unit, room)
    height: 44 * unit
    x: parent ? parent.width - width - 10 * unit : 0
    y: 10 * unit
    Keys.onEscapePressed: find.close()
    Keys.onReturnPressed: event => find.accept(event.modifiers & Qt.ShiftModifier)
    Keys.onEnterPressed: event => find.accept(event.modifiers & Qt.ShiftModifier)

    TerminalGlass { terminal: root.terminal }
    // What is under it belongs to the terminal.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
        onWheel: wheel => wheel.accepted = true
    }
    component Option: ToolButton {
        anchors.verticalCenter: parent?.verticalCenter
        horizontalPadding: 6 * root.unit
        focusPolicy: Qt.TabFocus
    }
    Row {
        id: row
        x: 8 * root.unit
        height: parent.height
        spacing: 2 * root.unit
        SearchField {
            id: field
            objectName: "TerminalFindText"
            anchors.verticalCenter: parent.verticalCenter
            width: Math.max(60 * root.unit, Math.min(200 * root.unit, root.room - (root.narrowest ? 110 : root.narrow ? 225 : 300) * root.unit))
            focus: true
            placeholderText: qsTranslate("Muxora", "Find")
            onTextChanged: root.find.search(text)
            Keys.onEscapePressed: root.find.close()
            ToolTip {
                visible: root.narrow && field.hovered && text !== ""
                text: root.find.result
            }
        }
        Item {
            visible: !root.narrow
            width: 4 * root.unit
            height: 1
        }
        Option {
            objectName: "TerminalFindMatchCase"
            visible: !root.narrowest
            text: "Aa"
            tip: qsTranslate("Muxora", "Match case")
            checked: root.find.matchCase
            onClicked: root.find.toggleMatchCase()
        }
        Option {
            objectName: "TerminalFindWholeWord"
            visible: !root.narrowest
            text: "ab"
            font.underline: true
            tip: qsTranslate("Muxora", "Whole words only")
            checked: root.find.wholeWord
            onClicked: root.find.toggleWholeWord()
        }
        Option {
            objectName: "TerminalFindRegularExpression"
            visible: !root.narrowest
            text: ".*"
            tip: qsTranslate("Muxora", "Regular expression")
            checked: root.find.regularExpression
            onClicked: root.find.toggleRegularExpression()
        }
        Label {
            objectName: "TerminalFindResult"
            height: parent.height
            visible: !root.narrow
            // Why it is no expression can be long.
            width: Math.max(64 * root.unit, Math.min(implicitWidth, 130 * root.unit))
            elide: Text.ElideRight
            leftPadding: 6 * root.unit
            rightPadding: 6 * root.unit
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            color: GlassTheme.glassLabel
            text: root.find.result
        }
        Option {
            objectName: "TerminalFindOlder"
            icon.name: "up"
            tip: qsTranslate("Muxora", "Go to the next place found above")
            onClicked: root.find.go(false)
        }
        Option {
            objectName: "TerminalFindNewer"
            icon.name: "down"
            tip: qsTranslate("Muxora", "Go to the next place found below")
            onClicked: root.find.go(true)
        }
        Option {
            objectName: "TerminalFindClose"
            icon.name: "close"
            tip: qsTranslate("Muxora", "Close")
            onClicked: root.find.close()
        }
    }
}
