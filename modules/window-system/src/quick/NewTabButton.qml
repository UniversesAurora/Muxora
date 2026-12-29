// SPDX-License-Identifier: MIT
import QtQuick
import QtQml.Models
import QtQuick.Templates as T
import GlassUi
import WindowSystem.Internal

// A click opens a tab of the usual kind. Holding it makes the menu of all kinds
// come out of it as on iPadOS; right-click or keyboard opens a normal context menu.
ToolGroup {
    id: root
    required property GroupItem owner
    function openDropMenu() {
        owner.ask(GroupItem.Kinds)
        if (owner.kinds.length === 0) return
        // Towards the side of the window that has more room.
        kinds.alignRight = mapToItem(null, width / 2, 0).x > Window.width / 2
        kinds.show()
    }
    function openContextMenu(globalPos: point, anchorRect: rect, byKeyboard: bool) {
        owner.ask(GroupItem.Kinds)
        if (owner.kinds.length === 0) return
        ContextMenu.open(contextKinds, root, globalPos, anchorRect, byKeyboard)
    }
    function updateBusy() { root.owner.busy = kinds.visible || contextKinds.visible }
    buttonHeight: 28 * GlassTheme.unit
    ToolButton {
        objectName: "NewTabButton"
        icon.name: "add"
        implicitWidth: implicitHeight
        horizontalPadding: 0
        focusPolicy: Qt.NoFocus
        tip: qsTranslate("WindowSystem", "New tab")
        onClicked: root.owner.ask(GroupItem.NewTab)
        onPressAndHold: root.openDropMenu()
    }
    ContextMenu.onRequested: (globalPos, anchorRect, byKeyboard) => root.openContextMenu(globalPos, anchorRect, byKeyboard)

    DropMenu {
        id: kinds
        objectName: "NewTabMenu"
        button: root
        backdrop: contents
        onVisibleChanged: root.updateBusy()
        Instantiator {
            model: root.owner.kinds
            delegate: DelegateChooser {
                role: "separator"
                DelegateChoice { roleValue: true; MenuSeparator {} }
                DelegateChoice {
                    DropMenuItem {
                        required property var modelData
                        objectName: modelData.id
                        text: modelData.title
                        icon.name: modelData.icon
                        enabled: modelData.enabled
                        onTriggered: root.owner.newTab(modelData.id)
                    }
                }
            }
            onObjectAdded: (index, object) => kinds.insertItem(index, object)
            onObjectRemoved: (index, object) => kinds.removeItem(object)
        }
    }
    Menu {
        id: contextKinds
        objectName: "NewTabContextMenu"
        onVisibleChanged: root.updateBusy()
        Instantiator {
            model: root.owner.kinds
            delegate: DelegateChooser {
                role: "separator"
                DelegateChoice { roleValue: true; MenuSeparator {} }
                DelegateChoice {
                    MenuItem {
                        required property var modelData
                        objectName: modelData.id
                        text: modelData.title
                        icon.name: modelData.icon
                        enabled: modelData.enabled
                        onTriggered: root.owner.newTab(modelData.id)
                    }
                }
            }
            onObjectAdded: (index, object) => contextKinds.insertItem(index, object)
            onObjectRemoved: (index, object) => contextKinds.removeItem(object)
        }
    }
    // Around the menu.
    WindowContents {
        id: contents
        user: root
        readonly property real reach: 140 * GlassTheme.unit
        readonly property Item menuItem: kinds.contentItem.parent
        x: kinds.visible ? menuItem.x - reach : 0
        y: kinds.visible ? menuItem.y - reach : 0
        width: kinds.width + 2 * reach
        height: kinds.height + 2 * reach
    }
}
