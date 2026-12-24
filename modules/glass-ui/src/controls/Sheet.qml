// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
import QtQuick.Templates as T
import GlassUi

// A card in the middle of the window for a task of its own. The window
// behind turns pale until it is done.
T.Popup {
    id: control
    parent: T.Overlay.overlay
    modal: true
    focus: true
    closePolicy: T.Popup.CloseOnEscape
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.round((parent.height - height) / 2) : 0
    padding: 20
    implicitWidth: contentWidth + 2 * padding
    implicitHeight: contentHeight + 2 * padding

    T.Overlay.modal: Rectangle {
        color: GlassTheme.dark ? Qt.rgba(0.078, 0.086, 0.096, 0.61) : Qt.rgba(0.667, 0.667, 0.667, 0.604)
        Behavior on opacity { NumberAnimation { duration: 260 } }
    }
    background: Item {
        RectangularShadow {
            anchors.fill: parent
            radius: 16
            blur: 40
            offset.y: 21.5
            color: Qt.rgba(0, 0, 0, GlassTheme.dark ? 0.45 : 0.219)
        }
        RoundRect {
            anchors.fill: parent
            radius: 16
            color: GlassTheme.window
            borderWidth: 0.5
            borderColor: GlassTheme.panelBorder
        }
    }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 270 } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 250 } }
}
