#pragma once

#include <QtTypes>
#include <optional>

namespace terminal_view {

enum class CursorStyle : quint8 {
    Block,
    Outline,
    LowBlock, // The lower part of the cell, as in old Windows consoles.
    Bar,
    Underline,
    DoubleUnderline,
    None,
};

// The names are those of the editor in VS Code, and they look as there.
enum class CursorBlink : quint8 { Blink, Smooth, Phase, Expand };

// How the cursor gets to another place.
enum class CursorMotion : quint8 {
    Jump,
    Slide,
    Trail, // It is there at once, and what it leaves behind follows.
};

struct CursorOptions {
    // Programs choose between block, bar and underline. Where they choose the
    // one that this is a kind of, it looks like this.
    CursorStyle style = CursorStyle::Block;
    bool blinking = false;
    bool programsChoose = true; // Otherwise these two hold whatever they say.
    // Nothing: the same without the focus.
    std::optional<CursorStyle> withoutFocus = CursorStyle::Outline;
    int thickness = 1; // Of lines, in item units.
    int lowBlockPercent = 25;
    CursorBlink blink = CursorBlink::Blink;
    CursorMotion motion = CursorMotion::Jump;

    friend bool operator==(const CursorOptions&, const CursorOptions&) = default;
};

} // namespace terminal_view
