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
    // The same for a symbol.
    readonly property bool symbolColumn: {
        for (let index = 0; index < count; ++index)
            if (itemAt(index)?.icon?.name) return true
        return false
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
