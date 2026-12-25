import QtQuick
import GlassUi

// Finds a text in the terminal that it lies over.
FocusScope {
    id: root
    required property QtObject find
    required property Item terminal
    readonly property real unit: GlassTheme.unit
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
    width: Math.min(row.implicitWidth + 16 * unit, parent ? parent.width - 20 * unit : 0)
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
            width: Math.min(200 * root.unit, root.width / 2)
            focus: true
            placeholderText: qsTranslate("Muxora", "Find")
            onTextChanged: root.find.search(text)
            Keys.onEscapePressed: root.find.close()
        }
        Item {
            width: 4 * root.unit
            height: 1
        }
        Option {
            objectName: "TerminalFindMatchCase"
            text: "Aa"
            tip: qsTranslate("Muxora", "Match case")
            checked: root.find.matchCase
            onClicked: root.find.toggleMatchCase()
        }
        Option {
            objectName: "TerminalFindWholeWord"
            text: "ab"
            font.underline: true
            tip: qsTranslate("Muxora", "Whole words only")
            checked: root.find.wholeWord
            onClicked: root.find.toggleWholeWord()
        }
        Option {
            objectName: "TerminalFindRegularExpression"
            text: ".*"
            tip: qsTranslate("Muxora", "Regular expression")
            checked: root.find.regularExpression
            onClicked: root.find.toggleRegularExpression()
        }
        Label {
            objectName: "TerminalFindResult"
            height: parent.height
            width: Math.max(implicitWidth, 64 * root.unit)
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
