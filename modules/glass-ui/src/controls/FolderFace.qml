// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// The head of a folder of tabs in a TabBar. A click on it folds the tabs away
// or shows them again; dragged, it takes them along.
TabShell {
    id: folder
    required property string title
    required property string symbol // a dot without one
    required property int count // of all its tabs
    required property bool folded

    readonly property real markSize: symbol !== "" || column ? (column ? 17 : 14) * GlassTheme.unit : 9 * GlassTheme.unit
    readonly property color markColor: tint.a > 0 ? tint : GlassTheme.secondaryLabel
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
        enabled: !folder.naming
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
        x: folder.column && !folder.narrow ? 10 * GlassTheme.unit : folder.worded && !folder.column ? 9 * GlassTheme.unit : (folder.width - folder.markSize) / 2
        height: parent.height
        spacing: (folder.column ? 9 : 5) * GlassTheme.unit
        opacity: folder.buried ? 0 : 1
        Behavior on opacity { NumberAnimation { duration: 150 } }
        Item {
            width: folder.markSize
            height: parent.height
            RoundRect {
                visible: folder.symbol === ""
                anchors.centerIn: parent
                width: (folder.column ? 11 : 9) * GlassTheme.unit
                height: width
                radius: width / 2
                color: folder.markColor
            }
            Symbol {
                visible: folder.symbol !== ""
                x: (parent.width - width) / 2
                y: (parent.height - height) / 2
                name: folder.symbol
                shaded: true
                size: folder.markSize
                color: folder.markColor
            }
        }
        Text {
            height: parent.height
            verticalAlignment: Text.AlignVCenter
            visible: text !== "" && !folder.naming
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
        Loader {
            active: folder.naming
            visible: active
            y: (parent.height - height) / 2
            width: {
                if (folder.column) return Math.max(0, folder.width - 70 * GlassTheme.unit)
                const text = (item as NameField)?.contentWidth ?? 0
                return Math.max(70 * GlassTheme.unit, Math.min(130 * GlassTheme.unit, text + 14 * GlassTheme.unit))
            }
            height: 20 * GlassTheme.unit
            sourceComponent: NameField { shell: folder; name: folder.title; placeholderText: qsTr("Folder Name") }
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
        opacity: folder.hovered && !folder.naming ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 150 } }
        x: folder.width - 26 * GlassTheme.unit - width
        anchors.verticalCenter: parent.verticalCenter
        size: 12 * GlassTheme.unit
        icon.name: "add"
        tip: qsTr("New Tab in Folder")
        onClicked: folder.bar.newInFolderWanted(folder.tabId)
    }
}
