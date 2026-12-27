// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi
import WindowSystem.Internal

// The panels put away at the top or bottom, with their names, or only the
// symbols of some where there is little room. With still less there are fewer to
// be seen, and the wheel brings the others.
Glass {
    id: root
    required property StripItem strip
    readonly property EdgeBarItem owner: strip.content as EdgeBarItem
    readonly property real natural: Math.max(least, Math.ceil(bar.flow.neededWidth))
    readonly property real one: 32 * GlassTheme.unit
    readonly property real least: owner.count * one
    readonly property list<double> steps: Array.from({ length: owner.count }, (_, index) => (index + 1) * one).concat(natural)
    readonly property int keep: 2
    radius: Math.min(width, height) / 2
    dark: GlassTheme.dark
    opaqueness: GlassTheme.opaqueness
    unit: GlassTheme.unit
    state: Window.active ? GlassMaterial.Active : GlassMaterial.Inactive

    Binding { root.owner.view: root }
    Binding { root.owner.area: root }
    function entry(tab: int): rect {
        bar.flow.ensurePolished()
        const place = bar.flow.placeOf(tab), at = strip.parent.mapToItem(null, strip.place.x, strip.place.y)
        return Qt.rect(at.x + place.x, at.y, place.width, strip.place.height)
    }
    TabBar {
        id: bar
        objectName: "EdgeTabs"
        width: Math.max(1, root.width)
        height: root.height
        arrangement: TabFlow.Row
        snug: true
        model: root.owner.tabs
        current: root.owner.current
        Binding on greatestNameWidth { value: root.owner.greatestNameWidth; when: value > 0 }
        TabAnswers { owner: root.owner; bar: bar }
    }
}
