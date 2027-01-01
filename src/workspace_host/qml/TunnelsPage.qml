import QtQuick
import QtQuick.Templates as T
import GlassUi

// The forwarded ports: a table, and beside it a draft editor for the chosen
// tunnel whose changes take effect only when applied.
Page {
    id: root
    required property QtObject tunnels
    readonly property real unit: GlassTheme.unit
    readonly property bool narrow: width < 720 * unit // One of both at a time.

    readonly property string selected: tunnels.selected
    readonly property bool editing: tunnels.editing
    readonly property var draft: tunnels.draft
    readonly property bool dirty: tunnels.dirty
    readonly property bool running: {
        tunnels.revision
        return selected !== "" && tunnels.runs(selected)
    }

    // Of a step of the model.
    function light(step: string): int {
        return step === "open" ? StatusDot.On : step === "failed" ? StatusDot.Failed
            : step === "connecting" || step === "waiting" ? StatusDot.Busy : StatusDot.Off
    }
    function syncSelection() {
        table.currentIndex = editing && selected !== "" ? tunnels.rowOf(selected) : -1
    }
    function showField(key: string) {
        const targets = {
            name: [nameRow, name],
            server: [serverRow, server],
            address: [addressRow, addressChoice],
            port: [portRow, portField],
            host: [hostRow, hostField],
            hostPort: [hostPortRow, hostPortField],
            secret: [secretRow, secret]
        }
        const entry = targets[key]
        if (!entry) return
        const row = entry[0], control = entry[1]
        const top = row.mapToItem(flick.contentItem, 0, 0).y
        if (top < flick.contentY)
            flick.contentY = Math.max(0, top - 8 * root.unit)
        else if (top + row.height > flick.contentY + flick.height)
            flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, top + row.height - flick.height + 8 * root.unit))
        control.forceActiveFocus(Qt.OtherFocusReason)
    }

    Connections {
        target: root.tunnels
        function onDraftChanged() {
            const hadPanelFocus = panel.activeFocus
            root.syncSelection()
            if (!root.editing && hadPanelFocus)
                table.forceActiveFocus(Qt.OtherFocusReason)
        }
        function onUpdated() { root.syncSelection() }
        function onFocusField(field) { root.showField(field) }
        function onColumnsChanged() { table.restoreColumns(root.tunnels.columns) }
    }
    onVisibleChanged: tunnels.watch(visible)
    Component.onCompleted: tunnels.watch(visible)


    Item {
        id: overview
        visible: !root.narrow || !root.editing
        width: root.width - (root.editing && !root.narrow ? panel.width : 0)
        height: root.height

        Toolbar {
            id: bar
            width: parent.width
            title: qsTranslate("Muxora", "Tunnels")
            ToolGroup {
                ToolButton {
                    objectName: "TunnelNew"
                    icon.name: "add"
                    tip: qsTranslate("Muxora", "New tunnel")
                    onClicked: root.tunnels.create()
                }
            }
            ToolGroup {
                enabled: table.count > 0
                ToolButton {
                    icon.name: "play"
                    tip: qsTranslate("Muxora", "Start all")
                    onClicked: root.tunnels.startAll()
                }
                ToolButton {
                    separated: true
                    icon.name: "stop"
                    tip: qsTranslate("Muxora", "Stop all")
                    onClicked: root.tunnels.stopAll()
                }
            }
        }
        Table {
            id: table
            objectName: "TunnelsList"
            bar: bar
            y: bar.height
            width: parent.width
            height: parent.height - y
            visible: count > 0
            focus: true
            model: root.tunnels
            sortRole: root.tunnels.sortRole
            sortDescending: root.tunnels.sortDescending
            onSortRequested: (role, descending) => root.tunnels.sortBy(role, descending)
            onSelectionRequested: index => {
                const target = index < 0 ? "" : root.tunnels.idOf(index)
                root.syncSelection()
                if (index < 0) root.tunnels.leave()
                else root.tunnels.edit(target)
            }
            onActivated: index => root.tunnels.toggle(root.tunnels.idOf(index))
            onColumnsEdited: root.tunnels.setColumns(table.columnState())
            Component.onCompleted: table.restoreColumns(root.tunnels.columns)
            Keys.onSpacePressed: if (root.selected) root.tunnels.toggle(root.selected)
            Keys.onDeletePressed: if (root.selected) root.tunnels.remove(root.selected)
            columns: [
                TableColumn {
                    title: qsTranslate("Muxora", "Name")
                    role: "name"
                    width: 140
                    cell: TableCell {
                        id: title
                        leading: StatusDot {
                            y: (parent.height - height) / 2
                            status: root.light(title.entry?.step ?? "")
                        }
                    }
                },
                TableColumn {
                    title: qsTranslate("Muxora", "Type")
                    role: "kind"
                    width: 70
                    secondary: true
                },
                TableColumn {
                    title: qsTranslate("Muxora", "Listens at")
                    role: "listen"
                    width: 140
                    secondary: true
                },
                TableColumn {
                    title: qsTranslate("Muxora", "Leads to")
                    role: "to"
                    width: 170
                    secondary: true
                },
                TableColumn {
                    title: qsTranslate("Muxora", "Server")
                    role: "server"
                    width: 110
                    secondary: true
                },
                TableColumn {
                    title: qsTranslate("Muxora", "Connections")
                    role: "connections"
                    width: 90
                    secondary: true
                    alignRight: true
                },
                TableColumn {
                    title: qsTranslate("Muxora", "Traffic / state")
                    role: "status"
                    width: 130
                    secondary: true
                },
                TableColumn {
                    role: "actions"
                    width: 92
                    minimumWidth: 92
                    sortable: false
                    hidable: false
                    format: () => ""
                    cell: TableCell {
                        id: actions
                        readonly property string step: entry?.step ?? ""
                        readonly property bool runs: step === "open" || step === "connecting" || step === "waiting"
                        leading: [
                            IconButton {
                                anchors.verticalCenter: parent.verticalCenter
                                objectName: "TunnelToggle"
                                icon.name: actions.runs ? "stop" : "play"
                                filled: true
                                accented: actions.accented
                                tip: actions.runs ? qsTranslate("Muxora", "Stop") : qsTranslate("Muxora", "Start")
                                onClicked: root.tunnels.toggle(actions.entry.tunnelId)
                            },
                            IconButton {
                                anchors.verticalCenter: parent.verticalCenter
                                icon.name: "copy"
                                accented: actions.accented
                                tip: qsTranslate("Muxora", "Copy address")
                                onClicked: root.tunnels.copy(root.tunnels.address(actions.entry.tunnelId))
                            },
                            IconButton {
                                anchors.verticalCenter: parent.verticalCenter
                                visible: actions.entry?.opens ?? false
                                enabled: actions.step === "open"
                                icon.name: "browser"
                                accented: actions.accented
                                tip: qsTranslate("Muxora", "Open in browser")
                                onClicked: root.tunnels.openInBrowser(actions.entry.tunnelId)
                            }
                        ]
                    }
                }
            ]
            menu: Menu {
                id: rowMenu
                objectName: "TunnelsRowMenu"
                property string targetId
                property bool targetOpens: false
                readonly property bool targetRunning: {
                    root.tunnels.revision
                    return targetId !== "" && root.tunnels.runs(targetId)
                }
                onAboutToShow: {
                    targetId = table.currentEntry?.tunnelId ?? ""
                    targetOpens = (table.currentEntry?.opens ?? false) && table.currentEntry.step === "open"
                }
                MenuItem {
                    text: rowMenu.targetRunning ? qsTranslate("Muxora", "Stop") : qsTranslate("Muxora", "Start")
                    onTriggered: if (rowMenu.targetId) root.tunnels.toggle(rowMenu.targetId)
                }
                MenuSeparator {}
                MenuItem {
                    text: qsTranslate("Muxora", "Copy address")
                    onTriggered: if (rowMenu.targetId) root.tunnels.copy(root.tunnels.address(rowMenu.targetId))
                }
                MenuItem {
                    text: qsTranslate("Muxora", "Open in browser")
                    enabled: rowMenu.targetOpens
                    onTriggered: if (rowMenu.targetId) root.tunnels.openInBrowser(rowMenu.targetId)
                }
                MenuSeparator {}
                MenuItem {
                    text: qsTranslate("Muxora", "Delete…")
                    onTriggered: if (rowMenu.targetId) root.tunnels.remove(rowMenu.targetId)
                }
            }
        }
        EmptyNote {
            visible: table.count === 0
            symbol: "tunnel"
            title: qsTranslate("Muxora", "No tunnels")
            detail: qsTranslate("Muxora", "Tunnels lead a port to somewhere else: to a page that only the server can open, to its network, or from it to yours.")
            Button {
                visible: !root.editing
                text: qsTranslate("Muxora", "New tunnel")
                onClicked: root.tunnels.create()
            }
        }
    }

    // As the inspectors of macOS.
    FocusScope {
        id: panel
        objectName: "TunnelSettings"
        visible: root.editing
        anchors.right: parent.right
        width: root.narrow ? root.width : Math.min(340 * root.unit, root.width * 0.45)
        height: root.height

        readonly property bool remote: root.draft.kind === "remote"
        readonly property bool proxy: root.draft.kind === "dynamic" || (remote && root.draft.proxy)
        readonly property real fieldWidth: 0.6 * (form.width - 20 * root.unit)
        function fieldProblem(key: string): string {
            return root.tunnels.problemField === key ? root.tunnels.problem : ""
        }

        Rectangle {
            visible: !root.narrow
            width: 1
            height: parent.height
            color: GlassTheme.separator
        }
        Toolbar {
            id: head
            x: root.narrow ? 0 : 1
            width: parent.width - x
            title: root.selected ? (root.draft.name || root.tunnels.savedName(root.selected)) : qsTranslate("Muxora", "New tunnel")
            leading: ToolGroup {
                visible: root.narrow
                ToolButton {
                    icon.name: "back"
                    tip: qsTranslate("Muxora", "Back")
                    onClicked: root.tunnels.leave()
                }
            }
            ToolGroup {
                visible: root.selected !== ""
                ToolButton {
                    objectName: "TunnelPanelToggle"
                    icon.name: root.running ? "stop" : "play"
                    text: root.running ? qsTranslate("Muxora", "Stop") : qsTranslate("Muxora", "Start")
                    onClicked: root.tunnels.toggle(root.selected)
                }
                ToolButton {
                    objectName: "TunnelDelete"
                    separated: true
                    icon.name: "trash"
                    tip: qsTranslate("Muxora", "Delete…")
                    onClicked: root.tunnels.remove(root.selected)
                }
            }
        }
        // What it holds, unless somebody types there.
        component Field: TextField {
            id: field
            property string value
            signal changed(value: string)
            width: panel.fieldWidth
            Binding on text { value: field.value; when: !field.activeFocus; restoreMode: Binding.RestoreNone }
            Connections {
                target: root.tunnels
                function onDraftReset() { field.text = field.value }
            }
            onTextEdited: changed(text)
        }
        // One of some values.
        component Choice: ComboBox {
            property var value
            signal chosen(value: var)
            flat: true
            width: Math.min(implicitWidth, form.width - 100 * root.unit)
            textRole: "text"
            currentIndex: model.findIndex(choice => choice.value === value)
            onActivated: index => chosen(model[index].value)
        }
        component Note: Label {
            width: parent.width - 20 * root.unit
            x: 10 * root.unit
            font: GlassTheme.fontOf(GlassTheme.Small)
            color: GlassTheme.secondaryLabel
            wrapMode: Text.Wrap
        }
        Flickable {
            id: flick
            y: head.height
            width: parent.width
            height: parent.height - y - foot.height
            contentHeight: form.y + form.height + 20 * root.unit
            clip: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds
            acceptedButtons: Qt.NoButton // Of the mouse; a finger scrolls.
            T.ScrollBar.vertical: ScrollBar {}
            Surface.color: GlassTheme.window

            Column {
                id: form
                x: 16 * root.unit
                y: 4 * root.unit
                width: flick.width - 2 * x
                spacing: 12 * root.unit

                Row {
                    x: 10 * root.unit
                    width: parent.width - 2 * x
                    visible: root.selected !== "" && !complaint.visible
                    spacing: 7 * root.unit
                    StatusDot {
                        y: (stateText.lineCount > 1 ? 16 * root.unit : parent.height) / 2 - height / 2
                        status: root.light(table.currentEntry?.step ?? "")
                    }
                    Label {
                        id: stateText
                        width: parent.width - x
                        wrapMode: Text.Wrap
                        color: GlassTheme.secondaryLabel
                        text: table.currentEntry?.status || (root.running ? qsTranslate("Muxora", "Running") : qsTranslate("Muxora", "Stopped"))
                    }
                }
                Label {
                    id: complaint
                    objectName: "TunnelProblem"
                    x: 10 * root.unit
                    width: parent.width - 2 * x
                    visible: text !== ""
                    wrapMode: Text.Wrap
                    color: GlassTheme.destructive
                    text: root.tunnels.problemField === "" ? root.tunnels.problem : ""
                }
                Card {
                    width: parent.width
                    CardRow {
                        id: nameRow
                        title: qsTranslate("Muxora", "Name")
                        problem: panel.fieldProblem("name")
                        Field {
                            id: name
                            objectName: "TunnelName"
                            Accessible.name: qsTranslate("Muxora", "Name")
                            value: root.draft.name ?? ""
                            invalid: root.tunnels.problemField === "name"
                            onChanged: value => root.tunnels.change("name", value)
                        }
                    }
                    CardRow {
                        id: serverRow
                        title: qsTranslate("Muxora", "Server")
                        problem: panel.fieldProblem("server")
                        ChoiceField {
                            id: server
                            objectName: "TunnelServer"
                            width: panel.fieldWidth
                            Accessible.name: qsTranslate("Muxora", "Server")
                            choices: root.editing ? root.tunnels.servers() : []
                            readonly property string value: root.draft.server ?? ""
                            invalid: root.tunnels.problemField === "server"
                            Binding on text { value: server.value; when: !server.activeFocus; restoreMode: Binding.RestoreNone }
                            Connections {
                                target: root.tunnels
                                function onDraftReset() { server.text = server.value }
                            }
                            onTextEdited: root.tunnels.change("server", text)
                            onPicked: text => root.tunnels.change("server", text)
                        }
                    }
                }
                SegmentedControl {
                    objectName: "TunnelKind"
                    width: parent.width
                    Accessible.name: qsTranslate("Muxora", "Type")
                    readonly property list<string> kinds: ["local", "dynamic", "remote"]
                    segments: [qsTranslate("Muxora", "Local"), qsTranslate("Muxora", "Dynamic"), qsTranslate("Muxora", "Remote")]
                    currentIndex: Math.max(0, kinds.indexOf(root.draft.kind))
                    onActivated: index => root.tunnels.change("kind", kinds[index])
                }
                Card {
                    width: parent.width
                    CardRow {
                        id: addressRow
                        title: qsTranslate("Muxora", "Listens at")
                        problem: panel.fieldProblem("address")
                        Choice {
                            id: addressChoice
                            readonly property string address: root.draft.address ?? ""
                            Accessible.name: qsTranslate("Muxora", "Listens at")
                            model: {
                                const known = [{ text: panel.remote ? qsTranslate("Muxora", "Only the server itself") : qsTranslate("Muxora", "Only this computer"), value: "" },
                                    { text: qsTranslate("Muxora", "All networks"), value: "*" }]
                                return known.some(choice => choice.value === address) ? known : known.concat([{ text: address, value: address }])
                            }
                            value: address
                            onChosen: value => root.tunnels.change("address", value)
                        }
                    }
                    CardRow {
                        id: portRow
                        title: qsTranslate("Muxora", "Port")
                        problem: panel.fieldProblem("port")
                        Field {
                            id: portField
                            objectName: "TunnelPort"
                            width: 80 * root.unit
                            Accessible.name: qsTranslate("Muxora", "Port")
                            inputMethodHints: Qt.ImhDigitsOnly
                            value: root.draft.port ?? ""
                            invalid: root.tunnels.problemField === "port"
                            onChanged: value => root.tunnels.change("port", value)
                        }
                    }
                }
                Card {
                    width: parent.width
                    visible: panel.remote || !panel.proxy
                    CardRow {
                        visible: panel.remote
                        title: qsTranslate("Muxora", "Leads to")
                        Choice {
                            objectName: "TunnelWhere"
                            Accessible.name: qsTranslate("Muxora", "Leads to")
                            model: [{ text: qsTranslate("Muxora", "A fixed address"), value: false }, { text: qsTranslate("Muxora", "Network of this computer (proxy)"), value: true }]
                            value: root.draft.proxy ?? false
                            onChosen: value => root.tunnels.change("proxy", value)
                        }
                    }
                    CardRow {
                        id: hostRow
                        visible: !panel.proxy
                        title: panel.remote ? qsTranslate("Muxora", "Address") : qsTranslate("Muxora", "Leads to")
                        problem: panel.fieldProblem("host")
                        Field {
                            id: hostField
                            objectName: "TunnelHost"
                            Accessible.name: hostRow.title
                            value: root.draft.host ?? ""
                            invalid: root.tunnels.problemField === "host"
                            onChanged: value => root.tunnels.change("host", value)
                        }
                    }
                    CardRow {
                        id: hostPortRow
                        visible: !panel.proxy
                        title: qsTranslate("Muxora", "Port")
                        problem: panel.fieldProblem("hostPort")
                        Field {
                            id: hostPortField
                            objectName: "TunnelHostPort"
                            width: 80 * root.unit
                            Accessible.name: qsTranslate("Muxora", "Port")
                            inputMethodHints: Qt.ImhDigitsOnly
                            value: root.draft.hostPort ?? ""
                            invalid: root.tunnels.problemField === "hostPort"
                            onChanged: value => root.tunnels.change("hostPort", value)
                        }
                    }
                }
                Note {
                    text: panel.remote ? (panel.proxy ? qsTranslate("Muxora", "A proxy for HTTP and SOCKS; this computer connects.") : qsTranslate("Muxora", "This computer connects to it."))
                        : panel.proxy ? qsTranslate("Muxora", "A proxy for HTTP and SOCKS; the server connects.")
                        : qsTranslate("Muxora", "The server connects to it, so it can be a port that is open to the server only.")
                }
                Card {
                    width: parent.width
                    visible: panel.proxy
                    CardRow {
                        title: qsTranslate("Muxora", "Password")
                        Switch {
                            objectName: "TunnelPassword"
                            controlSize: GlassTheme.Mini
                            Accessible.name: qsTranslate("Muxora", "Password")
                            checked: root.draft.password ?? false
                            onToggled: root.tunnels.change("password", checked)
                        }
                    }
                    CardRow {
                        id: secretRow
                        visible: root.draft.password === true
                        problem: panel.fieldProblem("secret")
                        Row {
                            spacing: 2 * root.unit
                            Field {
                                id: secret
                                objectName: "TunnelSecret"
                                Accessible.name: qsTranslate("Muxora", "Password")
                                Accessible.description: qsTranslate("Muxora", "Password")
                                echoMode: TextInput.Password
                                value: root.draft.secret ?? ""
                                invalid: root.tunnels.problemField === "secret"
                                onChanged: value => root.tunnels.change("secret", value)
                            }
                            IconButton {
                                icon.name: "copy"
                                tip: qsTranslate("Muxora", "Copy")
                                onClicked: root.tunnels.copy(secret.text)
                            }
                            IconButton {
                                objectName: "TunnelRegeneratePassword"
                                icon.name: "reload"
                                tip: qsTranslate("Muxora", "Another one")
                                onClicked: root.tunnels.regeneratePassword()
                            }
                        }
                    }
                    CardRow {
                        id: environmentRow
                        title: panel.remote ? qsTranslate("Muxora", "New terminals of the server use it") : qsTranslate("Muxora", "New terminals of this computer use it")
                        Switch {
                            objectName: "TunnelEnvironment"
                            controlSize: GlassTheme.Mini
                            Accessible.name: environmentRow.title
                            checked: root.draft.environment ?? false
                            onToggled: root.tunnels.change("environment", checked)
                        }
                    }
                    CardRow {
                        title: qsTranslate("Muxora", "Except for")
                        Field {
                            Accessible.name: qsTranslate("Muxora", "Except for")
                            value: root.draft.noProxy ?? ""
                            onChanged: value => root.tunnels.change("noProxy", value)
                        }
                    }
                    CardRow {
                        id: localRow
                        visible: panel.remote
                        title: qsTranslate("Muxora", "May reach services of this computer itself")
                        Switch {
                            controlSize: GlassTheme.Mini
                            Accessible.name: localRow.title
                            checked: root.draft.thisComputer ?? false
                            onToggled: root.tunnels.change("thisComputer", checked)
                        }
                    }
                }
                Card {
                    width: parent.width
                    CardRow {
                        title: qsTranslate("Muxora", "Starts")
                        Choice {
                            Accessible.name: qsTranslate("Muxora", "Starts")
                            model: [{ text: qsTranslate("Muxora", "By hand"), value: 0 }, { text: qsTranslate("Muxora", "With Muxora"), value: 1 },
                                { text: qsTranslate("Muxora", "With terminals of the server"), value: 2 }]
                            value: root.draft.start ?? 0
                            onChosen: value => root.tunnels.change("start", value)
                        }
                    }
                }
                Card {
                    width: parent.width
                    visible: root.selected !== "" && root.tunnels.appliedProxy
                    CardRow {
                        title: qsTranslate("Muxora", "For terminals that are open already:")
                        detail: {
                            root.tunnels.revision
                            return root.selected !== "" && root.tunnels.appliedProxy ? root.tunnels.command(root.selected, true) : ""
                        }
                        IconButton {
                            icon.name: "copy"
                            tip: qsTranslate("Muxora", "Copy the command")
                            onClicked: root.tunnels.copy(root.tunnels.command(root.selected, false))
                        }
                    }
                }
            }
        }
        Item {
            id: foot
            visible: root.editing
            anchors.bottom: parent.bottom
            width: parent.width
            height: visible ? 48 * root.unit : 0
            Rectangle {
                x: head.x
                width: parent.width - x
                height: 1
                visible: flick.contentHeight > flick.height
                color: GlassTheme.separator
            }
            Row {
                x: parent.width - width - 16 * root.unit
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8 * root.unit
                Button {
                    objectName: root.selected ? "TunnelRevert" : "TunnelCancel"
                    text: root.selected ? qsTranslate("Muxora", "Revert") : qsTranslate("Muxora", "Cancel")
                    enabled: !root.selected || root.dirty
                    onClicked: root.selected ? root.tunnels.revert() : root.tunnels.cancel()
                }
                Button {
                    objectName: "TunnelApply"
                    highlighted: true
                    text: qsTranslate("Muxora", "Apply")
                    enabled: root.dirty
                    onClicked: {
                        forceActiveFocus()
                        root.tunnels.apply()
                    }
                }
            }
        }
    }
}
