#pragma once

namespace terminal_view {

struct InputOptions {
    bool altClickMovesCursor = true;
    double wheelSpeed = 1;
    double fastWheelSpeed = 5; // With Alt, on top of the other.
    bool ctrlWheelZooms = true;
    bool hidePointerWhileTyping = false;
    bool focusFollowsMouse = false;
    bool ctrlAltIsAltGr = true; // On Windows, where both are reported alike.
    bool scrollOnInput = true;

    friend bool operator==(const InputOptions&, const InputOptions&) = default;
};

} // namespace terminal_view
