// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// A text field with a list of texts to pick from: a combo box.
TextField {
    id: control
    property var choices: []
    // What the field gets for each, if that is not what the list says.
    property var values: choices
    // One was picked, which the field shows now.
    signal picked(string text)

    rightPadding: button.width + 9 * GlassTheme.unit
    function openList() {
        list.minimumWidth = width
        ContextMenu.openAtItem(list, control)
    }
    Keys.onPressed: event => {
        event.accepted = event.key === Qt.Key_Down && button.visible
        if (event.accepted) openList()
    }

    RoundRect {
        id: button
        visible: control.enabled && !control.readOnly && control.choices.length > 0
        anchors.right: parent.right
        anchors.rightMargin: 4.5 * GlassTheme.unit
        y: (control.height - height) / 2
        width: 23 * GlassTheme.unit
        height: control.height - 7 * GlassTheme.unit
        radius: 4.5 * GlassTheme.unit
        color: GlassTheme.fill
        Accessible.role: Accessible.ButtonDropDown
        Accessible.name: control.Accessible.name
        Accessible.onPressAction: control.openList()
        Mark {
            anchors.centerIn: parent
            width: 7.5 * GlassTheme.unit
            height: 4 * GlassTheme.unit
            path: "M 0 0 L 0.5 1 L 1 0"
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.ArrowCursor
            onPressed: control.openList()
        }
    }
    Menu {
        id: list
        property real minimumWidth: 0
        width: Math.min(Math.max(implicitWidth, minimumWidth), available.width)
        Instantiator {
            model: control.choices
            delegate: MenuItem {
                required property string modelData
                required property int index
                text: modelData
                onTriggered: {
                    control.text = control.values[index]
                    control.picked(control.text)
                }
            }
            onObjectAdded: (index, object) => list.insertItem(index, object as T.MenuItem)
            onObjectRemoved: (index, object) => list.removeItem(object as T.MenuItem)
        }
    }
}
