// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
import QtQuick.Templates as T
import GlassUi

// What a popup lies on: glass over the backdrop, or a plain panel without
// one. In a window of its own the glass lies over what is behind the window.
Item {
    id: root
    property BackdropItem backdrop
    property int material: GlassMaterial.Menu
    property real cornerRadius: 12 * GlassTheme.unit
    property color veil: "transparent"
    // Of the pointer of a popover; see Glass.
    property var arrowTip: null
    // Whether the popup is a window of its own, and the room that it then
    // needs around the panel for the shadow: the negative of its insets.
    property bool inWindow: false
    // Then also the popup.
    property T.Popup popup
    property bool above: false // See PopupWindow.
    // For a press that was made before that window came.
    signal heldMoved(at: point)
    signal letGo()
    // How large the popup can be.
    readonly property size available: {
        if (inWindow) return (ownWindow.item as PopupWindow)?.available ?? Qt.size(1e6, 1e6)
        const over = T.Overlay.overlay
        const margins = 2 * Math.max(0, popup?.margins ?? 0)
        return over ? Qt.size(over.width - margins, over.height - margins) : Qt.size(1e6, 1e6)
    }
    readonly property real room: inWindow ? Math.round(48 * GlassTheme.unit) : 0
    // Until then, what lies on the panel has to wait.
    readonly property bool ready: !inWindow || (behind.item as WindowBackdrop)?.ready === true

    readonly property BackdropItem under: !inWindow ? backdrop
        : (behind.item as WindowBackdrop)?.available ? behind.item as WindowBackdrop : null

    Loader {
        id: ownWindow
        active: root.inWindow && root.popup !== null
        sourceComponent: PopupWindow {
            popup: root.popup
            above: root.above
            ready: root.ready
            onHeldMoved: at => root.heldMoved(at)
            onLetGo: root.letGo()
        }
    }
    Loader {
        id: behind
        anchors.fill: parent
        active: root.inWindow
        sourceComponent: WindowBackdrop {}
    }
    Loader {
        anchors.fill: parent
        anchors.margins: root.room
        active: root.under !== null
        sourceComponent: Glass {
            backdrop: root.under
            material: root.material
            radius: root.cornerRadius
            veil: root.veil
            arrowTip: root.arrowTip
            dark: GlassTheme.dark
            opaqueness: GlassTheme.opaqueness
            unit: GlassTheme.unit
        }
    }
    Loader {
        anchors.fill: parent
        anchors.margins: root.room
        active: root.under === null || (root.under as WindowBackdrop)?.missing === true
        sourceComponent: Item {
            objectName: "plainPanel"
            RectangularShadow {
                anchors.fill: parent
                radius: root.cornerRadius
                blur: 34 * GlassTheme.unit
                offset.y: 8 * GlassTheme.unit
                color: Qt.rgba(0, 0, 0, GlassTheme.dark ? 0.4 : 0.2)
            }
            RoundRect {
                anchors.fill: parent
                radius: root.cornerRadius
                color: GlassTheme.panel
                borderWidth: 1
                borderColor: GlassTheme.panelBorder
            }
        }
    }
}
