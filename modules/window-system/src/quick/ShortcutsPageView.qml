// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// The keyboard shortcuts: categories on the left as in System Settings, one
// line for each binding on the right as in the editor of VS Code. A double
// click opens the binding in a dialog.
FocusScope {
    id: root
    required property ShortcutsPageModel page
    readonly property real unit: GlassTheme.unit
    readonly property bool narrow: width < 640 * unit

    // A symbol after the keys, and what it says under the pointer.
    component Note: Item {
        id: sign
        required property string note
        property alias name: mark.name
        property alias filled: mark.filled
        property alias color: mark.color
        anchors.verticalCenter: parent.verticalCenter
        width: mark.x + mark.width
        height: mark.height
        Symbol {
            id: mark
            x: 6 * root.unit
            size: 13 * root.unit
        }
        Accessible.role: Accessible.StaticText
        Accessible.name: sign.note
        MouseArea {
            id: over
            anchors.fill: parent
            acceptedButtons: Qt.NoButton
            hoverEnabled: true
        }
        ToolTip {
            visible: over.containsMouse
            text: sign.note
        }
    }

    function find(query: string) {
        search.text = query
        recording.checked = false
    }
    function select(row: int) {
        root.page.current = row
        table.currentIndex = row
    }
    function selectTable() {
        if (table.count === 0) return
        if (table.currentIndex < 0) select(0)
        table.forceActiveFocus(Qt.TabFocusReason)
    }
    Connections {
        target: root.page
        function onUpdated() { table.currentIndex = root.page.current }
        function onStored(row: int) {
            root.select(row)
            table.showRow(row)
        }
    }
    Keys.onPressed: event => {
        event.accepted = event.matches(StandardKey.Find)
        if (!event.accepted) return
        recording.checked = false
        search.forceActiveFocus(Qt.ShortcutFocusReason)
        search.selectAll()
    }

    Rectangle {
        anchors.fill: parent
        color: GlassTheme.window
    }

    Rectangle {
        id: sidebar
        visible: !root.narrow
        width: root.narrow ? 0 : 180 * root.unit
        height: root.height
        color: Window.active ? GlassTheme.sidebar : GlassTheme.inactiveSidebar
        Rectangle {
            x: parent.width - width
            width: 1
            height: parent.height
            color: GlassTheme.ink(0.1)
        }
        ListView {
            id: categories
            objectName: "ShortcutCategories"
            anchors.fill: parent
            anchors.margins: 10 * root.unit
            clip: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds
            acceptedButtons: Qt.NoButton // Of the mouse; a finger scrolls.
            activeFocusOnTab: true
            keyNavigationEnabled: false
            model: root.page.categories
            currentIndex: root.page.category
            Keys.onUpPressed: root.page.category = Math.max(0, currentIndex - 1)
            Keys.onDownPressed: root.page.category = Math.min(count - 1, currentIndex + 1)
            T.ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                required property int index
                required property var modelData
                width: ListView.view.width
                implicitHeight: 28 * root.unit
                cornerRadius: 8 * root.unit
                text: modelData.title
                highlighted: ListView.isCurrentItem
                onClicked: {
                    categories.forceActiveFocus(Qt.MouseFocusReason)
                    root.page.category = index
                }
            }
        }
    }

    Item {
        id: content
        x: sidebar.width
        width: root.width - x
        height: root.height

        Toolbar {
            id: bar
            objectName: "ShortcutsBar"
            width: parent.width
            title: root.page.categories[root.page.category]?.title ?? ""
            ToolGroup {
                ToolButton {
                    objectName: "AddShortcut"
                    icon.name: "add"
                    tip: qsTranslate("WindowSystem", "Add Shortcut…")
                    enabled: table.currentIndex >= 0
                    onClicked: root.page.add(table.currentIndex)
                }
                ToolButton {
                    objectName: "EditShortcut"
                    separated: true
                    icon.name: "edit"
                    tip: qsTranslate("WindowSystem", "Edit Shortcut…")
                    enabled: table.currentIndex >= 0
                    onClicked: root.page.edit(table.currentIndex)
                }
                ToolButton {
                    objectName: "RemoveShortcut"
                    separated: true
                    icon.name: "trash"
                    tip: qsTranslate("WindowSystem", "Remove Shortcut")
                    enabled: table.currentEntry?.bound ?? false
                    onClicked: root.page.remove(table.currentIndex)
                }
            }
            ToolGroup {
                ToolButton {
                    id: recording
                    objectName: "RecordShortcutSearch"
                    icon.name: "keyboard"
                    checkable: true
                    tip: qsTranslate("WindowSystem", "Search by Typing the Keys")
                    onToggled: {
                        if (checked) {
                            keys.sequence = ""
                            keys.forceActiveFocus(Qt.OtherFocusReason)
                        } else search.forceActiveFocus(Qt.OtherFocusReason)
                    }
                }
                ToolButton {
                    objectName: "ShortcutOptions"
                    separated: true
                    icon.name: "more"
                    tip: qsTranslate("WindowSystem", "More")
                    onClicked: more.popup(this, 0, height + 4 * root.unit)
                    Menu {
                        id: more
                        MenuItem {
                            text: qsTranslate("WindowSystem", "Open keybindings.json")
                            enabled: root.page.hasFile
                            onTriggered: root.page.openFile()
                        }
                        MenuItem {
                            text: qsTranslate("WindowSystem", "Show Default Shortcuts")
                            onTriggered: root.page.showDefaults()
                        }
                    }
                }
            }
            Item {
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(110 * root.unit, Math.min(200 * root.unit, content.width - 320 * root.unit))
                height: search.implicitHeight
                SearchField {
                    id: search
                    backdrop: bar.ground
                    objectName: "ShortcutSearch"
                    anchors.fill: parent
                    visible: !recording.checked
                    focus: true
                    // Of all, as nothing would tell what a category leaves out.
                    onTextChanged: {
                        if (text !== "") root.page.category = 0
                        root.page.search(text)
                    }
                    onAccepted: root.selectTable()
                    Keys.onDownPressed: root.selectTable()
                }
                KeyField {
                    id: keys
                    objectName: "ShortcutSearchCapture"
                    anchors.fill: parent
                    visible: recording.checked
                    backdrop: bar.ground
                    cornerRadius: height / 2
                    Accessible.name: qsTranslate("WindowSystem", "Search by Typing the Keys")
                    onEdited: search.text = sequence ? '"' + displayText + '"' : ""
                    Keys.onEscapePressed: {
                        recording.checked = false
                        search.forceActiveFocus(Qt.OtherFocusReason)
                    }
                }
            }
        }

        Table {
            id: table
            objectName: "ShortcutTable"
            bar: bar
            y: bar.height
            width: parent.width
            height: parent.height - y
            model: root.page
            sortRole: root.page.sortRole
            sortDescending: root.page.sortDescending
            onSortRequested: (role, descending) => root.page.sort(role, descending)
            onSelectionRequested: index => root.page.current = index
            onActivated: index => root.page.edit(index)
            Keys.onDeletePressed: if (currentIndex >= 0) root.page.remove(currentIndex)
            Keys.onUpPressed: event => {
                event.accepted = currentIndex <= 0
                if (event.accepted) search.forceActiveFocus(Qt.BacktabFocusReason)
            }
            columns: [
                TableColumn {
                    title: qsTranslate("WindowSystem", "Command")
                    role: "title"
                    width: 220
                    minimumWidth: 100
                    fills: true
                    cell: TableCell {
                        id: command
                        trailing: Label {
                            height: parent.height
                            leftPadding: 8 * root.unit
                            // As much as the title leaves.
                            width: Math.min(implicitWidth, Math.max(0, command.width - command.label.implicitWidth))
                            visible: text !== ""
                            text: command.entry?.arguments ?? ""
                            color: command.accented ? GlassTheme.accentSecondaryLabel : GlassTheme.secondaryLabel
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                        }
                    }
                },
                TableColumn {
                    title: qsTranslate("WindowSystem", "Shortcut")
                    role: "shortcut"
                    width: 190
                    minimumWidth: 80
                    cell: TableCell {
                        id: shortcut
                        trailing: Row {
                            height: parent.height
                            Note {
                                visible: root.page.choosesPriority && (shortcut.entry?.priority ?? false)
                                name: "keyboard"
                                color: shortcut.accented ? GlassTheme.accentSecondaryLabel : GlassTheme.secondaryLabel
                                note: qsTranslate("WindowSystem", "Goes before the same shortcut of other programs.")
                            }
                            Note {
                                visible: shortcut.entry?.clash ?? false
                                name: "warning"
                                filled: true
                                color: shortcut.accented ? GlassTheme.accentLabel : GlassTheme.warning
                                note: qsTranslate("WindowSystem", "Another command has the same shortcut.")
                            }
                        }
                    }
                },
                TableColumn {
                    title: qsTranslate("WindowSystem", "When")
                    role: "when"
                    width: 150
                    fills: true
                    shown: content.width > 520 * root.unit
                },
                TableColumn {
                    title: qsTranslate("WindowSystem", "Source")
                    role: "source"
                    width: 80
                    shown: content.width > 400 * root.unit
                }
            ]
            menu: Menu {
                objectName: "ShortcutMenu"
                MenuItem {
                    objectName: "EditShortcutItem"
                    text: qsTranslate("WindowSystem", "Edit Shortcut…")
                    onTriggered: root.page.edit(table.currentIndex)
                }
                MenuItem {
                    text: qsTranslate("WindowSystem", "Add Shortcut…")
                    onTriggered: root.page.add(table.currentIndex)
                }
                MenuItem {
                    text: qsTranslate("WindowSystem", "Remove Shortcut")
                    enabled: table.currentEntry?.bound ?? false
                    onTriggered: root.page.remove(table.currentIndex)
                }
                MenuItem {
                    objectName: "ResetShortcutItem"
                    text: qsTranslate("WindowSystem", "Reset to Default")
                    enabled: table.currentEntry?.changed ?? false
                    onTriggered: root.page.reset(table.currentIndex)
                }
                MenuSeparator {}
                // Only where it is the user's choice; otherwise it tells how it is.
                MenuItem {
                    objectName: "ShortcutPriorityItem"
                    text: qsTranslate("WindowSystem", "Goes Before Other Programs")
                    checkable: true
                    checked: table.currentEntry?.priority ?? false
                    enabled: root.page.choosesPriority && (table.currentEntry?.bound ?? false)
                    onTriggered: root.page.togglePriority(table.currentIndex)
                }
                MenuItem {
                    objectName: "SameShortcutItem"
                    text: qsTranslate("WindowSystem", "Show Same Shortcuts")
                    enabled: table.currentEntry?.bound ?? false
                    onTriggered: root.find(root.page.sameKeys(table.currentIndex))
                }
                MenuSeparator {}
                MenuItem {
                    text: qsTranslate("WindowSystem", "Copy as JSON")
                    enabled: table.currentEntry?.bound ?? false
                    onTriggered: root.page.copyRule(table.currentIndex)
                }
                MenuItem {
                    text: qsTranslate("WindowSystem", "Copy Command ID")
                    onTriggered: root.page.copyCommand(table.currentIndex)
                }
            }
        }
        Label {
            objectName: "ShortcutsNothingFound"
            visible: table.count === 0
            anchors.horizontalCenter: table.horizontalCenter
            y: table.y + 48 * root.unit
            text: qsTranslate("WindowSystem", "No Results")
            color: GlassTheme.secondaryLabel
        }
    }
}
