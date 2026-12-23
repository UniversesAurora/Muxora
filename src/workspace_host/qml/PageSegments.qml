import QtQuick

// A few choices beside each other, of which one holds: {text, value}.
Rectangle {
    id: control
    required property var look
    property var choices: []
    property var value
    signal chosen(var value)
    readonly property int current: choices.findIndex(choice => choice.value === value)
    readonly property real part: (width - 4 * look.scale) / Math.max(1, choices.length)
    implicitHeight: look.controlHeight + 2 * look.scale
    radius: 7 * look.scale
    color: look.colors.raisedSurface
    border.width: activeFocus ? 2 * look.scale : 0
    border.color: look.colors.accent
    activeFocusOnTab: true
    function step(by) {
        const next = Math.max(0, Math.min(choices.length - 1, current + by))
        if (next !== current) chosen(choices[next].value)
    }
    Keys.onLeftPressed: step(-1)
    Keys.onRightPressed: step(1)
    Rectangle {
        visible: control.current >= 0
        x: 2 * control.look.scale + control.current * control.part
        y: 2 * control.look.scale
        width: control.part
        height: parent.height - 2 * y
        radius: 5 * control.look.scale
        color: control.look.colors.surface
        border.width: control.look.scale
        border.color: control.look.colors.border
        Behavior on x { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
    }
    Repeater {
        model: control.choices
        Text {
            required property var modelData
            required property int index
            objectName: "Segment-" + modelData.value
            x: 2 * control.look.scale + index * control.part
            width: control.part
            height: control.height
            text: modelData.text
            font: control.look.bodyFont
            color: index === control.current ? control.look.colors.text : control.look.colors.mutedText
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            Accessible.role: Accessible.RadioButton
            Accessible.name: text
            Accessible.checked: index === control.current
            TapHandler { onTapped: { control.forceActiveFocus(); if (index !== control.current) control.chosen(modelData.value) } }
        }
    }
}
