// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Up to three actions beside each other in a DropMenu, each a symbol over its
// name, as iPadOS has them at the top of a menu. For more, put rows of them
// below each other. The numbers are those of iPadOS 27.3, in its points.
DropMenuItem {
    id: control
    property list<T.Action> actions
    // The one that the pointer or the keys are on.
    property int current: 0
    readonly property T.Action tileAction: actions[current] ?? null
    readonly property int index: {
        for (let at = 0; at < (menu?.count ?? 0); ++at)
            if (menu.itemAt(at) === control) return at
        return -1
    }
    // They reach up to the edge of the menu, and lines part them from what
    // follows.
    readonly property real above: index === 0 ? (menu?.padding ?? 0) : 0
    readonly property bool last: !(menu?.itemAt(index + 1) instanceof DropTiles)
    readonly property real side: -3 * point // of the first, from the rows
    readonly property real tileWidth: (width - 2 * side) / Math.max(1, actions.length)

    function aim(at: point) {
        const x = mapFromItem(null, at).x - side
        current = Math.max(0, Math.min(actions.length - 1, Math.floor(x / tileWidth)))
    }
    takesClicks: true // Qt would close the menu also where nothing can be chosen.
    function choose() { if (tileAction?.enabled) click() }
    function step(by: int): bool {
        const to = current + by
        if (to < 0 || to >= actions.length) return false
        current = to
        return true
    }

    text: tileAction?.text ?? ""
    lit: tileAction?.enabled ? Qt.rect(side + current * tileWidth + 2 * point, 10 * point - above, tileWidth - 4 * point, 48 * point) : Qt.rect(0, 0, 0, 0)
    implicitWidth: Math.ceil(actions.length * 64 * point)
    implicitHeight: 69 * point - above + (last ? 8 * point : 0)
    Accessible.role: Accessible.Grouping
    Accessible.name: ""
    onTriggered: tileAction?.trigger()
    Keys.onLeftPressed: event => event.accepted = step(-1)
    Keys.onRightPressed: event => event.accepted = step(1)

    background: RoundRect {
        x: control.lit.x
        y: control.lit.y
        width: control.lit.width
        height: control.lit.height
        radius: 10 * control.point
        visible: control.level === null && control.highlighted && control.lit.width > 0
        color: GlassTheme.accent
    }
    contentItem: Item {
        opacity: control.level?.rowsShown ?? 1
        Repeater {
            model: control.actions
            Item {
                id: tile
                required property T.Action modelData
                required property int index
                readonly property bool selectedHere: control.level === null && control.highlighted && index === control.current && modelData.enabled
                readonly property color ink: selectedHere ? GlassTheme.accentLabel
                    : modelData.enabled ? GlassTheme.dark ? "white" : "black" : GlassTheme.ink(GlassTheme.dark ? 0.4 : 0.3)
                x: control.side + index * control.tileWidth
                y: -control.above
                width: control.tileWidth
                height: 68 * control.point
                enabled: modelData.enabled
                Accessible.ignored: !(control.menu?.opened ?? true)
                Accessible.role: Accessible.Button
                Accessible.name: modelData.text
                function accessiblePressAction() { if (modelData.enabled) { control.current = index; control.click() } }
                Symbol {
                    x: (parent.width - width) / 2
                    y: 24.5 * control.point - height / 2
                    name: tile.modelData.icon.name
                    size: 20 * GlassTheme.unit
                    color: tile.ink
                }
                Text {
                    x: 3 * control.point
                    y: 38.5 * control.point
                    width: parent.width - 2 * x
                    text: tile.modelData.text
                    textFormat: Text.PlainText
                    font: GlassTheme.fontOf(GlassTheme.Small)
                    color: tile.ink
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                }
            }
        }
        Rectangle {
            x: 12 * control.point
            y: 68 * control.point - control.above
            width: parent.width - 2 * x
            height: 1
            color: GlassTheme.ink(control.menu?.contentItem?.lineOpacity ?? 0.1)
        }
    }
}
