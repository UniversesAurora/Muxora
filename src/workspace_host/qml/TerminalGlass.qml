import QtQuick
import GlassUi

// Glass behind something that lies over a part of the terminal and is a sibling
// of it. The terminal draws itself as always; only this part is drawn once more.
Item {
    id: root
    required property Item terminal
    property real radius: -1
    readonly property real margin: 10 * GlassTheme.unit

    anchors.fill: parent

    BackdropItem {
        id: behind
        anchors.fill: parent
        anchors.margins: -root.margin
        source: part
        ShaderEffectSource {
            id: part
            anchors.fill: parent
            opacity: 0
            // Given a source before it is in a window, it counts itself twice as
            // a user of that window and leaves it once: the source would keep
            // pointing to the window for ever.
            sourceItem: Window.window ? root.terminal : null
            sourceRect: Qt.rect(root.parent.x - root.margin, root.parent.y - root.margin, width, height)
        }
    }
    Glass {
        anchors.fill: parent
        backdrop: behind
        material: GlassMaterial.Keyboard
        radius: root.radius
        dark: GlassTheme.dark
        opaqueness: GlassTheme.opaqueness
        unit: GlassTheme.unit
    }
}
