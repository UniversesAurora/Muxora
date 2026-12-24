// SPDX-License-Identifier: MIT
import QtQuick

Text {
    font: GlassTheme.fontOf(GlassTheme.Regular)
    color: enabled ? GlassTheme.label : GlassTheme.disabledLabel
    linkColor: GlassTheme.accent
    textFormat: Text.PlainText
}
