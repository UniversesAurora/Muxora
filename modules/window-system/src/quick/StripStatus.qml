// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi
import WindowSystem.Internal

// What is going on, the most important first, as much of it as there is room
// for. An item with a command runs it; anywhere else the glass opens up into
// all that there is to say.
ToolGroup {
    id: root
    required property StripItem strip
    readonly property real edge: 11 * GlassTheme.unit
    readonly property list<double> steps: {
        const widths = []
        let sum = edge
        for (let index = 0; index < parts.count; ++index) {
            sum += parts.itemAt(index)?.full ?? 0
            widths.push(sum + edge)
            sum += row.spacing
        }
        // The first one is cut off sooner than that it takes the room of others.
        return widths.length ? [Math.min(widths[0], 120 * GlassTheme.unit)].concat(widths.slice(1)) : [40 * GlassTheme.unit]
    }
    readonly property real least: steps[0]
    readonly property real natural: {
        const first = parts.count > 0 ? (parts.itemAt(0)?.full ?? 0) + 2 * edge : 0
        return Math.max(first, steps[steps.length - 1])
    }
    readonly property int keep: 3
    buttonHeight: height

    T.AbstractButton {
        id: button
        width: root.width
        implicitWidth: width
        height: root.height
        focusPolicy: Qt.NoFocus
        Accessible.name: qsTranslate("WindowSystem", "Status")
        onClicked: if (parts.count > 0) detail.open()
        background: RoundRect {
            anchors.fill: parent
            anchors.margins: 2 * GlassTheme.unit
            radius: height / 2
            color: GlassTheme.ink(0.06)
            visible: opacity > 0
            opacity: button.hovered ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: GlassTheme.hoverFade } }
        }
        contentItem: Item {
            // Its items can still be hidden and shown by the menu.
            Symbol {
                anchors.centerIn: parent
                visible: parts.count === 0
                name: "more"
                size: 14 * GlassTheme.unit
                color: GlassTheme.secondaryLabel
            }
            Row {
                id: row
                x: root.edge
                height: parent.height
                spacing: 14 * GlassTheme.unit
                Repeater {
                    id: parts
                    model: root.strip.content
                    T.AbstractButton {
                        id: part
                        required property int index
                        required property string itemId
                        required property string title
                        required property string tip
                        required property string command
                        // A long message is there in full once the glass opens up.
                        readonly property real full: Math.min(Math.ceil(label.implicitWidth), 300 * GlassTheme.unit)
                        readonly property real room: root.width - root.edge - x
                        readonly property bool cut: label.truncated
                        objectName: "StatusPart/" + itemId
                        text: title
                        width: index === 0 ? Math.max(0, Math.min(full, room)) : full
                        height: row.height
                        opacity: index === 0 ? 1 : Math.max(0, Math.min(1, room / full * 3 - 2))
                        visible: opacity > 0
                        focusPolicy: command ? Qt.TabFocus : Qt.NoFocus
                        // What says nothing of its own opens the whole.
                        onClicked: command ? root.strip.run(command) : detail.open()
                        ToolTip {
                            visible: part.hovered && text !== ""
                            text: part.tip || (part.cut ? part.title : "")
                        }
                        background: Item {
                            Item {
                                anchors.fill: parent
                                anchors.margins: 4 * GlassTheme.unit
                                anchors.leftMargin: -7 * GlassTheme.unit
                                anchors.rightMargin: -7 * GlassTheme.unit
                                RoundRect {
                                    anchors.fill: parent
                                    radius: height / 2
                                    color: GlassTheme.ink(part.down ? 0.14 : 0.08)
                                    visible: opacity > 0
                                    opacity: part.command && part.hovered ? 1 : 0
                                    Behavior on opacity { NumberAnimation { duration: GlassTheme.hoverFade } }
                                }
                                FocusRing {
                                    objectName: "StatusPartFocusRing"
                                    shown: part.visualFocus
                                    cornerRadius: height / 2
                                }
                            }
                        }
                        contentItem: Text {
                            id: label
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                            text: part.title
                            textFormat: Text.PlainText
                            font: GlassTheme.fontOf(GlassTheme.Small)
                            color: part.index === 0 || part.command ? GlassTheme.glassLabel : GlassTheme.secondaryLabel
                        }
                    }
                }
            }
        }
    }
    StatusDetail {
        id: detail
        strip: root.strip
        capsule: root
    }
}
