// SPDX-License-Identifier: MIT
#include "hotkey.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace window_system {

Hotkey hotkeyOf(QKeyCombination combination)
{
    static constexpr std::array<std::pair<Qt::Key, UINT>, 20> named{{{Qt::Key_Escape, VK_ESCAPE}, {Qt::Key_Tab, VK_TAB},
        {Qt::Key_Backtab, VK_TAB}, {Qt::Key_Backspace, VK_BACK}, {Qt::Key_Return, VK_RETURN}, {Qt::Key_Enter, VK_RETURN},
        {Qt::Key_Insert, VK_INSERT}, {Qt::Key_Delete, VK_DELETE}, {Qt::Key_Pause, VK_PAUSE}, {Qt::Key_Print, VK_SNAPSHOT},
        {Qt::Key_Home, VK_HOME}, {Qt::Key_End, VK_END}, {Qt::Key_Left, VK_LEFT}, {Qt::Key_Up, VK_UP}, {Qt::Key_Right, VK_RIGHT},
        {Qt::Key_Down, VK_DOWN}, {Qt::Key_PageUp, VK_PRIOR}, {Qt::Key_PageDown, VK_NEXT}, {Qt::Key_Menu, VK_APPS},
        {Qt::Key_Help, VK_HELP}}};
    const auto held = combination.keyboardModifiers();
    const auto key = combination.key();
    Hotkey result;
    if (held & Qt::ControlModifier) result.modifiers |= MOD_CONTROL;
    if (held & Qt::AltModifier) result.modifiers |= MOD_ALT;
    if (held & Qt::ShiftModifier) result.modifiers |= MOD_SHIFT;
    if (held & Qt::MetaModifier) result.modifiers |= MOD_WIN;
    if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9)) {
        result.key = key;
    } else if (key >= Qt::Key_F1 && key <= Qt::Key_F24) {
        result.key = VK_F1 + (key - Qt::Key_F1);
    } else if (const auto found = std::ranges::find(named, key, &std::pair<Qt::Key, UINT>::first); found != named.end()) {
        result.key = found->second;
    } else if (key < 0x10000) {
        // Any other character is on the key where the keyboard layout has it.
        if (const auto scan = VkKeyScanW(WCHAR(key)); scan != -1) {
            result.key = LOBYTE(scan);
            if (HIBYTE(scan) & 1) result.modifiers |= MOD_SHIFT;
        }
    }
    return result;
}

} // namespace window_system
