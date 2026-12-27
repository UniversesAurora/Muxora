// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// Anything that comes out of a piece of glass in the window and goes back into
// it, on the way that a DropMenu has. All places are in the item it fills.
Item {
    id: root
    property bool open: false
    // Where it comes out of, and where it lies.
    property rect from
    property rect place
    property real cornerRadius: 20 * GlassTheme.unit
    property BackdropItem backdrop
    default property alias content: holder.data
    // What is on that glass, to be seen until it has turned into the content.
    property Item face: null
    // Other glass that it flows together with as long as they are close.
    property rect beside
    property bool besideShown: false
    readonly property alias moving: morph.moving
    readonly property alias rect: morph.menuRect

    anchors.fill: parent
    visible: open || morph.moving || besideShown

    MenuMorph {
        id: morph
        open: root.open
        still: GlassTheme.reduceMotion
        unit: GlassTheme.unit * 13 / 15
        corner: root.cornerRadius
        menuPlace: root.place
        buttonPlace: root.from
    }

    component Drops: GlassGroup {
        id: glass
        readonly property real reach: 100 * GlassTheme.unit
        readonly property var all: [root.place, root.from].concat(root.besideShown ? [root.beside] : [])
        x: Math.min(...all.map(rect => rect.x)) - reach
        y: Math.min(...all.map(rect => rect.y)) - reach
        width: Math.max(...all.map(rect => rect.x + rect.width)) + reach - x
        height: Math.max(...all.map(rect => rect.y + rect.height)) + reach - y
        backdrop: root.backdrop
        dark: GlassTheme.dark
        opaqueness: GlassTheme.opaqueness
        unit: GlassTheme.unit
        softness: morph.moving ? morph.softness : -1
        Glass {
            group: glass
            visible: root.besideShown
            x: root.beside.x - glass.x
            y: root.beside.y - glass.y
            width: root.beside.width
            height: root.beside.height
            radius: Math.min(width, height) / 2
        }
        Glass {
            group: glass
            visible: root.open || morph.moving
            x: morph.menuRect.x - glass.x
            y: morph.menuRect.y - glass.y
            width: morph.menuRect.width
            height: morph.menuRect.height
            radius: morph.menuRadius
            isMenu: true
        }
    }
    Drops {
        id: before
        visible: opacity > 0
        opacity: morph.buttonGlass
        shortSide: Math.max(1, Math.min(root.from.width, root.from.height))
    }
    Drops {
        id: after
        opacity: morph.menuGlass
        shortSide: Math.max(1, Math.min(root.place.width, root.place.height))
    }

    Item {
        id: holder
        x: root.place.x
        y: root.place.y
        width: root.place.width
        height: root.place.height
        opacity: morph.moving ? 1 : morph.menuShown
        // What is meant for it does not go to what lies below.
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            hoverEnabled: true
            onWheel: wheel => wheel.accepted = true
        }
    }
    LiveLayer {
        id: layer
        sourceItem: morph.moving ? holder : null
        hideSource: true
        sourceRect: Qt.rect(0, 0, holder.width, holder.height)
        mipmap: true
        visible: false
    }
    LiveLayer {
        id: faceLayer
        readonly property real room: 8 * GlassTheme.unit // for its blur
        sourceItem: morph.moving ? root.face : null
        sourceRect: Qt.rect(-room, -room, (root.face?.width ?? 0) + 2 * room, (root.face?.height ?? 0) + 2 * room)
        mipmap: true
        visible: false
    }
    // On the way it is drawn as seen through the glass.
    ShaderEffect {
        // The one that is seen: the outline of the other stays as it was.
        readonly property Item field: morph.still || morph.menuGlass > morph.buttonGlass ? after : before
        function on(rect: rect): rect { return Qt.rect(rect.x - field.x, rect.y - field.y, rect.width, rect.height) }
        property Item rows: layer
        property rect menuRect: on(morph.menuRect)
        property size menuSize: Qt.size(root.place.width, root.place.height)
        property real menuScale: morph.menuScale
        property real menuShown: morph.menuShown
        property real menuBlur: morph.menuBlur
        property Item symbol: root.face ? faceLayer : layer
        property rect buttonRect: on(morph.buttonRect)
        property size symbolSize: root.face ? Qt.size(faceLayer.sourceRect.width, faceLayer.sourceRect.height) : Qt.size(1, 1)
        property real buttonScale: morph.buttonScale
        property real buttonShown: root.face ? morph.buttonShown : 0
        property real buttonBlur: morph.buttonBlur
        property real lensScale: morph.lensScale
        property real lensHeight: morph.lensHeight
        property real lensAmount: morph.lensAmount
        property size extent: Qt.size(width, height)
        anchors.fill: field
        visible: morph.moving
        fragmentShader: "qrc:/glass-ui/shaders/drops.frag.qsb"
    }
}
