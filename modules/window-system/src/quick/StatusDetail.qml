// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi
import WindowSystem.Internal

// All that the status strip has to say, in full. Its glass turns into this and
// back again.
T.Popup {
    id: root
    required property StripItem strip
    required property ToolGroup capsule
    readonly property real unit: GlassTheme.unit
    readonly property real gap: 6 * unit
    property bool leaving: false
    property bool upwards: false
    property bool alignRight: false
    readonly property bool isBack: leaving && !sheet.moving

    parent: capsule.parent
    popupType: T.Popup.Item
    modal: !leaving // The rest of the window does not wait for the way back.
    dim: false
    focus: true
    margins: 8 * unit
    padding: 0
    x: alignRight ? capsule.x + capsule.width - width : capsule.x
    y: upwards ? capsule.y + capsule.height - height : capsule.y
    width: Math.max(280 * unit, capsule.width)
    height: rows.height + 2 * gap
    onAboutToShow: {
        leaving = false
        rows.forceLayout()
        const at = capsule.mapToItem(null, capsule.width / 2, capsule.height / 2)
        upwards = at.y > capsule.Window.height / 2
        alignRight = at.x > capsule.Window.width / 2
    }
    onAboutToHide: leaving = true
    exit: Transition { PauseAnimation { duration: GlassTheme.reduceMotion ? 0 : 800 } }
    Binding {
        target: root.capsule
        property: "opacity"
        value: 0
        when: root.visible && !root.isBack
    }

    WindowContents {
        id: behind
        readonly property Item sheetItem: root.contentItem.parent
        readonly property real reach: 60 * root.unit
        user: root.capsule
        x: root.visible ? sheetItem.x - reach : 0
        y: root.visible ? sheetItem.y - reach : 0
        width: root.width + 2 * reach
        height: root.height + 2 * reach
    }
    contentItem: FocusScope {
        // The keys are for it, not for the shortcuts of the window.
        property bool windowSystemKeyCapture: true
        focus: true
        DropContent {
            id: sheet
            open: root.opened
            from: Qt.rect(root.capsule.x - root.x, root.capsule.y - root.y, root.capsule.width, root.capsule.height)
            place: Qt.rect(0, 0, root.width, root.height)
            backdrop: behind
            face: root.capsule.face
            Column {
                id: rows
                x: root.gap
                y: root.gap
                width: parent.width - 2 * root.gap
                Repeater {
                    model: root.strip.content
                    T.AbstractButton {
                        id: entry
                        required property string itemId
                        required property string title
                        required property string tip
                        required property string command
                        objectName: "StatusDetail/" + itemId
                        width: rows.width
                        implicitHeight: implicitContentHeight + topPadding + bottomPadding
                        verticalPadding: 7 * root.unit
                        horizontalPadding: 10 * root.unit
                        text: title
                        enabled: command !== ""
                        focusPolicy: Qt.TabFocus
                        onClicked: {
                            root.close()
                            root.strip.run(command)
                        }
                        background: RoundRect {
                            radius: sheet.cornerRadius - root.gap
                            additive: GlassTheme.dark
                            color: GlassTheme.dark ? Qt.rgba(1, 1, 1, 0.11) : Qt.rgba(0, 0, 0, 0.08)
                            visible: entry.hovered && entry.enabled
                            FocusRing {
                                shown: entry.visualFocus
                                cornerRadius: parent.radius
                            }
                        }
                        contentItem: Item {
                            // Not a Column, whose height is only known once
                            // it is drawn: the glass starts to open before.
                            implicitHeight: about.visible ? about.y + about.height : name.height
                            Text {
                                id: name
                                width: parent.width
                                text: entry.title
                                textFormat: Text.PlainText
                                wrapMode: Text.Wrap
                                font: GlassTheme.fontOf(GlassTheme.Regular)
                                color: GlassTheme.label
                            }
                            Text {
                                id: about
                                y: name.height + 2 * root.unit
                                width: parent.width
                                visible: entry.tip !== "" && entry.tip !== entry.title
                                text: entry.tip
                                textFormat: Text.PlainText
                                wrapMode: Text.Wrap
                                font: GlassTheme.fontOf(GlassTheme.Small)
                                color: GlassTheme.secondaryLabel
                            }
                        }
                    }
                }
            }
        }
    }
}
