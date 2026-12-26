// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// The head of a folder of tabs in a TabBar. A click on it folds the tabs away
// or shows them again; dragged, it takes them along.
TabShell {
    id: folder
    required property string title
    required property int count // of all its tabs
    required property bool folded

    readonly property real symbolSize: (column ? 17 : 14) * GlassTheme.unit
    readonly property bool narrow: width < 60 * GlassTheme.unit
    // The words only where they fit.
    readonly property bool worded: column ? !narrow : restWidth >= ownWidth - 1
    ownWidth: Math.min(Math.ceil(row.implicitWidth) + 18 * GlassTheme.unit, 180 * GlassTheme.unit)

    Accessible.role: Accessible.Button
    Accessible.name: title || qsTr("Folder")
    Accessible.checkable: true
    Accessible.checked: !folded
    Accessible.onPressAction: bar.folderClicked(tabId)
    Accessible.onToggleAction: bar.folderClicked(tabId)
    TapHandler {
        gesturePolicy: TapHandler.DragThreshold
        onTapped: if (!plus.hovered) folder.bar.folderClicked(folder.tabId)
    }

    RoundRect {
        anchors.fill: parent
        radius: height / 2
        color: GlassTheme.ink(GlassTheme.dark ? 0.07 : 0.05)
        visible: opacity > 0
        opacity: folder.hovered || folder.held ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 150 } }
    }
    Row {
        id: row
        // In a column it begins where the symbols of the tabs are.
        x: folder.column && !folder.narrow ? 10 * GlassTheme.unit : folder.worded && !folder.column ? 9 * GlassTheme.unit : (folder.width - folder.symbolSize) / 2
        height: parent.height
        spacing: (folder.column ? 9 : 5) * GlassTheme.unit
        opacity: folder.buried ? 0 : 1
        Behavior on opacity { NumberAnimation { duration: 150 } }
        Symbol {
            anchors.verticalCenter: parent.verticalCenter
            name: "folder"
            filled: true
            size: folder.symbolSize
            color: folder.tint
        }
        Text {
            height: parent.height
            verticalAlignment: Text.AlignVCenter
            visible: text !== ""
            opacity: folder.worded ? 1 : 0
            width: Math.min(Math.ceil(implicitWidth), folder.column ? folder.width - 120 * GlassTheme.unit : 130 * GlassTheme.unit)
            text: folder.title
            textFormat: Text.PlainText
            elide: Text.ElideRight
            color: GlassTheme.label
            font: {
                const font = ControlFont.sized(GlassTheme.baseFont, (folder.column ? 13 : 12) * GlassTheme.unit)
                font.weight = Font.Medium
                return font
            }
        }
        Text {
            height: parent.height
            verticalAlignment: Text.AlignVCenter
            visible: folder.folded || folder.held
            opacity: folder.worded ? 1 : 0
            text: folder.count
            color: GlassTheme.secondaryLabel
            font: ControlFont.sized(GlassTheme.baseFont, (folder.column ? 12 : 11) * GlassTheme.unit)
        }
    }
    Mark {
        visible: folder.column && !folder.narrow
        x: folder.width - 18 * GlassTheme.unit
        anchors.verticalCenter: parent.verticalCenter
        width: 4 * GlassTheme.unit
        height: 8 * GlassTheme.unit
        thickness: 1.4 * GlassTheme.unit
        path: "M 0 0 L 1 0.5 L 0 1"
        color: GlassTheme.secondaryLabel
        rotation: folder.folded ? 0 : 90
        Behavior on rotation { enabled: !GlassTheme.reduceMotion; NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
    }
    IconButton {
        id: plus
        visible: folder.column && !folder.narrow && opacity > 0
        opacity: folder.hovered ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 150 } }
        x: folder.width - 26 * GlassTheme.unit - width
        anchors.verticalCenter: parent.verticalCenter
        size: 12 * GlassTheme.unit
        icon.name: "add"
        tip: qsTr("New Tab in Folder")
        onClicked: folder.bar.newInFolderWanted(folder.tabId)
    }
}
