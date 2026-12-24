// SPDX-License-Identifier: MIT
import QtQuick

// The state of something that runs, as a small round lamp.
RoundRect {
    enum Status { Off, Busy, On, Failed }
    property int status: StatusDot.Off
    width: 8 * GlassTheme.unit
    height: width
    radius: width / 2
    color: [GlassTheme.tertiaryLabel, GlassTheme.warning, GlassTheme.good, GlassTheme.destructive][status]
}
