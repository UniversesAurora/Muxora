// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// A text field with a magnifier that clears itself with Escape.
TextField {
    id: control
    implicitHeight: 28
    cornerRadius: height / 2
    leftPadding: 28
    rightPadding: button.visible ? 26 : 10
    placeholderText: qsTr("Search")
    Keys.onEscapePressed: event => {
        event.accepted = text.length > 0
        if (event.accepted) empty()
    }
    // As if its user had deleted the text.
    function empty() {
        clear()
        textEdited()
    }

    Mark {
        x: 10
        y: (control.height - height) / 2
        width: 12
        height: 12
        thickness: 1.4
        color: GlassTheme.secondaryLabel
        path: "M 0.8 0.42 A 0.38 0.38 0 1 1 0.04 0.42 A 0.38 0.38 0 1 1 0.8 0.42 M 0.69 0.69 L 0.96 0.96"
    }
    RoundRect {
        id: button
        anchors.right: parent.right
        anchors.rightMargin: 8
        y: (control.height - height) / 2
        width: 14
        height: 14
        radius: 7
        visible: control.length > 0 && control.enabled && !control.readOnly
        color: area.pressed ? GlassTheme.label : GlassTheme.secondaryLabel
        Accessible.role: Accessible.Button
        Accessible.name: qsTr("Clear")
        Accessible.onPressAction: control.empty()
        Mark {
            anchors.centerIn: parent
            anchors.alignWhenCentered: false
            width: 5
            height: 5
            thickness: 1.2
            color: GlassTheme.window
            path: "M 0 0 L 1 1 M 1 0 L 0 1"
        }
        MouseArea {
            id: area
            anchors.fill: parent
            anchors.margins: -4
            cursorShape: Qt.ArrowCursor
            onClicked: control.empty()
        }
    }
}
