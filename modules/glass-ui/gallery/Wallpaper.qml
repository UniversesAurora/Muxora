// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Shapes

// Something with colors, edges and small text for glass to lie over.
Item {
    id: root
    property bool dark: false

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0; color: root.dark ? "#10162e" : "#bfe3ff" }
            GradientStop { position: 0.55; color: root.dark ? "#3b1f5c" : "#ffd9c2" }
            GradientStop { position: 1; color: root.dark ? "#0b3b46" : "#8fd3c1" }
        }
    }
    Repeater {
        model: [
            { x: 0.12, y: 0.2, size: 0.28, color: "#ff5e57" },
            { x: 0.42, y: 0.35, size: 0.22, color: "#ffc048" },
            { x: 0.7, y: 0.15, size: 0.3, color: "#0fbcf9" },
            { x: 0.25, y: 0.7, size: 0.3, color: "#05c46b" },
            { x: 0.65, y: 0.65, size: 0.34, color: "#7d5fff" }
        ]
        Rectangle {
            required property var modelData
            width: root.width * modelData.size
            height: width
            radius: width / 2
            x: root.width * modelData.x - width / 2
            y: root.height * modelData.y - height / 2
            color: modelData.color
            opacity: root.dark ? 0.7 : 0.85
        }
    }
    Text {
        anchors.fill: parent
        anchors.margins: 12
        wrapMode: Text.Wrap
        clip: true
        font.pixelSize: 15
        lineHeight: 1.3
        color: root.dark ? "white" : "#202020"
        text: "The quick brown fox jumps over the lazy dog 0123456789. ".repeat(80)
    }
}
