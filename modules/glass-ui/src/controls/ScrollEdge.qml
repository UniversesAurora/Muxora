// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// Put it over the end of a view that scrolls, with the controls that stay
// there on top. What scrolls out of the view goes on under it, blurred and
// faint. So the view lies right below, does not clip, and has items for as
// much more as this is high.
Item {
    id: root
    property Flickable view: null
    // With text right on it, such as the header of a table, less shows through.
    property bool strong: false
    visible: view !== null && view.visible && !view.atYBeginning

    // Measured in macOS 27.2: Finder and System Settings, scrolled.
    readonly property bool dark: GlassTheme.dark
    readonly property color wash: strong ? (dark ? Qt.rgba(0.153, 0.158, 0.178, 0.86) : Qt.rgba(1, 1, 1, 0.88))
        : dark ? Qt.rgba(0.169, 0.171, 0.187, 0.7) : Qt.rgba(1, 1, 1, 0.55)
    readonly property vector4d mixing: strong ? Qt.vector4d(0, 0, 1, 0) : dark ? Qt.vector4d(0.6, 0.4, 0, 0) : Qt.vector4d(0.4, 0.6, 0.7, 0)

    MouseArea { // The pointer is not for what lies under it.
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
    }
    LiveLayer {
        id: band
        sourceItem: root.visible ? root.view : null
        sourceRect: Qt.rect(0, -root.height, root.width, root.height)
        mipmap: true
        visible: false
    }
    ShaderEffect {
        anchors.fill: parent
        fragmentShader: "qrc:/glass-ui/shaders/scroll_edge.frag.qsb"
        property Item content: band
        property real nearRadius: 2 * GlassTheme.unit
        property real wideRadius: (root.strong ? 5.5 : 16) * GlassTheme.unit
        property real saturation: 1.25
        property size extent: Qt.size(root.width, root.height)
        property vector4d mixing: root.mixing
        property color ground: GlassTheme.window
        property color wash: root.wash
    }
    Rectangle {
        visible: !root.strong // The header has its own.
        y: parent.height - height
        width: parent.width
        height: 1 / Screen.devicePixelRatio
        color: GlassTheme.ink(root.dark ? 0.07 : 0.1)
    }
}
