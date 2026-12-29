// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi
import WindowSystem.Internal

// What a bar asks goes to whoever has its tabs, and the tabs that a pointer
// carries over it from elsewhere come from there.
Item {
    id: root
    required property TabBarOwner owner
    required property TabBar bar
    Connections {
        target: root.bar
        function onChosen(tab: int) { root.owner.ask(TabBarOwner.Choose, tab) }
        function onCloseWanted(tab: int) { root.owner.ask(TabBarOwner.Close, tab) }
        function onDeletePressed(tab: int) { root.owner.ask(TabBarOwner.CloseByKey, tab) }
        function onMiddleClicked(tab: int) { root.owner.ask(TabBarOwner.MiddleClick, tab) }
        function onDoubleClicked(tab: int) { root.owner.ask(TabBarOwner.DoubleClick, tab) }
        function onUnpinWanted(tab: int) { root.owner.ask(TabBarOwner.Unpin, tab) }
        function onFolderClicked(folder: int) { root.owner.ask(TabBarOwner.FoldFolder, folder) }
        function onNewInFolderWanted(folder: int) { root.owner.ask(TabBarOwner.NewInFolder, folder) }
        function onNamed(tab: int, name: string) { root.owner.name(tab, name) }
        function onMenuWanted(tab: int, where: rect) { root.owner.ask(TabBarOwner.Menu, tab, where) }
        function onDetached(tab: int, at: point) { root.askAt(TabBarOwner.Detach, tab, at) }
        function onDropped(tab: int, before: int, pinned: bool, folder: int) { root.owner.drop(tab, before, pinned, folder) }
    }
    Connections {
        target: root.owner
        function onNamingWanted(tab: int) { root.bar.naming = tab }
        function onGuestCame(tab: int, global: point) { root.bar.flow.welcome(tab, root.inBar(global)) }
        function onGuestMoved(global: point) { root.bar.flow.carry(root.inBar(global)) }
        function onGuestDropped() { root.bar.flow.drop() }
        function onGuestLeft() { root.bar.flow.cancel() }
        function onScrolled(global: point, distance: real, smooth: bool) {
            if (root.bar.flow.scrollBy(distance, root.inBar(global), smooth)) root.owner.markScrolled()
        }
    }
    function inBar(global: point): point { return bar.flow.mapFromGlobal(global.x, global.y) }
    function askAt(what: int, tab: int, at: point) {
        const global = bar.mapToGlobal(at.x, at.y)
        owner.ask(what, tab, Qt.rect(global.x, global.y, 1, 1))
    }
}
