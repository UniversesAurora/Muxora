#pragma once

#include "common/system_notifications.hpp"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <chrono>
#include <functional>
#include <memory>

class QWindow;

namespace window_system {
class SettingsRegistry;
class WindowManager;
}

namespace muxora {

class SecretStore;
class SystemVerification;

// Keeps others from seeing and using Muxora while the user is away. What runs
// goes on. The windows stay where they are, empty, and take no input but for
// the question that unlocks it.
class AppLock final : public QObject {
    Q_OBJECT

public:
    static void declareSettings(window_system::SettingsRegistry& settings);

    AppLock(window_system::WindowManager& windows, std::unique_ptr<SecretStore> secrets, std::unique_ptr<SystemVerification> system, QObject* parent = nullptr,
            std::chrono::milliseconds minute = std::chrono::minutes(1)); // Shorter in tests.
    ~AppLock() override;

    [[nodiscard]] bool isLocked() const { return locked_; }
    // Only if it can be unlocked again.
    bool lock();
    // If the user wants it locked from the start. The windows are there.
    void started();
    // At once, or when it is unlocked.
    void whenUnlocked(std::function<void()> function);
    // What others may see of it.
    [[nodiscard]] SystemNotification shown(const SystemNotification& notice) const;

signals:
    void changed(bool locked);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void follow();
    void unlock();
    void ask();
    void askAnew();
    void conceal(QWindow& window);
    [[nodiscard]] bool isQuestion(const QWindow* window) const;
    [[nodiscard]] QWindow* questionWindow() const;
    [[nodiscard]] QByteArray password() const;
    void askForPassword(const std::function<void()>& then);

    window_system::WindowManager& windows_;
    std::unique_ptr<SecretStore> secrets_;
    std::unique_ptr<SystemVerification> system_;
    QHash<QWindow*, QString> titles_; // Of those that are empty now.
    QList<std::function<void()>> waiting_;
    QPointer<QWindow> over_; // Where it asks.
    quint64 question_ = 0;
    QString error_; // Why it is still locked.
    QByteArray password_; // As it was kept when it was locked.
    std::chrono::milliseconds minute_;
    std::chrono::milliseconds wait_{}; // So long without use; idle_ may have less left.
    QTimer idle_;
    QElapsedTimer used_;
    bool locked_ = false;
    bool verifying_ = false;
    bool followsScreen_ = false;
};

} // namespace muxora
