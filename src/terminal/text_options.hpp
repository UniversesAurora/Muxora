#pragma once

#include <QByteArray>
#include <chrono>

namespace muxora {

// What the other side of a terminal takes for text. The terminal itself only
// knows UTF-8 and what xterm sends and expects.
struct TextOptions {
    enum class Newline { Return, LineFeed, Both };
    enum class Received { AsItIs, LineFeedOnly, ReturnOnly }; // What ends its lines.

    QByteArray encoding = "UTF-8";
    Newline enter = Newline::Return; // What Enter sends.
    Received received = Received::AsItIs;
    bool backspaceIsControlH = false; // Instead of DEL.
    // Of what the user types, where nobody else shows it. Telnet knows better.
    bool localEcho = false;
    // After each line, for devices that need time to take it.
    std::chrono::milliseconds linePause{0};

    bool operator==(const TextOptions&) const = default;
};

} // namespace muxora
