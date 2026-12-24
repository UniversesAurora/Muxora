// SPDX-License-Identifier: MIT
import QtQuick.Templates as T
import GlassUi

// The hover tip of items made in C++, which open and close it.
ToolTip {
    popupType: T.Popup.Window
    closePolicy: T.Popup.NoAutoClose
    delay: 0
}
