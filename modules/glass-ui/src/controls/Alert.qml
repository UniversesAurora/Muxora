// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
import QtQuick.Templates as T
import GlassUi

// Asks one question. The first of `buttons` is the one Return presses,
// Escape presses the one marked as `cancel`:
//     buttons: [{ text: qsTr("Delete"), destructive: true }, { text: qsTr("Cancel"), cancel: true }]
T.Popup {
    id: control
    property BackdropItem backdrop
    property string title
    property string message
    property var buttons: []
    // Something to fill in, between the text and the buttons.
    default property alias fields: fieldColumn.data
    signal chosen(int index)

    readonly property int cancelIndex: buttons.findIndex(button => button.cancel === true)
    // Leaving by the cancel button fades, any other one closes at once.
    property bool cancelled: false

    function press(index: int) {
        if (index < 0 || index >= buttons.length) return
        cancelled = index === cancelIndex
        close()
        chosen(index)
    }

    parent: T.Overlay.overlay
    modal: true
    focus: true
    closePolicy: T.Popup.NoAutoClose
    width: 260
    height: contentItem.implicitHeight + topPadding + bottomPadding
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: parent ? Math.max(0, Math.round(parent.height * 0.26 - height / 4)) : 0
    topPadding: 20
    bottomPadding: 16
    horizontalPadding: 16
    T.Overlay.modal: Item {}

    background: GlassPanel {
        backdrop: control.backdrop
        material: GlassMaterial.Dialog
        cornerRadius: 26
    }
    contentItem: FocusScope {
        id: content
        focus: true
        property real blur: 0
        implicitHeight: column.implicitHeight
        layer.enabled: blur > 0
        layer.effect: MultiEffect {
            blurEnabled: true
            blurMax: 32
            blur: content.blur
        }
        Keys.onReturnPressed: control.press(0)
        Keys.onEnterPressed: control.press(0)
        Keys.onEscapePressed: control.press(control.cancelIndex)
        Column {
            id: column
            width: parent.width
            Label {
                id: heading
                // A few words stand in the middle, anything longer reads
                // from the left.
                horizontalAlignment: lineCount < 2 && message.lineCount < 2 && fieldColumn.implicitHeight === 0
                    ? Text.AlignHCenter : Text.AlignLeft
                x: 6
                width: parent.width - 12
                text: control.title
                font.weight: Font.Bold
                wrapMode: Text.Wrap
            }
            Item { width: 1; height: message.visible ? 10 : 0 }
            Label {
                id: message
                horizontalAlignment: heading.horizontalAlignment
                x: 6
                width: parent.width - 12
                visible: text.length > 0
                text: control.message
                wrapMode: Text.Wrap
            }
            Item { width: 1; height: fieldColumn.implicitHeight > 0 ? 12 : 0 }
            Column {
                id: fieldColumn
                x: 6
                width: parent.width - 12
                spacing: 8
            }
            Item { width: 1; height: 16 }
            // Two stand side by side, the first on the right; more are
            // stacked, with the one to cancel at the bottom.
            Item {
                id: row
                readonly property int count: control.buttons.length
                width: parent.width
                height: count === 2 ? 28 : count * 34 - 6
                Repeater {
                    model: control.buttons
                    Button {
                        required property int index
                        required property var modelData
                        readonly property int place: row.count === 2 ? 0 : index === 0 ? 0
                            : control.cancelIndex <= 0 ? index
                            : index === control.cancelIndex ? row.count - 1
                            : index < control.cancelIndex ? index : index - 1
                        controlSize: GlassTheme.Large
                        width: row.count === 2 ? (row.width - 8) / 2 : row.width
                        x: row.count === 2 && index === 0 ? row.width - width : 0
                        y: place * 34
                        text: modelData.text
                        highlighted: index === 0
                        destructive: modelData.destructive === true
                        onClicked: control.press(index)
                    }
                }
            }
        }
    }

    // Pops up over its size and settles.
    property real appearing: 1
    function popScale(progress: real): real {
        if (GlassTheme.reduceMotion) return 1
        if (progress <= 0.6) return Math.pow(0.2 + 0.8 * progress / 0.6, 3) * 1.2
        const rest = (progress - 0.6) / 0.4
        return 1 + 0.2 * Math.cos(0.2 * Math.PI * rest) * Math.pow(1 - rest, 1.5)
    }
    // Of a spring that starts fast.
    property real leaving: 0
    readonly property real gone: {
        const w = 2 * Math.PI / 0.1812
        return Math.min(1, 1 - Math.exp(-w * leaving) * (1 + (w - 13) * leaving))
    }
    scale: leaving > 0 ? GlassTheme.reduceMotion ? 1 : 1 - 0.02 * gone : popScale(appearing)
    opacity: leaving > 0 ? 1 - gone : appearing
    onGoneChanged: content.blur = GlassTheme.reduceMotion ? 0 : 0.6 * gone
    onAboutToShow: {
        leaving = 0
        cancelled = false
    }
    enter: Transition {
        NumberAnimation { property: "appearing"; from: 0; to: 1; duration: GlassTheme.reduceMotion ? 150 : 400 }
    }
    exit: Transition {
        NumberAnimation { property: "leaving"; from: 0; to: 0.25; duration: control.cancelled ? 250 : 0 }
    }
}
