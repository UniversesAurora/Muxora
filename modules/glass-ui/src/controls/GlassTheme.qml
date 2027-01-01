// SPDX-License-Identifier: MIT
pragma Singleton
import QtQuick

// What all controls have in common. The program may set the first block; the
// rest follows from it. Colors are the ones macOS 27 computes for a window in
// use, or for one that is not where the name says so.
QtObject {
    id: theme

    enum Size { Mini, Small, Regular, Large }

    property bool dark: Application.styleHints.colorScheme === Qt.Dark
    property color accent: "#007aff"
    // Of all Liquid Glass: 0 the clearest, 1 the most tinted.
    property real opaqueness: 0
    // Things fade where they would otherwise grow, swing or stretch.
    property bool reduceMotion: Application.styleHints.accessibility.motionPreference === Qt.MotionPreference.ReducedMotion || !DisplayState.on
    // Of all text; the size of the text goes with `unit`.
    property font baseFont: Application.font
    // How long a point of macOS is in logical pixels. All controls and their
    // text grow with it, by the zoom of the program and its text size.
    property real unit: 1

    // Black over light, white over dark.
    function ink(opacity: real): color { return dark ? Qt.rgba(1, 1, 1, opacity) : Qt.rgba(0, 0, 0, opacity) }
    // Black when white has a contrast ratio below 2 against `background`, white otherwise.
    function onColor(background: color): color {
        const linear = channel => channel <= 0.04045 ? channel / 12.92 : Math.pow((channel + 0.055) / 1.055, 2.4)
        const luminance = 0.2126 * linear(background.r) + 0.7152 * linear(background.g) + 0.0722 * linear(background.b)
        return 1.05 / (luminance + 0.05) < 2 ? Qt.rgba(0, 0, 0, 1) : Qt.rgba(1, 1, 1, 1)
    }
    function bySize(size: int, mini: real, small: real, regular: real, large: real): real {
        return (size === GlassTheme.Regular ? regular : size === GlassTheme.Large ? large : size === GlassTheme.Small ? small : mini) * unit
    }
    function fontOf(size: int): font {
        return ControlFont.sized(baseFont, bySize(size, 9, 11, 13, 13))
    }
    // As large as SF Symbols are beside such text.
    function symbolSize(beside: font): real { return Math.round(beside.pixelSize * 16 / 13) }
    function heightOf(size: int): real { return bySize(size, 16, 20, 24, 28) }
    // Of buttons and all that looks like one; the large ones are capsules.
    function radiusOf(size: int): real { return bySize(size, 4, 5, 6, 14) }
    // Of what has a value in it.
    function fieldRadiusOf(size: int): real { return bySize(size, 4, 5, 6, 7) }

    readonly property color label: ink(0.847)
    readonly property color secondaryLabel: ink(0.498)
    readonly property color tertiaryLabel: ink(0.259)
    readonly property color disabledLabel: ink(0.25)
    readonly property color glassLabel: ink(1) // on glass that lies over anything
    readonly property color inactiveGlassLabel: ink(0.36)
    readonly property color accentLabel: onColor(accent)
    readonly property color accentSecondaryLabel: Qt.alpha(accentLabel, 0.75)
    readonly property color destructive: dark ? "#ff4245" : "#ff383c"
    readonly property color warning: dark ? "#ff9230" : "#ff8d28"
    readonly property color good: dark ? "#30d158" : "#34c759"
    readonly property color window: dark ? "#1e1f24" : "#ffffff"
    readonly property color separator: ink(0.1)
    readonly property color sidebar: dark ? "#252626" : "#ededed"
    readonly property color inactiveSidebar: dark ? "#24262b" : "#f2f2f2"
    readonly property color card: ink(0.03)
    readonly property color rowSeparator: ink(0.05) // in a card
    readonly property color stripe: ink(0.045) // every second row of a table

    readonly property color fill: ink(0.0756)         // buttons, segments
    readonly property color trackFill: ink(0.098)     // sliders, switches, check boxes
    readonly property color pressed: Qt.rgba(0, 0, 0, 0.098) // over any fill
    readonly property real disabledFill: 0.5          // opacity

    // Of what is under the pointer on glass, in added light. It comes and goes
    // slowly: together with the light of a press, a jump looks like a flash.
    readonly property real glassLight: dark ? 0.08 : -0.05
    readonly property int hoverFade: reduceMotion ? 0 : 200
    readonly property color accentFill: Qt.tint(accent, ink(0.0245))
    // Instead of the accent in windows that are not active. What lies on
    // them is drawn as a label then, no longer in `accentLabel`.
    readonly property color inactiveFill: ink(0.145)
    readonly property color inactiveSegment: ink(0.131)
    readonly property color inactiveProgress: "#aaaaaa"

    readonly property color field: dark ? Qt.rgba(0.0863, 0.0863, 0.0863, 0.85) : Qt.rgba(1, 1, 1, 0.85)
    readonly property color fieldBorder: dark ? Qt.rgba(1, 1, 1, 0.0471) : Qt.rgba(0, 0, 0, 0.0784)
    readonly property color selectedText: Qt.alpha(accent, dark ? 0.45 : 0.3)
    readonly property color focusRing: Qt.alpha(accent, 0.5)

    // Selected rows and highlighted menu items.
    readonly property color selection: Qt.darker(accent, 1.18)
    readonly property color inactiveSelection: ink(0.1)

    // Panels where there is no glass.
    readonly property color panel: dark ? "#2c2c2e" : "#f6f6f6"
    readonly property color panelBorder: ink(dark ? 0.12 : 0.1)
    readonly property color toolTip: dark ? "#4b4b49" : "#e8e8e7"
    // While it runs, the next tool tip comes sooner.
    readonly property Timer toolTipLeft: Timer { interval: 500 }
    readonly property int toolTipDelay: toolTipLeft.running ? 250 : 1500
    // The one that came up last. Others may still fade, but are not seen.
    property QtObject latestToolTip: null
    // Over a window that has to wait for something open on it.
    readonly property color pale: dark ? Qt.rgba(0.078, 0.086, 0.096, 0.61) : Qt.rgba(0.667, 0.667, 0.667, 0.604)
}
