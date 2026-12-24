// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

T.ToolTip {
    id: control
    property BackdropItem backdrop
    x: parent ? (parent.width - implicitWidth) / 2 : 0
    y: parent ? parent.height + 6 : 0
    font: GlassTheme.fontOf(GlassTheme.Small)
    implicitWidth: Math.min(260, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: implicitContentHeight + topPadding + bottomPadding
    margins: 4
    horizontalPadding: 8
    verticalPadding: 4
    delay: 700
    contentItem: Text {
        opacity: panel.ready ? 1 : 0
        text: control.text
        font: control.font
        color: GlassTheme.label
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
    }
    topInset: -panel.room
    bottomInset: -panel.room
    leftInset: -panel.room
    rightInset: -panel.room
    background: GlassPanel {
        id: panel
        backdrop: control.backdrop
        inWindow: control.popupType === T.Popup.Window
        material: GlassMaterial.Menu
        cornerRadius: Math.min(height / 2 - room, 8)
    }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 100 } }
    exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: 150 } }
}
