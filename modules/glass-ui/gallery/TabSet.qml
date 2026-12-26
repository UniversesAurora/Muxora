// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The tabs that all bars of the page show.
QtObject {
    id: root
    property int current: 3
    property int next: 9
    readonly property ListModel list: ListModel {
        ListElement { tabId: 1; pinned: true; title: "web-01"; symbol: "server" }
        ListElement { tabId: 2; pinned: true; title: "数据库"; symbol: "drive" }
        ListElement { tabId: 3; pinned: false; title: "PowerShell"; symbol: "terminal" }
        ListElement { tabId: 4; pinned: false; title: "~/develop/muxora"; symbol: "terminal" }
        ListElement { tabId: 5; pinned: false; title: "git log"; symbol: "terminal" }
        ListElement { tabId: 6; pinned: false; title: "root@router: /etc/config"; symbol: "server" }
        ListElement { tabId: 7; pinned: false; title: "文件传输"; symbol: "transfers" }
        ListElement { tabId: 8; pinned: false; title: "nvim main.cpp"; symbol: "file" }
    }
    readonly property var currentTab: list.get(indexOf(current)) ?? null
    signal menuWanted(tab: int, pinned: bool)

    function indexOf(tab: int): int {
        for (let i = 0; i < list.count; ++i)
            if (list.get(i).tabId === tab) return i
        return -1
    }
    function pinnedCount(): int {
        let count = 0
        while (count < list.count && list.get(count).pinned) ++count
        return count
    }
    function add(title: string, symbol: string) {
        list.append({ tabId: next, pinned: false, title: title, symbol: symbol })
        current = next++
    }
    function close(tab: int) {
        const at = indexOf(tab)
        if (at < 0) return
        if (current === tab) current = (list.get(at + 1) ?? list.get(at - 1))?.tabId ?? 0
        list.remove(at)
    }
    function pin(tab: int, wanted: bool) {
        const to = pinnedCount() - (wanted ? 0 : 1)
        place(tab, to, wanted)
    }
    function place(tab: int, index: int, pinned: bool) {
        const at = indexOf(tab)
        list.setProperty(at, "pinned", pinned)
        if (at !== index) list.move(at, index, 1)
    }
    function step(by: int) { current = list.get((indexOf(current) + by + list.count) % list.count).tabId }
    function showMenu(tab: int) { menuWanted(tab, list.get(indexOf(tab)).pinned) }
}
