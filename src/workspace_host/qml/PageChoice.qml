import QtQuick
import QtQuick.Controls.Basic as Basic

// A drop-down on a page: {text, value}.
Basic.ComboBox {
    id: control
    required property var look
    property var choices: []
    property var value
    property real popupWidth: width
    property string text // Read aloud.
    signal chosen(var value)
    readonly property real unit: look.scale
    model: choices
    textRole: "text"
    currentIndex: choices.findIndex(choice => choice.value === value)
    onActivated: index => chosen(choices[index].value)
    font: look.bodyFont
    Accessible.name: text
    implicitHeight: look.controlHeight
    implicitWidth: 0
    contentItem: Text {
        leftPadding: 8 * control.unit
        rightPadding: 20 * control.unit
        text: control.displayText
        font: control.font
        color: control.look.colors.text
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        visible: control.width > 2 * control.height
    }
    indicator: PageIcon {
        x: control.width - width - 5 * control.unit
        y: (control.height - height) / 2
        width: 14 * control.unit
        name: "down"
        color: control.look.colors.mutedText
    }
    background: Rectangle {
        radius: 6 * control.unit
        color: control.hovered ? control.look.colors.buttonHover : control.look.colors.surface
        border.width: control.visualFocus ? 2 * control.unit : control.unit
        border.color: control.visualFocus ? control.look.colors.accent : control.look.colors.border
    }
    delegate: Basic.ItemDelegate {
        id: row
        required property int index
        required property var modelData
        width: ListView.view ? ListView.view.width : implicitWidth
        height: control.look.controlHeight
        text: modelData.text
        padding: 0
        contentItem: Text {
            leftPadding: 8 * control.unit
            rightPadding: 8 * control.unit
            text: row.text
            font: control.font
            color: control.highlightedIndex === row.index ? control.look.colors.selectionText : control.look.colors.text
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        background: Rectangle {
            radius: 5 * control.unit
            color: control.highlightedIndex === row.index ? control.look.colors.selection : "transparent"
        }
    }
    popup: Basic.Popup {
        y: control.height + 4 * control.unit
        x: control.width - width
        width: control.popupWidth
        padding: 4 * control.unit
        implicitHeight: Math.min(contentItem.implicitHeight + 2 * padding, 300 * control.unit)
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: control.popup.visible ? control.delegateModel : null
            currentIndex: control.highlightedIndex
            boundsBehavior: Flickable.StopAtBounds
        }
        background: Rectangle {
            radius: 8 * control.unit
            color: control.look.colors.surface
            border.width: control.unit
            border.color: control.look.colors.border
        }
    }
}
