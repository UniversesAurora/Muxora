// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
import QtQuick.Templates as T
import GlassUi

// A few words about its parent, under the pointer. No glass, on macOS either.
T.ToolTip {
    id: control
    readonly property real room: popupType === T.Popup.Window ? 8 * GlassTheme.unit : 0
    property point place
    // Where in its parent the pointer is, from who knows better: over the
    // frame of a window Qt does not see it.
    property var pointerAt: null

    // Below the arrow of the pointer.
    onAboutToShow: {
        GlassTheme.latestToolTip = control
        const at = pointerAt ?? (pointer.hovered ? pointer.point.position : null)
        place = at ? Qt.point(at.x, at.y + 18 * GlassTheme.unit)
            : Qt.point((parent.width - implicitWidth) / 2, parent.height + 6 * GlassTheme.unit)
    }
    onAboutToHide: GlassTheme.toolTipLeft.restart()
    x: place.x
    y: place.y
    font: GlassTheme.fontOf(GlassTheme.Small)
    implicitWidth: Math.min(260 * GlassTheme.unit, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: implicitContentHeight + topPadding + bottomPadding
    margins: 4 * GlassTheme.unit
    horizontalPadding: 6 * GlassTheme.unit
    verticalPadding: 3.5 * GlassTheme.unit
    delay: GlassTheme.toolTipDelay
    contentItem: Text {
        text: control.text
        font: control.font
        color: GlassTheme.label
        wrapMode: Text.Wrap
        visible: GlassTheme.latestToolTip === control
        textFormat: Text.PlainText
        // An item of its own: with a handler the parent would take the presses
        // of all mouse buttons.
        Item {
            parent: control.parent
            z: -1
            anchors.fill: parent
            HoverHandler { id: pointer }
        }
    }
    topInset: -room
    bottomInset: -room
    leftInset: -room
    rightInset: -room
    background: Item {
        visible: GlassTheme.latestToolTip === control
        Loader {
            active: control.popupType === T.Popup.Window
            sourceComponent: PopupWindow {
                popup: control
                flipsUp: true
            }
        }
        RectangularShadow {
            anchors.fill: panel
            radius: panel.radius
            blur: 7 * GlassTheme.unit
            offset.y: 1
            color: Qt.rgba(0, 0, 0, GlassTheme.dark ? 0.5 : 0.3)
        }
        Rectangle {
            id: panel
            anchors.fill: parent
            anchors.margins: control.room
            radius: 5 * GlassTheme.unit
            color: GlassTheme.toolTip
            border.width: GlassTheme.dark ? 1 / Screen.devicePixelRatio : 0
            border.color: Qt.lighter(GlassTheme.toolTip, 1.19)
        }
    }
    // It may come back while it fades.
    enter: Transition { PropertyAction { property: "opacity"; value: 1 } }
    // On macOS it stays for 0.25 s and takes 0.5 s to fade. Users of Windows
    // find that slow.
    Transition { id: fadeOut; NumberAnimation { property: "opacity"; to: 0; duration: 150 } }
    exit: GlassTheme.reduceMotion ? null : fadeOut
}
