// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// In place of the name of a tab or folder in a TabBar, as Finder renames a
// file. Return and a press elsewhere take the name, Escape leaves the old one.
TextField {
    id: field
    required property TabShell shell
    required property string name
    readonly property TabBar bar: shell?.bar ?? null
    readonly property list<string> windowSystemKeyCapture: ["Escape"]
    property Item before: null // had the focus
    property bool over: false
    function begin() {
        forceActiveFocus(Qt.PopupFocusReason)
        if (text === name) selectAll() // Not what was typed since.
    }
    function end(takes: bool) {
        if (over || !bar) return
        over = true
        const asked = bar
        const tab = shell.tabId
        const name = text.trim()
        if (activeFocus) before?.forceActiveFocus()
        asked.naming = 0
        if (takes && name !== field.name) asked.named(tab, name)
    }
    controlSize: GlassTheme.Small
    cornerRadius: 5 * GlassTheme.unit
    leftPadding: 4 * GlassTheme.unit
    rightPadding: 4 * GlassTheme.unit
    Accessible.name: qsTr("Name")
    Component.onCompleted: {
        before = Window.activeFocusItem
        text = name
        begin()
    }
    // With the tab, or its folder is folded up.
    Component.onDestruction: if (!over && bar) bar.naming = 0
    // A new tab is hidden for a moment, and then loses the focus.
    onVisibleChanged: if (visible && !over) begin()
    onActiveFocusChanged: if (!activeFocus && visible) end(true)
    // What it has no use for is not for the bar either.
    Keys.priority: Keys.AfterItem
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) end(true)
        else if (event.key === Qt.Key_Escape) end(false)
        event.accepted = true
    }
}
