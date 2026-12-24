// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// A row in a list or a sidebar. The row that is `highlighted` takes the
// accent color while its list has the focus.
T.ItemDelegate {
    id: control
    property bool emphasized: ListView.view ? ListView.view.activeFocus : activeFocus
    property real cornerRadius: 6 * GlassTheme.unit

    readonly property bool accented: highlighted && emphasized && Window.active

    font: GlassTheme.fontOf(GlassTheme.Regular)
    implicitHeight: 24 * GlassTheme.unit
    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    padding: 0
    leftPadding: 10 * GlassTheme.unit
    rightPadding: 10 * GlassTheme.unit
    contentItem: Text {
        text: control.text
        font: control.font
        color: !control.enabled ? GlassTheme.disabledLabel : control.accented ? "white" : GlassTheme.label
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    background: RoundRect {
        radius: control.cornerRadius
        color: control.accented ? GlassTheme.selection
             : control.highlighted ? GlassTheme.inactiveSelection : "transparent"
    }
}
