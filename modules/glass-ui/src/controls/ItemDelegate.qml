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
    // Between the row and the edges of its list. Not for `x`: a ListView puts
    // its rows at 0 whenever it moves them.
    property real margin: 0
    // Shown on hover when the row's text does not fit. Callers with a custom
    // contentItem set `truncated` and `tip`.
    property bool truncated: (contentItem as Text)?.truncated ?? false
    property string tip: text

    readonly property bool accented: highlighted && emphasized && Window.active

    hoverEnabled: true
    font: GlassTheme.fontOf(GlassTheme.Regular)
    implicitHeight: 24 * GlassTheme.unit
    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    padding: 0
    leftInset: margin
    rightInset: margin
    leftPadding: margin + 10 * GlassTheme.unit
    rightPadding: margin + 10 * GlassTheme.unit
    Accessible.selected: highlighted
    function activate() { click() }
    Accessible.onPressAction: activate()
    ToolTip {
        visible: control.hovered && control.truncated && control.tip !== ""
        text: control.tip
    }
    contentItem: Text {
        text: control.text
        font: control.font
        color: !control.enabled ? GlassTheme.disabledLabel : control.accented ? GlassTheme.accentLabel : GlassTheme.label
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    background: RoundRect {
        radius: control.cornerRadius
        color: control.accented ? GlassTheme.selection
             : control.highlighted ? GlassTheme.inactiveSelection : "transparent"
    }
}
