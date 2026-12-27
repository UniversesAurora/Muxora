// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The red, yellow and green button of a macOS window. The pointer over any of
// them shows the signs of all; in a window behind others it also brings back
// their colors.
Item {
    id: root

    property bool expanded: false // The green one brings the window back.
    property alias closeName: close.name
    property alias minimizeName: minimize.name
    property alias zoomName: zoom.name
    readonly property Item zoomButton: zoom
    property real unit: GlassTheme.unit
    signal closeRequested()
    signal minimizeRequested()
    signal zoomRequested()

    implicitWidth: 60 * unit
    implicitHeight: 16 * unit

    readonly property bool inUse: Window.active
    readonly property bool pointed: hover.hovered || zoom.hovered || close.held || minimize.held || zoom.held
    onPointedChanged: {
        wait.stop()
        if (!pointed) signs.target = 0
        else if (!inUse || signs.value > 0) signs.target = 1
        else wait.start()
    }
    HoverHandler { id: hover }
    Timer { id: wait; interval: 70; onTriggered: signs.target = 1 }
    SpringValue {
        id: signs
        target: 0
        response: 0.1
        tolerance: 0.004
        enabled: root.inUse && !GlassTheme.reduceMotion
    }

    component Light: WindowButton {
        property string name
        Accessible.name: name
        unit: root.unit
        height: root.height
        colored: root.inUse || root.pointed
        signOpacity: signs.value
    }
    Light { id: close; objectName: "close"; kind: WindowButton.Close; onClicked: root.closeRequested() }
    Light {
        id: minimize
        objectName: "minimize"
        x: 23 * root.unit
        kind: WindowButton.Minimize
        onClicked: root.minimizeRequested()
    }
    Light {
        id: zoom
        objectName: "maximize"
        x: 46 * root.unit
        kind: WindowButton.Zoom
        expanded: root.expanded
        onClicked: root.zoomRequested()
    }
}
