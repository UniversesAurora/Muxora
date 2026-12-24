// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

Item {
    id: root
    property bool dark: false
    property double opaqueness: 0
    property int glassState: GlassMaterial.Active

    GlassBackdrop {
        id: scenery
        anchors.fill: parent
        Wallpaper {
            anchors.fill: parent
            dark: root.dark
        }
    }

    Flow {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 24
        Repeater {
            model: [
                { name: "Regular", material: GlassMaterial.Regular, width: 110, height: 36, radius: 18 },
                { name: "", material: GlassMaterial.Regular, width: 36, height: 36, radius: 18 },
                { name: "Clear", material: GlassMaterial.Clear, width: 110, height: 36, radius: 18 },
                { name: "TextField", material: GlassMaterial.TextField, width: 150, height: 28, radius: 14 },
                { name: "SliderLens", material: GlassMaterial.SliderLens, width: 75, height: 48, radius: 24 },
                { name: "SwitchLens", material: GlassMaterial.SwitchLens, width: 78, height: 50, radius: 25 },
                { name: "Regular", material: GlassMaterial.Regular, width: 220, height: 180, radius: 24 },
                { name: "Clear", material: GlassMaterial.Clear, width: 220, height: 180, radius: 24 },
                { name: "Menu", material: GlassMaterial.Menu, width: 180, height: 180, radius: 12 },
                { name: "Dialog", material: GlassMaterial.Dialog, width: 220, height: 180, radius: 26 },
                { name: "Sheet", material: GlassMaterial.Sheet, width: 220, height: 180, radius: 26 },
                { name: "Sidebar", material: GlassMaterial.AttachedSidebar, width: 160, height: 180, radius: 18 },
                { name: "ControlCenter", material: GlassMaterial.ControlCenter, width: 150, height: 150, radius: 32 },
                { name: "Dock", material: GlassMaterial.Dock, width: 300, height: 72, radius: 26 },
                { name: "Widget", material: GlassMaterial.Widget, width: 160, height: 160, radius: 26 },
                { name: "AppIcon", material: GlassMaterial.AppIcon, width: 64, height: 64, radius: 16 },
                { name: "Keyboard", material: GlassMaterial.Keyboard, width: 220, height: 120, radius: 24 },
                { name: "Monogram", material: GlassMaterial.Monogram, width: 100, height: 100, radius: 50 },
                { name: "Border", material: GlassMaterial.Border, width: 100, height: 60, radius: 16 },
                { name: "Loupe", material: GlassMaterial.Loupe, width: 120, height: 60, radius: 30 }
            ]
            Glass {
                id: sample
                required property var modelData
                width: modelData.width
                height: modelData.height
                radius: modelData.radius
                backdrop: scenery
                material: modelData.material
                state: root.glassState
                dark: root.dark
                opaqueness: root.opaqueness
                pressed: area.pressed
                pressPoint: Qt.point(area.mouseX, area.mouseY)
                Text {
                    anchors.centerIn: parent
                    text: sample.modelData.name
                    font.pixelSize: 13
                    color: root.dark ? "#d9ffffff" : "#d9000000"
                }
                MouseArea {
                    id: area
                    anchors.fill: parent
                }
            }
        }
    }
}
