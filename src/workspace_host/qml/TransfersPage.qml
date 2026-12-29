import QtQuick
import QtQuick.Templates as T
import GlassUi

// What is being copied, and what became of the rest: as the downloads of a
// browser.
Page {
    id: root
    required property QtObject transfers
    readonly property real unit: GlassTheme.unit

    Toolbar {
        id: bar
        width: parent.width
        title: qsTranslate("Muxora", "Transfers")
        view: list
        ToolGroup {
            ToolButton {
                objectName: "TransfersPauseAll"
                icon.name: root.transfers.allPaused ? "play" : "pause"
                tip: root.transfers.allPaused ? qsTranslate("Muxora", "Go on with all") : qsTranslate("Muxora", "Pause all")
                onClicked: root.transfers.pauseAll()
            }
            ToolButton {
                objectName: "TransfersRemoveDone"
                separated: true
                icon.name: "clean"
                tip: qsTranslate("Muxora", "Remove those that are done")
                onClicked: root.transfers.removeDone()
            }
        }
    }
    EmptyNote {
        visible: list.count === 0
        symbol: "transfers"
        title: qsTranslate("Muxora", "No transfers")
        detail: qsTranslate("Muxora", "Files that are copied show up here.")
    }

    ListView {
        id: list
        objectName: "TransfersList"
        readonly property var windowSystemContextKeys: ({transfersFocus: true})
        y: bar.height
        width: parent.width
        height: parent.height - y
        bottomMargin: 6 * root.unit
        displayMarginBeginning: Math.ceil(y)
        focus: true
        activeFocusOnTab: true
        boundsBehavior: Flickable.StopAtBounds
        acceptedButtons: Qt.NoButton // Of the mouse; a finger scrolls.
        T.ScrollBar.vertical: ScrollBar {}
        currentIndex: root.transfers.current
        highlightMoveDuration: 0
        keyNavigationEnabled: false
        model: root.transfers
        Accessible.role: Accessible.List
        Keys.onUpPressed: root.transfers.current = Math.max(0, root.transfers.current - 1)
        Keys.onDownPressed: root.transfers.current = Math.min(count - 1, root.transfers.current + 1)
        delegate: ItemDelegate {
            id: row
            required property var model
            required property int index
            readonly property color faint: accented ? GlassTheme.accentSecondaryLabel : GlassTheme.secondaryLabel
            objectName: "Transfer-" + model.name
            margin: 10 * root.unit
            width: list.width
            implicitHeight: 58 * root.unit
            cornerRadius: 8 * root.unit
            highlighted: root.transfers.current === index
            truncated: name.truncated || to.truncated || detail.truncated
            tip: row.model.name + " → " + row.model.to + "\n" + detail.text
            Accessible.name: model.name + ", " + model.state + ", " + model.detail
            // Before the menu of the right button opens, for which Qt leaves no
            // room with a TapHandler, and before the buttons.
            PointHandler {
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onActiveChanged: if (active) {
                    list.forceActiveFocus(Qt.MouseFocusReason)
                    root.transfers.current = row.index
                }
            }
            contentItem: Item {
                Symbol {
                    id: icon
                    anchors.verticalCenter: parent.verticalCenter
                    size: 22 * root.unit
                    name: row.model.upload ? "upload" : "download"
                    color: row.accented ? GlassTheme.accentLabel : GlassTheme.accent
                }
                Column {
                    x: icon.width + 10 * root.unit
                    width: buttons.x - x - 8 * root.unit
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 3 * root.unit
                    Row {
                        width: parent.width
                        spacing: 6 * root.unit
                        Label {
                            id: name
                            width: Math.min(implicitWidth, 0.6 * parent.width)
                            elide: Text.ElideMiddle
                            text: row.model.name
                            color: row.accented ? GlassTheme.accentLabel : GlassTheme.label
                        }
                        Label {
                            id: to
                            width: Math.max(0, parent.width - name.width - parent.spacing)
                            elide: Text.ElideMiddle
                            text: "→ " + row.model.to
                            color: row.faint
                        }
                    }
                    ProgressBar {
                        width: parent.width
                        height: 6 * root.unit
                        visible: row.model.progress < 1 && !row.model.failed
                        value: row.model.progress
                    }
                    Label {
                        id: detail
                        width: parent.width
                        elide: Text.ElideRight
                        font: GlassTheme.fontOf(GlassTheme.Small)
                        text: row.model.state + "  ·  " + row.model.detail
                        color: row.model.failed && !row.accented ? GlassTheme.destructive : row.faint
                    }
                }
                Row {
                    id: buttons
                    x: parent.width - width
                    anchors.verticalCenter: parent.verticalCenter
                    IconButton {
                        objectName: "TransferToggle"
                        visible: row.model.progress < 1 || row.model.paused
                        enabled: !root.transfers.allPaused
                        icon.name: row.model.failed ? "reload" : row.model.paused ? "play" : "pause"
                        filled: !row.model.failed
                        accented: row.accented
                        tip: root.transfers.allPaused ? qsTranslate("Muxora", "Resume all transfers first")
                           : row.model.paused ? qsTranslate("Muxora", "Go on") : qsTranslate("Muxora", "Pause")
                        onClicked: {
                            root.transfers.current = row.index
                            root.transfers.toggle()
                        }
                    }
                    IconButton {
                        objectName: "TransferCancel"
                        icon.name: "cancel"
                        filled: true
                        accented: row.accented
                        tip: qsTranslate("Muxora", "Cancel or remove")
                        onClicked: {
                            root.transfers.current = row.index
                            root.transfers.cancel()
                        }
                    }
                }
            }
        }
    }
}
