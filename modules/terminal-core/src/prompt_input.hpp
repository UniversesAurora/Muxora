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
    void reset();
    // From its start to the cursor; `manual` falls back to the cursor's row
    // only when the shell has not reported prompts at all.
    [[nodiscard]] std::optional<CommandLine> read(bool manual = false) const;
    [[nodiscard]] QString readAfterCursor(bool manual = false) const;
    [[nodiscard]] CommandLine readCursorRow() const;
    [[nodiscard]] QString readCursorRowAfterCursor() const;
    [[nodiscard]] QString promptText(bool manual = false) const;
    // How often to press the right arrow, or the left one when negative, until
    // the cursor is at a cell of the command line. Zero when that is elsewhere.
    [[nodiscard]] int stepsTo(int column, qint64 row) const;

private:
    void start();

    GhosttyTerminal terminal_;
    // The last cell of the prompt. One that is still blank would not move with
    // the cursor when the window gets narrower.
    TrackedCell promptEnd_;
    bool hasPrompt_ = false;  // Otherwise promptEnd_ is where the input starts.
    bool isAside_ = false;    // In a prompt at the right or of a further line.
    bool integrated_ = false; // The shell reports prompts with OSC 133.
};

} // namespace terminal_core::detail
