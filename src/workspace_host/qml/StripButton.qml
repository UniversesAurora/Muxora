import QtQuick
import QtQuick.Templates as T
import GlassUi

// A button with a name on a strip that the application puts between the
// toolbars.
T.AbstractButton {
    id: control
    readonly property real unit: GlassTheme.unit
    property color fill: GlassTheme.ink(down ? 0.18 : hovered ? 0.12 : 0.07)
    property bool opensMenu: false
    readonly property real beside: 18 * unit + (icon.name ? 19 * unit : 0) + (opensMenu ? 14 * unit : 0)
    implicitWidth: Math.ceil(label.implicitWidth + beside)
    implicitHeight: 24 * unit
    focusPolicy: Qt.TabFocus
    background: RoundRect {
        radius: height / 2
        color: control.fill
        FocusRing {
            shown: control.visualFocus
            cornerRadius: height / 2
        }
    }
    contentItem: Item {
        Row {
            x: 9 * control.unit
            height: parent.height
            spacing: 5 * control.unit
            Symbol {
                anchors.verticalCenter: parent.verticalCenter
                visible: control.icon.name !== ""
                name: control.icon.name
                size: 14 * control.unit
                color: GlassTheme.glassLabel
            }
            Text {
                id: label
                width: Math.min(implicitWidth, Math.max(0, control.width - control.beside))
                height: parent.height
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
                textFormat: Text.PlainText
                text: control.text
                font: GlassTheme.fontOf(GlassTheme.Small)
                color: GlassTheme.glassLabel
            }
            Symbol {
                anchors.verticalCenter: parent.verticalCenter
                visible: control.opensMenu
                name: "down"
                size: 9 * control.unit
                color: GlassTheme.secondaryLabel
            }
        }
    }
}
