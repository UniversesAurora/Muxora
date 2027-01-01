// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi
import WindowSystem.Internal

// A group of tabs as in Finder, the bar above or below a card with the page,
// or as in Safari of macOS 27 with the tabs at the side, on a sheet of glass
// that lies over the edge of the card.
Item {
    id: root
    required property GroupItem group
    readonly property groupLook look: group.look
    // Of the page, which only moves with the bar: it must not be laid out
    // anew in every frame. It gets the size of `pageFit` as soon as nothing
    // moves (x is 0), or at once where that is larger.
    readonly property alias place: place
    readonly property rect pageFit: Qt.rect(Math.abs(barNow - barRest) + Math.abs(sideNow - sideRest) > 0.5 ? 1 : 0, 0,
                                            Math.max(0, frame.width - sideRest), Math.max(0, frame.height - barRest))
    // Where the background of the page goes: over the whole card, also below
    // the sheet of glass. In the page, so that it stays where it is while the
    // page moves aside.
    readonly property rect backgroundArea: Qt.rect(-place.x, 0, card.width, card.height)
    readonly property Item barArea: strip.item?.area ?? sheet.item
    readonly property bool rowsOpen: strip.item?.escapeOpen ?? false
    // A vertical tab strip auto-folds to icons when the group narrows, so its
    // minimum space contribution is the folded width rather than fullWidth.
    readonly property size around: Qt.size(group.width - frame.width + sideMin, group.height - frame.height + barRest)
    width: group.width
    height: group.height

    readonly property rect frame: group.frame
    readonly property real gap: 8 * GlassTheme.unit
    readonly property bool inTitle: strip.active && group.titlePlace !== null
    readonly property bool above: strip.item !== null && !inTitle
    readonly property real barNow: above ? strip.item.takenHeight + gap : 0
    readonly property real barRest: above ? strip.item.restHeight + gap : 0
    readonly property real roomForBar: frame.width - 2 * gap - group.pageMinimumWidth
    readonly property bool autoFolded: sheet.item !== null && frame.width > 0 && roomForBar < sheet.item.leastWidth
    readonly property bool effectiveFolded: look.folded || autoFolded
    readonly property real sideNow: sheet.item ? sheet.item.takenWidth + 2 * gap : 0
    readonly property real sideRest: sheet.item ? (effectiveFolded ? sheet.item.foldedWidth : sheet.item.fullWidth) + 2 * gap : 0
    readonly property real sideMin: sheet.item ? sheet.item.foldedWidth + 2 * gap : 0

    GlassBackdrop {
        id: scenery
        anchors.fill: parent
        replaces: true
        Rectangle { anchors.fill: parent; color: root.look.ground }
        RoundRect {
            id: card
            readonly property bool whole: root.frame.width === root.width && root.frame.height === root.height
            x: root.frame.x
            y: root.frame.y + (root.look.atEnd ? 0 : root.barNow)
            width: root.frame.width
            height: Math.max(0, root.frame.height - root.barNow)
            radius: whole ? 0 : 12 * GlassTheme.unit
            color: root.look.surface
        }
        Item {
            x: card.x
            y: card.y
            width: card.width
            height: card.height
            clip: true
            Item {
                id: place
                x: root.look.atEnd ? 0 : root.sideNow
                width: root.pageFit.width
                height: root.pageFit.height
            }
        }
        // Pages have corners: what is outside of those of the card lies over
        // them, and its edge.
        RoundRect {
            readonly property real reach: 6 * GlassTheme.unit
            visible: !card.whole
            x: card.x - reach
            y: card.y - reach
            width: card.width + 2 * reach
            height: card.height + 2 * reach
            radius: card.radius + reach
            color: "transparent"
            borderWidth: reach
            borderColor: root.look.ground
        }
        RoundRect {
            visible: !card.whole
            x: card.x
            y: card.y
            width: card.width
            height: card.height
            radius: card.radius
            color: "transparent"
            borderWidth: 1
            borderColor: GlassTheme.ink(0.08)
        }
    }

    Loader {
        id: strip
        active: root.look.shown && !root.look.upright
        parent: root.inTitle ? root.group.titlePlace : root
        x: root.inTitle ? 0 : root.frame.x
        y: root.inTitle ? 0 : root.look.atEnd ? root.frame.y + root.frame.height - height : root.frame.y
        width: root.inTitle ? parent?.width ?? 0 : root.frame.width
        height: item?.implicitHeight ?? 0
        sourceComponent: TabStrip { objectName: "TabStrip"; group: root.group; under: root.inTitle ? null : scenery }
    }

    // Only the part below the sheet is drawn once more for the glass.
    BackdropItem {
        id: below
        anchors.fill: sheet
        anchors.margins: -root.gap
        source: LiveLayer {
            parent: below
            anchors.fill: parent
            opacity: 0
            sourceItem: sheet.active ? scenery.source : null
            sourceRect: Qt.rect(below.x, below.y, below.width, below.height)
        }
    }
    Loader {
        id: sheet
        active: root.look.shown && root.look.upright
        x: root.look.atEnd ? root.frame.x + root.frame.width - width - root.gap : root.frame.x + root.gap
        y: root.frame.y + root.gap
        height: root.frame.height - 2 * root.gap
        sourceComponent: TabSheet {
            id: tabs
            objectName: "TabSheet"
            property bool dragStartedOverlay: false
            height: root.frame.height - 2 * root.gap
            backdrop: below
            onRight: root.look.atEnd
            folded: root.effectiveFolded
            canUnfold: !root.autoFolded
            roomWidth: root.frame.width > 0 ? root.roomForBar : -1
            fullWidth: {
                const wanted = root.look.columnWidth * GlassTheme.unit
                if (root.frame.width <= 0) return wanted
                if (root.autoFolded) return Math.min(wanted, Math.max(foldedWidth + GlassTheme.unit, root.frame.width - 2 * root.gap))
                return Math.max(leastWidth, Math.min(wanted, maxDragWidth))
            }
            busy: root.group.busy
            head: name.visible ? 34 * GlassTheme.unit : 0
            onDraggingChanged: {
                if (!dragging) return
                dragStartedOverlay = root.look.folded && !narrow
                root.group.beginColumnDrag()
            }
            onDragEnded: commit => root.group.endColumnDrag(commit)
            onWidthChosen: (width, folded) => {
                if (root.autoFolded) return
                root.group.changeColumn(width / GlassTheme.unit, folded, folded && !dragStartedOverlay)
            }
            onUsualWidthChosen: if (!root.autoFolded) root.group.changeColumn(0, root.look.folded)
            bar {
                strong: root.look.strong
                plain: root.look.plain
                model: root.group.tabs
                current: root.group.current
            }
            TabAnswers { owner: root.group; bar: tabs.bar }
            Text {
                id: name
                objectName: "TabGroupName"
                visible: root.look.name !== ""
                opacity: tabs.unfolded
                x: 18 * GlassTheme.unit
                y: 6 * GlassTheme.unit
                width: tabs.width - 2 * x
                height: 28 * GlassTheme.unit
                verticalAlignment: Text.AlignVCenter
                text: root.look.name
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: GlassTheme.secondaryLabel
                font: {
                    const font = ControlFont.sized(GlassTheme.baseFont, 12 * GlassTheme.unit)
                    font.weight = Font.Medium
                    return font
                }
            }
            NewTabButton {
                visible: root.look.plus
                owner: root.group
                backdrop: tabs.backdrop
                // Where it is as the bar is folded up: the pointer may already be on it.
                x: tabs.onRight ? tabs.width - width - 12 * GlassTheme.unit : 12 * GlassTheme.unit
                y: tabs.height - 40 * GlassTheme.unit
            }
            ToolGroup {
                visible: opacity > 0
                // Only once it does not lie over the button for a new tab.
                opacity: Math.max(0, 2 * tabs.unfolded - 1)
                buttonHeight: 28 * GlassTheme.unit
                backdrop: tabs.backdrop
                x: tabs.onRight ? 12 * GlassTheme.unit : tabs.width - width - 12 * GlassTheme.unit
                y: tabs.height - 40 * GlassTheme.unit
                GroupButton { visible: root.look.panel; owner: root.group; asks: GroupItem.UnpinCurrent; icon.name: "unpin"; tip: qsTranslate("WindowSystem", "Unpin current tab") }
                GroupButton { visible: root.look.panel; owner: root.group; asks: GroupItem.UnpinAll; icon.name: "window"; tip: qsTranslate("WindowSystem", "Unpin all sidebar tabs") }
                GroupButton { visible: tabs.bar.flow.range > 0; objectName: "TabListButton"; owner: root.group; asks: GroupItem.TabList; icon.name: "down"; tip: qsTranslate("WindowSystem", "All tabs") }
                GroupButton {
                    objectName: "FoldTabsButton"
                    owner: root.group
                    icon.name: "sidebar"
                    enabled: !root.autoFolded
                    tip: root.effectiveFolded ? qsTranslate("WindowSystem", "Show tab titles") : qsTranslate("WindowSystem", "Show only tab icons")
                    onClicked: root.group.setColumnFolded(!root.look.folded)
                }
            }
        }
    }
}
