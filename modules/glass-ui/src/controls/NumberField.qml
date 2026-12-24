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
        if (emptyText && text === emptyText) return from
        const parsed = parseFloat(text)
        return isNaN(parsed) ? value : Math.round(Math.min(maximum, Math.max(minimum, parsed)) * factor)
    }
    onValueModified: edited(value / factor)
    onTyped: text => {
        if (emptyText && text === emptyText) { edited(minimum); return }
        const parsed = parseFloat(text)
        if (!isNaN(parsed) && parsed >= minimum && parsed <= maximum) edited(Math.round(parsed * factor) / factor)
    }
}
