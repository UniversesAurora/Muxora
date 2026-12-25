// SPDX-License-Identifier: MIT
#pragma once

#include <QList>
#include <QObject>
#include <QTimer>
#include <functional>
#include <memory>

class QThread;

namespace window_system {

// Those of the key combinations that another program has as global hotkeys,
// which the system gives to it whatever program is in front.
[[nodiscard]] QList<QKeyCombination> hotkeysOfOtherPrograms(const QList<QKeyCombination>& combinations);

// While this program is in front, its shortcuts reach it even where another
// program has them as global hotkeys. All other hotkeys work as ever.
class ShortcutPriority final : public QObject {
public:
    explicit ShortcutPriority(std::function<QList<QKeyCombination>()> shortcuts, QObject* parent = nullptr);
    ~ShortcutPriority() override;
    // After the shortcuts changed.
    void refresh() { refresh_.start(); }

private:
    void restart();

    std::function<QList<QKeyCombination>()> shortcuts_;
    QTimer refresh_;
    std::unique_ptr<QThread> guard_;
};

} // namespace window_system
