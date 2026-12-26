// SPDX-License-Identifier: MIT
import QtQuick

// Follows the pointer from a press on, also outside of the item: unlike the
// button under it, glass stays pulled until the release.
PointHandler {
    id: root
    property point start
    property point position
    // Changes after `position`, so that a press begins where the pointer is.
    property bool held: false
    // Let go, not taken away by something else.
    signal released()

    onActiveChanged: {
        if (active) start = position = point.position
        held = active
    }
    onPointChanged: if (active) position = point.position
    onGrabChanged: transition => { if (transition === PointerDevice.UngrabPassive) released() }
}
