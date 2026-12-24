import QtQuick
import QtQuick.Controls.Basic as Basic

// Two folders and what differs between them. A click on what is to be done
// changes it.
FocusScope {
    id: root
    required property QtObject comparison
    required property var texts
    required property var colors
    required property font bodyFont
    required property font titleFont
    required property font subtitleFont
    required property font monoFont
    required property real scale
    readonly property real controlHeight: Math.round(metrics.height + 10 * scale)
    readonly property real gap: 8 * scale
    readonly property real side: Math.min(200 * scale, width * 0.28)
    readonly property bool locked: comparison.busy || comparison.keeping

    FontMetrics { id: metrics; font: root.bodyFont }

    component Label: Text {
        color: root.colors.text
        font: root.bodyFont
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
        textFormat: Text.PlainText
    }

    Column {
        id: top
        x: root.gap
        y: root.gap
        width: parent.width - 2 * root.gap
        spacing: root.gap
        Row {
            width: parent.width
            Label { width: parent.width / 2; text: root.comparison.leftText; elide: Text.ElideMiddle }
            Label { width: parent.width / 2; text: root.comparison.rightText; elide: Text.ElideMiddle; horizontalAlignment: Text.AlignRight }
        }
        Flow {
            width: parent.width
            spacing: root.gap
            enabled: !root.locked
            opacity: enabled ? 1 : 0.5
            PageSegments {
                objectName: "CompareDirection"
                look: root
                width: Math.min(parent.width, 330 * root.scale)
                choices: root.texts.directions
                value: root.comparison.direction
                onChosen: value => root.comparison.direction = value
            }
            PageChoice {
                objectName: "CompareBy"
                look: root
                width: 150 * root.scale
                choices: root.texts.ways
                value: root.comparison.by
                onChosen: value => root.comparison.by = value
            }
        }
        PageCheckBox {
            objectName: "CompareRemoveExtra"
            look: root
            width: parent.width
            enabled: !root.locked && root.comparison.direction !== 2
            opacity: enabled ? 1 : 0.5
            text: root.texts.removeExtra
            checked: root.comparison.removeExtra
            onToggled: root.comparison.removeExtra = checked
        }
        PageCheckBox {
            objectName: "CompareKeep"
            look: root
            width: parent.width
            visible: root.comparison.canKeep || root.comparison.keeping
            enabled: !root.comparison.busy
            text: root.texts.keep
            // Set once the user has confirmed it.
            onToggled: { const wanted = checked; checked = Qt.binding(() => root.comparison.keeping); root.comparison.setKeeping(wanted) }
            checked: root.comparison.keeping
        }
        Row {
            spacing: root.gap
            PageButton {
                objectName: "CompareStart"
                look: root
                enabled: !root.comparison.keeping
                primary: list.count === 0
                text: root.comparison.busy ? root.texts.stop : root.texts.compare
                onClicked: root.comparison.busy ? root.comparison.stop() : root.comparison.compare()
            }
            PageButton {
                objectName: "CompareApply"
                look: root
                visible: list.count > 0
                enabled: root.comparison.chosen > 0
                primary: true
                text: root.texts.applyCount.arg(root.comparison.chosen)
                onClicked: root.comparison.apply()
            }
        }
        Label {
            objectName: "CompareMessage"
            width: parent.width
            visible: text !== ""
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            color: root.colors.mutedText
            text: root.comparison.message || (root.comparison.keeping ? root.texts.keeping : "")
        }
    }

    ListView {
        id: list
        objectName: "CompareList"
        anchors.top: top.bottom
        anchors.topMargin: root.gap
        anchors.bottom: parent.bottom
        width: parent.width
        clip: true
        focus: true
        activeFocusOnTab: true
        boundsBehavior: Flickable.StopAtBounds
        highlightMoveDuration: 0
        model: root.comparison
        Accessible.role: Accessible.List
        Basic.ScrollBar.vertical: Basic.ScrollBar {}
        Keys.onSpacePressed: if (currentIndex >= 0) root.comparison.change(currentIndex)
        delegate: Rectangle {
            id: row
            required property var model
            required property int index
            readonly property bool chosen: ListView.isCurrentItem && list.activeFocus
            readonly property color ink: chosen ? root.colors.selectionText : root.colors.text
            readonly property color soft: chosen ? root.colors.selectionText : root.colors.mutedText
            readonly property string what: root.texts.actions[model.action]
            objectName: "Difference-" + model.path
            width: list.width
            height: root.controlHeight
            color: chosen ? root.colors.selection : hover.hovered ? root.colors.buttonHover : "transparent"
            Accessible.role: Accessible.ListItem
            Accessible.name: model.path + ", " + what
            HoverHandler { id: hover }
            TapHandler { onTapped: { list.forceActiveFocus(); list.currentIndex = row.index } }
            PageIcon {
                x: root.gap
                width: 16 * root.scale
                anchors.verticalCenter: parent.verticalCenter
                name: row.model.folder ? "folder" : "file"
                color: row.ink
            }
            Label {
                x: 30 * root.scale
                width: action.x - x - root.side
                height: parent.height
                text: row.model.path
                elide: Text.ElideMiddle
                color: row.ink
            }
            Label { x: action.x - root.side; width: root.side - root.gap; height: parent.height; text: row.model.left; color: row.soft; horizontalAlignment: Text.AlignRight }
            Label { x: action.x + action.width + root.gap; width: root.side - root.gap; height: parent.height; text: row.model.right; color: row.soft }
            PageButton {
                id: action
                objectName: "DifferenceAction"
                x: parent.width - root.side - width
                look: root
                focusPolicy: Qt.NoFocus
                drawing: ({right: "toRight", left: "toLeft", remove: "close", none: "nothing"})[row.model.action]
                dangerous: row.model.action === "remove"
                text: row.what
                onClicked: { list.forceActiveFocus(); list.currentIndex = row.index; root.comparison.change(row.index) }
            }
        }
    }
}
