#pragma once

#include "grid.hpp"

#include <terminal_core/terminal.hpp>

namespace terminal_core::detail {

// What the user types at a prompt of a shell that reports it (OSC 133). Only
// where it starts is kept; the text is read from the screen when asked for.
class PromptInput {
public:
    explicit PromptInput(GhosttyTerminal terminal)
        : terminal_(terminal)
    {
    }

    void follow(const GhosttyTerminalSemanticPrompt& mark);
    void clear();
    // From its start to the cursor.
    [[nodiscard]] std::optional<CommandLine> read() const;

private:
    void start();

    GhosttyTerminal terminal_;
    // The last cell of the prompt. One that is still blank would not move with
    // the cursor when the window gets narrower.
    TrackedCell promptEnd_;
    bool hasPrompt_ = false; // Otherwise promptEnd_ is where the input starts.
    bool isAside_ = false;   // In a prompt at the right or of a further line.
};

} // namespace terminal_core::detail
