// SPDX-License-Identifier: MIT
import QtQuick

// The bar over a page: `leading` tool groups, its title with a line below it,
// and more groups at the end. Buttons that there is no room for beside the
// beginning of the title go into a menu, as on macOS: from the last one on, and
// those that are essential after all others. It has to lie over the view below,
// which goes on under it as ScrollEdge says.
Item {
    id: root
    property alias title: label.text
    property alias subtitle: below.text
    property alias leading: before.data
    default property alias groups: after.data
    readonly property alias ground: ground // What the glass of the groups lies over.
    // What scrolls under it, and the height of a header between the two.
    property Flickable view: null
    property real headerHeight: 0
    // Where the groups at the end begin.
    readonly property real groupsStart: after.x
    readonly property Item moreButton: more
    readonly property real gap: 8 * GlassTheme.unit
    readonly property var crowdedOut: {
        let room = width - 24 * GlassTheme.unit + gap - (title === "" ? 0 : 24 * GlassTheme.unit - gap + (subtitle ? 96 * GlassTheme.unit : Math.min(label.implicitWidth, 96 * GlassTheme.unit)))
        const buttons = []
        for (const item of [...before.children, ...after.children]) {
            if (!item.visible) continue
            room -= gap
            if (item instanceof ToolGroup)
                buttons.push(...Array.from(item.face.children).filter(button => (button as ToolButton)?.wanted))
            else
                room -= item instanceof SearchField ? 110 * GlassTheme.unit : item.width
        }
        if (buttons.reduce((sum, button) => sum + button.implicitWidth, 0) <= room) return []
        room -= gap + more.implicitWidth
        const out = []
        for (const button of buttons.filter(button => button.essential).concat(buttons.filter(button => !button.essential))) {
            room -= button.implicitWidth
            if (room < 0) out.push(button)
        }
        return out
    }

    implicitHeight: 52 * GlassTheme.unit
    z: view ? 1 : 0

    GlassBackdrop {
        id: ground
        width: parent.width
        height: parent.height + (root.view?.visible ? root.headerHeight : 0)
        Rectangle {
            anchors.fill: parent
            color: GlassTheme.window
        }
        ScrollEdge {
            anchors.fill: parent
            view: root.view
            strong: root.headerHeight > 0
        }
    }
    Row {
        id: before
        x: 12 * GlassTheme.unit
        anchors.verticalCenter: parent.verticalCenter
        spacing: root.gap
    }
    Label {
        id: label
        x: before.width > 0 ? before.x + before.width + 12 * GlassTheme.unit : 20 * GlassTheme.unit
        width: Math.max(0, after.x - x - 12 * GlassTheme.unit)
        // Dots alone say nothing.
        visible: width >= Math.min(implicitWidth, 30 * GlassTheme.unit)
        height: below.text ? 30 * GlassTheme.unit : parent.height
        bottomPadding: below.text ? -8 * GlassTheme.unit : 0
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        font.pixelSize: (below.text ? 13 : 15) * GlassTheme.unit
        font.weight: Font.DemiBold
        opacity: 0.83
        Accessible.role: text.length > 0 ? Accessible.Heading : Accessible.NoRole
        Accessible.name: text
    }
    Label {
        id: below
        x: label.x
        y: 27 * GlassTheme.unit
        width: label.width
        visible: label.visible
        elide: Text.ElideRight
        font: GlassTheme.fontOf(GlassTheme.Small)
        color: GlassTheme.secondaryLabel
    }
    Row {
        id: after
        x: parent.width - width - 12 * GlassTheme.unit - (more.visible ? more.width + (width > 0 ? root.gap : 0) : 0)
        anchors.verticalCenter: parent.verticalCenter
        spacing: root.gap
    }
    ToolGroup {
        id: more
        x: parent.width - width - 12 * GlassTheme.unit
        anchors.verticalCenter: parent.verticalCenter
        backdrop: ground
        visible: root.crowdedOut.length > 0
        ToolButton {
            objectName: "ToolbarMore"
            icon.name: "overflow"
            tip: qsTr("More")
            onClicked: ContextMenu.openAtItem(menu, more)
            Menu {
                id: menu
                objectName: "ToolbarMoreMenu"
                Instantiator {
                    model: root.crowdedOut
                    delegate: MenuItem {
                        required property ToolButton modelData
                        text: modelData.tip || modelData.text
                        icon.name: modelData.icon.name
                        enabled: modelData.enabled
                        checkable: modelData.checked
                        checked: modelData.checked
                        onTriggered: modelData.click()
                    }
                    onObjectAdded: (index, object) => menu.insertItem(index, object as MenuItem)
                    onObjectRemoved: (index, object) => menu.removeItem(object as MenuItem)
                }
            }
        }
    }
}
