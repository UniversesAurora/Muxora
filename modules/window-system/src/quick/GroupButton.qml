// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi
import WindowSystem.Internal

// One of the other buttons of a group of tabs.
ToolButton {
    id: button
    required property GroupItem owner
    property int asks: -1 // one of GroupItem.Ask
    implicitWidth: implicitHeight
    horizontalPadding: 0
    focusPolicy: Qt.NoFocus
    onClicked: if (asks >= 0) owner.ask(asks, 0, Qt.rect(mapToGlobal(0, 0).x, mapToGlobal(0, 0).y, width, height))
}
