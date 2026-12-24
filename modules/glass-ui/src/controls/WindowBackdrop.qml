// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// Lets the glass of a window with a transparent background lie over whatever
// is behind that window: other windows and the desktop.
BackdropItem {
    id: root
    // Where the system cannot do this, the window needs a background.
    readonly property bool available: behind.available
    // Whether the window can show itself: it takes a few frames until what is
    // behind it is known.
    readonly property bool ready: behind.ready || !behind.available
    source: behind

    BehindWindow {
        id: behind
        anchors.fill: parent
        active: root.used && root.Window.visibility !== Window.Hidden
    }
}
