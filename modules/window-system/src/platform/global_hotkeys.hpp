// SPDX-License-Identifier: MIT
#pragma once

#include <QAbstractNativeEventFilter>
#include <QList>
#include <functional>

namespace window_system {

// Key combinations that come here whatever program is in front.
class GlobalHotkeys final : public QAbstractNativeEventFilter {
public:
    explicit GlobalHotkeys(std::function<void(QKeyCombination)> pressed);
    ~GlobalHotkeys() override;
    // Instead of those before. Returns those that the system refuses, mostly
    // because another program has them.
    QList<QKeyCombination> set(const QList<QKeyCombination>& combinations);
    [[nodiscard]] bool has(QKeyCombination combination) const { return combinations_.contains(combination); }

    bool nativeEventFilter(const QByteArray& type, void* message, qintptr* result) override;

private:
    std::function<void(QKeyCombination)> pressed_;
    QList<QKeyCombination> combinations_; // The index is the number the system knows it by.
};

} // namespace window_system
