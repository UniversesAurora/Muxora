#pragma once

#include "grid.hpp"

#include <terminal_core/terminal.hpp>

#include <deque>

namespace terminal_core::detail {

// Where the commands of a shell are that reports its prompts (OSC 133).
class CommandPlaces {
public:
    explicit CommandPlaces(GhosttyTerminal terminal)
        : terminal_(terminal)
    {
    }

    void follow(const GhosttyTerminalSemanticPrompt& mark);
    // The shell is gone, or starts again.
    void stop();
    [[nodiscard]] QList<Command> now() const;

private:
    struct Place {
        TrackedCell prompt;
        Command::State state = Command::State::Running;
    };

    void add(Command::State state);
    void end(Command::State state);

    GhosttyTerminal terminal_;
    std::deque<Place> places_;
    TrackedCell prompt_;         // Of a command that has not been started.
    bool tellsCommands_ = false; // cmd only reports its prompts.
};

} // namespace terminal_core::detail
