// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

T.Menu {
    id: control
    property BackdropItem backdrop
    // The titles leave room for a check mark once an item can have one.
    readonly property bool checkColumn: {
        for (let index = 0; index < count; ++index)
            if (itemAt(index)?.checkable) return true
        return false
    }
    // For a symbol only those do that stand together with an item that has one,
    // without a separator between them.
    readonly property list<Item> besideSymbols: {
        const result = []
        let section = []
        for (let index = 0; index <= count; ++index) {
            const item = itemAt(index)
            if (item && !(item instanceof T.MenuSeparator)) {
                section.push(item)
                continue
            }
            if (section.some(other => other.icon?.name)) result.push(...section)
            section = []
        }
        return result
    }
    // The item just chosen, which blinks before the menu fades.
    property Item chosen: null

    font: GlassTheme.fontOf(GlassTheme.Regular)
    implicitWidth: contentItem.implicitWidth + 2 * padding
    implicitHeight: contentItem.implicitHeight + 2 * padding
    padding: 5
    margins: 4
    overlap: 5
    delegate: MenuItem {}
    onAboutToShow: chosen = null

    contentItem: MenuList {
        open: control.opened
        titleColumn: control.checkColumn ? 25 : 11
        opacity: panel.ready ? 1 : 0
        implicitWidth: {
            let widest = 0
            for (let index = 0; index < control.count; ++index)
                widest = Math.max(widest, control.itemAt(index)?.implicitWidth ?? 0)
            return widest
        }
        model: control.contentModel
        currentIndex: control.currentIndex
    }
    topInset: -panel.room
    bottomInset: -panel.room
    leftInset: -panel.room
    rightInset: -panel.room
    background: GlassPanel {
        id: panel
        backdrop: control.backdrop
        inWindow: control.popupType === T.Popup.Window
    }

    // Menus are there at once and only fade away.
    enter: Transition { PropertyAction { property: "opacity"; value: 1 } }
    exit: MenuFade { chosen: control.chosen }
}
