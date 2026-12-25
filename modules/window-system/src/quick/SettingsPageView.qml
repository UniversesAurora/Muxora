// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// The settings, laid out as System Settings: pages and what a search finds on
// the left, the settings of one page in cards on the right. Where there is no
// room for both, the list leads to a page and the page back to the list, as
// on a small iPad window.
FocusScope {
    id: root
    required property SettingsPageModel page
    readonly property real unit: GlassTheme.unit
    readonly property bool narrow: width < 560 * unit
    property bool listShown: true // While narrow.
    readonly property bool searching: search.text.trim().length > 0

    function open(index: int) {
        page.open(index)
        listShown = false
    }
    function reveal(result: var) {
        page.reveal(result.setting)
        listShown = false
    }
    Connections {
        target: root.page
        function onCurrentChanged() { flick.contentY = 0 }
        function onRevealed(setting: int) {
            for (let part = 0; part < sections.count; ++part) {
                const row = (sections.itemAt(part) as Section).rowOf(setting)
                if (!row) continue
                root.page.arrange(column)
                const middle = row.mapToItem(column, 0, row.height / 2).y + column.y
                flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, middle - flick.height / 2))
                row.pointOut()
            }
        }
    }
    Keys.onPressed: event => {
        event.accepted = true
        if (event.matches(StandardKey.Find)) {
            listShown = true
            search.forceActiveFocus(Qt.ShortcutFocusReason)
            search.selectAll()
        } else if (event.matches(StandardKey.Back)) back.click()
        else if (event.matches(StandardKey.Forward)) page.goForward()
        else event.accepted = false
    }
    TapHandler { acceptedButtons: Qt.BackButton; onTapped: back.click() }
    TapHandler { acceptedButtons: Qt.ForwardButton; onTapped: root.page.goForward() }

    Rectangle {
        anchors.fill: parent
        color: GlassTheme.window
    }

    Rectangle {
        id: sidebar
        visible: !root.narrow || root.listShown
        width: root.narrow ? root.width : 232 * root.unit
        height: root.height
        color: Window.active ? GlassTheme.sidebar : GlassTheme.inactiveSidebar
        Rectangle {
            visible: !root.narrow
            x: parent.width - width
            width: 1
            height: parent.height
            color: GlassTheme.ink(0.1)
        }
        SearchField {
            id: search
            objectName: "SettingsSearch"
            x: 10 * root.unit
            y: 12 * root.unit
            width: parent.width - 2 * x
            onTextChanged: root.page.search(text)
            Keys.onDownPressed: if (found.count > 0) { found.currentIndex = 0; found.forceActiveFocus(Qt.TabFocusReason) }
            onAccepted: if (found.count > 0) root.reveal(root.page.results[0])
        }

        component Listing: ListView {
            anchors.fill: parent
            anchors.margins: 10 * root.unit
            anchors.topMargin: search.y + search.height + 9 * root.unit
            clip: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds
            acceptedButtons: Qt.NoButton // Of the mouse; a finger scrolls.
            activeFocusOnTab: true
            keyNavigationEnabled: false
            T.ScrollBar.vertical: ScrollBar {}
        }
        Listing {
            id: pages
            objectName: "SettingsPages"
            visible: !root.searching
            focus: true
            model: root.page.pages
            currentIndex: root.page.current
            Keys.onUpPressed: root.page.open(Math.max(0, currentIndex - 1))
            Keys.onDownPressed: root.page.open(Math.min(count - 1, currentIndex + 1))
            Keys.onReturnPressed: root.listShown = false
            delegate: ItemDelegate {
                id: entry
                required property int index
                required property var modelData
                objectName: "SettingsPage/" + modelData.id
                width: ListView.view.width
                implicitHeight: 32 * root.unit
                leftPadding: 9 * root.unit
                cornerRadius: 8.5 * root.unit
                text: modelData.title
                highlighted: ListView.isCurrentItem && !root.narrow
                onClicked: {
                    pages.forceActiveFocus(Qt.MouseFocusReason)
                    root.open(index)
                }
                contentItem: Row {
                    spacing: 7 * root.unit
                    SymbolTile {
                        anchors.verticalCenter: parent.verticalCenter
                        name: entry.modelData.symbol
                        color: entry.modelData.color
                    }
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        width: entry.availableWidth - x - leads.width
                        text: entry.text
                        elide: Text.ElideRight
                        font.weight: entry.highlighted ? Font.DemiBold : Font.Normal
                        color: entry.accented ? "white" : GlassTheme.label
                    }
                    Symbol {
                        id: leads
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root.narrow
                        width: root.narrow ? size : 0
                        name: "forward"
                        size: 12 * root.unit
                        color: GlassTheme.secondaryLabel
                    }
                }
            }
        }
        Listing {
            id: found
            objectName: "SettingsResults"
            visible: root.searching
            model: root.page.results
            currentIndex: -1
            onModelChanged: currentIndex = -1
            function go(index: int) {
                currentIndex = Math.min(count - 1, index)
                if (index < 0) search.forceActiveFocus(Qt.BacktabFocusReason)
                else root.page.reveal(root.page.results[currentIndex].setting)
            }
            Keys.onUpPressed: go(currentIndex - 1)
            Keys.onDownPressed: go(currentIndex + 1)
            Keys.onReturnPressed: if (currentIndex >= 0) root.reveal(root.page.results[currentIndex])
            Keys.onEscapePressed: search.forceActiveFocus(Qt.BacktabFocusReason)
            delegate: ItemDelegate {
                id: result
                required property int index
                required property var modelData
                width: ListView.view.width
                implicitHeight: 45 * root.unit
                cornerRadius: 8.5 * root.unit
                text: modelData.title
                highlighted: ListView.isCurrentItem
                onClicked: {
                    found.forceActiveFocus(Qt.MouseFocusReason)
                    found.currentIndex = index
                    root.reveal(modelData)
                }
                contentItem: Item {
                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width
                        spacing: root.unit
                        Label {
                            width: parent.width
                            text: result.text
                            elide: Text.ElideRight
                            color: result.accented ? "white" : GlassTheme.label
                        }
                        Label {
                            width: parent.width
                            text: result.modelData.place
                            elide: Text.ElideRight
                            font: GlassTheme.fontOf(GlassTheme.Small)
                            color: result.accented ? Qt.rgba(1, 1, 1, 0.75) : GlassTheme.secondaryLabel
                        }
                    }
                }
            }
        }
        Label {
            objectName: "SettingsNothingFound"
            visible: root.searching && found.count === 0
            anchors.horizontalCenter: parent.horizontalCenter
            y: found.y + 20 * root.unit
            text: qsTranslate("WindowSystem", "No Results")
            color: GlassTheme.secondaryLabel
        }
    }

    component Section: Column {
        id: section
        required property int index
        required property var modelData
        function rowOf(setting: int): SettingRow {
            for (let row = 0; row < rows.count; ++row)
                if (modelData.settings[row].setting === setting) return rows.itemAt(row) as SettingRow
            return null
        }
        width: column.width
        spacing: 10 * root.unit
        topPadding: index > 0 && modelData.title ? 20 * root.unit : 0
        Label {
            visible: text.length > 0
            leftPadding: 10 * root.unit
            text: section.modelData.title
            font.weight: Font.Bold
            Accessible.role: Accessible.Heading
        }
        Label {
            visible: text.length > 0
            topPadding: -8 * root.unit
            leftPadding: 10 * root.unit
            rightPadding: leftPadding
            width: parent.width
            text: section.modelData.description
            font: GlassTheme.fontOf(GlassTheme.Small)
            color: GlassTheme.secondaryLabel
            wrapMode: Text.Wrap
        }
        Card {
            width: parent.width
            Repeater {
                id: rows
                model: section.modelData.settings
                SettingRow {
                    id: row
                    required property var modelData
                    page: root.page
                    setting: modelData
                    onMenuRequested: menu.openFor(modelData.setting)
                }
            }
        }
    }

    Item {
        id: content
        visible: !root.narrow || !root.listShown
        x: root.narrow ? 0 : sidebar.width
        width: root.width - x
        height: root.height

        Flickable {
            id: flick
            objectName: "SettingsRows"
            y: bar.height
            width: parent.width
            height: parent.height - y
            clip: true
            contentHeight: column.y + column.height + 20 * root.unit
            boundsBehavior: Flickable.StopAtBounds
            acceptedButtons: Qt.NoButton // Of the mouse; a finger scrolls.
            T.ScrollBar.vertical: ScrollBar {}
            Surface.color: GlassTheme.window
            Column {
                id: column
                x: (parent.width - width) / 2
                y: 12 * root.unit
                width: Math.min(640 * root.unit, parent.width - 40 * root.unit)
                spacing: 10 * root.unit
                Repeater {
                    id: sections
                    model: root.page.sections
                    Section {}
                }
            }
        }
        // The page goes away under it.
        GlassBackdrop {
            id: bar
            width: parent.width
            height: 52 * root.unit
            Rectangle {
                anchors.fill: parent
                color: GlassTheme.window
            }
            Rectangle {
                y: parent.height - height
                width: parent.width
                height: 1
                visible: flick.contentY > 0
                color: GlassTheme.separator
            }
        }
        ToolGroup {
            id: tools
            x: 8 * root.unit
            y: 8 * root.unit
            backdrop: bar
            ToolButton {
                id: back
                objectName: "SettingsBack"
                icon.name: "back"
                Accessible.name: qsTranslate("WindowSystem", "Back")
                enabled: root.narrow ? !root.listShown : root.page.canGoBack
                onClicked: root.narrow ? root.listShown = true : root.page.goBack()
            }
            ToolButton {
                objectName: "SettingsForward"
                visible: !root.narrow
                separated: true
                icon.name: "forward"
                Accessible.name: qsTranslate("WindowSystem", "Forward")
                enabled: root.page.canGoForward
                onClicked: root.page.goForward()
            }
        }
        Label {
            objectName: "SettingsTitle"
            x: tools.x + tools.width + 12 * root.unit
            width: parent.width - x - 20 * root.unit
            anchors.verticalCenter: tools.verticalCenter
            text: root.page.pages[root.page.current]?.title ?? ""
            elide: Text.ElideRight
            font.pixelSize: 15 * root.unit
            font.weight: Font.DemiBold
            opacity: 0.83
        }
    }

    Menu {
        id: menu
        objectName: "SettingMenu"
        property int setting: -1
        function openFor(setting: int) {
            menu.setting = setting
            reset.enabled = root.page.editable[setting] && !root.page.isDefault(setting)
            popup()
        }
        MenuItem {
            id: reset
            text: qsTranslate("WindowSystem", "Reset to Default")
            onTriggered: root.page.reset(menu.setting)
        }
        MenuItem {
            text: qsTranslate("WindowSystem", "Copy Setting ID")
            onTriggered: root.page.copyId(menu.setting)
        }
    }
}
