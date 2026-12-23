import QtQuick
import QtQuick.Controls.Basic as Basic

// A button of a page. One with an icon or a sign shows only that, and its text
// as a tip.
Basic.Button {
    id: control
    required property var look // The page, for colors, fonts and scale.
    property bool primary: false
    property bool dangerous: false
    property string drawing: "" // The name of an icon.
    property string sign: "" // A few characters.
    readonly property bool small: drawing !== "" || sign !== ""
    readonly property real unit: look.scale
    readonly property color ink: !enabled ? look.colors.mutedText : primary ? look.colors.accentText : checked ? look.colors.selectionText
                                          : dangerous ? look.colors.danger : look.colors.text
    font: look.bodyFont
    implicitHeight: look.controlHeight
    padding: 0
    leftPadding: (small ? 0 : 12) * unit
    rightPadding: leftPadding
    Accessible.name: text
    implicitWidth: small ? implicitHeight : label.implicitWidth + leftPadding + rightPadding
    contentItem: Item {
        Text {
            id: label
            anchors.centerIn: parent
            width: Math.min(implicitWidth, parent.width)
            visible: !control.drawing
            text: control.sign || control.text
            font: control.font
            color: control.ink
            elide: Text.ElideRight
        }
        PageIcon {
            anchors.centerIn: parent
            width: 15 * control.unit
            visible: control.drawing
            name: control.drawing || "check"
            color: control.ink
        }
    }
    Basic.ToolTip {
        id: tip
        visible: control.hovered && control.small
        delay: 600
        text: control.text
        font: control.look.bodyFont
        contentItem: Text { text: tip.text; font: tip.font; color: control.look.colors.text }
        background: Rectangle {
            radius: 5 * control.unit
            color: control.look.colors.surface
            border.width: control.unit
            border.color: control.look.colors.border
        }
    }
    background: Rectangle {
        radius: 6 * control.unit
        color: control.primary ? control.look.colors.accent
             : control.checked ? control.look.colors.selection
             : control.hovered || control.down ? control.look.colors.buttonHover
             : control.small ? "transparent" : control.look.colors.raisedSurface
        opacity: control.primary && (control.down || control.hovered) ? (control.down ? 0.8 : 0.9) : 1
        border.width: control.visualFocus ? 2 * control.unit : control.small || control.primary ? 0 : control.unit
        border.color: control.visualFocus ? control.look.colors.accent : control.look.colors.border
        Behavior on color { ColorAnimation { duration: 120 } }
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
