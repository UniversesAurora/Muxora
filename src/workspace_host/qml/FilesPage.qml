import QtQuick
import QtQuick.Dialogs
import GlassUi

// Files of this computer or of a server; two folders beside each other when
// the user wants.
Page {
    id: root
    required property QtObject files
    readonly property real unit: GlassTheme.unit
    readonly property real minSideWidth: 200 * unit
    readonly property real minTreeWidth: 120 * unit
    readonly property bool treeShown: root.files.treeVisible && root.width >= (right.active ? 640 : 480) * unit
    readonly property string activePlaceName: {
        const current = root.files.active === 1 && root.files.right ? root.files.right : root.files.left
        return root.files.places.find(place => place.value === current.place)?.text ?? ""
    }

    readonly property bool treeSeen: treeShown && visible // Reads nothing for a hidden tab.
    readonly property list<string> windowSystemKeyCapture: treeDivider.dragging || splitDivider.dragging ? ["Escape"] : []

    Component.onCompleted: root.files.setTreeShown(treeSeen)
    onTreeSeenChanged: root.files.setTreeShown(treeSeen)

    Loader {
        id: tree
        active: root.treeShown
        width: Math.max(root.minTreeWidth, Math.min(root.files.treeWidth * root.unit, root.width - (right.active ? 2 : 1) * root.minSideWidth))
        height: parent.height
        sourceComponent: FilesTree {
            page: root
            files: root.files
            placeName: root.activePlaceName
        }
    }

    FilesDivider {
        id: treeDivider
        property real before: 0
        objectName: "FilesTreeDivider"
        visible: tree.active
        x: tree.width
        height: parent.height
        onStarted: before = root.files.treeWidth
        onMoved: position => root.files.treeWidth = position / root.unit
        onCanceled: root.files.treeWidth = before
        onReset: root.files.treeWidth = 200
        onFinished: root.files.save()
    }

    Item {
        id: panes
        x: tree.active ? tree.width + 1 : 0
        width: parent.width - x
        height: parent.height
        readonly property real available: Math.max(0, width - 1)
        readonly property real clampedMin: Math.min(root.minSideWidth, Math.floor(available / 2))
        readonly property real leftWidth: right.active
            ? Math.round(Math.max(clampedMin, Math.min(available - clampedMin, available * root.files.splitRatio)))
            : width

        FilesView {
            id: left
            objectName: "FilesLeft"
            page: root.files
            browser: root.files.left
            side: 0
            focus: root.files.active === 0
            width: panes.leftWidth
            height: parent.height
        }
        FilesDivider {
            id: splitDivider
            property real before: 0
            objectName: "FilesDivider"
            visible: right.active
            x: left.width
            height: parent.height
            onStarted: before = root.files.splitRatio
            onMoved: position => root.files.splitRatio = Math.max(panes.clampedMin, Math.min(panes.available - panes.clampedMin, position)) / panes.available
            onCanceled: root.files.splitRatio = before
            onReset: root.files.splitRatio = 0.5
            onFinished: root.files.save()
        }
        Loader {
            id: right
            active: root.files.right !== null
            focus: root.files.active === 1
            x: left.width + 1
            width: parent.width - x
            height: parent.height
            sourceComponent: FilesView {
                objectName: "FilesRight"
                page: root.files
                browser: root.files.right
                side: 1
                focus: true
            }
        }
    }

    Loader { id: chooser }
    Component {
        id: fileDialog
        FileDialog {
            fileMode: FileDialog.OpenFiles
            onAccepted: root.files.uploadFiles(selectedFiles)
        }
    }
    Component {
        id: folderDialog
        FolderDialog { onAccepted: root.files.downloadTo(selectedFolder) }
    }
    Connections {
        target: root.files
        function onFilesWanted() {
            chooser.sourceComponent = fileDialog
            chooser.item.open()
        }
        function onFolderWanted() {
            chooser.sourceComponent = folderDialog
            chooser.item.open()
        }
        function onAddressWanted() { (root.files.active === 0 ? left : right.item).askForAddress() }
        function onRenameWanted() { (root.files.active === 0 ? left : right.item).beginRename() }
    }
}
