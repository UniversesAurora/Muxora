// SPDX-License-Identifier: MIT
pragma Singleton
import QtQuick
import GlassUi

// How alerts and sheets come to their window, of a share from 0 to 1 of the
// way. For those in the window and those that are a window of their own.
QtObject {
    readonly property int duration: GlassTheme.reduceMotion ? 0 : 267
    readonly property int fadeDuration: GlassTheme.reduceMotion ? 0 : 133

    // Of an alert, which grows past its size and settles.
    function alertScale(shown: real): real {
        if (GlassTheme.reduceMotion) return 1
        if (shown < 0.56) return 0.9 + 0.1175 * Math.pow(shown / 0.56, 2)
        return 1 + 0.00875 * (1 + Math.cos(Math.PI * (shown - 0.56) / 0.44))
    }
    // Of a sheet, which slides down to its place.
    function sheetOffset(shown: real): real {
        return GlassTheme.reduceMotion ? 0 : -16 * GlassTheme.unit * (1 + Math.cos(Math.PI * shown))
    }
}
