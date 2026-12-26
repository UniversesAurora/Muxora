// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The button for a new tab, which opens into the menu of all kinds.
ToolGroup {
    id: plus
    required property TabSet tabs
    required property BackdropItem window // For the menu.
    property bool openAtOnce: false
    property bool alignRight: true
    buttonHeight: 28
    ToolButton {
        icon.name: "add"
        implicitWidth: implicitHeight
        horizontalPadding: 0
        tip: "新建标签；右键或按住选择类型"
        onClicked: plus.tabs.add("PowerShell", "terminal")
        onPressAndHold: newMenu.open()
    }
    TapHandler { acceptedButtons: Qt.RightButton; onTapped: newMenu.open() }
    Timer { running: plus.openAtOnce && plus.visible; interval: 1000; onTriggered: newMenu.open() }
    DropMenu {
        id: newMenu
        parent: plus
        backdrop: plus.window
        alignRight: plus.alignRight
        DropMenuItem { text: "PowerShell"; icon.name: "terminal"; onTriggered: plus.tabs.add(text, "terminal") }
        DropMenuItem { text: "命令提示符"; icon.name: "terminal"; onTriggered: plus.tabs.add(text, "terminal") }
        DropMenuItem { text: "Ubuntu"; icon.name: "terminal"; onTriggered: plus.tabs.add(text, "terminal") }
        MenuSeparator {}
        DropMenuItem { text: "SSH 连接…"; icon.name: "server"; onTriggered: plus.tabs.add("新的 SSH", "server") }
        DropMenuItem { text: "文件传输"; icon.name: "transfers"; onTriggered: plus.tabs.add(text, "transfers") }
        DropMenuItem { text: "串口"; icon.name: "connect"; onTriggered: plus.tabs.add(text, "connect") }
        MenuSeparator {}
        DropMenuItem { text: "新窗口"; icon.name: "window" }
    }
}
