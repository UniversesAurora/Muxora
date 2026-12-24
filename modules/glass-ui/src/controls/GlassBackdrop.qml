// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// Put here what glass is to lie over: the glass itself goes on top, as a
// sibling. Backdrops nest, so that glass can lie over other glass. The items
// are drawn into a texture only while glass uses them.
BackdropItem {
    id: root
    default property alias content: contentItem.data
    source: contentItem

    Item {
        id: contentItem
        anchors.fill: parent
        layer.enabled: root.used
        layer.smooth: true
    }
}
