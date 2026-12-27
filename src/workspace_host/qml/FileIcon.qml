import QtQuick
import GlassUi

// A file's system icon, or the application's folder symbol for a folder.
// While an uncached file icon is fetched on a background thread the slot stays
// blank at its final size so rows do not jump.
Item {
    id: root
    property string name
    property bool folder: false
    property string localPath
    property bool thumbnail: false
    property double modified: 0
    property real size: 16 * GlassTheme.unit
    property bool accented: false

    width: size
    height: size
    Accessible.ignored: true

    Symbol {
        visible: root.folder
        name: "folder"
        shaded: true
        size: root.size
        color: root.accented ? GlassTheme.accentLabel : GlassTheme.accent
    }

    Image {
        anchors.fill: parent
        visible: !root.folder
        source: root.folder || root.name === "" ? ""
            : root.thumbnail ? FileIcons.thumbnailUrl(root.name, root.localPath, Math.trunc(root.modified))
            : FileIcons.url(root.name, root.localPath)
        // Logical pixels: QQuickImageBase multiplies sourceSize by the window's
        // devicePixelRatio for requestedSize and reloads when DPR changes.
        sourceSize: Qt.size(Math.max(1, Math.round(root.size)), Math.max(1, Math.round(root.size)))
        fillMode: Image.PreserveAspectFit
        smooth: true
        Accessible.ignored: true
    }
}
