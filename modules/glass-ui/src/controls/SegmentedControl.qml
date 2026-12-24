// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// A few choices side by side, one of them chosen.
T.Control {
    id: control
    property int controlSize: GlassTheme.Regular
    property list<string> segments
    property int currentIndex: 0
    signal activated(int index)

    readonly property int pressedIndex: mouse.pressed ? mouse.segment : -1
    readonly property real cornerRadius: Math.min(height / 2, GlassTheme.radiusOf(controlSize))
    readonly property real titlePadding: GlassTheme.bySize(controlSize, 8, 10, 12, 14)
    readonly property list<real> titleWidths: segments.map(title => Math.ceil(metrics.advanceWidth(title)) + 2 * titlePadding)
    readonly property real titlesWidth: titleWidths.reduce((sum, width) => sum + width, 0)

    // Each is as wide as its title needs; what is left over is shared out.
    function widthOf(segment: int): real {
        const width = titleWidths[segment] ?? 0
        return titlesWidth > availableWidth ? width * availableWidth / titlesWidth
                                            : width + (availableWidth - titlesWidth) / segments.length
    }
    function startOf(segment: int): real {
        let start = 0
        for (let index = 0; index < segment; ++index) start += widthOf(index)
        return start
    }
    function segmentAt(x: real): int {
        let segment = 0
        while (segment < segments.length - 1 && x >= startOf(segment + 1)) ++segment
        return segment
    }

    function choose(index: int) {
        if (index < 0 || index >= segments.length || index === currentIndex) return
        ControlValue.set(control, "currentIndex", index)
        activated(index)
    }

    font: GlassTheme.fontOf(controlSize)
    implicitHeight: GlassTheme.heightOf(controlSize)
    implicitWidth: titlesWidth
    FontMetrics { id: metrics; font: control.font }
    focusPolicy: Qt.TabFocus
    Keys.onLeftPressed: choose(currentIndex - 1)
    Keys.onRightPressed: choose(currentIndex + 1)
    Accessible.role: Accessible.PageTabList

    background: RoundRect {
        radius: control.cornerRadius
        opacity: control.enabled ? 1 : GlassTheme.disabledFill
        color: GlassTheme.fill
        Repeater {
            model: Math.max(0, control.segments.length - 1)
            Rectangle {
                required property int index
                function beside(segment: int): bool { return segment === index || segment === index + 1 }
                visible: !beside(control.currentIndex) && !(control.pressedIndex >= 0 && beside(control.pressedIndex))
                x: control.startOf(index + 1)
                y: (parent.height - height) / 2
                width: 1
                height: Math.round(parent.height * 7 / 12)
                color: GlassTheme.trackFill
            }
        }
        component Pill: RoundRect {
            property int segment
            visible: segment >= 0
            x: control.startOf(segment)
            width: control.widthOf(segment)
            height: parent.height
            radius: control.cornerRadius
            color: control.Window.active ? GlassTheme.accentFill : GlassTheme.inactiveSegment
        }
        Pill {
            segment: control.currentIndex
            FocusRing {
                shown: control.visualFocus
                cornerRadius: control.cornerRadius
            }
        }
        // Pressing goes along under the pointer and takes hold on release.
        Pill {
            segment: control.pressedIndex
            RoundRect {
                anchors.fill: parent
                visible: parent.segment === control.currentIndex
                radius: parent.radius
                color: GlassTheme.pressed
            }
        }
    }
    contentItem: Item {
        Repeater {
            model: control.segments
            Text {
                required property int index
                required property string modelData
                readonly property bool chosen: index === control.currentIndex || index === control.pressedIndex
                x: control.startOf(index)
                width: control.widthOf(index)
                height: parent.height
                leftPadding: control.titlePadding
                rightPadding: leftPadding
                text: modelData
                font: control.font
                color: !control.enabled ? GlassTheme.disabledLabel
                     : chosen && control.Window.active ? GlassTheme.accentLabel : GlassTheme.label
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
                Accessible.role: Accessible.PageTab
                Accessible.name: modelData
                Accessible.selected: index === control.currentIndex
                Accessible.onPressAction: control.choose(index)
            }
        }
        MouseArea {
            id: mouse
            readonly property int segment: containsMouse ? control.segmentAt(mouseX) : -1
            anchors.fill: parent
            preventStealing: true
            onReleased: control.choose(segment)
        }
    }
}
