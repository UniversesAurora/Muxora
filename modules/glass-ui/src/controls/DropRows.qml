// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The rows of a menu while its glass changes, which cuts them off; see
// drops.frag. The symbol of a button may be on it too.
ShaderEffect {
    id: root
    required property DropLevel level
    required property Item field // the glass
    function onDrops(rect: rect): rect { return Qt.rect(rect.x - field.x, rect.y - field.y, rect.width, rect.height) }

    property Item rows: LiveLayer {
        parent: root
        sourceItem: root.visible ? root.level.list : null
        hideSource: true
        sourceRect: Qt.rect(-root.level.padding, -root.level.padding, root.level.width, root.level.height)
        mipmap: true
        visible: false
        width: 1
        height: 1
    }
    property rect menuRect: onDrops(Qt.rect(level.place.x, level.place.y - level.cut * level.placeScale, level.place.width, level.place.height))
    property size menuSize: Qt.size(level.width, level.height)
    property real menuScale: level.placeScale
    property real menuShown: level.drawnOpacity
    property real menuBlur: 0

    property Item symbol: rows
    property rect buttonRect
    property size symbolSize: Qt.size(1, 1)
    property real buttonScale: 1
    property real buttonShown: 0
    property real buttonBlur: 0

    property real lensScale: 1
    property real lensHeight: 0
    property real lensAmount: 0

    property size extent: Qt.size(width, height)
    anchors.fill: field
    fragmentShader: "qrc:/glass-ui/shaders/drops.frag.qsb"
}
