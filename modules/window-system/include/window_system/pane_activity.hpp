#pragma once

#include <QString>

namespace window_system {

// What goes on in a pane, for a user who looks elsewhere.
struct PaneActivity {
    // The more it needs the user, the later.
    enum class State { Idle, Done, Working, Error, Waiting };
    enum class Progress { None, Known, Unknown, Paused, Failed };

    State state = State::Idle;
    QString message; // What it does, has done or waits for.
    Progress progress = Progress::None;
    int percent = -1; // -1 when not known.
    int unread = 0;   // Notices that the user has not seen.
    QString notice;   // The latest of them.

    // Whether there is something to look at, and which of two comes first.
    [[nodiscard]] bool needsUser() const { return state == State::Waiting || state == State::Error || state == State::Done || unread > 0; }
    [[nodiscard]] bool comesBefore(const PaneActivity& other) const
    {
        return state != other.state ? state > other.state : unread > 0 && other.unread == 0;
    }

    friend bool operator==(const PaneActivity&, const PaneActivity&) = default;
};

} // namespace window_system
