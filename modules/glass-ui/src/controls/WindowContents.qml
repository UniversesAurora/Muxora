// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// For glass that comes up over anything the window shows, such as a menu out of
// a button. It lies in the content item of the window, over the part that the
// glass needs; other popups are not seen through it.
BackdropItem {
    id: root
    // In the window: what the menu comes out of, or the glass itself.
    required property Item user
    // Glass that is not in a popup shows only what lies below the part of the
    // window that it is in: what is above may be such glass itself, and the two
    // would show each other.
    property bool inPopup: true
    function below(items: list<Item>): list<Item> {
        let own = user
        while (own && own.parent !== parent) own = own.parent
        const at = items.indexOf(own)
        return items.filter((item, index) => item.z < own?.z || (item.z === own?.z && index < at))
    }
    // It leaves a window only for another one: what goes along with it in the
    // window is still on its way out when that is told.
    readonly property Item place: user.Window.contentItem
    onPlaceChanged: if (place) parent = place
    z: -1
    source: Item {
        id: picture
        parent: root
        anchors.fill: parent
        layer.enabled: root.used
        layer.smooth: true
        visible: root.used
        opacity: 0 // Only in the texture.
        Rectangle { anchors.fill: parent; color: GlassTheme.window }
        Repeater {
            // Not what other such glass lies over: each would show the other.
            // One that is being destroyed is null.
            model: {
                if (!root.used || !root.parent) return []
                const items = Array.from(root.parent.children).filter(item => item && !(item instanceof WindowContents) && item !== T.Overlay.overlay)
                return root.inPopup ? items : root.below(items)
            }
            LiveLayer {
                required property Item modelData
                sourceItem: modelData
                sourceRect: Qt.rect(root.x - modelData.x, root.y - modelData.y, root.width, root.height)
                anchors.fill: parent
                z: modelData.z
                visible: modelData.visible
            }
        }
    }
}
