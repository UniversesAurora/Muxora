#pragma once

#include "handles.hpp"

#include <terminal_core/input.hpp>
#include <terminal_core/terminal.hpp>

#include <QByteArray>

namespace terminal_core::detail {

// Turns input into the bytes a program expects, which depends on the modes it
// has set in the terminal.
class InputEncoder {
public:
    InputEncoder();

    [[nodiscard]] QByteArray key(GhosttyTerminal terminal, const KeyInput& input);
    [[nodiscard]] QByteArray mouse(GhosttyTerminal terminal, const Size& size, const MouseInput& input);

private:
    KeyEncoderHandle keyEncoder_;
    KeyEventHandle keyEvent_;
    MouseEncoderHandle mouseEncoder_;
    MouseEventHandle mouseEvent_;
};

} // namespace terminal_core::detail
