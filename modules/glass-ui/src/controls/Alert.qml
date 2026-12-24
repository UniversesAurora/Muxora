// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Asks one question. The first of `buttons` is the one Return presses,
// Escape presses the one marked as `cancel`:
//     buttons: [{ text: qsTr("Delete"), destructive: true }, { text: qsTr("Cancel"), cancel: true }]
T.Popup {
    id: control
    property BackdropItem backdrop
    // Whether it is about its window alone: it then stands in the middle of
    // it like a sheet, and the window turns pale.
    property bool attached: false
    property alias title: body.title
    property alias message: body.message
    property alias buttons: body.buttons
    // Something to fill in, between the text and the buttons.
    default property alias fields: body.fields
    signal chosen(int index)

    parent: T.Overlay.overlay
    modal: true
    focus: true
    closePolicy: T.Popup.NoAutoClose
    width: 260 * GlassTheme.unit
    height: contentItem.implicitHeight + topPadding + bottomPadding
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: !parent ? 0 : attached ? Math.round((parent.height - height) / 2)
        : Math.max(0, Math.round(parent.height * 0.26 - height / 4))
    topPadding: 20 * GlassTheme.unit
    bottomPadding: 16 * GlassTheme.unit
    horizontalPadding: 16 * GlassTheme.unit
    T.Overlay.modal: PaleWindow { visible: control.attached }

    background: GlassPanel {
        backdrop: control.backdrop
        material: GlassMaterial.Dialog
        cornerRadius: 26 * GlassTheme.unit
        veil: Qt.alpha(GlassTheme.pale, control.attached ? GlassTheme.pale.a * control.shown : 0)
    }
    contentItem: AlertBody {
        id: body
        focus: true
        onChosen: index => {
            control.close()
            control.chosen(index)
        }
    }

    // From 0 to 1 as it comes; attached ones also go back.
    property real shown: 0
    property bool leaving: false
    readonly property real size: {
        if (GlassTheme.reduceMotion) return 1
        if (leaving) return attached ? 0.9 + 0.1 * shown : 1
        // Both grow past their size and settle.
        if (attached) {
            if (shown < 0.56) return 0.9 + 0.1175 * Math.pow(shown / 0.56, 2)
            return 1 + 0.00875 * (1 + Math.cos(Math.PI * (shown - 0.56) / 0.44))
        }
        if (shown < 0.6) return Math.pow(0.2 + 0.8 * shown / 0.6, 3) * 1.2
        const rest = (shown - 0.6) / 0.4
        return 1 + 0.2 * Math.cos(0.2 * Math.PI * rest) * Math.pow(1 - rest, 1.5)
    }
    scale: size
    onAboutToShow: leaving = false
    onAboutToHide: leaving = true
    enter: Transition {
        NumberAnimation {
            property: "shown"
            from: 0
            to: 1
            duration: control.attached ? 267 : 400
        }
        NumberAnimation {
            property: "opacity"
            from: 0
            to: 1
            duration: control.attached ? 133 : GlassTheme.reduceMotion ? 150 : 400
        }
    }
    exit: Transition { NumberAnimation { properties: "shown,opacity"; to: 0; duration: control.attached ? 267 : 0 } }
}
