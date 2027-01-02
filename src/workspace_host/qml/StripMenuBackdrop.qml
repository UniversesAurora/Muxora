import QtQuick
import GlassUi

// What is behind a menu that comes out of a button on a strip.
WindowContents {
    id: root
    required property DropMenu dropMenu
    readonly property Item menuItem: dropMenu.contentItem.parent
    readonly property real reach: 140 * GlassTheme.unit
    x: dropMenu.visible ? menuItem.x + dropMenu.span.x - reach : 0
    y: dropMenu.visible ? menuItem.y + dropMenu.span.y - reach : 0
    width: dropMenu.span.width + 2 * reach
    height: dropMenu.span.height + 2 * reach
}
