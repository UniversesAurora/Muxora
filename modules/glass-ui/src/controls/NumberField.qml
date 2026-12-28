// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// A spin box for whole or decimal numbers. Typing changes the number at once
// while it is in range.
SpinBox {
    id: control
    property int decimals: 0
    // Shown for the minimum, which then means none.
    property string emptyText: ""
    property real minimum: 0
    property real maximum: 100
    property real step: 1
    property real number: 0
    signal edited(real number)

    readonly property real factor: Math.pow(10, decimals) // `value` is whole
    from: Math.round(minimum * factor)
    to: Math.round(maximum * factor)
    stepSize: Math.max(1, Math.round(step * factor))
    value: Math.round(number * factor)
    implicitWidth: Math.max(80 * GlassTheme.unit, Math.ceil(Math.max(metrics.advanceWidth(textFromValue(from, locale)),
        metrics.advanceWidth(textFromValue(to, locale)))) + leftPadding + rightPadding)
    FontMetrics { id: metrics; font: control.font }
    textFromValue: (value, locale) => emptyText && value === from ? emptyText : (value / factor).toFixed(decimals) + suffix
    valueFromText: (text, locale) => {
        if (emptyText && text.trim() === emptyText) return from
        const parsed = parseNumber(text, decimals > 0)
        return isNaN(parsed) ? value : Math.round(Math.min(maximum, Math.max(minimum, parsed)) * factor)
    }
    // While typing: the last number told, which is not always the one that the
    // box ends with.
    property var told: undefined
    function tell(value: real) {
        told = value
        edited(value / factor)
    }
    onValueModified: tell(value)
    onTyped: text => {
        const typed = emptyText && text.trim() === emptyText ? minimum : parseNumber(text, decimals > 0)
        if (typed >= minimum && typed <= maximum) tell(Math.round(typed * factor))
    }
    onSettled: {
        if (told !== undefined && told !== value) tell(value)
        told = undefined
    }
}
