// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi
import WindowSystem.Internal

// A click opens a tab of the usual kind, the right button or holding it the
// menu of all kinds.
ToolGroup {
    id: root
    required property GroupItem owner
    function menu() { owner.ask(GroupItem.NewTabMenu, 0, Qt.rect(mapToGlobal(0, 0).x, mapToGlobal(0, 0).y, width, height)) }
    buttonHeight: 28 * GlassTheme.unit
    ToolButton {
        objectName: "NewTabButton"
        icon.name: "add"
        implicitWidth: implicitHeight
        horizontalPadding: 0
        focusPolicy: Qt.NoFocus
        tip: qsTranslate("WindowSystem", "New tab")
        onClicked: root.owner.ask(GroupItem.NewTab)
        onPressAndHold: root.menu()
    }
    T.ContextMenu.onRequested: root.menu()
}
