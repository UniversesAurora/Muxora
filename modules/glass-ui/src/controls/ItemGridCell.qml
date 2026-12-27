// SPDX-License-Identifier: MIT
import QtQuick

// Base item for an ItemGrid cell. Override `hitsContent` and `contentBounds`
// when empty margin inside the cell should start a rubber-band selection.
Item {
    id: root
    property int row: -1
    property var entry: null
    property bool chosen: false
    property bool accented: false
    property bool current: false
    property bool emphasized: false
    property bool dropTarget: false

    // Whether a point in cell coordinates hits the item itself (icon or label).
    function hitsContent(x: real, y: real): bool {
        return x >= 0 && y >= 0 && x <= width && y <= height
    }
    // Visual content rect in cell coordinates, tested against the rubber band.
    function contentBounds(): rect {
        return Qt.rect(0, 0, width, height)
    }
}
