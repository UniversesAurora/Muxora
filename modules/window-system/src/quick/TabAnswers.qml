// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi
import WindowSystem.Internal

// What a bar asks goes to its group, and the tabs that a pointer carries over
// it from elsewhere come from there.
Item {
    id: root
    required property GroupItem group
    required property TabBar bar
    Connections {
        target: root.bar
        function onChosen(tab: int) { root.group.ask(GroupItem.Choose, tab) }
        function onCloseWanted(tab: int) { root.group.ask(GroupItem.Close, tab) }
        function onMiddleClicked(tab: int) { root.group.ask(GroupItem.MiddleClick, tab) }
        function onUnpinWanted(tab: int) { root.group.ask(GroupItem.Unpin, tab) }
        function onFolderClicked(folder: int) { root.group.ask(GroupItem.FoldFolder, folder) }
        function onNewInFolderWanted(folder: int) { root.group.ask(GroupItem.NewInFolder, folder) }
        function onNamed(tab: int, name: string) { root.group.name(tab, name) }
        function onMenuWanted(tab: int, at: point) { root.askAt(GroupItem.Menu, tab, at) }
        function onDetached(tab: int, at: point) { root.askAt(GroupItem.Detach, tab, at) }
        function onDropped(tab: int, before: int, pinned: bool, folder: int) { root.group.drop(tab, before, pinned, folder) }
    }
    Connections {
        target: root.group
        function onNamingWanted(tab: int) { root.bar.naming = tab }
        function onGuestCame(tab: int, global: point) { root.bar.flow.welcome(tab, root.inBar(global)) }
        function onGuestMoved(global: point) { root.bar.flow.carry(root.inBar(global)) }
        function onGuestDropped() { root.bar.flow.drop() }
        function onGuestLeft() { root.bar.flow.cancel() }
        function onScrolled(global: point, distance: real, smooth: bool) { root.bar.flow.scrollBy(distance, root.inBar(global), smooth) }
    }
    function inBar(global: point): point { return bar.flow.mapFromGlobal(global.x, global.y) }
    function askAt(what: int, tab: int, at: point) {
        const global = bar.mapToGlobal(at.x, at.y)
        group.ask(what, tab, Qt.rect(global.x, global.y, 1, 1))
    }
}
