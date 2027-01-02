#pragma once

#include <QPointF>
#include <QString>
#include <Qt>
#include <variant>

namespace terminal_core {

// One key event, with the fields of a QKeyEvent.
struct KeyInput {
    enum class Action : quint8 { Press, Repeat, Release };

    Action action = Action::Press;
    Qt::Key key = Qt::Key_unknown;
    Qt::KeyboardModifiers modifiers;
    QString text;
    // As Windows reports them: bit 8 of the scan code marks an extended key.
    // The scan code says which key it is on layouts without Latin letters.
    quint32 scanCode = 0;
    quint32 virtualKey = 0;
    // Windows reports AltGr as Ctrl+Alt. Set when these two themselves were
    // meant, so that what they typed does not count.
    bool isCtrlAlt = false;
};

// What an input method or the clipboard gave.
struct TextInput {
    QString text;
    bool pasted = false;
};

// Says what was typed, whatever bytes a program wants for it.
using TypedInput = std::variant<KeyInput, TextInput>;

struct MouseInput {
    enum class Action : quint8 { Press, Release, Move };
    // The wheel is reported as presses of its own buttons.
    enum class Button : quint8 { None, Left, Middle, Right, WheelUp, WheelDown, WheelLeft, WheelRight };

    Action action = Action::Press;
    Button button = Button::None; // For a move, the button held, if any.
    Qt::KeyboardModifiers modifiers;
    QPointF position; // Pixels from the corner of the first cell.
};

} // namespace terminal_core
