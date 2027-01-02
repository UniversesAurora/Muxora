import QtQuick
import QtQuick.Templates as T
import GlassUi

// A button for each snippet of a group that is for the terminal in front. The
// left end says which group. Those without room are in the menu at the right.
Item {
    id: root
    required property QtObject bar
    readonly property real unit: GlassTheme.unit
    readonly property real gap: 2 * unit
    readonly property real space: 4 * unit
    readonly property real room: adder.x - buttons.x - space
    // How many have room, with the button for the others if it takes one.
    readonly property int fitting: {
        const widths = []
        let sum = 0
        for (let index = 0; index < items.count; ++index) {
            sum += (items.itemAt(index)?.width ?? 0) + (index > 0 ? space : 0)
            widths.push(sum)
        }
        if (sum <= room) return items.count
        return widths.filter(width => width + space + more.width <= room).length
    }
    function groupName(group: string): string { return group || qsTranslate("Muxora", "All snippets") }

    clip: true
    implicitWidth: 260 * unit
    implicitHeight: 28 * unit

    StripButton {
        id: group
        objectName: "SnippetGroup"
        x: root.gap
        y: root.gap
        width: Math.min(implicitWidth, 140 * root.unit)
        text: root.groupName(root.bar.group)
        icon.name: "code"
        opensMenu: true
        Accessible.description: qsTranslate("Muxora", "Which snippets are shown")
        onClicked: groupMenu.show()
        DropMenu {
            id: groupMenu
            button: group
            keepsButton: true
            backdrop: behindGroups
            onAboutToShow: {
                for (let row = 0; row < groups.count; ++row)
                    ControlValue.set(groups.objectAt(row), "checked", root.bar.groups[row] === root.bar.group)
            }
            Instantiator {
                id: groups
                model: root.bar.groups
                delegate: DropMenuItem {
                    required property string modelData
                    objectName: "SnippetGroup/" + modelData
                    text: root.groupName(modelData)
                    checkable: true
                    onTriggered: root.bar.group = modelData
                }
                onObjectAdded: (index, object) => groupMenu.insertItem(index, object as T.MenuItem)
                onObjectRemoved: (index, object) => groupMenu.removeItem(object as T.MenuItem)
            }
        }
    }
    StripMenuBackdrop {
        id: behindGroups
        user: root
        dropMenu: groupMenu
    }

    Row {
        id: buttons
        x: group.x + group.width + root.space
        y: root.gap
        spacing: root.space
        Repeater {
            id: items
            model: root.bar.snippets
            StripButton {
                id: button
                required property var modelData
                required property int index
                objectName: "Snippet/" + modelData.name
                width: Math.min(implicitWidth, 160 * root.unit)
                visible: index < root.fitting
                text: modelData.name
                opacity: root.bar.hasTerminal ? 1 : 0.4
                Accessible.description: modelData.text
                onClicked: root.bar.send(modelData.path)
                ContextMenu.onRequested: (globalPos, anchorRect, byKeyboard) => {
                    rowMenu.path = modelData.path
                    ContextMenu.open(rowMenu, button, globalPos, anchorRect, byKeyboard)
                }
                ToolTip {
                    visible: button.hovered && !button.down
                    text: button.modelData.tip
                }
            }
        }
    }
    Menu {
        id: rowMenu
        objectName: "SnippetMenu"
        property string path
        MenuItem {
            objectName: "SnippetSend"
            text: qsTranslate("Muxora", "Send")
            enabled: root.bar.hasTerminal
            onTriggered: root.bar.send(rowMenu.path)
        }
        MenuItem {
            objectName: "SnippetInsert"
            text: qsTranslate("Muxora", "Insert without Enter")
            enabled: root.bar.hasTerminal
            onTriggered: root.bar.send(rowMenu.path, false)
        }
        MenuSeparator {}
        MenuItem {
            objectName: "SnippetEdit"
            text: qsTranslate("Muxora", "Edit…")
            onTriggered: root.bar.edit(rowMenu.path)
        }
        MenuItem {
            objectName: "SnippetRemove"
            text: qsTranslate("Muxora", "Delete…")
            onTriggered: root.bar.remove(rowMenu.path)
        }
    }

    StripButton {
        id: more
        objectName: "SnippetsMore"
        // After the last one with room.
        x: buttons.x + (root.fitting > 0 ? (items.itemAt(root.fitting - 1)?.x ?? 0) + (items.itemAt(root.fitting - 1)?.width ?? 0) + root.space : 0)
        y: root.gap
        visible: root.fitting < items.count
        text: qsTranslate("Muxora", "%n more", "", items.count - root.fitting)
        opensMenu: true
        onClicked: {
            moreMenu.listed = root.bar.snippets.slice(root.fitting)
            moreMenu.show()
        }
        DropMenu {
            id: moreMenu
            property var listed: []
            button: more
            keepsButton: true
            backdrop: behindMore
            Instantiator {
                model: moreMenu.listed
                delegate: DropMenuItem {
                    required property var modelData
                    required property int index
                    objectName: "SnippetsMore/" + modelData.name
                    text: modelData.name
                    shortcut: modelData.keys
                    enabled: root.bar.hasTerminal
                    onTriggered: root.bar.send(modelData.path)
                }
                onObjectAdded: (index, object) => moreMenu.insertItem(index, object as T.MenuItem)
                onObjectRemoved: (index, object) => moreMenu.removeItem(object as T.MenuItem)
            }
        }
    }
    StripMenuBackdrop {
        id: behindMore
        user: root
        dropMenu: moreMenu
    }

    StripButton {
        id: adder
        objectName: "SnippetAdd"
        x: root.width - width - root.gap
        y: root.gap
        width: height
        text: qsTranslate("Muxora", "Add snippet…")
        onClicked: root.bar.add()
        contentItem: Item {
            Symbol {
                anchors.centerIn: parent
                name: "add"
                size: 14 * root.unit
                color: GlassTheme.glassLabel
            }
        }
        ToolTip {
            visible: adder.hovered
            text: adder.text
        }
    }
}
