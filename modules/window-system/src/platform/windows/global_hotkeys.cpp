// SPDX-License-Identifier: MIT
#include "platform/global_hotkeys.hpp"
#include "hotkey.hpp"

#include <QCoreApplication>
#include <utility>

namespace window_system {

GlobalHotkeys::GlobalHotkeys(std::function<void(QKeyCombination)> pressed) : pressed_(std::move(pressed))
{
    qApp->installNativeEventFilter(this); // Its own destructor takes it out.
}

GlobalHotkeys::~GlobalHotkeys()
{
    set({});
}

QList<QKeyCombination> GlobalHotkeys::set(const QList<QKeyCombination>& combinations)
{
    for (int id = 0; id < combinations_.size(); ++id) UnregisterHotKey(nullptr, id);
    combinations_.clear();
    QList<QKeyCombination> refused;
    for (const auto combination : combinations) {
        const auto hotkey = hotkeyOf(combination);
        // Held down, it comes only once.
        if (hotkey.key && RegisterHotKey(nullptr, int(combinations_.size()), hotkey.modifiers | MOD_NOREPEAT, hotkey.key))
            combinations_.append(combination);
        else refused.append(combination);
    }
    return refused;
}

bool GlobalHotkeys::nativeEventFilter(const QByteArray&, void* message, qintptr*)
{
    const auto* native = static_cast<const MSG*>(message);
    if (native->message != WM_HOTKEY || native->hwnd || native->wParam >= size_t(combinations_.size())) return false;
    pressed_(combinations_.at(qsizetype(native->wParam)));
    return true;
}

} // namespace window_system
