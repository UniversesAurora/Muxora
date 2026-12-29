// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi as Ui

Ui.MenuItem {
    id: control
    required property PopupMenu session
    required property MenuEntry entry
    readonly property bool shown: entry?.visible ?? false
    readonly property var actions: entry?.rowActions ?? []
    objectName: entry?.id ?? ""
    // The title of a tab is not a text of ours: what looks like an access key
    // there is none.
    text: !entry ? "" : entry.literal ? entry.title.replace(/&/g, "&&") : entry.title
    shortcut: entry?.shortcut ?? ""
    showsAccessKey: session.mnemonicsShown
    icon.name: entry?.iconName ?? ""
    icon.color: entry?.marker ?? "transparent"
    visible: shown
    // Qt Menu's arrow navigation skips disabled rows, including retained
    // rows that are currently hidden by their command state.
    enabled: shown && entry.enabled
    checkable: entry?.checkable ?? false
    checked: entry?.checked ?? false
    implicitWidth: !shown ? 0 : entry.literal ? Math.min(Math.max(naturalWidth, 220 * Ui.GlassTheme.unit), 420 * Ui.GlassTheme.unit) : other.item ? Math.max(naturalWidth, widthFor(other.item.titleWidth, other.item.keysWidth)) : naturalWidth
    implicitHeight: shown ? 24 * Ui.GlassTheme.unit : 0
    endRoom: actions.length * 24 * Ui.GlassTheme.unit
    hasCustomToolTip: (entry?.tooltip ?? "") !== ""
    onTriggered: {
        if (subMenu) session.prepareSubmenu(subMenu) // An access key opens it without pointing at it.
        if (entry) entry.activate()
    }

    Repeater {
        model: control.actions
        Ui.IconButton {
            required property var modelData
            required property int index
            objectName: modelData.id
            x: control.width - (control.actions.length - index) * 24 * Ui.GlassTheme.unit - 4 * Ui.GlassTheme.unit
            y: (control.height - height) / 2
            visible: !modelData.hoverOnly || control.lit
            icon.name: modelData.iconName
            size: 12 * Ui.GlassTheme.unit
            tip: modelData.tooltip
            accented: control.lit
            onClicked: control.entry.activateAction(modelData.id)
        }
    }
    Loader {
        id: other
        active: (control.entry?.otherTitle ?? "") !== ""
        sourceComponent: OtherTitle { entry: control.entry; font: control.font }
    }
    Loader {
        active: control.lit && (control.entry?.tooltip ?? "") !== ""
        sourceComponent: Ui.ToolTip {
            parent: control
            popupType: Ui.ToolTip.Window
            text: control.entry.tooltip
            visible: true
        }
    }
}
