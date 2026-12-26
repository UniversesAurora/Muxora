// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The tabs that all bars of the page show.
QtObject {
    id: root
    property int current: 3
    property int next: 9
    readonly property ListModel pinned: ListModel {
        ListElement { tabId: 1; title: "web-01"; symbol: "server" }
        ListElement { tabId: 2; title: "数据库"; symbol: "drive" }
    }
    readonly property ListModel open: ListModel {
        ListElement { tabId: 3; title: "PowerShell"; symbol: "terminal" }
        ListElement { tabId: 4; title: "~/develop/muxora"; symbol: "terminal" }
        ListElement { tabId: 5; title: "git log"; symbol: "terminal" }
        ListElement { tabId: 6; title: "root@router: /etc/config"; symbol: "server" }
        ListElement { tabId: 7; title: "文件传输"; symbol: "transfers" }
        ListElement { tabId: 8; title: "nvim main.cpp"; symbol: "file" }
    }
    readonly property var currentTab: {
        for (const list of [pinned, open])
            for (let i = 0; i < list.count; ++i)
                if (list.get(i).tabId === current) return list.get(i)
        return null
    }
    signal menuWanted(tab: int, pinnedTab: bool)

    function add(title: string, symbol: string) {
        open.append({ tabId: next, title: title, symbol: symbol })
        current = next++
    }
    function close(tab: int) {
        for (const list of [pinned, open]) {
            for (let i = 0; i < list.count; ++i) {
                if (list.get(i).tabId !== tab) continue
                if (current === tab) {
                    const other = list.get(i + 1) ?? list.get(i - 1) ?? (list === open ? pinned : open).get(0)
                    current = other?.tabId ?? 0
                }
                list.remove(i)
                return
            }
        }
    }
    function pin(tab: int, wanted: bool) {
        const from = wanted ? open : pinned
        const to = wanted ? pinned : open
        for (let i = 0; i < from.count; ++i) {
            if (from.get(i).tabId !== tab) continue
            const moved = { tabId: tab, title: from.get(i).title, symbol: from.get(i).symbol }
            from.remove(i)
            if (wanted) to.append(moved)
            else to.insert(0, moved)
            return
        }
    }
    function showMenu(tab: int, pinnedTab: bool) { menuWanted(tab, pinnedTab) }
}
