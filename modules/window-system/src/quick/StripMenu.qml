// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi
import WindowSystem.Internal

// The menu of the window: all titles, or one button for them.
ToolGroup {
    id: root
    required property StripItem strip
    readonly property MainMenu menu: strip.content as MainMenu
    readonly property real least: 32 * GlassTheme.unit
    readonly property real natural: Math.max(least, titles.implicitWidth) // All titles may be hidden.
    readonly property list<double> steps: [least, natural]
    readonly property int keep: 3
    readonly property bool folded: strip.place.width < 40 * GlassTheme.unit
    onFoldedChanged: menu.folded = folded
    Component.onCompleted: menu.folded = folded
    buttonHeight: height

    function open(title: int) {
        if (folded || title < 0) menu.open(title, root, face)
        else menu.open(title, entries.itemAt(title), null)
    }
    Connections {
        target: root.menu
        function onWanted(title: int) { root.open(title) }
        // With a menu open, the others are only a move of the pointer away.
        function onPointed(scene: point) {
            const at = titles.mapFromItem(null, scene)
            if (root.folded || at.y < 0 || at.y >= titles.height) return
            for (let title = 0; title < entries.count; ++title) {
                const entry = entries.itemAt(title)
                if (at.x < entry.x || at.x >= entry.x + entry.width) continue
                if (entry.enabled && title !== root.menu.opened) root.open(title)
            }
        }
    }

    // A press that stays opens it too, and can go on to a row.
    component Press: TapHandler {
        required property int title
        gesturePolicy: TapHandler.DragThreshold
        longPressThreshold: 0.25
        onTapped: root.open(title)
        onLongPressed: {
            root.opensHeld()
            root.open(title)
        }
    }
    signal opensHeld()
    component Entry: Item {
        id: entry
        required property var modelData
        required property int index
        readonly property bool lit: root.menu.opened === index || root.menu.selected === index
        objectName: modelData.id
        enabled: modelData.enabled
        width: Math.ceil(name.implicitWidth) + 22 * GlassTheme.unit
        implicitWidth: width
        height: root.height
        // Those at the end go first as it gets narrower.
        opacity: Math.max(0, Math.min(1, (root.width - x) / width * 2 - 1))
        Accessible.role: Accessible.MenuItem
        Accessible.name: name.plainText
        Accessible.expandable: true
        Accessible.expanded: root.menu.opened === index
        Accessible.onPressAction: root.open(index)
        RoundRect {
            anchors.fill: parent
            anchors.margins: 2 * GlassTheme.unit
            radius: height / 2
            color: GlassTheme.ink(entry.lit ? 0.13 : 0.07)
            visible: opacity > 0
            opacity: entry.lit || hover.hovered ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: GlassTheme.hoverFade } }
        }
        MenuTitle {
            id: name
            x: 11 * GlassTheme.unit
            height: parent.height
            title: entry.modelData.title
            showsAccessKey: root.menu.mnemonicsShown
            font: GlassTheme.fontOf(GlassTheme.Regular)
            color: entry.enabled ? GlassTheme.glassLabel : GlassTheme.disabledLabel
        }
        HoverHandler { id: hover }
        Press { title: entry.index }
    }
    Item {
        width: root.width
        height: root.height
        Row {
            id: titles
            height: parent.height
            enabled: !root.folded
            opacity: Math.max(0, Math.min(1, (root.width - 40 * GlassTheme.unit) / Math.max(1, root.natural - 60 * GlassTheme.unit)))
            visible: opacity > 0
            Repeater {
                id: entries
                model: root.menu.titles
                Entry {}
            }
        }
        Item {
            objectName: "MenuButton"
            width: root.least
            height: parent.height
            visible: opacity > 0
            enabled: root.folded
            opacity: Math.max(0, 1 - (root.width - root.least) / (50 * GlassTheme.unit))
            Accessible.role: Accessible.ButtonMenu
            Accessible.name: qsTranslate("WindowSystem", "Menu")
            Accessible.expandable: true
            Accessible.expanded: root.menu.opened >= 0
            Accessible.onPressAction: root.open(-1)
            RoundRect {
                anchors.fill: parent
                anchors.margins: 2 * GlassTheme.unit
                radius: height / 2
                color: GlassTheme.ink(0.07)
                visible: opacity > 0
                opacity: root.folded && (over.hovered || root.menu.selected >= 0) ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: GlassTheme.hoverFade } }
            }
            Symbol {
                anchors.centerIn: parent
                name: "more"
                size: 16 * GlassTheme.unit
                color: GlassTheme.glassLabel
            }
            HoverHandler { id: over }
            Press { title: -1 }
        }
    }
}
