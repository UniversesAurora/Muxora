import QtQuick
import GlassUi

// In-place rename box positioned over an item's name, with an error callout
// underneath when the entered name is invalid or already exists.
Item {
    id: root
    property bool active: false
    property string originalName
    property string errorText
    property real anchorX: 0
    property real anchorY: 0
    property real maxWidth: 200 * GlassTheme.unit
    property real fieldHeight: 22 * GlassTheme.unit
    property bool centered: false
    property font textFont: GlassTheme.fontOf(GlassTheme.Regular)
    property var validate: null

    signal committed(newName: string, restoreFocus: bool)
    signal canceled()

    readonly property real unit: GlassTheme.unit
    property bool settling: false

    visible: active

    function begin(name: string, selectionEnd: int) {
        settling = true
        originalName = name
        errorText = ""
        field.text = name
        active = true
        settling = false
        field.forceActiveFocus(Qt.OtherFocusReason)
        field.select(0, Math.max(0, Math.min(name.length, selectionEnd)))
    }

    function tryCommit(restoreFocus: bool) {
        if (!active || settling) return
        const problem = validate ? validate(field.text) : ""
        if (problem !== "") {
            errorText = problem
            if (!field.activeFocus && Window.active) {
                Qt.callLater(() => {
                    if (root.active && !field.activeFocus && Window.active)
                        field.forceActiveFocus(Qt.PopupFocusReason)
                })
            }
            return
        }
        settling = true
        const result = field.text
        errorText = ""
        active = false
        settling = false
        committed(result, restoreFocus)
    }

    function cancel() {
        if (!active || settling) return
        settling = true
        errorText = ""
        active = false
        settling = false
        canceled()
    }

    TextMetrics {
        id: metrics
        font: field.font
        text: field.text
    }

    TextField {
        id: field
        objectName: "FilesRenameField"
        // Editing text must not fire file commands (Delete, Backspace, Ctrl+C, F2).
        readonly property var windowSystemContextKeys: ({filesFocus: false})
        readonly property list<string> windowSystemKeyCapture: ["Escape"]
        readonly property real wantedWidth: Math.min(
            Math.max(44 * root.unit, root.maxWidth),
            Math.max(44 * root.unit, Math.ceil(metrics.advanceWidth) + leftPadding + rightPadding + 8 * root.unit))

        x: root.centered
            ? Math.max(4 * root.unit, Math.min(root.width - width - 4 * root.unit, root.anchorX - width / 2))
            : Math.max(4 * root.unit, Math.min(root.width - width - 4 * root.unit, root.anchorX - leftPadding))
        y: Math.max(0, Math.min(root.height - height, root.anchorY))
        width: wantedWidth
        height: root.fieldHeight
        font: root.textFont
        cornerRadius: 4 * root.unit
        leftPadding: 4 * root.unit
        rightPadding: 4 * root.unit
        horizontalAlignment: root.centered ? TextInput.AlignHCenter : TextInput.AlignLeft
        Accessible.name: qsTranslate("Muxora", "Name")

        onTextEdited: if (root.errorText !== "") root.errorText = root.validate ? root.validate(text) : ""
        onAccepted: root.tryCommit(true)
        onActiveFocusChanged: if (!activeFocus && root.active && !root.settling) root.tryCommit(false)
        Keys.priority: Keys.AfterItem
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Escape) root.cancel()
            event.accepted = true
        }
    }

    RoundRect {
        id: errorBox
        objectName: "FilesRenameError"
        visible: root.active && root.errorText !== ""
        readonly property real belowY: field.y + field.height + 3 * root.unit
        x: Math.max(4 * root.unit, Math.min(root.width - width - 4 * root.unit,
            root.centered ? field.x + (field.width - width) / 2 : field.x))
        y: belowY + height <= root.height - 4 * root.unit ? belowY : Math.max(4 * root.unit, field.y - height - 3 * root.unit)
        width: Math.min(root.width - 8 * root.unit, errorLabel.implicitWidth + 16 * root.unit)
        height: errorLabel.implicitHeight + 8 * root.unit
        radius: 5 * root.unit
        color: GlassTheme.panel
        borderWidth: 1
        borderColor: GlassTheme.destructive

        Label {
            id: errorLabel
            anchors.centerIn: parent
            width: Math.min(implicitWidth, root.width - 24 * root.unit)
            text: root.errorText
            font: GlassTheme.fontOf(GlassTheme.Small)
            color: GlassTheme.destructive
            wrapMode: Text.Wrap
        }
    }
}
