// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls.Basic as Basic

// A number box for whole or decimal numbers with an optional unit. The unit
// is only shown: typing reads the leading number and applies it at each key
// while it is in range, as QSpinBox's keyboard tracking does; finishing
// restores the unit, and text without a number keeps the last valid value.
// Its arrows show while hovered or focused.
Basic.SpinBox {
    id: control
    required property SettingsStyle style
    readonly property real unit: style.unit
    property int decimals: 0
    property string suffix: ""
    // Shown for the minimum, which then means none (QSpinBox's special value).
    property string emptyText: ""
    property real minimum: 0
    property real maximum: 100
    property real step: 1
    readonly property real factor: Math.pow(10, decimals)
    // The value in its own unit; `value` holds it scaled to an integer.
    property real number: 0
    signal edited(real number)
    font: style.font
    editable: true
    from: Math.round(minimum * factor)
    to: Math.round(maximum * factor)
    stepSize: Math.max(1, Math.round(step * factor))
    value: Math.round(number * factor)
    implicitHeight: style.controlHeight
    implicitWidth: Math.max(96 * unit, contentItem.implicitWidth + 2 * up.indicator.width)
    leftPadding: 5 * unit
    rightPadding: up.indicator.width + 2 * unit
    validator: null
    textFromValue: (value, locale) => emptyText && value === from ? emptyText : (value / factor).toFixed(decimals) + suffix
    valueFromText: (text, locale) => {
        if (emptyText && text === emptyText) return from
        const parsed = parseFloat(text)
        return isNaN(parsed) ? value : Math.round(Math.min(maximum, Math.max(minimum, parsed)) * factor)
    }
    // A step or a finished edit shows the value again.
    onValueModified: { typing = false; edited(value / factor) }
    // Set while the text is the user's: a value applied from it must not
    // rewrite the text under the cursor.
    property bool typing: false
    function typed(text) {
        typing = true
        if (emptyText && text === emptyText) { edited(minimum); return }
        const parsed = parseFloat(text)
        if (!isNaN(parsed) && parsed >= minimum && parsed <= maximum
                && Math.round(parsed * factor) !== value) edited(Math.round(parsed * factor) / factor)
    }
    onActiveFocusChanged: if (!activeFocus) typing = false
    function selectAll() { contentItem.selectAll() }
    contentItem: TextInput {
        Binding on text { value: control.displayText; when: !control.typing; restoreMode: Binding.RestoreNone }
        onTextEdited: control.typed(text)
        // After the box has read the text, which it clamps into range.
        onEditingFinished: Qt.callLater(() => { control.typing = false })
        font: control.font
        color: control.enabled ? control.style.colors.text : control.style.colors.muted
        selectionColor: control.style.colors.selection
        selectedTextColor: control.style.colors.selectionText
        selectByMouse: true
        readOnly: !control.editable
        verticalAlignment: TextInput.AlignVCenter
        inputMethodHints: Qt.ImhFormattedNumbersOnly
    }
    readonly property bool arrowsShown: (hovered || activeFocus) && enabled
    up.indicator: Rectangle {
        x: control.width - width - control.unit
        y: control.unit
        width: 16 * control.unit
        height: control.height / 2 - control.unit
        visible: control.arrowsShown
        color: control.up.pressed ? control.style.colors.selection : control.up.hovered ? control.style.colors.buttonHover : "transparent"
        Text { anchors.centerIn: parent; text: "▴"; font: control.font; color: control.style.colors.text }
    }
    down.indicator: Rectangle {
        x: control.width - width - control.unit
        y: control.height / 2
        width: 16 * control.unit
        height: control.height / 2 - control.unit
        visible: control.arrowsShown
        color: control.down.pressed ? control.style.colors.selection : control.down.hovered ? control.style.colors.buttonHover : "transparent"
        Text { anchors.centerIn: parent; text: "▾"; font: control.font; color: control.style.colors.text }
    }
    background: Rectangle {
        color: control.enabled ? control.style.colors.surface : control.style.colors.raised
        border.width: control.unit
        border.color: control.activeFocus ? control.style.colors.focus : control.style.colors.border
    }
}
