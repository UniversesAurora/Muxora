// SPDX-License-Identifier: MIT
#include "platform/shortcut_priority.hpp"

#include <QGuiApplication>
#include <QThread>

#include <qt_windows.h>
#include <algorithm>
#include <array>
#include <utility>

namespace window_system {
namespace {

struct Hotkey {
    UINT modifiers = 0;
    UINT key = 0; // 0: no key of this keyboard gives it.
};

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

UINT heldModifiers()
{
    const auto held = [](int key) { return GetAsyncKeyState(key) < 0; };
    return (held(VK_CONTROL) ? MOD_CONTROL : 0) | (held(VK_MENU) ? MOD_ALT : 0) | (held(VK_SHIFT) ? MOD_SHIFT : 0)
        | (held(VK_LWIN) || held(VK_RWIN) ? MOD_WIN : 0);
}

// Raw input can be asked for without the hotkeys of other programs, which
// then get no key while this one is in front. That goes for all of them, so
// it only lasts as long as a key of ours is down.
[[nodiscard]] bool ignoreHotkeys(bool ignore)
{
    const RAWINPUTDEVICE keyboard{0x01, 0x06, DWORD(ignore ? RIDEV_NOHOTKEYS : RIDEV_REMOVE), nullptr};
    return RegisterRawInputDevices(&keyboard, 1, sizeof(keyboard));
}

// Windows asks this thread about every key while the hook is there, and all
// typing waits for the answer; the user interface may be busy.
class Guard final : public QThread {
public:
    explicit Guard(QList<QKeyCombination> shortcuts) : shortcuts_(std::move(shortcuts)) { }

protected:
    void run() override
    {
        for (const auto shortcut : hotkeysOfOtherPrograms(shortcuts_)) taken_.append(hotkeyOf(shortcut));
        if (taken_.isEmpty()) return;
        current_ = this;
        const auto hook = SetWindowsHookExW(WH_KEYBOARD_LL, &Guard::keyChanged, GetModuleHandleW(nullptr), 0);
        if (!hook) return;
        exec();
        UnhookWindowsHookEx(hook);
        if (ignoring_) ignoring_ = !ignoreHotkeys(false);
    }

private:
    static LRESULT CALLBACK keyChanged(int code, WPARAM message, LPARAM data)
    {
        if (code == HC_ACTION) {
            const auto key = reinterpret_cast<const KBDLLHOOKSTRUCT*>(data)->vkCode;
            const bool ours = (message == WM_KEYDOWN || message == WM_SYSKEYDOWN)
                && std::ranges::any_of(std::as_const(current_->taken_), [key, held = heldModifiers()](const Hotkey& hotkey) {
                       return hotkey.key == key && hotkey.modifiers == held;
                   });
            // If it fails, the next key tries again.
            if (ours != current_->ignoring_ && ignoreHotkeys(ours)) current_->ignoring_ = ours;
        }
        return CallNextHookEx(nullptr, code, message, data);
    }

    static inline thread_local Guard* current_ = nullptr;
    QList<QKeyCombination> shortcuts_;
    QList<Hotkey> taken_;
    bool ignoring_ = false;
};

} // namespace

QList<QKeyCombination> hotkeysOfOtherPrograms(const QList<QKeyCombination>& combinations)
{
    // Windows has no list of them, but refuses a second owner.
    constexpr int id = 0x4d58;
    QList<QKeyCombination> result;
    for (const auto combination : combinations) {
        const auto hotkey = hotkeyOf(combination);
        if (!hotkey.key) continue;
        if (RegisterHotKey(nullptr, id, hotkey.modifiers, hotkey.key)) UnregisterHotKey(nullptr, id);
        else if (GetLastError() == ERROR_HOTKEY_ALREADY_REGISTERED) result.append(combination);
    }
    return result;
}

ShortcutPriority::ShortcutPriority(std::function<QList<QKeyCombination>()> shortcuts, QObject* parent)
    : QObject(parent), shortcuts_(std::move(shortcuts))
{
    refresh_.setSingleShot(true);
    refresh_.setInterval(0);
    connect(&refresh_, &QTimer::timeout, this, &ShortcutPriority::restart);
    // Another program may have taken or left a hotkey while it was in front.
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, &ShortcutPriority::refresh);
    refresh();
}

ShortcutPriority::~ShortcutPriority()
{
    if (!guard_) return;
    guard_->quit();
    guard_->wait();
}

void ShortcutPriority::restart()
{
    if (guard_) {
        guard_->quit();
        guard_->wait();
        guard_.reset();
    }
    if (QGuiApplication::applicationState() != Qt::ApplicationActive) return;
    guard_ = std::make_unique<Guard>(shortcuts_());
    guard_->setObjectName(QStringLiteral("ShortcutPriority"));
    guard_->start();
}

} // namespace window_system
