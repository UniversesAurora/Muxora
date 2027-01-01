// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// A whole number with a stepper beside its field.
T.SpinBox {
    id: control
    property int controlSize: GlassTheme.Regular
    property string suffix: ""
    // Set while the text is the user's: a value taken from it must not
    // rewrite the text under the cursor.
    property bool typing: false
    signal typed(string text)
    // The box has read what was typed.
    signal settled()

    font: GlassTheme.fontOf(controlSize)
    editable: true
    implicitWidth: 80 * GlassTheme.unit
    implicitHeight: GlassTheme.heightOf(controlSize)
    padding: 0
    leftPadding: 7 * GlassTheme.unit
    rightPadding: stepper.width + 4 * GlassTheme.unit + 7 * GlassTheme.unit
    // Parses a whole or decimal number, allowing surrounding whitespace and an
    // optional trailing `suffix`, rejecting any other trailing or mixed text.
    function parseNumber(text: string, allowDecimal: bool): real {
        let s = text.trim()
        if (suffix !== "") {
            const unit = suffix.trim()
            if (s.endsWith(suffix)) s = s.slice(0, -suffix.length).trim()
            else if (unit !== "" && s.endsWith(unit)) s = s.slice(0, -unit.length).trim()
        }
        const pattern = allowDecimal ? /^[+-]?(?:\d+(?:\.\d*)?|\.\d+)$/ : /^[+-]?\d+$/
        if (!pattern.test(s)) return NaN
        const parsed = Number(s)
        return isFinite(parsed) ? parsed : NaN
    }

    textFromValue: (value, locale) => value + suffix
    valueFromText: (text, locale) => {
        const number = parseNumber(text, false)
        return isNaN(number) ? value : Math.round(Math.min(to, Math.max(from, number)))
    }
    validator: null
    onValueModified: typing = false
    onActiveFocusChanged: if (!activeFocus) finish()
    function finish() {
        typing = false
        settled()
    }
    function selectAll() { contentItem.selectAll() }
    inputMethodHints: Qt.ImhFormattedNumbersOnly
    Accessible.description: displayText
    function accessibleIncreaseAction() { if (enabled) { increase(); valueModified() } }
    function accessibleDecreaseAction() { if (enabled) { decrease(); valueModified() } }

    contentItem: TextInput {
        Accessible.ignored: true
        Binding on text { value: control.displayText; when: !control.typing; restoreMode: Binding.RestoreNone }
        onTextEdited: {
            control.typing = true
            control.typed(text)
        }
        // After the box has read the text.
        onEditingFinished: Qt.callLater(control.finish)
        font: control.font
        color: control.enabled ? GlassTheme.label : GlassTheme.disabledLabel
        selectionColor: activeFocus ? GlassTheme.selectedText : GlassTheme.inactiveSelection
        selectedTextColor: color
        horizontalAlignment: TextInput.AlignRight
        verticalAlignment: TextInput.AlignVCenter
        readOnly: !control.editable
        inputMethodHints: control.inputMethodHints
        selectByMouse: true
        clip: width < contentWidth
    }
    background: Item {
        FieldFrame {
            width: parent.width - stepper.width - 4 * GlassTheme.unit
            height: parent.height
            field: control
            cornerRadius: GlassTheme.fieldRadiusOf(control.controlSize)
        }
        RoundRect {
            id: stepper
            anchors.right: parent.right
            width: GlassTheme.bySize(control.controlSize, 13, 17, 20, 23)
            height: parent.height
            radius: GlassTheme.fieldRadiusOf(control.controlSize)
            color: GlassTheme.fill
            opacity: control.enabled ? 1 : GlassTheme.disabledFill
            RoundRect {
                anchors.centerIn: parent
                anchors.alignWhenCentered: false
                width: parent.width * 0.7
                height: 1
                radius: 0.5 * GlassTheme.unit
                color: GlassTheme.ink(0.136)
            }
        }
    }
    component Half: Item {
        id: half
        required property bool pressed
        required property bool possible
        required property bool upwards
        width: stepper.width
        height: control.height / 2
        x: control.width - width
        // The stepper's shape, of which this half shows.
        clip: pressed
        RoundRect {
            y: half.upwards ? 0 : -half.height
            width: stepper.width
            height: control.height
            visible: half.pressed
            radius: stepper.radius
            color: GlassTheme.ink(0.1)
        }
        Mark {
            anchors.centerIn: parent
            anchors.alignWhenCentered: false
            anchors.verticalCenterOffset: half.upwards ? 1 : -1
            width: 7 * GlassTheme.unit
            height: 3.5 * GlassTheme.unit
            path: half.upwards ? "M 0 1 L 0.5 0 L 1 1" : "M 0 0 L 0.5 1 L 1 0"
            color: half.possible ? GlassTheme.label : GlassTheme.disabledLabel
        }
    }
    up.indicator: Half {
        pressed: control.up.pressed
        possible: control.enabled && (control.wrap || control.value < control.to)
        upwards: true
    }
    down.indicator: Half {
        y: control.height / 2
        pressed: control.down.pressed
        possible: control.enabled && (control.wrap || control.value > control.from)
        upwards: false
    }
}
