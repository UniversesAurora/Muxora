import QtQuick

// Finds a text in the terminal that it lies over.
FocusScope {
    id: root
    required property QtObject find
    required property var texts
    required property var colors
    required property font bodyFont
    required property font titleFont
    required property font subtitleFont
    required property font monoFont
    required property real scale
    readonly property real controlHeight: Math.round(metrics.height + 8 * scale)
    // Its keys are not for the program in the terminal.
    readonly property var windowSystemContextKeys: ({contentCapturesKeys: false, terminalFocus: false})

    function edit(text: string) {
        if (text !== "")
            field.text = text
        field.forceActiveFocus()
        field.selectAll()
    }

    objectName: "TerminalFindBar"
    width: Math.min(row.implicitWidth + 12 * scale, parent ? parent.width - 16 * scale : 0)
    height: controlHeight + 12 * scale
    x: parent ? parent.width - width - 8 * scale : 0
    y: 8 * scale
    Keys.onEscapePressed: find.close()
    Keys.onReturnPressed: event => find.go(event.modifiers & Qt.ShiftModifier)
    Keys.onEnterPressed: event => find.go(event.modifiers & Qt.ShiftModifier)

    FontMetrics { id: metrics; font: root.bodyFont }
    Rectangle {
        anchors.fill: parent
        radius: 10 * root.scale
        color: root.colors.surface
        border.width: root.scale
        border.color: root.colors.border
        // What is under it belongs to the terminal.
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; hoverEnabled: true; onWheel: wheel => wheel.accepted = true }
    }
    Row {
        id: row
        x: 6 * root.scale
        y: 6 * root.scale
        spacing: 4 * root.scale
        PageField {
            id: field
            objectName: "TerminalFindText"
            look: root
            width: 200 * root.scale
            focus: true
            placeholderText: root.texts.find
            onTextChanged: root.find.search(text)
        }
        PageButton { objectName: "TerminalFindMatchCase"; look: root; sign: "Aa"; text: root.texts.matchCase; checked: root.find.matchCase; focusPolicy: Qt.TabFocus; onClicked: root.find.toggleMatchCase() }
        PageButton { objectName: "TerminalFindWholeWord"; look: root; sign: "ab"; font.underline: true; text: root.texts.wholeWord; checked: root.find.wholeWord; focusPolicy: Qt.TabFocus; onClicked: root.find.toggleWholeWord() }
        PageButton { objectName: "TerminalFindRegularExpression"; look: root; sign: ".*"; text: root.texts.regularExpression; checked: root.find.regularExpression; focusPolicy: Qt.TabFocus; onClicked: root.find.toggleRegularExpression() }
        Text {
            objectName: "TerminalFindResult"
            height: root.controlHeight
            width: Math.max(implicitWidth, 64 * root.scale)
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font: root.bodyFont
            color: root.colors.mutedText
            text: root.find.result
        }
        PageButton { objectName: "TerminalFindOlder"; look: root; drawing: "up"; text: root.texts.older; focusPolicy: Qt.TabFocus; onClicked: root.find.go(false) }
        PageButton { objectName: "TerminalFindNewer"; look: root; drawing: "down"; text: root.texts.newer; focusPolicy: Qt.TabFocus; onClicked: root.find.go(true) }
        PageButton { objectName: "TerminalFindClose"; look: root; drawing: "close"; text: root.texts.close; focusPolicy: Qt.TabFocus; onClicked: root.find.close() }
    }
}
