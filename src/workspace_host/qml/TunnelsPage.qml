import QtQuick
import QtQuick.Templates as T
import GlassUi

// The forwarded ports: a table, and beside it the settings of the chosen one,
// which hold as soon as they are changed.
Page {
    id: root
    required property QtObject tunnels
    readonly property real unit: GlassTheme.unit
    readonly property bool narrow: width < 720 * unit // One of both at a time.

    property string selected // The ID; empty while a new one is made.
    property bool editing: false
    property var draft: ({})
    property string problem
    readonly property bool running: {
        tunnels.revision
        return selected !== "" && tunnels.runs(selected)
    }

    function edit(id: string) {
        selected = id
        draft = tunnels.settings(id)
        problem = ""
        editing = true
        table.currentIndex = tunnels.rowOf(id)
    }
    function create() {
        edit("")
        name.forceActiveFocus(Qt.OtherFocusReason)
    }
    function close() {
        selected = ""
        editing = false
        table.currentIndex = -1
        table.focus = true
    }
    function leave() {
        close()
        table.forceActiveFocus(Qt.OtherFocusReason)
    }
    function change(name: string, value: var) {
        const next = Object.assign({}, draft)
        next[name] = value
        if (name === "server")
            next.serverReference = ""
        if (name === "kind") { // Others may be on the server too.
            next.password = value === "remote"
            next.thisComputer = false
        }
        draft = next
        if (selected) keep()
    }
    function keep() {
        problem = ""
        const id = tunnels.save(draft)
        if (id) edit(id)
    }
    // Of a step of the model.
    function light(step: string): int {
        return step === "open" ? StatusDot.On : step === "failed" ? StatusDot.Failed
            : step === "connecting" || step === "waiting" ? StatusDot.Busy : StatusDot.Off
    }

    Connections {
        target: root.tunnels
        function onFailed(text) { root.problem = text }
        function onTunnelChanged(id) { if (id === root.selected && !root.problem) root.draft = root.tunnels.settings(id) }
        function onUpdated() {
            if (root.selected && !root.tunnels.has(root.selected)) root.close()
            else table.currentIndex = root.tunnels.rowOf(root.selected)
        }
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
                    onClicked: root.create()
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
            readonly property real room: width / root.unit
            onSelectionRequested: index => index < 0 ? root.leave() : root.edit(root.tunnels.idOf(index))
            onActivated: index => root.tunnels.toggle(root.tunnels.idOf(index))
            Keys.onSpacePressed: if (root.selected) root.tunnels.toggle(root.selected)
            Keys.onDeletePressed: if (root.selected) root.tunnels.remove(root.selected)
            columns: [
                TableColumn {
                    title: qsTranslate("Muxora", "Name")
                    role: "name"
                    width: 140
                    fills: true
                    sortable: false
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
                    sortable: false
                    secondary: true
                    shown: table.room > 620
                },
                TableColumn {
                    title: qsTranslate("Muxora", "Listens at")
                    role: "listen"
                    width: 140
                    fills: true
                    sortable: false
                    secondary: true
                    shown: table.room > 320
                },
                TableColumn {
                    title: qsTranslate("Muxora", "Leads to")
                    role: "to"
                    width: 170
                    fills: true
                    sortable: false
                    secondary: true
                    shown: table.room > 460
                },
                TableColumn {
                    title: qsTranslate("Muxora", "Server")
                    role: "server"
                    width: 110
                    fills: true
                    sortable: false
                    secondary: true
                    shown: table.room > 720
                },
                TableColumn {
                    title: qsTranslate("Muxora", "Connections")
                    role: "connections"
                    width: 90
                    sortable: false
                    secondary: true
                    alignRight: true
                    shown: table.room > 820
                },
                TableColumn {
                    title: qsTranslate("Muxora", "Traffic / state")
                    role: "status"
                    width: 130
                    fills: true
                    sortable: false
                    secondary: true
                    shown: table.room > 420
                },
                TableColumn {
                    role: "actions"
                    width: 92
                    sortable: false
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
                                tip: qsTranslate("Muxora", "Copy the address")
                                onClicked: root.tunnels.copy(root.tunnels.address(actions.entry.tunnelId))
                            },
                            IconButton {
                                anchors.verticalCenter: parent.verticalCenter
                                visible: actions.entry?.opens ?? false
                                enabled: actions.step === "open"
                                icon.name: "browser"
                                accented: actions.accented
                                tip: qsTranslate("Muxora", "Open in the browser")
                                onClicked: root.tunnels.openInBrowser(actions.entry.tunnelId)
                            }
                        ]
                    }
                }
            ]
            menu: Menu {
                MenuItem {
                    text: root.running ? qsTranslate("Muxora", "Stop") : qsTranslate("Muxora", "Start")
                    onTriggered: root.tunnels.toggle(root.selected)
                }
                MenuSeparator {}
                MenuItem {
                    text: qsTranslate("Muxora", "Copy the address")
                    onTriggered: root.tunnels.copy(root.tunnels.address(root.selected))
                }
                MenuItem {
                    text: qsTranslate("Muxora", "Open in the browser")
                    enabled: (table.currentEntry?.opens ?? false) && table.currentEntry.step === "open"
                    onTriggered: root.tunnels.openInBrowser(root.selected)
                }
                MenuSeparator {}
                MenuItem {
                    text: qsTranslate("Muxora", "Delete…")
                    onTriggered: root.tunnels.remove(root.selected)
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
                onClicked: root.create()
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
            title: root.selected ? root.draft.name : qsTranslate("Muxora", "New tunnel")
            leading: ToolGroup {
                visible: root.narrow
                ToolButton {
                    icon.name: "back"
                    tip: qsTranslate("Muxora", "Back")
                    onClicked: root.leave()
                }
            }
            ToolGroup {
                visible: root.selected !== ""
                ToolButton {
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
            property string value
            signal changed(value: string)
            width: panel.fieldWidth
            Binding on text { value: field.value; when: !field.activeFocus; restoreMode: Binding.RestoreNone }
            id: field
            onEditingFinished: if (text !== value) changed(text)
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
                    text: root.problem
                }
                Card {
                    width: parent.width
                    CardRow {
                        title: qsTranslate("Muxora", "Name")
                        Field {
                            id: name
                            objectName: "TunnelName"
                            Accessible.name: qsTranslate("Muxora", "Name")
                            value: root.draft.name ?? ""
                            onChanged: value => root.change("name", value)
                        }
                    }
                    CardRow {
                        title: qsTranslate("Muxora", "Server")
                        ChoiceField {
                            id: server
                            objectName: "TunnelServer"
                            width: panel.fieldWidth
                            Accessible.name: qsTranslate("Muxora", "Server")
                            choices: root.editing ? root.tunnels.servers() : []
                            readonly property string value: root.draft.server ?? ""
                            Binding on text { value: server.value; when: !server.activeFocus; restoreMode: Binding.RestoreNone }
                            onEditingFinished: if (text !== value) root.change("server", text)
                            onPicked: text => { if (text !== value) root.change("server", text) }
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
                    onActivated: index => root.change("kind", kinds[index])
                }
                Card {
                    width: parent.width
                    CardRow {
                        title: qsTranslate("Muxora", "Listens at")
                        Choice {
                            readonly property string address: root.draft.address ?? ""
                            Accessible.name: qsTranslate("Muxora", "Listens at")
                            model: {
                                const known = [{ text: panel.remote ? qsTranslate("Muxora", "Only the server itself") : qsTranslate("Muxora", "Only this computer"), value: "" },
                                    { text: qsTranslate("Muxora", "All networks"), value: "*" }]
                                return known.some(choice => choice.value === address) ? known : known.concat([{ text: address, value: address }])
                            }
                            value: address
                            onChosen: value => root.change("address", value)
                        }
                    }
                    CardRow {
                        title: qsTranslate("Muxora", "Port")
                        Field {
                            objectName: "TunnelPort"
                            width: 80 * root.unit
                            Accessible.name: qsTranslate("Muxora", "Port")
                            inputMethodHints: Qt.ImhDigitsOnly
                            value: root.draft.port ?? ""
                            onChanged: value => root.change("port", value)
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
                            onChosen: value => root.change("proxy", value)
                        }
                    }
                    CardRow {
                        id: hostRow
                        visible: !panel.proxy
                        title: panel.remote ? qsTranslate("Muxora", "Address") : qsTranslate("Muxora", "Leads to")
                        Field {
                            objectName: "TunnelHost"
                            Accessible.name: hostRow.title
                            value: root.draft.host ?? ""
                            onChanged: value => root.change("host", value)
                        }
                    }
                    CardRow {
                        visible: !panel.proxy
                        title: qsTranslate("Muxora", "Port")
                        Field {
                            objectName: "TunnelHostPort"
                            width: 80 * root.unit
                            Accessible.name: qsTranslate("Muxora", "Port")
                            inputMethodHints: Qt.ImhDigitsOnly
                            value: root.draft.hostPort ?? ""
                            onChanged: value => root.change("hostPort", value)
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
                            onToggled: root.change("password", checked)
                        }
                    }
                    CardRow {
                        visible: root.selected !== "" && root.draft.password === true
                        Row {
                            spacing: 2 * root.unit
                            Field {
                                id: secret
                                Accessible.name: qsTranslate("Muxora", "Password")
                                echoMode: TextInput.Password
                                // To ask for the password makes one if there is none.
                                value: {
                                    root.draft
                                    return root.selected && panel.proxy && root.draft.password ? root.tunnels.password(root.selected) : ""
                                }
                                onChanged: value => root.tunnels.setPassword(root.selected, value)
                            }
                            IconButton {
                                icon.name: "copy"
                                tip: qsTranslate("Muxora", "Copy")
                                onClicked: root.tunnels.copy(secret.text)
                            }
                            IconButton {
                                icon.name: "reload"
                                tip: qsTranslate("Muxora", "Another one")
                                onClicked: root.tunnels.setPassword(root.selected, "")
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
                            onToggled: root.change("environment", checked)
                        }
                    }
                    CardRow {
                        title: qsTranslate("Muxora", "Except for")
                        Field {
                            Accessible.name: qsTranslate("Muxora", "Except for")
                            value: root.draft.noProxy ?? ""
                            onChanged: value => root.change("noProxy", value)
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
                            onToggled: root.change("thisComputer", checked)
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
                            onChosen: value => root.change("start", value)
                        }
                    }
                }
                Card {
                    width: parent.width
                    visible: panel.proxy && root.selected !== ""
                    CardRow {
                        title: qsTranslate("Muxora", "For terminals that are open already:")
                        detail: {
                            root.draft
                            return panel.proxy && root.selected ? root.tunnels.command(root.selected, true) : ""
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
            visible: !root.selected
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
                    text: qsTranslate("Muxora", "Cancel")
                    onClicked: root.leave()
                }
                Button {
                    objectName: "TunnelCreate"
                    highlighted: true
                    text: qsTranslate("Muxora", "Create")
                    onClicked: {
                        forceActiveFocus() // Ends the typing.
                        root.keep()
                    }
                }
            }
        }
    }
}
