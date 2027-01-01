// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// Put here what glass is to lie over: the glass itself goes on top, as a
// sibling. Backdrops nest, so that glass can lie over other glass. The items
// are drawn into a texture only while glass uses them.
BackdropItem {
    id: root
    default property alias content: contentItem.data
    // Nothing below shows, also where the content is not opaque: what is behind
    // the window does there, if that has an alpha channel.
    property bool replaces: false
    source: contentItem

    Item {
        id: contentItem
        anchors.fill: parent
        layer.enabled: root.used
        layer.smooth: true
        layer.effect: root.replaces ? plain : null
    }
    Component {
        id: plain
        ShaderEffect {
            property var source
            blending: false
        }
    }
}
