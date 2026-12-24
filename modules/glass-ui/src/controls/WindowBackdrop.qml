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
    readonly property bool ready: behind.picture !== BehindWindow.Awaited || !behind.available
    // Nothing came. Its glass draws nothing then, so it needs a background too.
    readonly property bool missing: behind.picture === BehindWindow.Missing
    source: behind

    BehindWindow {
        id: behind
        anchors.fill: parent
        active: root.used && root.Window.visibility !== Window.Hidden && root.Window.visibility !== Window.Minimized
    }
}
