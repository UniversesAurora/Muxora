#include "input_encoder.hpp"

#include <algorithm>
#include <array>
#include <string_view>

namespace terminal_core::detail {
namespace {

// Printing keys by where they are, for scan codes 0x02 to 0x35: the row of
// digits, then the three rows of letters, on a US keyboard. A space marks a
// key that is not a printing one.
constexpr char printingKeys[] = "1234567890-=  qwertyuiop[]  asdfghjkl;'` \\zxcvbnm,./";
constexpr quint32 firstPrintingScanCode = 0x02;
constexpr quint32 lastPrintingScanCode = 0x35;
static_assert(sizeof(printingKeys) - 1 == lastPrintingScanCode - firstPrintingScanCode + 1);

struct PrintingKey {
    char character;
    GhosttyKey key;
};
constexpr std::array punctuation{
    PrintingKey{'`', GHOSTTY_KEY_BACKQUOTE},     PrintingKey{'\\', GHOSTTY_KEY_BACKSLASH},
    PrintingKey{'[', GHOSTTY_KEY_BRACKET_LEFT},  PrintingKey{']', GHOSTTY_KEY_BRACKET_RIGHT},
    PrintingKey{',', GHOSTTY_KEY_COMMA},         PrintingKey{'=', GHOSTTY_KEY_EQUAL},
    PrintingKey{'-', GHOSTTY_KEY_MINUS},         PrintingKey{'.', GHOSTTY_KEY_PERIOD},
    PrintingKey{'\'', GHOSTTY_KEY_QUOTE},        PrintingKey{';', GHOSTTY_KEY_SEMICOLON},
    PrintingKey{'/', GHOSTTY_KEY_SLASH},         PrintingKey{' ', GHOSTTY_KEY_SPACE},
};

GhosttyKey keyForCharacter(char32_t character)
{
    if (character >= 'a' && character <= 'z')
        return GhosttyKey(GHOSTTY_KEY_A + int(character - 'a'));
    if (character >= '0' && character <= '9')
        return GhosttyKey(GHOSTTY_KEY_DIGIT_0 + int(character - '0'));
    const auto found = std::ranges::find(punctuation, character, [](const PrintingKey& key) {
        return char32_t(key.character);
    });
    return found == punctuation.end() ? GHOSTTY_KEY_UNIDENTIFIED : found->key;
}

GhosttyKey keypadKey(Qt::Key key)
{
    if (key >= Qt::Key_0 && key <= Qt::Key_9)
        return GhosttyKey(GHOSTTY_KEY_NUMPAD_0 + (key - Qt::Key_0));
    switch (key) {
    case Qt::Key_Plus: return GHOSTTY_KEY_NUMPAD_ADD;
    case Qt::Key_Minus: return GHOSTTY_KEY_NUMPAD_SUBTRACT;
    case Qt::Key_Asterisk: return GHOSTTY_KEY_NUMPAD_MULTIPLY;
    case Qt::Key_Slash: return GHOSTTY_KEY_NUMPAD_DIVIDE;
    case Qt::Key_Period:
    case Qt::Key_Comma: return GHOSTTY_KEY_NUMPAD_DECIMAL;
    case Qt::Key_Enter: return GHOSTTY_KEY_NUMPAD_ENTER;
    case Qt::Key_Up: return GHOSTTY_KEY_NUMPAD_UP;
    case Qt::Key_Down: return GHOSTTY_KEY_NUMPAD_DOWN;
    case Qt::Key_Left: return GHOSTTY_KEY_NUMPAD_LEFT;
    case Qt::Key_Right: return GHOSTTY_KEY_NUMPAD_RIGHT;
    case Qt::Key_Home: return GHOSTTY_KEY_NUMPAD_HOME;
    case Qt::Key_End: return GHOSTTY_KEY_NUMPAD_END;
    case Qt::Key_PageUp: return GHOSTTY_KEY_NUMPAD_PAGE_UP;
    case Qt::Key_PageDown: return GHOSTTY_KEY_NUMPAD_PAGE_DOWN;
    case Qt::Key_Insert: return GHOSTTY_KEY_NUMPAD_INSERT;
    case Qt::Key_Delete: return GHOSTTY_KEY_NUMPAD_DELETE;
    case Qt::Key_Clear: return GHOSTTY_KEY_NUMPAD_BEGIN;
    default: return GHOSTTY_KEY_UNIDENTIFIED;
    }
}

GhosttyKey functionKey(Qt::Key key, quint32 scanCode)
{
    constexpr quint32 extended = 0x100;
    constexpr quint32 rightShift = 0x36;
    if (key >= Qt::Key_F1 && key <= Qt::Key_F25)
        return GhosttyKey(GHOSTTY_KEY_F1 + (key - Qt::Key_F1));
    switch (key) {
    case Qt::Key_Escape: return GHOSTTY_KEY_ESCAPE;
    case Qt::Key_Tab:
    case Qt::Key_Backtab: return GHOSTTY_KEY_TAB;
    case Qt::Key_Backspace: return GHOSTTY_KEY_BACKSPACE;
    case Qt::Key_Return:
    case Qt::Key_Enter: return GHOSTTY_KEY_ENTER;
    case Qt::Key_Insert: return GHOSTTY_KEY_INSERT;
    case Qt::Key_Delete: return GHOSTTY_KEY_DELETE;
    case Qt::Key_Home: return GHOSTTY_KEY_HOME;
    case Qt::Key_End: return GHOSTTY_KEY_END;
    case Qt::Key_PageUp: return GHOSTTY_KEY_PAGE_UP;
    case Qt::Key_PageDown: return GHOSTTY_KEY_PAGE_DOWN;
    case Qt::Key_Up: return GHOSTTY_KEY_ARROW_UP;
    case Qt::Key_Down: return GHOSTTY_KEY_ARROW_DOWN;
    case Qt::Key_Left: return GHOSTTY_KEY_ARROW_LEFT;
    case Qt::Key_Right: return GHOSTTY_KEY_ARROW_RIGHT;
    case Qt::Key_Pause: return GHOSTTY_KEY_PAUSE;
    case Qt::Key_Print: return GHOSTTY_KEY_PRINT_SCREEN;
    case Qt::Key_Menu: return GHOSTTY_KEY_CONTEXT_MENU;
    case Qt::Key_CapsLock: return GHOSTTY_KEY_CAPS_LOCK;
    case Qt::Key_NumLock: return GHOSTTY_KEY_NUM_LOCK;
    case Qt::Key_ScrollLock: return GHOSTTY_KEY_SCROLL_LOCK;
    case Qt::Key_Shift: return scanCode == rightShift ? GHOSTTY_KEY_SHIFT_RIGHT : GHOSTTY_KEY_SHIFT_LEFT;
    case Qt::Key_Control: return scanCode & extended ? GHOSTTY_KEY_CONTROL_RIGHT : GHOSTTY_KEY_CONTROL_LEFT;
    case Qt::Key_Alt: return scanCode & extended ? GHOSTTY_KEY_ALT_RIGHT : GHOSTTY_KEY_ALT_LEFT;
    case Qt::Key_AltGr: return GHOSTTY_KEY_ALT_RIGHT;
    case Qt::Key_Meta:
    case Qt::Key_Super_L: return GHOSTTY_KEY_META_LEFT;
    case Qt::Key_Super_R: return GHOSTTY_KEY_META_RIGHT;
    default: return GHOSTTY_KEY_UNIDENTIFIED;
    }
}

// The character of a printing key with Shift applied but not Ctrl or Alt.
char32_t keyCharacter(const KeyInput& input)
{
    if (input.key < Qt::Key_Space || input.key >= Qt::Key_Escape)
        return 0;
    const char32_t character = char32_t(input.key);
    return input.modifiers & Qt::ShiftModifier ? character : QChar::toLower(character);
}

GhosttyMods modifiers(Qt::KeyboardModifiers modifiers)
{
    GhosttyMods mods = 0;
    if (modifiers & Qt::ShiftModifier)
        mods |= GHOSTTY_MODS_SHIFT;
    if (modifiers & Qt::ControlModifier)
        mods |= GHOSTTY_MODS_CTRL;
    if (modifiers & Qt::AltModifier)
        mods |= GHOSTTY_MODS_ALT;
    if (modifiers & Qt::MetaModifier)
        mods |= GHOSTTY_MODS_SUPER;
    return mods;
}

// Whether the program knows only the classic encoding of keys.
bool usesClassicKeys(GhosttyTerminal terminal)
{
    GhosttyKittyKeyFlags kitty = GHOSTTY_KITTY_KEY_DISABLED;
    ghostty_terminal_get(terminal, GHOSTTY_TERMINAL_DATA_KITTY_KEYBOARD_FLAGS, &kitty);
    bool modifyOtherKeys = false;
    ghostty_terminal_get(terminal, GHOSTTY_TERMINAL_DATA_MODIFY_OTHER_KEYS_STATE_2, &modifyOtherKeys);
    return kitty == GHOSTTY_KITTY_KEY_DISABLED && !modifyOtherKeys;
}

// The library sends Ctrl combinations that the classic encoding cannot tell
// apart, such as Ctrl+I and Tab or Ctrl+Shift+C and Ctrl+C, as sequences that
// most programs do not know and show as text. Send what xterm sends instead.
void applyClassicControl(char32_t character, GhosttyMods& mods, QString& text)
{
    constexpr std::u32string_view encodedByLibrary = U" /0123456789?@\\]^_~";
    character = QChar::toLower(character);
    if (character >= 'a' && character <= 'z') {
        mods = GhosttyMods(mods & ~GHOSTTY_MODS_SHIFT);
        text = QChar(char16_t(character));
    }
    if (character == 'i' || character == 'm' || character == '[') {
        mods = GhosttyMods(mods & ~GHOSTTY_MODS_CTRL);
        text = QChar(char16_t(character & 0x1f));
    } else if ((character < 'a' || character > 'z') && encodedByLibrary.find(character) == std::u32string_view::npos) {
        mods = GhosttyMods(mods & ~GHOSTTY_MODS_CTRL);
    }
}

bool isPrintable(const QString& text)
{
    return !text.isEmpty() && text.front() >= QChar(0x20) && text.front() != QChar(0x7f);
}

// As the same key is reported when it types nothing with Ctrl+Alt.
KeyInput withoutTyped(KeyInput input)
{
    const bool isNamed = (input.virtualKey >= 'A' && input.virtualKey <= 'Z') || (input.virtualKey >= '0' && input.virtualKey <= '9');
    if (isNamed)
        input.key = Qt::Key(input.virtualKey);
    else if (input.scanCode >= firstPrintingScanCode && input.scanCode <= lastPrintingScanCode)
        input.key = Qt::Key(QChar::toUpper(char32_t(printingKeys[input.scanCode - firstPrintingScanCode])));
    input.text.clear();
    return input;
}

// Asks for the needed size only when a sequence does not fit the usual one.
template <typename Encode>
QByteArray encoded(Encode encode)
{
    QByteArray result(128, Qt::Uninitialized);
    size_t written = 0;
    GhosttyResult status = encode(reinterpret_cast<uint8_t*>(result.data()), size_t(result.size()), &written);
    if (status == GHOSTTY_OUT_OF_SPACE) {
        result.resize(qsizetype(written));
        status = encode(reinterpret_cast<uint8_t*>(result.data()), size_t(result.size()), &written);
    }
    result.resize(status == GHOSTTY_SUCCESS ? qsizetype(written) : 0);
    return result;
}

} // namespace

InputEncoder::InputEncoder()
    : keyEncoder_(create<KeyEncoderHandle>(ghostty_key_encoder_new))
    , keyEvent_(create<KeyEventHandle>(ghostty_key_event_new))
    , mouseEncoder_(create<MouseEncoderHandle>(ghostty_mouse_encoder_new))
    , mouseEvent_(create<MouseEventHandle>(ghostty_mouse_event_new))
{
}

QByteArray InputEncoder::key(GhosttyTerminal terminal, const KeyInput& reported)
{
    const KeyInput input = reported.isCtrlAlt && isPrintable(reported.text) ? withoutTyped(reported) : reported;
    ghostty_key_encoder_set_from_terminal(keyEncoder_.get(), terminal);
    const bool windowsRecords = mode(terminal, GHOSTTY_MODE_WIN32_INPUT);
    ghostty_key_encoder_set(keyEncoder_.get(), GHOSTTY_KEY_ENCODER_OPT_WIN32_INPUT, &windowsRecords);

    const bool keypad = input.modifiers & Qt::KeypadModifier;
    GhosttyKey key = keypad ? keypadKey(input.key) : functionKey(input.key, input.scanCode);
    char32_t unshifted = 0;
    char32_t position = 0; // What the key types on a US keyboard.
    if (key == GHOSTTY_KEY_UNIDENTIFIED) {
        const char32_t character = QChar::toLower(keyCharacter(input));
        position = character;
        if (input.scanCode >= firstPrintingScanCode && input.scanCode <= lastPrintingScanCode
            && printingKeys[input.scanCode - firstPrintingScanCode] != ' ')
            position = char32_t(printingKeys[input.scanCode - firstPrintingScanCode]);
        key = keyForCharacter(position);
        // With Shift, Qt names the symbol above a digit or sign, and only the
        // key's place says what it is without.
        const bool shiftedSymbol = input.modifiers & Qt::ShiftModifier && !QChar::isLetter(character);
        unshifted = shiftedSymbol ? position : character;
    }

    GhosttyMods mods = modifiers(input.modifiers);
    if (keypad && ((input.key >= Qt::Key_0 && input.key <= Qt::Key_9) || input.key == Qt::Key_Period))
        mods |= GHOSTTY_MODS_NUM_LOCK;
    QString text = input.text;
    GhosttyMods consumed = 0;
    if (isPrintable(text)) {
        if (input.modifiers & Qt::ShiftModifier)
            consumed |= GHOSTTY_MODS_SHIFT;
        // Windows reports AltGr as Ctrl+Alt. When that typed a character, it
        // is only the way to type it, not a combination for the program.
        constexpr GhosttyMods altGr = GHOSTTY_MODS_CTRL | GHOSTTY_MODS_ALT;
        if ((mods & altGr) == altGr) {
            consumed |= altGr;
            if (!windowsRecords)
                mods = GhosttyMods(mods & ~altGr);
        }
    } else {
        // Qt gives the control character; the encoder wants the plain one.
        const char32_t character = keyCharacter(input);
        text = character != 0 ? QString::fromUcs4(&character, 1) : QString();
    }
    if (mods & GHOSTTY_MODS_CTRL && position != 0 && !windowsRecords && usesClassicKeys(terminal)) {
        const char32_t character = keyCharacter(input);
        applyClassicControl(character < 0x80 ? character : position, mods, text);
    }

    const QByteArray utf8 = text.toUtf8();
    GhosttyKeyEvent event = keyEvent_.get();
    ghostty_key_event_set_action(event, input.action == KeyInput::Action::Release ? GHOSTTY_KEY_ACTION_RELEASE
                                 : input.action == KeyInput::Action::Repeat       ? GHOSTTY_KEY_ACTION_REPEAT
                                                                                  : GHOSTTY_KEY_ACTION_PRESS);
    ghostty_key_event_set_key(event, key);
    ghostty_key_event_set_mods(event, mods);
    ghostty_key_event_set_consumed_mods(event, consumed);
    ghostty_key_event_set_unshifted_codepoint(event, unshifted);
    ghostty_key_event_set_utf8(event, {reinterpret_cast<const uint8_t*>(utf8.constData()), size_t(utf8.size())});
    GhosttyKeyEventWin32 native{};
    native.virtual_key = uint16_t(input.virtualKey);
    native.scan_code = uint16_t(input.scanCode & 0xff);
    native.extended = (input.scanCode & 0x100) != 0;
    ghostty_key_event_set_win32(event, native);

    const QByteArray result = encoded([&](uint8_t* buffer, size_t size, size_t* written) {
        return ghostty_key_encoder_encode(keyEncoder_.get(), event, buffer, size, written);
    });
    ghostty_key_event_set_utf8(event, {}); // The event only borrowed it.
    return result;
}

QByteArray InputEncoder::mouse(GhosttyTerminal terminal, const Size& size, const MouseInput& input)
{
    ghostty_mouse_encoder_set_from_terminal(mouseEncoder_.get(), terminal);
    auto geometry = GHOSTTY_INIT_SIZED(GhosttyMouseEncoderSize);
    geometry.cell_width = uint32_t(size.cellWidth);
    geometry.cell_height = uint32_t(size.cellHeight);
    geometry.screen_width = uint32_t(size.columns * size.cellWidth);
    geometry.screen_height = uint32_t(size.rows * size.cellHeight);
    ghostty_mouse_encoder_set(mouseEncoder_.get(), GHOSTTY_MOUSE_ENCODER_OPT_SIZE, &geometry);
    const bool pressed = input.button != MouseInput::Button::None && input.action != MouseInput::Action::Release;
    ghostty_mouse_encoder_set(mouseEncoder_.get(), GHOSTTY_MOUSE_ENCODER_OPT_ANY_BUTTON_PRESSED, &pressed);

    GhosttyMouseEvent event = mouseEvent_.get();
    ghostty_mouse_event_set_action(event, input.action == MouseInput::Action::Press     ? GHOSTTY_MOUSE_ACTION_PRESS
                                   : input.action == MouseInput::Action::Release ? GHOSTTY_MOUSE_ACTION_RELEASE
                                                                                 : GHOSTTY_MOUSE_ACTION_MOTION);
    // In the order of MouseInput::Button. The protocol numbers the wheel's
    // directions as buttons four to seven.
    constexpr std::array buttons{GHOSTTY_MOUSE_BUTTON_UNKNOWN, GHOSTTY_MOUSE_BUTTON_LEFT, GHOSTTY_MOUSE_BUTTON_MIDDLE,
                                 GHOSTTY_MOUSE_BUTTON_RIGHT,   GHOSTTY_MOUSE_BUTTON_FOUR, GHOSTTY_MOUSE_BUTTON_FIVE,
                                 GHOSTTY_MOUSE_BUTTON_SIX,     GHOSTTY_MOUSE_BUTTON_SEVEN};
    if (input.button == MouseInput::Button::None)
        ghostty_mouse_event_clear_button(event);
    else
        ghostty_mouse_event_set_button(event, buttons[size_t(input.button)]);
    ghostty_mouse_event_set_mods(event, modifiers(input.modifiers));
    ghostty_mouse_event_set_position(event, {float(input.position.x()), float(input.position.y())});
    return encoded([&](uint8_t* buffer, size_t capacity, size_t* written) {
        return ghostty_mouse_encoder_encode(mouseEncoder_.get(), event, buffer, capacity, written);
    });
}

} // namespace terminal_core::detail
