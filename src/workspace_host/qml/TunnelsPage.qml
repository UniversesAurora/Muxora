import QtQuick

// The forwarded ports: a list, and beside it the settings of the chosen one,
// which hold as soon as they are changed.
FocusScope {
    id: root
    required property QtObject tunnels
    required property var texts
    required property var colors
    required property font bodyFont
    required property font titleFont
    required property font subtitleFont
    required property font monoFont
    required property real scale
    readonly property real controlHeight: Math.round(metrics.height + 10 * scale)
    readonly property bool narrow: width < 720 * scale // One of both at a time.

    property string selected // The ID; empty while a new one is made.
    property bool editing: false
    property var draft: ({})
    property string problem

    function edit(id) {
        selected = id
        draft = tunnels.settings(id)
        problem = ""
        editing = true
    }
    function leave() {
        selected = ""
        editing = false
        list.forceActiveFocus()
    }
    function change(name, value) {
        const next = Object.assign({}, draft)
        next[name] = value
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

    Connections {
        target: root.tunnels
        function onFailed(text) { root.problem = text }
        function onTunnelChanged(id) { if (id === root.selected && !root.problem) root.draft = root.tunnels.settings(id) }
        function onModelReset() { if (root.selected && !root.tunnels.has(root.selected)) root.leave() }
    }
    onVisibleChanged: tunnels.watch(visible)
    Component.onCompleted: tunnels.watch(visible)

    FontMetrics { id: metrics; font: root.bodyFont }

    component Label: Text {
        color: root.colors.text
        font: root.bodyFont
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
        textFormat: Text.PlainText
    }

    Item {
        id: overview
        visible: !root.narrow || !root.editing
        width: root.width - (root.editing && !root.narrow ? panel.width : 0)
        height: root.height
        readonly property real inner: width - 16 * root.scale
        readonly property bool wide: width > 640 * root.scale
        readonly property real buttons: 3 * root.controlHeight + 4 * root.scale
        readonly property real shared: inner - 20 * root.scale - buttons - (wide ? 122 * root.scale : 0)
        // The parts of the row, and how wide each is.
        readonly property var columns: wide
            ? [["name", shared * 0.21], ["kind", 50 * root.scale], ["listen", shared * 0.2], ["to", shared * 0.25],
               ["server", shared * 0.14], ["connections", 72 * root.scale], ["status", shared * 0.2]]
            : [["name", shared * 0.4], ["listen", shared * 0.3], ["status", shared * 0.3]]

        Row {
            id: actions
            x: 12 * root.scale
            y: 12 * root.scale
            spacing: 8 * root.scale
            PageButton { objectName: "TunnelNew"; look: root; primary: true; text: root.texts.create; onClicked: { root.edit(""); name.forceActiveFocus() } }
            PageButton { look: root; text: root.texts.startAll; enabled: list.count > 0; onClicked: root.tunnels.startAll() }
            PageButton { look: root; text: root.texts.stopAll; enabled: list.count > 0; onClicked: root.tunnels.stopAll() }
        }
        Label {
            visible: list.count === 0
            anchors.centerIn: parent
            width: Math.min(parent.width - 32 * root.scale, 380 * root.scale)
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            color: root.colors.mutedText
            text: root.texts.empty
        }
        Row {
            id: heads
            visible: list.count > 0
            x: 28 * root.scale
            anchors.top: actions.bottom
            anchors.topMargin: 10 * root.scale
            Repeater {
                model: overview.columns
                Label {
                    required property var modelData
                    width: modelData[1]
                    height: root.controlHeight
                    rightPadding: 8 * root.scale
                    color: root.colors.mutedText
                    text: root.texts[modelData[0]]
                }
            }
        }
        Rectangle {
            visible: heads.visible
            anchors.top: heads.bottom
            x: 8 * root.scale
            width: overview.inner
            height: root.scale
            color: root.colors.border
            opacity: 0.4
        }
        ListView {
            id: list
            objectName: "TunnelsList"
            anchors.top: heads.bottom
            anchors.topMargin: 5 * root.scale
            anchors.bottom: parent.bottom
            x: 8 * root.scale
            width: overview.inner
            clip: true
            focus: true
            activeFocusOnTab: true
            keyNavigationEnabled: false
            boundsBehavior: Flickable.StopAtBounds
            model: root.tunnels
            Accessible.role: Accessible.List
            function step(by) {
                const at = root.tunnels.rowOf(root.selected)
                const next = Math.max(0, Math.min(count - 1, at < 0 ? 0 : at + by))
                if (count === 0) return
                root.edit(root.tunnels.idOf(next))
                positionViewAtIndex(next, ListView.Contain)
            }
            Keys.onUpPressed: step(-1)
            Keys.onDownPressed: step(1)
            Keys.onSpacePressed: if (root.selected) root.tunnels.toggle(root.selected)
            Keys.onDeletePressed: if (root.selected) root.tunnels.remove(root.selected)
            delegate: Rectangle {
                id: row
                required property var model
                readonly property bool current: model.tunnelId === root.selected
                readonly property bool running: model.step === "open" || model.step === "connecting" || model.step === "waiting"
                objectName: "Tunnel-" + model.name
                width: list.width
                height: root.controlHeight + 6 * root.scale
                radius: 7 * root.scale
                color: current ? root.colors.selection : rowHover.hovered ? root.colors.buttonHover : "transparent"
                Accessible.role: Accessible.ListItem
                Accessible.name: [model.name, model.listen, model.to, model.status].join(", ")
                HoverHandler { id: rowHover }
                TapHandler { onTapped: { root.edit(row.model.tunnelId); list.forceActiveFocus() } }
                Rectangle {
                    x: 8 * root.scale
                    anchors.verticalCenter: parent.verticalCenter
                    width: 8 * root.scale
                    height: width
                    radius: width / 2
                    color: row.model.step === "open" ? root.colors.good : row.model.step === "failed" ? root.colors.danger
                         : row.running ? root.colors.busy : root.colors.mutedText
                    opacity: row.model.step === "stopped" ? 0.4 : 1
                    Behavior on color { ColorAnimation { duration: 160 } }
                }
                Row {
                    x: 20 * root.scale
                    Repeater {
                        model: overview.columns
                        Label {
                            required property var modelData
                            width: modelData[1]
                            height: row.height
                            rightPadding: 8 * root.scale
                            text: row.model[modelData[0]] ?? "" // Nothing once the row is removed.
                            color: modelData[0] === "status" && row.model.step === "failed" ? root.colors.danger
                                 : row.current ? root.colors.selectionText
                                 : modelData[0] === "server" || modelData[0] === "status" ? root.colors.mutedText : root.colors.text
                        }
                    }
                }
                Row {
                    anchors.right: parent.right
                    anchors.rightMargin: 4 * root.scale
                    anchors.verticalCenter: parent.verticalCenter
                    PageButton { look: root; drawing: "browser"; text: root.texts.browser; visible: row.model.opens; enabled: row.model.step === "open"; focusPolicy: Qt.NoFocus; onClicked: root.tunnels.openInBrowser(row.model.tunnelId) }
                    PageButton { look: root; drawing: "copy"; text: root.texts.copyAddress; focusPolicy: Qt.NoFocus; onClicked: root.tunnels.copy(root.tunnels.address(row.model.tunnelId)) }
                    PageButton { objectName: "TunnelToggle"; look: root; drawing: row.running ? "stop" : "play"; text: row.running ? root.texts.stop : root.texts.start; focusPolicy: Qt.NoFocus; onClicked: root.tunnels.toggle(row.model.tunnelId) }
                }
            }
        }
    }

    Rectangle {
        visible: panel.visible && !root.narrow
        anchors.right: panel.left
        width: root.scale
        height: root.height
        color: root.colors.border
        opacity: 0.4
    }

    Flickable {
        id: panel
        objectName: "TunnelSettings"
        visible: root.editing
        anchors.right: parent.right
        width: root.narrow ? root.width : Math.min(380 * root.scale, root.width * 0.42)
        height: root.height
        contentHeight: form.height + 32 * root.scale
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        readonly property bool remote: root.draft.kind === "remote"
        readonly property bool proxy: root.draft.kind === "dynamic" || (remote && root.draft.proxy)
        readonly property real labels: 76 * root.scale

        component Line: Item {
            id: line
            property string label
            default property alias parts: holder.data
            width: form.width
            height: holder.childrenRect.height
            Label { width: panel.labels - 8 * root.scale; height: root.controlHeight; color: root.colors.mutedText; text: line.label }
            Item { id: holder; x: panel.labels; width: line.width - x; height: line.height }
        }

        Column {
            id: form
            x: 16 * root.scale
            y: 16 * root.scale
            width: panel.width - 32 * root.scale
            spacing: 10 * root.scale

            Item {
                width: parent.width
                height: root.controlHeight
                PageButton { id: back; look: root; visible: root.narrow; drawing: "back"; text: root.texts.cancel; onClicked: root.leave() }
                Label {
                    x: back.visible ? back.width + 4 * root.scale : 0
                    width: parent.width - x - (toggle.visible ? toggle.width + 8 * root.scale : 0)
                    height: parent.height
                    font.family: root.bodyFont.family
                    font.pointSize: root.bodyFont.pointSize * 1.15
                    font.weight: Font.DemiBold
                    text: root.selected ? root.draft.name : root.texts.create
                }
                PageButton {
                    id: toggle
                    readonly property bool running: { root.tunnels.revision; return root.tunnels.runs(root.selected) }
                    anchors.right: parent.right
                    look: root
                    visible: root.selected !== ""
                    primary: !running
                    text: running ? root.texts.stop : root.texts.start
                    onClicked: root.tunnels.toggle(root.selected)
                }
            }
            Label {
                objectName: "TunnelProblem"
                visible: text !== ""
                width: parent.width
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                color: root.colors.danger
                text: root.problem
            }
            Line {
                label: root.texts.name
                PageField { id: name; objectName: "TunnelName"; look: root; width: parent.width; value: root.draft.name ?? ""; onChanged: value => root.change("name", value) }
            }
            Line {
                label: root.texts.server
                PageField {
                    objectName: "TunnelServer"
                    look: root
                    width: parent.width - pick.width - 6 * root.scale
                    value: root.draft.server ?? ""
                    onChanged: value => root.change("server", value)
                }
                PageChoice {
                    id: pick
                    look: root
                    width: root.controlHeight
                    anchors.right: parent.right
                    popupWidth: parent.width
                    text: root.texts.server
                    choices: root.tunnels.servers().map(host => ({text: host, value: host}))
                    value: root.draft.server
                    onChosen: value => root.change("server", value)
                }
            }
            Line {
                label: root.texts.kind
                PageSegments {
                    objectName: "TunnelKind"
                    look: root
                    width: parent.width
                    choices: [{text: root.texts.local, value: "local"}, {text: root.texts.dynamic, value: "dynamic"}, {text: root.texts.remote, value: "remote"}]
                    value: root.draft.kind
                    onChosen: value => root.change("kind", value)
                }
            }
            Line {
                label: root.texts.listen
                PageChoice {
                    readonly property string address: root.draft.address ?? ""
                    look: root
                    width: parent.width - port.width - 6 * root.scale
                    choices: {
                        const known = [{text: panel.remote ? root.texts.onlyServer : root.texts.onlyHere, value: ""}, {text: root.texts.everywhere, value: "*"}]
                        return known.some(choice => choice.value === address) ? known : known.concat([{text: address, value: address}])
                    }
                    value: address
                    onChosen: value => root.change("address", value)
                }
                PageField {
                    id: port
                    objectName: "TunnelPort"
                    look: root
                    width: 76 * root.scale
                    anchors.right: parent.right
                    placeholderText: root.texts.port
                    inputMethodHints: Qt.ImhDigitsOnly
                    value: root.draft.port ?? ""
                    onChanged: value => root.change("port", value)
                }
            }
            Line {
                label: root.texts.to
                Column {
                    width: parent.width
                    spacing: 6 * root.scale
                    PageChoice {
                        objectName: "TunnelWhere"
                        look: root
                        visible: panel.remote
                        width: parent.width
                        choices: [{text: root.texts.fixed, value: false}, {text: root.texts.lent, value: true}]
                        value: root.draft.proxy
                        onChosen: value => root.change("proxy", value)
                    }
                    Item {
                        visible: !panel.proxy
                        width: parent.width
                        height: root.controlHeight
                        PageField { objectName: "TunnelHost"; look: root; width: parent.width - hostPort.width - 6 * root.scale; value: root.draft.host ?? ""; onChanged: value => root.change("host", value) }
                        PageField { id: hostPort; objectName: "TunnelHostPort"; look: root; width: 76 * root.scale; anchors.right: parent.right; placeholderText: root.texts.port; inputMethodHints: Qt.ImhDigitsOnly; value: root.draft.hostPort ?? ""; onChanged: value => root.change("hostPort", value) }
                    }
                    Label {
                        width: parent.width
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                        color: root.colors.mutedText
                        text: panel.remote ? (panel.proxy ? root.texts.lentHint : root.texts.remoteHint)
                                           : panel.proxy ? root.texts.dynamicHint : root.texts.localHint
                    }
                }
            }
            Line {
                visible: panel.proxy
                label: root.texts.password
                PageChoice {
                    objectName: "TunnelPassword"
                    look: root
                    width: secret.visible ? 104 * root.scale : parent.width
                    choices: [{text: root.texts.noPassword, value: false}, {text: root.texts.withPassword, value: true}]
                    value: root.draft.password
                    onChosen: value => root.change("password", value)
                }
                PageField {
                    id: secret
                    look: root
                    visible: root.selected !== "" && root.draft.password === true
                    x: 110 * root.scale
                    width: parent.width - x - 2 * root.controlHeight - 4 * root.scale
                    echoMode: TextInput.Password
                    value: { root.draft; return visible ? root.tunnels.password(root.selected) : "" }
                    onChanged: value => root.tunnels.setPassword(root.selected, value)
                }
                Row {
                    visible: secret.visible
                    anchors.right: parent.right
                    PageButton { look: root; drawing: "copy"; text: root.texts.copy; onClicked: root.tunnels.copy(secret.text) }
                    PageButton { look: root; drawing: "renew"; text: root.texts.another; onClicked: root.tunnels.setPassword(root.selected, "") }
                }
            }
            Line {
                visible: panel.proxy
                PageCheckBox { objectName: "TunnelEnvironment"; look: root; width: parent.width; text: panel.remote ? root.texts.terminalsThere : root.texts.terminalsHere; checked: root.draft.environment ?? false; onToggled: root.change("environment", checked) }
            }
            Line {
                visible: panel.proxy
                label: root.texts.noProxy
                PageField { look: root; width: parent.width; value: root.draft.noProxy ?? ""; onChanged: value => root.change("noProxy", value) }
            }
            Line {
                visible: panel.proxy && panel.remote
                PageCheckBox { look: root; width: parent.width; text: root.texts.thisComputer; checked: root.draft.thisComputer ?? false; onToggled: root.change("thisComputer", checked) }
            }
            Line {
                label: root.texts.begins
                PageChoice {
                    look: root
                    width: parent.width
                    choices: [{text: root.texts.manual, value: 0}, {text: root.texts.withMuxora, value: 1}, {text: root.texts.withTerminal, value: 2}]
                    value: root.draft.start
                    onChosen: value => root.change("start", value)
                }
            }
            Label {
                visible: command.visible
                topPadding: 6 * root.scale
                width: parent.width
                color: root.colors.mutedText
                text: root.texts.open
            }
            Rectangle {
                id: command
                visible: panel.proxy && root.selected !== ""
                width: parent.width
                height: root.controlHeight
                radius: 6 * root.scale
                color: root.colors.raisedSurface
                Label {
                    x: 8 * root.scale
                    width: parent.width - x - root.controlHeight - 4 * root.scale
                    height: parent.height
                    font.family: root.monoFont.family
                    font.pointSize: root.bodyFont.pointSize
                    text: { root.draft; return command.visible ? root.tunnels.command(root.selected, true) : "" }
                }
                PageButton { anchors.right: parent.right; look: root; drawing: "copy"; text: root.texts.copyCommand; onClicked: root.tunnels.copy(root.tunnels.command(root.selected, false)) }
            }
            Row {
                topPadding: 6 * root.scale
                spacing: 8 * root.scale
                PageButton { objectName: "TunnelCreate"; look: root; visible: !root.selected; primary: true; text: root.texts.save; onClicked: { forceActiveFocus(); root.keep() } }
                PageButton { look: root; visible: !root.selected && !root.narrow; text: root.texts.cancel; onClicked: root.leave() }
                PageButton { objectName: "TunnelDelete"; look: root; visible: root.selected !== ""; dangerous: true; text: root.texts.remove; onClicked: root.tunnels.remove(root.selected) }
            }
        }
    }
}
