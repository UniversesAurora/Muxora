// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// What an alert says and asks, without its glass: for an alert that is a
// window of its own. See Alert.
FocusScope {
    id: root
    property string title
    property string message
    property var buttons: []
    property bool open: true
    // Whether the first button can be pressed.
    property bool acceptable: true
    // Whether the first button deletes something; it may change meanwhile.
    property bool destructive: false
    default property alias fields: fieldColumn.data
    signal chosen(int index)

    readonly property int cancelIndex: buttons.findIndex(button => button.cancel === true)

    function press(index: int) {
        if (index < 0 || index >= buttons.length || (index === 0 && !acceptable)) return
        chosen(index)
    }

    implicitHeight: column.implicitHeight
    Keys.onReturnPressed: root.press(0)
    Keys.onEnterPressed: root.press(0)
    Keys.onEscapePressed: root.press(root.cancelIndex)
    Column {
        id: column
        width: parent.width
        Label {
            id: heading
            // A few words stand in the middle, anything longer reads
            // from the left.
            horizontalAlignment: lineCount < 2 && message.lineCount < 2 && fieldColumn.implicitHeight === 0
                ? Text.AlignHCenter : Text.AlignLeft
            x: 6 * GlassTheme.unit
            width: parent.width - 12 * GlassTheme.unit
            text: root.title
            font.weight: Font.Bold
            wrapMode: Text.Wrap
        }
        Item { width: 1; height: message.visible ? 10 * GlassTheme.unit : 0 }
        Label {
            id: message
            horizontalAlignment: heading.horizontalAlignment
            x: 6 * GlassTheme.unit
            width: parent.width - 12 * GlassTheme.unit
            visible: text.length > 0
            text: root.message
            wrapMode: Text.Wrap
            Accessible.role: Accessible.StaticText
            Accessible.name: text
            Accessible.ignored: !root.open
        }
        Item { width: 1; height: fieldColumn.implicitHeight > 0 ? 12 * GlassTheme.unit : 0 }
        Column {
            id: fieldColumn
            x: 6 * GlassTheme.unit
            width: parent.width - 12 * GlassTheme.unit
            spacing: 8 * GlassTheme.unit
        }
        Item { width: 1; height: 16 * GlassTheme.unit }
        // Two stand side by side, the first on the right; more, or those with
        // longer words, are stacked, with the one to cancel at the bottom.
        Item {
            id: row
            readonly property int count: root.buttons.length
            property real widest: 0
            readonly property real half: (width - 8 * GlassTheme.unit) / 2
            readonly property bool beside: count === 2 && widest <= half
            width: parent.width
            height: beside ? 28 * GlassTheme.unit : (count * 34 - 6) * GlassTheme.unit
            Repeater {
                model: root.buttons
                Button {
                    required property int index
                    required property var modelData
                    readonly property int place: row.beside ? 0 : index === 0 ? 0
                        : root.cancelIndex <= 0 ? index
                        : index === root.cancelIndex ? row.count - 1
                        : index < root.cancelIndex ? index : index - 1
                    controlSize: GlassTheme.Large
                    width: row.beside ? row.half : row.width
                    onImplicitWidthChanged: row.widest = Math.max(row.widest, implicitWidth)
                    x: row.beside && index === 0 ? row.width - width : 0
                    y: place * 34 * GlassTheme.unit
                    objectName: modelData.name ?? ""
                    text: modelData.text
                    Accessible.ignored: !root.open
                    highlighted: index === 0
                    enabled: index > 0 || root.acceptable
                    destructive: (index === 0 && root.destructive) || modelData.destructive === true
                    onClicked: root.press(index)
                }
            }
        }
    }
}
