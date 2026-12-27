// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi as Ui
import WindowSystem.Internal

// The first menu of a session that comes out of glass.
Ui.DropMenu {
    id: control
    required property PopupMenu session
    readonly property bool showing: link.showing
    hold: {
        for (let item = button; item; item = item.parent) if (item instanceof Ui.ToolGroup) return item.hold
        return null
    }
    delegate: DropMenuRow {
        session: control.session
        entry: subMenu ? (subMenu as DropSubmenuNode).entry : null
    }
    readonly property MenuSessionLink link: MenuSessionLink { menu: control; session: control.session; entry: null }
    backdrop: Ui.WindowContents {
        readonly property Item menuItem: control.contentItem.parent
        // So far submenus and the drops on the way reach.
        readonly property real reach: 260 * Ui.GlassTheme.unit
        user: control.button
        x: control.visible ? menuItem.x + control.span.x - reach : 0
        y: control.visible ? menuItem.y + control.span.y - reach : 0
        width: control.span.width + 2 * reach
        height: control.span.height + 2 * reach
    }
    function unfold(): void {
        // Towards the side of the window that has more room.
        alignRight = button.mapToItem(null, button.width / 2, 0).x > button.Window.width / 2
        show()
    }
    // While it is open the rest of the window hears nothing of the pointer,
    // but the other titles beside its own do.
    readonly property Item around: Item {
        parent: control.contentItem.parent
        z: -1
        visible: control.keepsButton && control.opened
        anchors.fill: parent
        anchors.margins: -1e4
        HoverHandler { onPointChanged: if (hovered) control.session.pointed(point.scenePosition) }
    }
}
