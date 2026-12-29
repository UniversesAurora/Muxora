// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// A submenu of a DropMenu: beside it, as on iPadOS, or where there is no room
// at either side over it, as on iOS. There the row it belongs to becomes its
// title, which leads back.
DropLevel {
    id: control
    readonly property DropMenuItem row: parent as DropMenuItem
    backdrop: outer?.backdrop ?? null
    small: !over
    // At the side it covers a little of the edge of the menu.
    overlap: over ? width : 10 * point
    width: Math.min(over && outer ? Math.max(implicitWidth, outer.width) : implicitWidth, maxWidth)
    corner: Qt.point(leftwards ? width : 0, 0)
    hinge: corner

    // How far the menu that it belongs to is from here, and where its row is.
    readonly property point way: {
        if (!outer?.visible) return Qt.point(0, 0)
        const popup = outer.contentItem.parent
        const mine = contentItem.parent
        return Qt.point(popup.x - mine.x, popup.y - mine.y)
    }
    readonly property rect rowPlace: row && outer?.visible
        ? Qt.rect(way.x + outer.padding, way.y + outer.padding + row.y - outer.list.contentY, row.width, row.height) : Qt.rect(0, 0, 0, 0)
    readonly property bool leftwards: way.x > 0
    // It stays at its row while that menu makes room.
    function shiftAt(yielding: real): point {
        if (!outer?.visible) return Qt.point(0, 0)
        const still = outer.afterCover ? outer.corner : outer.hinge
        const x = way.x + still.x - (leftwards ? width : 0)
        const y = way.y + still.y - rowPlace.y
        return Qt.point(x * (1 - yielding), y * (1 - yielding))
    }
    readonly property point shift: over ? Qt.point(0, 0) : shiftAt(outer?.yielding ?? 1)

    // Goes with all menus into the button.
    property bool folding: false
    readonly property bool allLeave: leaving && !outermost.opened
    onAllLeaveChanged: {
        if (!allLeave || GlassTheme.reduceMotion) return
        folding = true
        folded.target = 0
    }
    SpringValue {
        id: folded
        response: 0.35
        damping: 0.85
        enabled: !GlassTheme.reduceMotion
        onMovingChanged: control.checkExit()
    }
    readonly property real foldScale: 44 / 236 + (1 - 44 / 236) * folded.value
    readonly property point foldTo: {
        if (!folding) return Qt.point(0, 0)
        const popup = outermost.contentItem.parent
        const mine = contentItem.parent
        return Qt.point(popup.x + outermost.hinge.x - mine.x, popup.y + outermost.hinge.y - mine.y)
    }
    drawn: Qt.rect(foldTo.x + (morph.rect.x + shift.x - foldTo.x) * foldScale, foldTo.y + (morph.rect.y + shift.y - foldTo.y) * foldScale,
                   morph.rect.width * foldScale, morph.rect.height * foldScale)
    drawnScale: morph.scale * foldScale
    drawnOpacity: (over ? 1 : morph.shown) * folded.value
    rowsShown: over ? morph.shown : 1
    cut: over ? padding * (1 - morph.grown) : 0

    SubmenuMorph {
        id: morph
        open: control.visible && (!control.leaving || control.folding)
        over: control.over
        still: GlassTheme.reduceMotion
        unit: control.point
        // Over the menu, that shift is part of the way.
        menuPlace: {
            const shift = control.over && !GlassTheme.reduceMotion ? control.shiftAt(control.coveredScale) : Qt.point(0, 0)
            return Qt.rect(shift.x, shift.y, control.width, control.height)
        }
        rowPlace: control.rowPlace
        onMovingChanged: control.checkExit()
    }

    function checkExit() {
        if (leaving && !morph.moving && (!folding || !folded.moving)) MenuOpener.finishExit(control)
    }
    onLeavingChanged: if (leaving && !morph.moving && (!folding || !folded.moving)) Qt.callLater(checkExit)

    function checkLayout() {
        if (opened && outer?.opened && outer.covers(control) !== over) close()
    }
    onImplicitWidthChanged: checkLayout()
    Connections {
        target: control.outer?.contentItem?.parent ?? null
        function onXChanged() { control.checkLayout() }
        function onWidthChanged() { control.checkLayout() }
    }
    Connections {
        target: control.outer?.parent?.Window.window ?? null
        function onWidthChanged() { control.checkLayout() }
    }

    onAboutToShow: {
        over = outer.covers(control)
        folding = false
        folded.jump(1)
    }
    // Qt gives the keys back only when nothing of it is seen any more, and then
    // to any menu that does not have them. They are where they belong before.
    onAboutToHide: {
        if (outer?.opened && outer.contentItem && outer.contentItem.visible && outer.contentItem.enabled)
            outer.contentItem.forceActiveFocus(Qt.PopupFocusReason)
    }
    property Item keysAt: null
    Connections {
        target: control.contentItem
        function onVisibleChanged() {
            if (!target.visible) control.keysAt = control.outer?.opened ? control.outer.contentItem.Window.activeFocusItem : null
        }
    }
    onClosed: {
        morph.finish()
        const target = keysAt
        keysAt = null
        // Undo Qt's exit-transition focus theft back to the still-open parent menu.
        if (target && target.Window.window && target.visible && target.enabled)
            target.forceActiveFocus(Qt.PopupFocusReason)
    }
    // The keys go on from the row they came from, the pointer does not.
    function goBack() {
        close()
        outer.clearCurrent()
    }
    Transition { id: exitHold; PauseAnimation { duration: 10000 } }
    exit: GlassTheme.reduceMotion ? null : exitHold

    header: over ? title : null
    Component {
        id: title
        Item {
            width: ListView.view?.width ?? 0
            height: control.titleHeight
            DropMenuItem {
                width: parent.width
                text: control.title
                icon.name: control.row?.symbol ?? ""
                column: control.row?.column ?? 0
                titled: morph.titled
                wasLit: !control.leaving
                Accessible.role: Accessible.Button
                onClicked: control.goBack()
            }
            Rectangle {
                x: 12 * control.point
                y: 46 * control.point
                width: parent.width - 2 * x
                height: 1
                color: GlassTheme.ink(control.list.lineOpacity)
            }
        }
    }

    closePolicy: over ? T.Popup.CloseOnEscape : T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent | T.Popup.CloseMultiple
    background: Item {
        id: ground
        // A click anywhere beside it leads back, and chooses nothing there.
        MouseArea {
            anchors.fill: parent
            anchors.margins: -1e4
            visible: control.over && control.opened
            acceptedButtons: Qt.AllButtons
            onClicked: mouse => { if (!ground.contains(mapToItem(ground, mouse.x, mouse.y))) control.goBack() }
        }
        GlassGroup {
            id: glass
            anchors.fill: parent
            anchors.margins: -120 * GlassTheme.unit
            backdrop: control.backdrop
            dark: GlassTheme.dark
            opaqueness: GlassTheme.opaqueness
            unit: control.point
            shortSide: Math.min(control.width, control.height)
            opacity: control.drawnOpacity * Math.min(1, 2 * control.rowsShown)
            softness: morph.moving ? 0 : -1 // for DropRows
            Glass {
                group: glass
                x: control.place.x - glass.x
                y: control.place.y - glass.y
                width: control.place.width
                height: control.place.height
                radius: Math.min(control.cornerRadius * control.placeScale, width / 2, height / 2)
                isMenu: true
                flexItem: control.contentItem.parent
                pressed: control.held && !GlassTheme.reduceMotion
                pressPoint: control.heldAt
            }
        }
        // What it lies over gets blurred and fades.
        LiveLayer {
            id: under
            sourceItem: morph.moving && control.over ? control.outer?.list ?? null : null
            sourceRect: Qt.rect(-control.padding, -control.padding, control.outer?.width ?? 0, control.outer?.height ?? 0)
            mipmap: true
            visible: false
        }
        DropRows {
            level: control
            field: glass
            visible: morph.moving
            symbol: control.over ? under : rows
            symbolSize: Qt.size(under.sourceRect.width, under.sourceRect.height)
            buttonRect: {
                const place = control.outer?.place ?? Qt.rect(0, 0, 0, 0)
                return onDrops(Qt.rect(control.way.x + place.x, control.way.y + place.y, place.width, place.height))
            }
            buttonScale: control.outer?.placeScale ?? 1
            buttonShown: control.over ? (1 - control.rowsShown) * (control.outer?.list.opacity ?? 0) : 0
            buttonBlur: 5 * control.point * control.rowsShown
        }
    }
}
