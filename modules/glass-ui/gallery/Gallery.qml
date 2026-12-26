// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

Window {
    id: root
    property string page: "controls"
    property string open: ""
    property bool onTop: false
    property real scroll: 0

    visible: true
    flags: onTop ? Qt.Window | Qt.WindowStaysOnTopHint : Qt.Window
    width: 1100
    height: 760
    title: "Glass Gallery"

    GlassBackdrop {
        id: content
        anchors.fill: parent
        Loader {
            anchors.fill: parent
            sourceComponent: ({ materials: materials, table: table })[root.page] ?? controls
            Component {
                id: materials
                MaterialsPage {
                    dark: GlassTheme.dark
                    opaqueness: GlassTheme.opaqueness
                }
            }
            Component { id: table; TablePage { scroll: root.scroll } }
            Component {
                id: controls
                ControlsPage { open: root.open; onTop: root.onTop }
            }
        }
    }

    ToolGroup {
        backdrop: content
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 16
        buttonHeight: 32
        ToolButton { text: "Controls"; checked: root.page === "controls"; onClicked: root.page = "controls" }
        ToolButton { text: "Materials"; checked: root.page === "materials"; onClicked: root.page = "materials" }
        ToolButton { text: "Table"; checked: root.page === "table"; onClicked: root.page = "table" }
        ToolButton { text: "Dark"; checked: GlassTheme.dark; separated: true; onClicked: GlassTheme.dark = !GlassTheme.dark }
        ToolButton {
            text: "Tinted"
            checked: GlassTheme.opaqueness > 0
            onClicked: GlassTheme.opaqueness = GlassTheme.opaqueness > 0 ? 0 : 1
        }
        ToolButton {
            text: "Still"
            checked: GlassTheme.reduceMotion
            onClicked: GlassTheme.reduceMotion = !GlassTheme.reduceMotion
        }
    }
}
