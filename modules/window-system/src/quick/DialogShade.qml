// SPDX-License-Identifier: MIT
import GlassUi

// Over the window that a dialog belongs to. It outlives the dialog to fade.
PaleWindow {
    property bool open: false
    anchors.fill: parent
    z: 1000
    opacity: open ? 1 : 0
}
