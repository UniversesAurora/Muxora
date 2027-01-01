import QtQuick
import QtQuick.Templates as T
import GlassUi

// Folder tree sidebar for the active file pane's machine. Follows the same
// flat ListView + ItemDelegate + Disclosure layout as SessionsPage.
FocusScope {
    id: root
    required property Page page
    required property var files
    required property string placeName
    readonly property real unit: GlassTheme.unit
    // Tree navigation keys belong to the tree, not to the file list commands.
    readonly property var windowSystemContextKeys: ({filesFocus: false})

    Rectangle {
        x: root.page.ground.x
        y: root.page.ground.y
        width: root.width - x
        height: root.page.ground.height
        color: Window.active ? GlassTheme.sidebar : GlassTheme.inactiveSidebar
    }
    Label {
        id: heading
        x: 14 * root.unit
        y: 12 * root.unit
        width: parent.width - 2 * x
        height: 20 * root.unit
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        font.pixelSize: 11 * root.unit
        font.weight: Font.DemiBold
        color: GlassTheme.secondaryLabel
        text: root.placeName
    }

    ListView {
        id: list
        objectName: "FilesTree"
        property int dropIndex: -1
        y: heading.y + heading.height + 6 * root.unit
        width: parent.width
        height: parent.height - y
        topMargin: 2 * root.unit
        bottomMargin: 8 * root.unit
        clip: true
        activeFocusOnTab: true
        boundsBehavior: Flickable.StopAtBounds
        acceptedButtons: Qt.NoButton
        keyNavigationEnabled: false
        highlightMoveDuration: 0
        T.ScrollBar.vertical: ScrollBar {}
        model: root.files.tree
        currentIndex: -1
        Accessible.role: Accessible.Tree

        function syncCurrent() {
            list.currentIndex = root.files.tree.current
            if (list.currentIndex >= 0) list.positionViewAtIndex(list.currentIndex, ListView.Contain)
        }
        function moveTo(index: int) {
            if (count === 0) return
            currentIndex = Math.max(0, Math.min(count - 1, index))
            positionViewAtIndex(currentIndex, ListView.Contain)
        }

        Component.onCompleted: syncCurrent()
        Connections {
            target: root.files.tree
            function onCurrentChanged() { list.syncCurrent() }
        }

        Keys.onUpPressed: moveTo(currentIndex < 0 ? 0 : currentIndex - 1)
        Keys.onDownPressed: moveTo(currentIndex < 0 ? 0 : currentIndex + 1)
        Keys.onLeftPressed: if (currentIndex >= 0) moveTo(root.files.tree.collapseOrParent(currentIndex))
        Keys.onRightPressed: if (currentIndex >= 0) moveTo(root.files.tree.expandOrChild(currentIndex))
        Keys.onReturnPressed: if (currentIndex >= 0) root.files.openFromTree(currentIndex)
        Keys.onEnterPressed: if (currentIndex >= 0) root.files.openFromTree(currentIndex)
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Home) {
                moveTo(0)
                event.accepted = true
            } else if (event.key === Qt.Key_End) {
                moveTo(count - 1)
                event.accepted = true
            }
        }

        delegate: ItemDelegate {
            id: row
            required property var model
            required property int index
            objectName: "FilesTreeRow/" + model.name
            margin: 8 * root.unit
            width: list.width
            implicitHeight: 24 * root.unit
            cornerRadius: 6 * root.unit
            leftPadding: margin + (4 + 10 * model.depth) * root.unit
            highlighted: ListView.isCurrentItem || list.dropIndex === index
            emphasized: list.activeFocus || list.dropIndex === index
            Accessible.name: model.name
            Accessible.expandable: model.hasChildren
            Accessible.expanded: model.open
            Accessible.onToggleAction: if (model.hasChildren) root.files.tree.toggle(row.index)
            onClicked: {
                list.forceActiveFocus(Qt.MouseFocusReason)
                list.currentIndex = row.index
                root.files.openFromTree(row.index)
            }
            contentItem: Item {
                Disclosure {
                    id: arrow
                    objectName: "FilesTreeArrow/" + row.model.name
                    anchors.verticalCenter: parent.verticalCenter
                    visible: row.model.hasChildren
                    width: 16 * root.unit
                    focusPolicy: Qt.NoFocus
                    Accessible.ignored: true
                    checkable: false
                    checked: row.model.open
                    onClicked: root.files.tree.toggle(row.index)
                }
                Symbol {
                    id: glyph
                    x: 16 * root.unit
                    anchors.verticalCenter: parent.verticalCenter
                    size: 15 * root.unit
                    name: row.model.symbol
                    shaded: true
                    color: row.accented ? GlassTheme.accentLabel : GlassTheme.accent
                }
                Label {
                    x: glyph.x + glyph.width + 6 * root.unit
                    width: Math.max(0, parent.width - x)
                    height: parent.height
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    text: row.model.name
                    color: row.accented ? GlassTheme.accentLabel : GlassTheme.label
                }
            }
        }
    }
    DropArea {
        readonly property string type: "application/x-muxora-files"
        anchors.fill: list
        function takes(drag) { return drag.hasUrls || drag.formats.includes(type) }
        function rowAt(x: real, y: real): int {
            const at = list.contentItem.mapFromItem(list, x, y)
            return list.indexAt(at.x, at.y)
        }
        onEntered: drag => drag.accepted = takes(drag)
        onPositionChanged: drag => list.dropIndex = rowAt(drag.x, drag.y)
        onExited: list.dropIndex = -1
        onDropped: drop => {
            const row = rowAt(drop.x, drop.y)
            list.dropIndex = -1
            if (row < 0) return
            const ours = drop.formats.includes(type) ? drop.getDataAsArrayBuffer(type) : new ArrayBuffer(0)
            root.files.dropOnTree(row, drop.urls, ours)
            drop.accept(Qt.CopyAction)
        }
    }
}
