// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates
import GlassUi

Item {
    id: root
    // Opens one of the popups at once, to look at a picture of it.
    property string open: ""
    property bool onTop: false

    component Part: Column {
        property alias title: heading.text
        spacing: 12
        Label {
            id: heading
            font.weight: Font.DemiBold
        }
    }
    component Line: Row { spacing: 12 }

    GlassBackdrop {
        id: scenery
        anchors.fill: parent
        Rectangle {
            anchors.fill: parent
            color: GlassTheme.window
        }
        Wallpaper {
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            width: parent.width - 700
            dark: GlassTheme.dark
        }
        Flow {
            x: 32
            y: 24
            width: 640
            height: parent.height - 48
            flow: Flow.TopToBottom
            spacing: 28

            Part {
                title: "Buttons"
                Line {
                    Button { text: "OK"; highlighted: true }
                    Button { text: "Cancel" }
                    Button { text: "Delete"; destructive: true }
                    Button { text: "Disabled"; enabled: false }
                    Button { icon.name: "add" }
                }
                Line {
                    Button { text: "Mini"; controlSize: GlassTheme.Mini }
                    Button { text: "Small"; controlSize: GlassTheme.Small }
                    Button { text: "Regular" }
                    Button { text: "Large"; controlSize: GlassTheme.Large; icon.name: "folder" }
                }
                WindowButtons {}
            }
            Part {
                title: "Choices"
                Line {
                    CheckBox { text: "On"; checked: true }
                    CheckBox { text: "Off" }
                    CheckBox { text: "Mixed"; tristate: true; checkState: Qt.PartiallyChecked }
                    CheckBox { text: "Disabled"; checked: true; enabled: false }
                }
                Line {
                    RadioButton { text: "One"; checked: true }
                    RadioButton { text: "Two" }
                    RadioButton { text: "Three"; enabled: false }
                }
                Line {
                    Switch { checked: true }
                    Switch {}
                    Switch { checked: true; controlSize: GlassTheme.Small }
                    Switch { checked: true; controlSize: GlassTheme.Mini }
                    Switch { checked: true; enabled: false }
                }
                SegmentedControl { segments: ["Day", "Week", "Month"]; currentIndex: 1 }
                ComboBox {
                    id: combo
                    backdrop: scenery
                    model: ["Automatic", "Light", "Dark", "Something longer"]
                    currentIndex: 1
                }
            }
            Part {
                title: "Values"
                Slider { value: 0.4; width: 220 }
                Slider { value: 0.5; width: 220; stepSize: 0.25; ticks: 5 }
                Slider { value: 0.6; width: 220; enabled: false }
                Line {
                    ProgressBar { value: 0.6 }
                    BusyIndicator {}
                }
                ProgressBar { indeterminate: true }
                SpinBox { value: 14; from: 6; to: 72 }
            }
            Part {
                title: "Text"
                TextField { text: "Some text"; width: 220 }
                TextField { placeholderText: "Placeholder"; width: 220 }
                SearchField { width: 220 }
                TextArea {
                    width: 260
                    height: 80
                    text: "One line after another,\nand one more, which is long enough to be wrapped.\nThree\nFour\nFive"
                }
            }
            Part {
                title: "Lists"
                Card {
                    width: 280
                    CardRow {
                        title: "Follow the system"
                        detail: "Light by day, dark by night"
                        Switch { checked: true; controlSize: GlassTheme.Small }
                    }
                    CardRow {
                        title: "Transparency"
                        Slider { width: 110 }
                    }
                }
                Column {
                    width: 200
                    ItemDelegate { width: parent.width; text: "Selected"; highlighted: true; emphasized: true }
                    ItemDelegate { width: parent.width; text: "Selected elsewhere"; highlighted: true }
                    ItemDelegate { width: parent.width; text: "A row" }
                }
                Disclosure { text: "Advanced"; checked: true }
            }
        }
    }

    Column {
        anchors.right: parent.right
        anchors.rightMargin: 40
        y: 40
        spacing: 24
        ToolGroup {
            backdrop: scenery
            ToolButton { icon.name: "back" }
            ToolButton { icon.name: "forward"; separated: true }
        }
        ToolGroup {
            backdrop: scenery
            ToolButton { text: "Edit"; icon.name: "edit" }
            ToolButton { text: "Share"; checkable: true; checked: true }
            ToolButton { icon.name: "more" }
        }
        ToolGroup {
            id: tools
            backdrop: scenery
            ToolButton { icon.name: "search"; onClicked: toolMenu.show() }
            ToolButton { icon.name: "edit"; onClicked: toolMenu.show() }
            ToolButton { icon.name: "transfers"; onClicked: toolMenu.show() }
            DropMenu {
                id: toolMenu
                button: tools
                backdrop: scenery
                alignRight: true
                DropTiles { actions: [Action { text: "Search"; icon.name: "search" }, Action { text: "Edit"; icon.name: "edit" }, Action { text: "Transfers"; icon.name: "transfers" }] }
                DropTiles { actions: [Action { text: "Keys"; icon.name: "key" }, Action { text: "Tunnels"; icon.name: "tunnel"; enabled: false }] }
                DropSubmenu {
                    title: "Buttons"
                    icon.name: "check"
                    DropMenuItem { text: "Search"; checkable: true; checked: true }
                    DropMenuItem { text: "Keys"; checkable: true }
                }
                DropMenuItem { text: "Lock"; shortcut: "Ctrl+L"; icon.name: "lock" }
            }
        }
        Button { text: "Glass"; backdrop: scenery; controlSize: GlassTheme.Large }
        Button { text: "Default"; backdrop: scenery; controlSize: GlassTheme.Large; highlighted: true }
        Button {
            id: menuButton
            text: "Menu"
            backdrop: scenery
            controlSize: GlassTheme.Large
            onClicked: menu.popup(menuButton, 0, height + 4)
            Menu {
                id: menu
                backdrop: scenery
                MenuItem { text: "New Window"; shortcut: "Ctrl+N"; icon.name: "terminal" }
                MenuItem { text: "New Tab"; shortcut: "Ctrl+T"; icon.name: "add" }
                MenuSeparator {}
                MenuItem { text: "Show Sidebar"; checkable: true; checked: true }
                MenuItem { text: "Not now"; enabled: false }
                Menu {
                    title: "More"
                    backdrop: scenery
                    MenuItem { text: "First" }
                    MenuItem { text: "Second" }
                }
            }
        }
        Button {
            id: popoverButton
            text: "Popover"
            backdrop: scenery
            controlSize: GlassTheme.Large
            onClicked: popover.open()
            Popover {
                id: popover
                backdrop: scenery
                contentItem: Label { text: "Something about the button.\nIt may take a few lines." }
            }
            ToolTip {
                visible: popoverButton.hovered || root.open === "tooltip"
                text: "Opens a popover"
            }
        }
        Button {
            text: "Alert"
            backdrop: scenery
            controlSize: GlassTheme.Large
            onClicked: alert.open()
        }
        Button {
            text: "Window Alert"
            backdrop: scenery
            controlSize: GlassTheme.Large
            onClicked: windowAlert.open()
        }
        Button {
            text: "Sheet"
            backdrop: scenery
            controlSize: GlassTheme.Large
            onClicked: sheet.open()
        }
        Button {
            text: "Window"
            backdrop: scenery
            controlSize: GlassTheme.Large
            onClicked: glassWindow.show()
        }
    }

    // Its glass lies over whatever is behind it on the screen.
    Window {
        id: glassWindow
        transientParent: root.Window.window
        flags: Qt.Tool | Qt.FramelessWindowHint | (root.onTop ? Qt.WindowStaysOnTopHint : 0)
        color: "transparent"
        width: 360
        height: 260
        WindowBackdrop {
            id: behind
            anchors.fill: parent
        }
        Glass {
            anchors.fill: parent
            anchors.margins: 40
            backdrop: behind
            material: GlassMaterial.Dialog
            radius: 26
            dark: GlassTheme.dark
            opaqueness: GlassTheme.opaqueness
            Label {
                anchors.centerIn: parent
                text: behind.available ? "Drag me" : "Not on this system"
            }
            Button {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 16
                text: "Close"
                onClicked: glassWindow.close()
            }
        }
        DragHandler {
            target: null
            onActiveChanged: if (active) glassWindow.startSystemMove()
        }
    }

    // The same in windows of their own, which may reach out of this one.
    Menu {
        id: windowMenu
        popupType: Popup.Window
        MenuItem { text: "New Window"; shortcut: "Ctrl+N" }
        MenuSeparator {}
        MenuItem { text: "Show Sidebar"; checkable: true; checked: true }
        Menu {
            title: "More"
            popupType: Popup.Window
            MenuItem { text: "First" }
            MenuItem { text: "Second" }
        }
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: point => windowMenu.popup(root, point.position.x, point.position.y)
    }

    Alert {
        id: alert
        backdrop: scenery
        title: "Close all three tabs?"
        message: "The programs in them will be ended."
        buttons: [{ text: "Close" }, { text: "Cancel", cancel: true }]
    }
    Alert {
        id: windowAlert
        attached: true
        backdrop: scenery
        title: "Close this tab?"
        message: "The program in it will be ended."
        buttons: [{ text: "Close" }, { text: "Cancel", cancel: true }]
    }
    Sheet {
        id: sheet
        contentItem: Column {
            spacing: 16
            Label { text: "A task of its own"; font.weight: Font.Bold }
            TextField { width: 300 }
            Button { text: "Done"; highlighted: true; onClicked: sheet.close() }
        }
    }

    Component.onCompleted: {
        if (open === "menu") menu.popup(menuButton, 0, menuButton.height + 4)
        else if (open === "tool-menu") toolMenu.show()
        else if (open === "popover") popover.open()
        else if (open === "alert") alert.open()
        else if (open === "window-alert") windowAlert.open()
        else if (open === "sheet") sheet.open()
        else if (open === "combo") combo.popup.open()
        else if (open === "window-menu") Qt.callLater(() => windowMenu.popup(root, 250, 650))
        else if (open === "window") Qt.callLater(glassWindow.show) // after its parent
    }
}
