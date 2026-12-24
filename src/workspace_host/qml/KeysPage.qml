import QtQuick

// The private keys that the user may log in with.
FocusScope {
    id: root
    required property QtObject keys
    required property var texts
    required property var colors
    required property font bodyFont
    required property font titleFont
    required property font subtitleFont
    required property font monoFont
    required property real scale
    readonly property real controlHeight: Math.round(metrics.height + 10 * scale)
    property string selected // The reference of a key.
    property bool renames: false // The selected one can have another name.

    onVisibleChanged: if (visible) keys.read()

    FontMetrics { id: metrics; font: root.bodyFont }

    component Label: Text {
        color: root.colors.text
        font: root.bodyFont
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
        textFormat: Text.PlainText
    }

    Flow {
        id: actions
        x: 12 * root.scale
        y: 12 * root.scale
        width: parent.width - 2 * x
        spacing: 8 * root.scale
        PageButton { objectName: "KeyNew"; look: root; primary: true; text: root.texts.create; onClicked: root.keys.create() }
        PageButton { objectName: "KeyImport"; look: root; text: root.texts.import; onClicked: root.keys.import() }
        PageButton { objectName: "KeyCopy"; look: root; enabled: root.selected !== ""; text: root.texts.copy; onClicked: root.keys.copyPublicKey(root.selected) }
        PageButton { objectName: "KeyMove"; look: root; enabled: root.selected !== ""; text: root.texts.move; onClicked: root.keys.move(root.selected) }
        PageButton { objectName: "KeyRename"; look: root; enabled: root.selected !== "" && root.renames; text: root.texts.rename; onClicked: root.keys.rename(root.selected) }
        PageButton { objectName: "KeyRemove"; look: root; enabled: root.selected !== ""; dangerous: true; text: root.texts.remove; onClicked: root.keys.remove(root.selected) }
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
        x: 16 * root.scale
        anchors.top: actions.bottom
        anchors.topMargin: 10 * root.scale
        Repeater {
            model: list.columns
            Label {
                required property var modelData
                width: modelData[1] * list.inner
                height: root.controlHeight
                rightPadding: 8 * root.scale
                color: root.colors.mutedText
                text: root.texts[modelData[0]]
            }
        }
    }
    ListView {
        id: list
        objectName: "KeysList"
        readonly property real inner: width - 16 * root.scale
        // The parts of the row, and how much of the width each has.
        readonly property var columns: [["name", 0.17], ["type", 0.13], ["fingerprint", 0.23], ["where", 0.14], ["sessions", 0.15], ["used", 0.18]]
        anchors.top: heads.bottom
        anchors.topMargin: 5 * root.scale
        anchors.bottom: parent.bottom
        x: 8 * root.scale
        width: root.width - 2 * x
        clip: true
        focus: true
        activeFocusOnTab: true
        boundsBehavior: Flickable.StopAtBounds
        model: root.keys
        currentIndex: -1
        // The same key again after the list was read anew.
        function choose() {
            root.selected = currentItem ? currentItem.model.reference : ""
            root.renames = root.selected.startsWith("muxora-key:")
        }
        Connections {
            target: root.keys
            function onModelReset() {
                const before = root.selected
                list.currentIndex = -1
                for (let row = 0; row < list.count; ++row) {
                    list.currentIndex = row
                    if (list.currentItem && list.currentItem.model.reference === before) break
                    list.currentIndex = -1
                }
                list.choose()
            }
        }
        onCurrentItemChanged: if (currentItem) choose()
        Accessible.role: Accessible.List
        Keys.onDeletePressed: if (root.selected) root.keys.remove(root.selected)
        delegate: Rectangle {
            id: row
            required property var model
            required property int index
            objectName: "Key-" + model.name
            width: list.width
            height: root.controlHeight + 6 * root.scale
            radius: 7 * root.scale
            color: ListView.isCurrentItem ? root.colors.selection : rowHover.hovered ? root.colors.buttonHover : "transparent"
            Accessible.role: Accessible.ListItem
            Accessible.name: [model.name, model.type, model.where, model.sessions].join(", ")
            HoverHandler { id: rowHover }
            TapHandler { onTapped: { list.currentIndex = row.index; list.forceActiveFocus() } }
            Row {
                x: 8 * root.scale
                Repeater {
                    model: list.columns
                    Label {
                        required property var modelData
                        width: modelData[1] * list.inner
                        height: row.height
                        rightPadding: 8 * root.scale
                        text: row.model[modelData[0]] ?? "" // Nothing once the row is removed.
                        color: row.ListView.isCurrentItem ? root.colors.selectionText : modelData[0] === "name" ? root.colors.text : root.colors.mutedText
                    }
                }
            }
        }
    }
}
