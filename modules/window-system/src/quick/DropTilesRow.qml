// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi as Ui

// A row of commands as tiles.
Ui.DropTiles {
    id: control
    required property PopupMenu session
    required property MenuEntry entry
    objectName: entry.id
    component Tile: T.Action {
        required property int place
        readonly property MenuEntry entry: control.entry.tiles[place] ?? null
        text: entry?.label ?? ""
        icon.name: entry?.iconName ?? ""
        enabled: entry?.enabled ?? false
        onTriggered: entry.activate()
    }
    readonly property list<T.Action> places: [Tile { place: 0 }, Tile { place: 1 }, Tile { place: 2 }]
    actions: places.filter(tile => (tile as Tile).entry)
}
