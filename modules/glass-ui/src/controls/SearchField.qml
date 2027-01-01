// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// A text field with a magnifier that clears itself with Escape. In a toolbar it
// is of glass and as high as the groups of buttons.
TextField {
    id: control
    backdrop: (parent?.parent as Toolbar)?.ground ?? null
    implicitHeight: (backdrop ? 36 : 28) * GlassTheme.unit
    cornerRadius: height / 2
    leftPadding: 28 * GlassTheme.unit
    rightPadding: button.visible ? 26 * GlassTheme.unit : 10 * GlassTheme.unit
    placeholderText: qsTr("Search")
    Accessible.name: placeholderText
    readonly property bool clearable: length > 0 && enabled && !readOnly
    Keys.onEscapePressed: event => {
        event.accepted = clearable
        if (clearable) empty()
    }
    // As if its user had deleted the text.
    function empty() {
        clear()
        textEdited()
    }

    Mark {
        x: 10 * GlassTheme.unit
        y: (control.height - height) / 2
        width: 12 * GlassTheme.unit
        height: 12 * GlassTheme.unit
        thickness: 1.4 * GlassTheme.unit
        color: GlassTheme.secondaryLabel
        path: "M 0.8 0.42 A 0.38 0.38 0 1 1 0.04 0.42 A 0.38 0.38 0 1 1 0.8 0.42 M 0.69 0.69 L 0.96 0.96"
    }
    RoundRect {
        id: button
        anchors.right: parent.right
        anchors.rightMargin: 8 * GlassTheme.unit
        y: (control.height - height) / 2
        width: 14 * GlassTheme.unit
        height: 14 * GlassTheme.unit
        radius: 7 * GlassTheme.unit
        visible: control.clearable
        color: area.pressed ? GlassTheme.label : GlassTheme.secondaryLabel
        Accessible.role: Accessible.Button
        Accessible.name: qsTr("Clear")
        Accessible.onPressAction: control.empty()
        Mark {
            anchors.centerIn: parent
            anchors.alignWhenCentered: false
            width: 5 * GlassTheme.unit
            height: 5 * GlassTheme.unit
            thickness: 1.2 * GlassTheme.unit
            color: GlassTheme.window
            path: "M 0 0 L 1 1 M 1 0 L 0 1"
        }
        MouseArea {
            id: area
            anchors.fill: parent
            anchors.margins: -4 * GlassTheme.unit
            cursorShape: Qt.ArrowCursor
            onClicked: control.empty()
        }
    }
}
