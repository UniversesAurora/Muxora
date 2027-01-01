// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// One setting: its title, what it does, and the control for its kind.
CardRow {
    id: root
    required property SettingsPageModel page
    required property var setting // As the model describes it.
    readonly property var value: page.values[setting.setting]
    readonly property real unit: GlassTheme.unit
    // The right button, Menu key, or Shift+F10 was pressed on it.
    signal menuRequested(globalPos: point, anchorRect: rect, byKeyboard: bool)

    function write(value: var) { page.write(setting.setting, value) }
    function pointOut() { light.restart() }

    objectName: "SettingRow/" + setting.id
    title: setting.title
    detail: setting.kind === "action" ? value : setting.description

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && event.modifiers === Qt.ShiftModifier)) {
            event.accepted = true
            root.menuRequested(Qt.point(0, 0), ContextMenu.itemRect(control.item ?? root), true)
        }
    }
    ContextMenu.keyboardAnchor: control.item ?? root
    ContextMenu.onRequested: (globalPos, anchorRect, byKeyboard) => root.menuRequested(globalPos, anchorRect, byKeyboard)
    property RoundRect glow: RoundRect {
        parent: root
        z: -1
        anchors.fill: parent
        anchors.leftMargin: -6 * root.unit
        anchors.rightMargin: -6 * root.unit
        anchors.topMargin: 3 * root.unit
        anchors.bottomMargin: 3 * root.unit
        radius: 8 * root.unit
        color: GlassTheme.selectedText
        visible: opacity > 0
        opacity: 0
        SequentialAnimation on opacity {
            id: light
            running: false
            NumberAnimation { to: 1; duration: GlassTheme.reduceMotion ? 0 : 150 }
            PauseAnimation { duration: 700 }
            NumberAnimation { to: 0; duration: GlassTheme.reduceMotion ? 0 : 600 }
        }
    }

    Loader {
        id: control
        readonly property var kinds: ({ toggle: toggle, choice: choice, text: line, slider: slider, json: json, color: color, action: action })
        enabled: root.page.editable[root.setting.setting] === true
        sourceComponent: kinds[root.setting.kind] ?? number
        onLoaded: {
            item.objectName = "SettingControl/" + root.setting.id
            if (root.setting.kind === "action") item.Accessible.description = root.title
            else if (root.setting.kind !== "slider") item.Accessible.name = root.title
        }
    }
    Component {
        id: toggle
        Switch {
            controlSize: GlassTheme.Mini
            checked: root.value === true
            onToggled: root.write(checked)
        }
    }
    Component {
        id: choice
        ComboBox {
            flat: true
            // The mark ends where the other controls do.
            width: Math.min(implicitWidth, 0.6 * root.width)
            textRole: "label"
            model: root.setting.choices
            currentIndex: root.setting.choices.findIndex(choice => choice.value === root.value)
            onActivated: index => root.write(root.setting.choices[index].value)
        }
    }
    Component {
        id: color
        ColorDots {
            colors: root.setting.choices
            value: root.value ?? ""
            onChosen: value => root.write(value)
        }
    }
    Component {
        id: line
        TextField {
            id: field
            width: Math.min(240 * root.unit, 0.5 * root.width)
            maximumLength: root.setting.maximumLength > 0 ? root.setting.maximumLength : 32767
            placeholderText: root.setting.placeholder
            // Typing keeps its text; a change made elsewhere shows once it leaves.
            Binding on text { value: typeof root.value === "string" ? root.value : ""; when: !field.activeFocus; restoreMode: Binding.RestoreNone }
            onEditingFinished: root.write(text)
        }
    }
    component Number: NumberField {
        minimum: root.setting.minimum
        maximum: root.setting.maximum
        step: root.setting.step
        decimals: root.setting.decimals
        suffix: root.setting.suffix
        number: typeof root.value === "number" ? root.value : 0
        onEdited: number => root.write(root.setting.kind === "real" ? number : Math.round(number))
    }
    Component {
        id: number
        Number {}
    }
    Component {
        id: slider
        Row {
            spacing: 10 * root.unit
            Slider {
                anchors.verticalCenter: parent.verticalCenter
                Accessible.name: root.title
                width: 130 * root.unit
                from: root.setting.minimum
                to: root.setting.sliderMaximum
                stepSize: 1
                value: typeof root.value === "number" ? root.value : 0
                onMoved: root.write(Math.round(value))
            }
            Number { Accessible.name: root.title }
        }
    }
    Component {
        id: action
        Button {
            text: root.setting.button
            onClicked: root.page.run(root.setting.setting)
        }
    }
    Component {
        id: json
        Button {
            text: qsTranslate("WindowSystem", "Edit…")
            onClicked: root.page.edit(root.setting.setting)
        }
    }
}
