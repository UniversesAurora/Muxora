// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi
import WindowSystem.Internal

// The glass under what the application puts between the toolbars.
Glass {
    id: root
    required property StripItem strip
    readonly property Item hosted: strip.content as Item
    readonly property real least: hosted?.implicitWidth ?? 0
    readonly property real natural: least
    readonly property real most: 1e5
    implicitHeight: hosted?.implicitHeight ?? 0
    radius: 14 * GlassTheme.unit
    dark: GlassTheme.dark
    opaqueness: GlassTheme.opaqueness
    unit: GlassTheme.unit
    state: Window.active ? GlassMaterial.Active : GlassMaterial.Inactive
    Binding { target: root.hosted; property: "parent"; value: root }
    Binding { target: root.hosted; property: "width"; value: root.width }
    Binding { target: root.hosted; property: "height"; value: root.height }
}
