import QtQuick
import QtQuick.Templates as T
import GlassUi

// What one is likely to want first, with its keys.
Page {
    id: root
    required property QtObject actions
    readonly property real unit: GlassTheme.unit

    Flickable {
        id: flick
        anchors.fill: parent
        contentHeight: Math.max(height, column.height + 32 * root.unit)
        T.ScrollBar.vertical: ScrollBar {}
        Column {
            id: column
            x: (flick.width - width) / 2
            y: Math.max(16 * root.unit, (flick.height - height) / 2)
            width: Math.min(flick.width - 32 * root.unit, 340 * root.unit)
            spacing: 4 * root.unit
            Label {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: "Muxora"
                font.pixelSize: 36 * root.unit
                font.weight: Font.Bold
            }
            Label {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                bottomPadding: 24 * root.unit
                text: qsTranslate("Muxora", "Arrange remote workspaces your way")
                font.pixelSize: 15 * root.unit
                color: GlassTheme.secondaryLabel
            }
            Repeater {
                model: [
                    {text: qsTranslate("Muxora", "Open a terminal"), symbol: "terminal", command: "terminal.new"},
                    {text: qsTranslate("Muxora", "Connect to a server…"), symbol: "server", command: "ssh.connect"},
                    {text: qsTranslate("Muxora", "Show all commands"), symbol: "search", command: "workbench.showCommandPalette"},
                    {text: qsTranslate("Muxora", "Settings"), symbol: "settings", command: "window.settings"}
                ]
                delegate: ItemDelegate {
                    id: row
                    required property var modelData
                    objectName: "Welcome/" + modelData.command
                    width: parent.width
                    implicitHeight: 40 * root.unit
                    cornerRadius: 10 * root.unit
                    Accessible.name: modelData.text
                    highlighted: hovered || visualFocus
                    emphasized: false
                    focusPolicy: Qt.StrongFocus
                    onClicked: root.actions.run(modelData.command)
                    Keys.onReturnPressed: clicked()
                    contentItem: Item {
                        Symbol {
                            id: icon
                            anchors.verticalCenter: parent.verticalCenter
                            size: 20 * root.unit
                            name: row.modelData.symbol
                            shaded: true
                            color: GlassTheme.accent
                        }
                        Label {
                            x: icon.width + 12 * root.unit
                            width: keys.x - x - 8 * root.unit
                            height: parent.height
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                            text: row.modelData.text
                        }
                        Label {
                            id: keys
                            x: parent.width - width
                            height: parent.height
                            verticalAlignment: Text.AlignVCenter
                            text: {
                                root.actions.revision
                                return root.actions.keys(row.modelData.command)
                            }
                            color: GlassTheme.secondaryLabel
                        }
                    }
                }
            }
        }
    }
}
