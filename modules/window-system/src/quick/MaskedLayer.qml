// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

Item {
    id: root
    property Item contourItem
    property bool hasContour: false
    property bool hasFades: false
    property bool maskValid: true
    property rect pixels // This item, out to whole pixels of the window.
    property vector4d fadeArea0
    property vector4d fadeArea1
    property vector4d fadeArea2
    property vector4d fadeArea3
    property vector4d fadeRamp0
    property vector4d fadeRamp1
    property vector4d fadeRamp2
    property vector4d fadeRamp3
    property alias contentItem: children

    LiveLayer {
        id: contour
        sourceItem: root.maskValid && root.hasContour ? root.contourItem : null
        hideSource: true
        sourceRect: root.pixels
        visible: false
        samples: 4
    }
    LiveLayer {
        id: layer
        sourceItem: root.maskValid && (root.hasFades || root.hasContour) ? content : null
        hideSource: true
        visible: false
        samples: 4
    }
    Item {
        id: content
        visible: root.maskValid
        x: root.pixels.x; y: root.pixels.y
        width: root.pixels.width; height: root.pixels.height

        Item {
            id: children
            x: -content.x; y: -content.y
            width: root.width; height: root.height
        }
    }
    ShaderEffect {
        visible: layer.sourceItem
        x: root.pixels.x; y: root.pixels.y
        width: root.pixels.width; height: root.pixels.height
        property Item source: layer
        property Item maskTexture: root.hasContour ? contour : layer
        property real hasContour: root.hasContour ? 1 : 0
        property vector2d viewSize: Qt.vector2d(root.pixels.width, root.pixels.height)
        property vector2d viewOrigin: Qt.vector2d(root.pixels.x, root.pixels.y)
        property vector4d fadeArea0: root.fadeArea0
        property vector4d fadeArea1: root.fadeArea1
        property vector4d fadeArea2: root.fadeArea2
        property vector4d fadeArea3: root.fadeArea3
        property vector4d fadeRamp0: root.fadeRamp0
        property vector4d fadeRamp1: root.fadeRamp1
        property vector4d fadeRamp2: root.fadeRamp2
        property vector4d fadeRamp3: root.fadeRamp3
        fragmentShader: "qrc:/window-system/shaders/alpha_mask.frag.qsb"
    }
}
