// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Asks one question. The first of `buttons` is the one Return presses,
// Escape presses the one marked as `cancel`:
//     buttons: [{ text: qsTr("Delete"), destructive: true }, { text: qsTr("Cancel"), cancel: true }]
T.Popup {
    id: control
    property BackdropItem backdrop
    // Whether it is about its window alone: it then stands in the middle of
    // it like a sheet, and the window turns pale.
    property bool attached: false
    property string title
    property string message
    property var buttons: []
    // Something to fill in, between the text and the buttons.
    default property alias fields: fieldColumn.data
    signal chosen(int index)

    readonly property int cancelIndex: buttons.findIndex(button => button.cancel === true)

    function press(index: int) {
        if (index < 0 || index >= buttons.length) return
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
    y: !parent ? 0 : attached ? Math.round((parent.height - height) / 2)
        : Math.max(0, Math.round(parent.height * 0.26 - height / 4))
    topPadding: 20
    bottomPadding: 16
    horizontalPadding: 16
    T.Overlay.modal: PaleWindow { visible: control.attached }

    background: GlassPanel {
        backdrop: control.backdrop
        material: GlassMaterial.Dialog
        cornerRadius: 26
        veil: Qt.alpha(GlassTheme.pale, control.attached ? GlassTheme.pale.a * control.shown : 0)
    }
    contentItem: FocusScope {
        focus: true
        implicitHeight: column.implicitHeight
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

    // From 0 to 1 as it comes; attached ones also go back.
    property real shown: 0
    property bool leaving: false
    readonly property real size: {
        if (GlassTheme.reduceMotion) return 1
        if (leaving) return attached ? 0.9 + 0.1 * shown : 1
        // Both grow past their size and settle.
        if (attached) {
            if (shown < 0.56) return 0.9 + 0.1175 * Math.pow(shown / 0.56, 2)
            return 1 + 0.00875 * (1 + Math.cos(Math.PI * (shown - 0.56) / 0.44))
        }
        if (shown < 0.6) return Math.pow(0.2 + 0.8 * shown / 0.6, 3) * 1.2
        const rest = (shown - 0.6) / 0.4
        return 1 + 0.2 * Math.cos(0.2 * Math.PI * rest) * Math.pow(1 - rest, 1.5)
    }
    scale: size
    onAboutToShow: leaving = false
    onAboutToHide: leaving = true
    enter: Transition {
        NumberAnimation {
            property: "shown"
            from: 0
            to: 1
            duration: control.attached ? 267 : 400
        }
        NumberAnimation {
            property: "opacity"
            from: 0
            to: 1
            duration: control.attached ? 133 : GlassTheme.reduceMotion ? 150 : 400
        }
    }
    exit: Transition { NumberAnimation { properties: "shown,opacity"; to: 0; duration: control.attached ? 267 : 0 } }
}
