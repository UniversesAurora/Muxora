import QtQuick
import QtQuick.Dialogs

// Files of this computer or of a server; two folders beside each other when
// the user wants.
FocusScope {
    id: root
    required property QtObject files
    required property var texts
    required property var colors
    required property font bodyFont
    required property font titleFont
    required property font subtitleFont
    required property font monoFont
    required property real scale
    readonly property real controlHeight: Math.round(metrics.height + 10 * scale)

    FontMetrics { id: metrics; font: root.bodyFont }

    FilesView {
        id: left
        objectName: "FilesLeft"
        look: root
        page: root.files
        browser: root.files.left
        side: 0
        focus: root.files.active === 0
        width: right.active ? Math.floor((parent.width - root.scale) / 2) : parent.width
        height: parent.height
    }
    Rectangle {
        visible: right.active
        x: left.width
        width: root.scale
        height: parent.height
        color: root.colors.border
    }
    Loader {
        id: right
        active: root.files.right !== null
        focus: root.files.active === 1
        x: left.width + root.scale
        width: parent.width - x
        height: parent.height
        sourceComponent: FilesView {
            objectName: "FilesRight"
            look: root
            page: root.files
            browser: root.files.right
            side: 1
            focus: true
        }
    }

    Loader { id: chooser }
    Component { id: fileDialog; FileDialog { fileMode: FileDialog.OpenFiles; onAccepted: root.files.uploadFiles(selectedFiles) } }
    Component { id: folderDialog; FolderDialog { onAccepted: root.files.downloadTo(selectedFolder) } }
    Connections {
        target: root.files
        function onFilesWanted() { chooser.sourceComponent = fileDialog; chooser.item.open() }
        function onFolderWanted() { chooser.sourceComponent = folderDialog; chooser.item.open() }
    }
}
