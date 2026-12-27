import QtQuick
import QtQuick.Dialogs
import GlassUi

// Files of this computer or of a server; two folders beside each other when
// the user wants.
Page {
    id: root
    required property QtObject files
    readonly property real unit: GlassTheme.unit

    FilesView {
        id: left
        objectName: "FilesLeft"
        page: root.files
        browser: root.files.left
        side: 0
        focus: root.files.active === 0
        width: right.active ? Math.floor((parent.width - 1) / 2) : parent.width
        height: parent.height
    }
    Rectangle {
        visible: right.active
        x: left.width
        width: 1
        height: parent.height
        color: GlassTheme.separator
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
